#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

namespace Exchange {
struct Reply {
    QByteArray body;
    QString error;
};

Reply post(const QUrl &endpoint, const QString &user, QByteArray password, const QByteArray &body);
}
