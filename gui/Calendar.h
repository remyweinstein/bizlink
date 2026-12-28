// GPLv2+
#pragma once
#include <QDateTime>
#include <QVariant>
#include <QStringList>
namespace Calendar {
QByteArray request(QDate from);
QByteArray detailsRequest(const QString &id);
QVariantMap parseDetails(const QByteArray &body);
// The pictures of an invitation: first what it has, then the files themselves.
QByteArray picturesRequest(const QString &id);
// Attachments to show, in the order of the text: those it refers to, then attached picture files.
QStringList parsePictures(const QByteArray &body);
QByteArray attachmentsRequest(const QStringList &ids);
QList<QByteArray> parseAttachments(const QByteArray &body);
QVariantList parse(const QByteArray &body,QString &error);
QString conferenceKey(QString link);
QString conferenceTitle(QString title);
// A new meeting: "title", "start", "end", "location", "html" (its text), "people" (addresses), "wanted" (whether they are asked
// for a reply); "private" (others see only the time); "reminder" (minutes before, -1 for none), "show" (free, tentative, busy, oof); "repeat" (daily, workdays, weekly,
// fortnightly, monthly, yearly) with "until", the last day as yyyy-MM-dd. With a Skype conference if it has "link", the web address,
// and "conference", the uri. Exchange sends the invitations.
QByteArray createRequest(const QVariantMap &meeting);
// When people are busy between two moments (Unix time). For each address, in the same order: "state" (known, unknown)
// and "slots" with "start", "end" and "kind" (tentative, busy, oof).
QByteArray availabilityRequest(const QStringList &people,qint64 from,qint64 to);
QVariantList parseAvailability(const QByteArray &body,qint64 from);
// My answer to an invitation, "accept", "tentative" or "decline", with a comment for the organizer.
// It names the version of the meeting, which is asked for first.
QByteArray changeKeyRequest(const QString &id);
QString changeKey(const QByteArray &body);
QByteArray answerRequest(const QString &id,const QString &key,const QString &answer,const QString &text);
// Whether Exchange has made it; if not, error is its reason.
bool created(const QByteArray &body,QString &error);
// The reason in an answer that is a SOAP fault.
QString fault(const QByteArray &body);
}
