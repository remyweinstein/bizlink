// The manager and the employees of a person for the contact card. GPLv2+
#include "Organization.h"
#include "Client.h"
#include <QDateTime>
#include <QXmlStreamReader>
#include <algorithm>

static QByteArray envelope(const QString &version, const QString &body)
{
    return QStringLiteral(R"xml(<?xml version="1.0" encoding="utf-8"?>
        <soap:Envelope xmlns:soap="http://schemas.xmlsoap.org/soap/envelope/"
                       xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
                       xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
          <soap:Header><t:RequestServerVersion Version="%1"/></soap:Header>
          <soap:Body>%2</soap:Body>
        </soap:Envelope>)xml").arg(version, body).toUtf8();
}

QByteArray Organization::request(const QString &entry)
{
    return envelope("Exchange2010_SP2", QStringLiteral(
        "<m:ResolveNames ReturnFullContactData=\"true\" SearchScope=\"ActiveDirectory\" ContactDataShape=\"AllProperties\">"
        "<m:UnresolvedEntry>%1</m:UnresolvedEntry></m:ResolveNames>").arg(entry.toHtmlEscaped()));
}

QByteArray Organization::photoRequest(const QString &email)
{
    return envelope("Exchange2013", QStringLiteral(
        "<m:GetUserPhoto><m:Email>%1</m:Email><m:SizeRequested>HR96x96</m:SizeRequested></m:GetUserPhoto>")
        .arg(email.toHtmlEscaped()));
}

QByteArray Organization::parsePhoto(const QByteArray &body)
{
    QXmlStreamReader xml(body);
    while (!xml.atEnd())
        if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QLatin1String("PictureData"))
            return QByteArray::fromBase64(xml.readElementText().toLatin1());
    return {};
}

QList<Organization::Person> Organization::parse(const QByteArray &body, bool &ok)
{
    ok = false;
    QXmlStreamReader xml(body);
    QList<Person> found;
    Person person;
    Mailbox box;
    enum { Own, Manager, Report } whose = Own;
    bool inside = false, addresses = false;
    while (!xml.atEnd()) {
        xml.readNext();
        const auto tag = xml.name().toString();
        if (xml.isEndElement()) {
            if (tag == "Resolution") { found.append(person); inside = false; }
            else if (tag == "EmailAddresses" || tag == "ImAddresses") addresses = false;
            else if (tag == "ManagerMailbox" || tag == "DirectReports") whose = Own;
            else if (tag == "Mailbox" && inside && !(box.name.isEmpty() && box.address.isEmpty())) {
                if (whose == Report) person.reports.append(box);
                else if (whose == Manager) person.manager = box;
                else {
                    if (person.name.isEmpty()) person.name = box.name;
                    if (box.address.contains('@')) {
                        person.email = box.address.toLower();
                        person.addresses.append(person.email);
                    }
                }
            }
        }
        if (!xml.isStartElement()) continue;
        if (tag == "ResponseCode") {
            const auto code = xml.readElementText();
            ok = code == "NoError" || code == "ErrorNameResolutionNoResults" || code == "ErrorNameResolutionMultipleResults";
        } else if (tag == "Resolution") {
            person = {}; whose = Own; inside = true;
        } else if (!inside) {
            continue;
        } else if (tag == "Mailbox") box = {};
        else if (tag == "ManagerMailbox") whose = Manager;
        else if (tag == "DirectReports") whose = Report;
        else if (tag == "EmailAddresses" || tag == "ImAddresses") addresses = true;
        else if (tag == "Name") box.name = xml.readElementText().simplified();
        else if (tag == "EmailAddress") box.address = xml.readElementText().trimmed();
        else if (tag == "DisplayName") person.name = xml.readElementText().simplified();
        else if (tag == "JobTitle") person.job = xml.readElementText().simplified();
        else if (tag == "Photo") person.picture = QByteArray::fromBase64(xml.readElementText().toLatin1());
        else if (tag == "Manager") {
            // Only the name; the mailbox, when there is one, says more.
            const auto name = xml.readElementText().simplified();
            if (person.manager.name.isEmpty()) person.manager.name = name;
        } else if (tag == "Entry" && addresses) {
            const auto entry = xml.readElementText().trimmed().toLower();
            const bool sip = entry.startsWith("sip:");
            const auto address = sip || entry.startsWith("smtp:") ? entry.section(':', 1) : entry;
            if (!address.contains('@')) continue;
            if (sip) person.sip = address;
            person.addresses.append(address);
        }
    }
    if (xml.hasError()) ok = false;
    return ok ? found : QList<Person>();
}

QStringList Organization::entries(const QString &address)
{
    if (!address.contains('@')) return {address};
    return {"smtp:" + address, "sip:" + address, address};
}

int Organization::match(const QList<Person> &found, const QString &address, const QString &entry)
{
    for (int i = 0; i < found.size(); ++i)
        if (found[i].addresses.contains(address)) return i;
    // Asked by the exact address: whoever it is, it is the one. A bare one may find a namesake.
    return found.size() == 1 && (entry != address || !address.contains('@')) ? 0 : -1;
}

// People are kept under the address they were asked by.
QString Client::staffKey(const QString &id) const
{
    const auto email = peers.value(id).fields.value("email").toString().trimmed().toLower();
    return email.contains('@') ? email : id;
}

void Client::organization(QString id, bool whole)
{
    const auto time = QDateTime::currentSecsSinceEpoch();
    if (!offlineDemo && staffAsked.isEmpty() && time - staffSince > 12 * 3600) {
        staff.clear(); staffPhotos.clear();
        staffSince = time;
    }
    staffFailed.clear();   // a new look, a new try
    staffOf = id; staffWhole = whole;
    organizationStep();
}

// The same person may be known by the mail address and by that of the sign-in.
bool Client::samePerson(const QString &a, const QString &b) const
{
    if (a.isEmpty() || b.isEmpty()) return false;
    if (a == b) return true;
    const auto one = staff.value(a), other = staff.value(b);
    return one.addresses.contains(b) || other.addresses.contains(a) || (!one.id().isEmpty() && one.id() == other.id());
}

// The head of a company may be their own manager, and so among their own employees.
QList<Organization::Mailbox> Client::reports(const QString &key) const
{
    auto list = staff.value(key).reports;
    for (auto i = list.size() - 1; i >= 0; --i)
        if (samePerson(key, list[i].address.toLower())) list.removeAt(i);
    return list;
}

// The managers above a person, the nearest first.
QList<Organization::Mailbox> Client::managers(const QString &key) const
{
    QList<Organization::Mailbox> above;
    QStringList seen{key};
    auto next = key;
    while (above.size() < 10 && staff.contains(next)) {
        const auto manager = staff[next].manager;
        next = manager.address.toLower();
        if (manager.name.isEmpty() && next.isEmpty()) break;
        if (std::any_of(seen.cbegin(), seen.cend(), [&](const QString &who) { return samePerson(who, next); })) break;
        seen.append(next);
        above.append(manager);
    }
    return above;
}

void Client::organizationStep()
{
    if (!staffOf.isEmpty() && client && mode == "online" && !ews.isEmpty()) {
        const auto want = [this](const QString &address) {
            const auto key = address.toLower();
            if (!key.isEmpty() && !staff.contains(key) && !staffFailed.contains(key)) askStaff(key, 0);
        };
        const auto key = staffKey(staffOf);
        want(key);
        const auto above = managers(key);
        for (int i = 0; i < above.size() && (!i || staffWhole); ++i) want(above[i].address);
        if (staffWhole && staff.contains(key)) {
            if (!above.isEmpty())
                for (const auto &peer : reports(above.first().address.toLower())) want(peer.address);
            for (const auto &report : reports(key)) want(report.address);
        }
    }
    Q_EMIT organizationChanged();
}

void Client::askStaff(const QString &key, int attempt)
{
    if (staffAsked.contains(key) || staffAsked.size() >= 6) return;   // the answers ask for the rest
    staffAsked.insert(key);
    const auto entry = Organization::entries(key).at(attempt);
    askExchange(Organization::request(entry), [this, key, attempt, entry](const QByteArray &body) {
        staffAsked.remove(key);
        bool ok = false;
        const auto found = Organization::parse(body, ok);
        const int i = Organization::match(found, key, entry);
        if (i >= 0) {
            staff[key] = found[i];
            if (!found[i].picture.isEmpty()) staffPhotos[key] = avatarSource(found[i].picture);
            askStaffPhoto(key);
        } else if (ok && attempt + 1 < Organization::entries(key).size()) {
            askStaff(key, attempt + 1);
        } else staffFailed.insert(key);
        organizationStep();
    });
}

void Client::askStaffPhoto(const QString &key)
{
    const auto &person = staff[key];
    if (staffPhotos.contains(key) || person.email.isEmpty() || !peers.value(person.id()).photo.isEmpty()) return;
    staffPhotos[key].clear();   // asked once
    askExchange(Organization::photoRequest(person.email), [this, key](const QByteArray &body) {
        const auto picture = Organization::parsePhoto(body);
        if (picture.isEmpty()) return;
        staffPhotos[key] = avatarSource(picture);
        Q_EMIT organizationChanged();
    });
}

QVariantMap Client::staffRow(const Organization::Mailbox &box) const
{
    const auto key = box.address.toLower();
    const auto person = staff.value(key);
    auto id = person.id();
    if (id.isEmpty() && key.contains('@')) id = key;
    const auto peer = peers.value(id);
    auto title = peer.name;
    if (title.isEmpty()) title = person.name;
    if (title.isEmpty()) title = box.name;
    if (title.isEmpty()) title = id;
    return {{"uri", id}, {"title", title}, {"job", person.job}, {"self", id == staffOf || samePerson(key, staffKey(staffOf))},
            {"own", id == user}, {"photo", peer.photo.isEmpty() ? staffPhotos.value(key) : peer.photo}};
}

QVariantMap Client::organizationInfo() const
{
    if (staffOf.isEmpty()) return {};
    const auto key = staffKey(staffOf);
    const auto above = managers(key);
    QVariantMap shown{{"uri", staffOf}, {"loading", !staffAsked.isEmpty()}};
    if (!above.isEmpty()) shown["manager"] = staffRow(above.first());
    const auto team = reports(key);
    shown["known"] = !above.isEmpty() || !team.isEmpty();
    shown["person"] = staffRow({{}, key});
    if (!staffWhole) return shown;
    const auto rows = [this](const QList<Organization::Mailbox> &list) {
        QVariantList people;
        for (const auto &box : list) people.append(staffRow(box));
        std::sort(people.begin(), people.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap()["title"].toString().localeAwareCompare(b.toMap()["title"].toString()) < 0;
        });
        return people;
    };
    QVariantList chain, peers;
    for (const auto &manager : above) chain.prepend(staffRow(manager));
    // Everybody with the same manager, the person too; nobody but the person is no list.
    if (!above.isEmpty()) peers = rows(reports(above.first().address.toLower()));
    if (peers.size() == 1 && peers.first().toMap()["self"].toBool()) peers.clear();
    shown["chain"] = chain;
    shown["peers"] = peers;
    shown["people"] = rows(team);
    return shown;
}

// Somebody from the list, who may be neither a contact nor in the history.
void Client::openColleague(QString id, QString name)
{
    if (mode != "online" || !id.contains('@') || id == user) return;
    auto &p = peers[id];
    if (p.name.isEmpty()) p.name = name;
    select(id);
}
