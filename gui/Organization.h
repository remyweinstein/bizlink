// GPLv2+
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
// Who leads whom, as Exchange tells it from Active Directory (EWS ResolveNames).
namespace Organization {
struct Mailbox {
    QString name, address;   // the address may be an Exchange one ("/o=…"), or missing
};
struct Person {
    QString name, job, email, sip;
    QStringList addresses;   // all of the person's, in lower case
    QByteArray picture;
    Mailbox manager;
    QList<Mailbox> reports;
    // The address the person is known by here: that of the sign-in, else the mail.
    QString id() const { return sip.isEmpty() ? email : sip; }
};
QByteArray request(const QString &entry);
// ok: Exchange answered, be it with nobody found.
QList<Person> parse(const QByteArray &body, bool &ok);
// What to ask for an address, one after another until somebody is found.
QStringList entries(const QString &address);
// The person with this address among the found ones, or -1.
int match(const QList<Person> &found, const QString &address, const QString &entry);
QByteArray photoRequest(const QString &email);
QByteArray parsePhoto(const QByteArray &body);
}
