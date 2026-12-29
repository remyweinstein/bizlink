// GPLv2+. The number over the icon in the dock of Ubuntu, in KDE and in other panels that
// know the signal of the Unity launcher; the rest do not notice it.
#pragma once
#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariantMap>

namespace LauncherCount {

// urgent: a new message waits, the icon asks for attention.
inline void show(int count, bool urgent)
{
    auto update=QDBusMessage::createSignal("/com/canonical/unity/launcherentry/1",
                                           "com.canonical.Unity.LauncherEntry","Update");
    update << QStringLiteral("application://bizlink.desktop")
           << QVariantMap{{"count",qint64(count)},{"count-visible",count>0},{"urgent",urgent}};
    QDBusConnection::sessionBus().send(update);
}

}
