// GPLv2+. GNOME may provide notifications without a system tray.
#pragma once
#include "Client.h"
#include <QCoreApplication>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

class DesktopAlerts final : public QObject {
    Q_OBJECT
    Client &client;
    QHash<uint,QString> targets;
    QDBusInterface service{"org.freedesktop.Notifications","/org/freedesktop/Notifications",
                           "org.freedesktop.Notifications"};
public:
    explicit DesktopAlerts(Client &c) : client(c) {
        auto bus=service.connection();
        bus.connect(service.service(),service.path(),service.interface(),"ActionInvoked",
                    this,SLOT(clicked(uint,QString)));
        bus.connect(service.service(),service.path(),service.interface(),"NotificationClosed",
                    this,SLOT(closed(uint,uint)));
        connect(&client,&Client::stateChanged,this,[this]{targets.clear();});
    }
    bool available() const { return service.isValid(); }
    void send(QString title,QString body,QString target) {
        auto call=service.asyncCall("Notify",QString("BizLink"),uint(0),QString("mail-unread"),
            title,body.toHtmlEscaped(),QStringList{"default",QCoreApplication::translate("Client","Open")},QVariantMap{},int(-1));
        auto watcher=new QDBusPendingCallWatcher(call,this);
        connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,target,account=client.account()]{
            QDBusPendingReply<uint> reply=*watcher;
            if (!reply.isError() && client.account()==account) targets.insert(reply.value(),target);
            watcher->deleteLater();
        });
    }
private Q_SLOTS:
    void clicked(uint id,QString action) {
        if (action=="default" && targets.contains(id)) client.activateNotification(targets.take(id));
    }
    void closed(uint id,uint) { targets.remove(id); }
};
