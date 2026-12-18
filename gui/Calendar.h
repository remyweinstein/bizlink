// GPLv2+
#pragma once
#include <QDateTime>
#include <QVariant>
namespace Calendar {
QByteArray request(QDate from);
QByteArray detailsRequest(const QString &id);
QVariantMap parseDetails(const QByteArray &body);
QVariantList parse(const QByteArray &body,QString &error);
QString conferenceKey(QString link);
QString conferenceTitle(QString title);
}
