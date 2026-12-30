// System idle time, suspend and resume. GPLv2+
#include "Client.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QNetworkInformation>
#include <QScreen>
#include <QSettings>
#include <utility>
#include <vector>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(Q_OS_WIN)
#include <QAbstractNativeEventFilter>
#include <windows.h>
class PowerEvents final : public QObject, public QAbstractNativeEventFilter {
public:
    explicit PowerEvents(Client *client):QObject(client) { qApp->installNativeEventFilter(this); }
    bool nativeEventFilter(const QByteArray &,void *raw,qintptr *) override {
        const auto msg=static_cast<MSG*>(raw);
        if (msg->message==WM_POWERBROADCAST) {
            if (msg->wParam==PBT_APMSUSPEND) static_cast<Client*>(parent())->power(true);
            if (msg->wParam==PBT_APMRESUMEAUTOMATIC) static_cast<Client*>(parent())->power(false);
        }
        return false;
    }
};
#elif defined(Q_OS_LINUX)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#ifdef HAVE_XSCREENSAVER
#include <cstdlib>
#include <xcb/screensaver.h>

// Any X11 desktop (Cinnamon, Xfce, MATE...): the X server itself knows when the last
// input was. Under Wayland XWayland sees only the input to its own windows.
static bool x11Idle(double &seconds)
{
    if (qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) return false;
    const auto app=qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    const auto x11=app ? app->connection() : nullptr;
    if (!x11 || xcb_connection_has_error(x11)) return false;
    const auto extension=xcb_get_extension_data(x11,&xcb_screensaver_id);
    if (!extension || !extension->present) return false;
    const auto root=xcb_setup_roots_iterator(xcb_get_setup(x11)).data->root;
    const auto info=xcb_screensaver_query_info_reply(x11,xcb_screensaver_query_info(x11,root),nullptr);
    if (!info) return false;
    seconds=info->ms_since_user_input/1000.;
    free(info);
    return true;
}
#endif
#endif

void Client::watchNetwork()
{
    offlineGrace.setSingleShot(true);
    offlineGrace.setInterval(8000);
    connect(&offlineGrace,&QTimer::timeout,this,[this] {
        if (mode=="online" && client && !offlineDemo) lost(tr("No network connection"));
    });
    if (!QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Reachability)) return;
    connect(QNetworkInformation::instance(),&QNetworkInformation::reachabilityChanged,this,
            [this](QNetworkInformation::Reachability reach) {
        using R=QNetworkInformation::Reachability;
        if (offlineDemo || reach==R::Unknown) return;
        if (reach==R::Disconnected) {
            // The connection is dead if the network stays away: reconnect right
            // when it is back rather than wait for TCP to time out.
            if (mode=="online") { recordLog(tr("The network is gone")); offlineGrace.start(); }
            return;
        }
        // Local or site reach is enough: the server may be inside the company network.
        offlineGrace.stop();
        if (mode=="retry" && !client && !asleep) {
            recordLog(tr("The network is back, reconnecting"));
            reconnect.start(500);
        }
    });
}

void Client::watchPower()
{
#ifdef SFB_QT_MAC
    apple_watch(this,[](void *ctx,bool sleep){ static_cast<Client*>(ctx)->power(sleep); });
#elif defined(Q_OS_WIN)
    new PowerEvents(this);
#elif defined(Q_OS_LINUX)
    QDBusConnection::systemBus().connect("org.freedesktop.login1","/org/freedesktop/login1",
        "org.freedesktop.login1.Manager","PrepareForSleep",this,SLOT(power(bool)));
#endif
}

void Client::power(bool sleep)
{
    if (offlineDemo || asleep==sleep) return;
    if (sleep) {
        if (mode!="online" && mode!="retry") return;
        asleep=true;
        if (client && mode=="online") sfb_client_deregister(client);
        lost(tr("Going to sleep"));
        reconnect.stop();
    } else {
        asleep=false;
        if (mode=="retry") reconnect.start(1500);
    }
}

int Client::idleMinutes(const char *key) const
{
    return qBound(1,QSettings().value(key,15).toInt(),360);
}

// First "Inactive", then "Away", as Skype for Business does. "Away" is set as the user's
// own status: it stays until they are back.
void Client::updateIdle(double seconds)
{
    if (mode!="online") return;
    // Much sooner than "Inactive": who went away with the phone should get new messages there.
    if (const bool here=seconds<120 || !calls.isEmpty(); here!=present) {
        present=here;
        if (client) sfb_set_present(client,here);
    }
    const int first=idleMinutes("inactiveMinutes")*60, second=first+idleMinutes("awayMinutes")*60;
    if (seconds<first) {
        if (idleAway) {
            idleAway=false;
            if (ownStatus==8) status(1,ownNote);
        }
        if (inactive) {
            inactive=false;
            if (ownStatus==3) ownStatus=1;   // else a meeting or a call has begun meanwhile
            sfb_set_idle(client,false);
            Q_EMIT peopleChanged();
        }
        return;
    }
    if (idleAway || !calls.isEmpty() || ownStatus<1 || ownStatus>3) return;
    if (seconds>=second) {
        status(8,ownNote);
        idleAway=true;
    } else if (!inactive) {
        inactive=true;
        ownStatus=3;
        sfb_set_idle(client,true);
        Q_EMIT peopleChanged();
    }
}

// While the screen is duplicated others may be looking at it: no messages then.
void Client::updateMirrored(bool on)
{
    if (mode!="online" || on==mirrored) return;
    // Back from "Away" or from presenting the status changes by itself: wait for that.
    if (on && (idleAway || inactive || ownStatus==17)) return;
    mirrored=on;
    if (on) {
        const int before=publishableStatus(ownStatus);
        if (before!=1 && before!=4) return;
        status(6,ownNote);
        beforeMirror=before;
    } else if (const int before=std::exchange(beforeMirror,0); before && publishableStatus(ownStatus)==6)
        status(before,ownNote);
}

static bool screenMirrored()
{
#ifdef SFB_QT_MAC
    return apple_mirrored();
#elif defined(Q_OS_WIN)
    UINT32 paths=0, modes=0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&paths,&modes)!=ERROR_SUCCESS) return false;
    std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
    std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths,path.data(),&modes,mode.data(),nullptr)!=ERROR_SUCCESS) return false;
    // Duplicated displays show the same source.
    for (UINT32 i=0;i<paths;++i) for (UINT32 j=0;j<i;++j) {
        const auto &a=path[i].sourceInfo, &b=path[j].sourceInfo;
        if (a.id==b.id && a.adapterId.LowPart==b.adapterId.LowPart && a.adapterId.HighPart==b.adapterId.HighPart) return true;
    }
    return false;
#else
    const auto screens=QGuiApplication::screens();
    for (int i=0;i<screens.size();++i) for (int j=0;j<i;++j)
        if (!screens[i]->geometry().isEmpty() && screens[i]->geometry().topLeft()==screens[j]->geometry().topLeft()) return true;
    return false;
#endif
}

void Client::checkIdle()
{
    if (!offlineDemo) updateMirrored(settings().value("mirroredDnd",true).toBool() && screenMirrored());
#ifdef SFB_QT_MAC
    updateIdle(apple_idle());
#elif defined(Q_OS_WIN)
    LASTINPUTINFO info={sizeof(LASTINPUTINFO),0};
    if (GetLastInputInfo(&info)) updateIdle(DWORD(GetTickCount()-info.dwTime)/1000.);
#elif defined(Q_OS_LINUX)
#ifdef HAVE_XSCREENSAVER
    double seconds=0;
    if (x11Idle(seconds)) { updateIdle(seconds); return; }
#endif
    // Wayland: GNOME, or Cinnamon with its fork of Mutter.
    const bool cinnamon=qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("Cinnamon");
    const QString name=cinnamon ? "org.cinnamon.Muffin.IdleMonitor" : "org.gnome.Mutter.IdleMonitor";
    const QString path=cinnamon ? "/org/cinnamon/Muffin/IdleMonitor/Core" : "/org/gnome/Mutter/IdleMonitor/Core";
    auto req=QDBusMessage::createMethodCall(name,path,name,"GetIdletime");
    auto watcher=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(req,3000),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,g=epoch.load()](QDBusPendingCallWatcher *w){
        QDBusPendingReply<qulonglong> result=*w;
        if (!result.isError() && g==epoch.load()) updateIdle(result.value()/1000.);
        w->deleteLater();
    });
#endif
}
