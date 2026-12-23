#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

namespace Exchange {
struct Reply {
    QByteArray body;
    QString error;
};

// Without a password: the account Windows was signed in with.
Reply post(const QUrl &endpoint, const QString &user, QByteArray password, const QByteArray &body);
}
