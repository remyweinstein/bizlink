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
    auto req=QDBusMessage::createMethodCall("org.gnome.Mutter.IdleMonitor",
        "/org/gnome/Mutter/IdleMonitor/Core","org.gnome.Mutter.IdleMonitor","GetIdletime");
    auto watcher=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(req,3000),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,g=epoch.load()](QDBusPendingCallWatcher *w){
        QDBusPendingReply<qulonglong> result=*w;
        if (!result.isError() && g==epoch.load()) updateIdle(result.value()/1000.);
        w->deleteLater();
    });
#endif
}
