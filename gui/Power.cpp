// System idle time, suspend and resume. GPLv2+
#include "Client.h"
#include <QCoreApplication>
#include <QNetworkInformation>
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
#include <QGuiApplication>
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

void Client::updateIdle(double seconds)
{
    if (mode!="online") return;
    if (seconds>=600 && !idleAway && calls.isEmpty() && (ownStatus==1 || ownStatus==2)) {
        status(8,ownNote);
        idleAway=true;
    } else if (seconds<600 && idleAway) {
        idleAway=false;
        if (ownStatus==8) status(1,ownNote);
    }
}

void Client::checkIdle()
{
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
