// GPLv2+
#include "Client.h"
#include "Calendar.h"
#include <gio/gio.h>
#include <openssl/crypto.h>
#include <QDateTime>
#include <QDesktopServices>
#include <QRegularExpression>
#include <algorithm>
#include <array>
#include <QSettings>
#include <QCoreApplication>
#include <QFileInfo>
#include <QCryptographicHash>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(SFB_QT_MEDIA)
#include "gstreamer/devices.h"
#endif

// As Skype for Business 2016 names itself.
static constexpr auto officialAgent = "UCCAPI/16.0.13628.20000 OC/16.0.13628.20274 (Skype for Business)";

static QString address(QString s)
{
    s = s.trimmed().toLower();
    return s.startsWith("sip:") ? s.mid(4) : s;
}

Client::Client()
{
    // QML hears a signal before any connection made here: with peopleChanged itself
    // it would still read the old lists.
    connect(this, &Client::peopleChanged, this, [this] {
        peopleShown.reset();
        callsShown.reset();
        Q_EMIT listsChanged();
    });
    watchPower();
    watchNetwork();
    // Qt on macOS and Windows does not normally dispatch the GLib default context.
    // Keep callbacks on the GUI thread, with bounded work per event-loop turn.
#ifndef SFB_QT_MAC
    connect(&pump, &QTimer::timeout, this, [] {
        for (int i = 0; i < 32 && g_main_context_iteration(nullptr, false); ++i) {}
    });
#endif
    periodic.setInterval(500);
    connect(&periodic, &QTimer::timeout, this, &Client::tick);
    reconnect.setSingleShot(true);
    connect(&reconnect, &QTimer::timeout, this, &Client::retry);
    persist.setSingleShot(true);
    connect(&persist, &QTimer::timeout, this, &Client::saveHistory);
    // All contacts online, one at a time so as not to burden the server.
    // Started by their statuses, stops when there is nobody left to ask.
    probing.setInterval(2500);
    connect(&probing, &QTimer::timeout, this, [this] {
        const auto id=mode=="online" ? nextProbe() : QString();
        if (id.isEmpty()) probing.stop(); else probe(id);
    });
    // Contacts tell their status themselves; other people are asked, all at once.
    asking.setSingleShot(true);
    connect(&asking, &QTimer::timeout, this, &Client::askStrangers);
    noticeTime.setSingleShot(true);
    noticeTime.setInterval(20000);
    returnWait.setSingleShot(true);
    returnWait.setInterval(20000);
    connect(&returnWait, &QTimer::timeout, this, [this]{ returnFailed(); });
    connect(&noticeTime, &QTimer::timeout, this, [this] {
        // Why the sign-in failed stays on the sign-in page.
        if (mode != "login") dismiss();
    });
    refresh.setSingleShot(true);
    connect(&refresh, &QTimer::timeout, this, &Client::peopleChanged);
    // The list of chats shows the draft after a pause: not rebuilt for every letter.
    draftPause.setSingleShot(true);
    connect(&draftPause, &QTimer::timeout, this, &Client::peopleChanged);
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, this, [this] {
        lost(tr("The server did not answer in %1 seconds.").arg(deadline.interval() / 1000));
    });
    connect(&pageSignIn, &SignIn::done, this, &Client::signedInOnPage);
    connect(&pageSignIn, &SignIn::failed, this, &Client::pageFailed);
    connect(&pageSignIn, &SignIn::showPage, this, [](const QUrl &page) { QDesktopServices::openUrl(page); });
}

Client::~Client()
{
#ifdef SFB_QT_MAC
    apple_watch(nullptr,nullptr);
#endif
    saveHistory();
    disconnectCore();
    OPENSSL_cleanse(credential.data(), credential.size());
}

void Client::disconnectCore()
{
    deadline.stop();
    closeMedia();
    if (client) sfb_client_free(client);
    client = nullptr;
    ++epoch;
    for (auto &p:peers) for (auto &row:p.items) {
        auto m=row.toMap();
        if (m.value("receipt")=="pending") { m["receipt"]="unknown"; row=m; }
    }
}

void Client::warn(const QString &reason, bool stays)
{
    problem = nativeText(reason);
    problemSettings.clear();
    if (problem.isEmpty() || stays) noticeTime.stop();
    else noticeTime.start();
    Q_EMIT errorChanged();
}

void Client::dismiss() { warn({}); }

void Client::reset(bool keepLog)
{
    deadline.stop();
    refresh.stop();
    draftPause.stop();
    pump.stop();
    saveHistory();
    disconnectCore();
    periodic.stop();
    reconnect.stop();
    persist.stop();
    asleep = wasOnline = idleAway = inactive = mirrored = false;
    beforeMirror = 0;
    attempts = 0;
    historyFile.clear();
    recorded.setFolder({});
    OPENSSL_cleanse(credential.data(), credential.size());
    credential.clear();
    kerberos = browser = pageDeclined = false;
    pageSignIn.clear();
    meetings.clear(); recentCalls.clear(); directory.clear();
    calendarTitles.clear(); conferenceTopics.clear();
    if (!keepLog) {
        journal.clear();
        Q_EMIT logChanged();
    }
    ews.clear(); calendarError.clear();
    reminded.clear(); requests.clear(); ownNote.clear(); ownName.clear();
    mode = "login";
    offlineDemo = false;
    active.clear();
    user.clear();
    peers.clear();
    bizlinkUsers.clear();
    skyworkUsers.clear();
    skypeUsers.clear();
    probed.clear();
    answered.clear();
    silent.clear();
    skypeStatus.clear();
    noDevice.clear();
    askedAgain.clear();
    probing.stop();
    asking.stop();
    callChats.clear();
    callRooms.clear();
    returning.clear();
    returnWait.stop();
    addingRoom.clear();
    ownStatus = 0;
    resumeStatus = 0;
    resumeNote.clear();
    offlineGrace.stop();
    dismiss();
    Q_EMIT stateChanged();
    Q_EMIT selectedChanged();
    Q_EMIT peopleChanged();
    Q_EMIT messagesChanged();
}

void Client::logout(bool explicitExit)
{
    if (explicitExit && !offlineDemo && !QCoreApplication::closingDown()) setting("auto", false);
    if (client && mode == "online") {
        mode = "closing";
        Q_EMIT stateChanged();
        sfb_client_deregister(client);
        deadline.stop();
        QTimer::singleShot(500, this, [this] { if (mode == "closing") reset(); });
    } else if (mode != "closing") reset();
}

void Client::login(QString id, QString loginName, QString password, QString host, QString port)
{
    if (mode != "login" && mode != "retry" && !(mode == "connecting" && !client)) return;
    id = address(id);
    host = host.trimmed();
    port = port.trimmed();
    const int auth = settings().value("auth", SFB_AUTH_NTLM).toInt();
    const bool ticket = auth == SFB_AUTH_KERBEROS, page = auth == SFB_AUTH_BROWSER;
    if (ticket || page) password.clear();
    if (!id.contains(QRegularExpression("^[^@\\s]+@[^@\\s]+$")) || (password.isEmpty() && !ticket && !page)) {
        warn(ticket || page ? tr("Enter the SIP address.") : tr("Enter the SIP address and the password."));
        return;
    }
    if ((!host.isEmpty() && !host.contains(QRegularExpression("^[a-zA-Z0-9.-]+$"))) || !port.toUShort()) {
        warn(tr("Enter the server name without a protocol and a port from 1 to 65535."));
        return;
    }
#ifndef SFB_QT_MAC
    if (!g_tls_backend_supports_tls(g_tls_backend_get_default())) {
        warn(tr("The GIO TLS module was not found. Check the glib-networking setup."));
        return;
    }
#endif
    dismiss();
    if (mode == "login") {
        journal.clear();
        Q_EMIT logChanged();
    }
    profile = id; this->loginName = loginName; hostName = host; servicePort = port;
    credential = password.toUtf8();
    kerberos = ticket;
    browser = page;
    pageDeclined = false;
    auto sip = id.toUtf8(), name = loginName.trimmed().toUtf8(), secret = password.toUtf8();
    auto server = host.toUtf8(), service = port.toUtf8();
    // Some servers let in only the clients they know by name.
    const char *agent = settings().value("clientName").toString() == "official" ? officialAgent : nullptr;
    sfb_config cfg{sip.constData(), name.constData(), secret.constData(), server.constData(),
                   service.constData(), SFB_TRANSPORT_TLS, auth, agent, settings().value("protocolLog").toBool()};
    const char *reason = nullptr;
    client = sfb_client_new(&cfg, event, this, &reason);
    OPENSSL_cleanse(secret.data(), secret.size());
    if (!client) {
        if (wasOnline) { lost(reason ? QString::fromUtf8(reason) : tr("Could not restore the connection.")); return; }
        OPENSSL_cleanse(credential.data(),credential.size());
        credential.clear();
        if (mode == "connecting") reset(true);
        warn(reason ? QString::fromUtf8(reason) : tr("Could not create the client."));
        return;
    }
    if (page) {
        const auto tokens = pageSignIn.tokens();
        for (auto it = tokens.cbegin(); it != tokens.cend(); ++it)
            sfb_client_set_token(client, it.key().toUtf8().constData(), it->value.constData(), it->expires);
    }
#ifdef SFB_QT_MAC
    apple_session(client);
#elif defined(SFB_QT_MEDIA)
    gst_session(client);
    gst_on_screen(screenShown,this);
#endif
    sfb_set_presenting_dnd(client, settings().value("presentingDnd", true).toBool());
    mode = wasOnline ? "retry" : "connecting";
    Q_EMIT stateChanged();
#ifndef SFB_QT_MAC
    pump.start(16);
#endif
    // Without a server name several addresses are tried in turn.
    deadline.start(host.isEmpty() ? 60000 : 25000);
    sfb_client_connect(client);
}

// A person, not a chat or a service, whose client has not told its name yet.
bool Client::unknownClient(const QString &id, const Person &p) const
{
    return !p.multi && !p.fields.contains("disabled") && id!=user && id.contains('@') && !id.contains(';')
        && !bizlinkUsers.contains(id) && !skyworkUsers.contains(id) && !skypeUsers.contains(id);
}

// The people of a meeting by name, the user last.
QVariantList Client::attendees(const Person &meeting) const
{
    QVariantList rows;
    for (auto it=meeting.attendees.cbegin();it!=meeting.attendees.cend();++it) {
        auto row=personFor(it.key());
        const auto known=peers.value(it.key()).name;
        const auto &title=known.isEmpty()?it->name:known;
        if (!title.isEmpty()) row["title"]=title;
        row["audio"]=it->audio;
        row["camera"]=it->camera;
        row["muted"]=it->muted;
        row["audioId"]=it->audioId;
        row["videoId"]=it->videoId;
        row["me"]=it.key()==user;
        row["presenter"]=meeting.presenters.contains(it.key());
        row["organizer"]=it.key()==organizerOf(meeting);
        rows.append(row);
    }
    std::sort(rows.begin(),rows.end(),[](const QVariant &left,const QVariant &right) {
        const auto a=left.toMap(), b=right.toMap();
        if (a["me"]!=b["me"]) return b["me"].toBool();
        return a["title"].toString().localeAwareCompare(b["title"].toString())<0;
    });
    return rows;
}

// The members of a chat by name, the user last; the address is only for those nobody named.
QStringList Client::memberTitles(const Person &room) const
{
    QStringList titles;
    for (const auto &id:room.members) {
        if (id==user) continue;
        auto title=peers.value(id).name;
        if (title.isEmpty()) title=room.memberNames.value(id).toString();
        titles.append(title.isEmpty()?id:title);
    }
    std::sort(titles.begin(),titles.end(),[](const QString &a,const QString &b) { return a.localeAwareCompare(b)<0; });
    if (room.members.contains(user)) titles.append(ownName.isEmpty()?user:ownName);
    return titles;
}

// A meeting or a group chat without a subject goes by the other people in it: those there now,
// else those who were.
QString Client::othersTitle(const Person &room) const
{
    QSet<QString> others=room.members;
    for (auto it=room.attendees.cbegin();it!=room.attendees.cend();++it) others.insert(it.key());
    others.remove(user);
    if (others.isEmpty())
        for (auto it=room.memberNames.cbegin();it!=room.memberNames.cend();++it)
            if (it.key()!=user) others.insert(it.key());
    QStringList titles;
    for (const auto &id:others) {
        auto title=peers.value(id).name;
        if (title.isEmpty()) title=room.memberNames.value(id).toString();
        titles.append(title.isEmpty()?id:title);
    }
    std::sort(titles.begin(),titles.end(),[](const QString &a,const QString &b) { return a.localeAwareCompare(b)<0; });
    return titles.isEmpty() ? tr("No other participants") : titles.join(", ");
}

QVariantMap Client::info(const QString &id, const Person &p) const
{
    QVariantMap last;
    for (auto i = p.items.size() - 1; i >= 0 && last.isEmpty(); --i)
        if (const auto m = p.items.at(i).toMap(); !carrier(m)) last = m;
    const bool audioConference=id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive);
    const auto key=audioConference ? Calendar::conferenceKey(id) : p.conferenceKey;
    auto title=conferenceTitle(key);
    if (title.isEmpty())
        title=audioConference ? tr("Meeting") : (p.name.isEmpty() ? id : p.name);
    if (audioConference && !key.isEmpty() && conferenceTitle(key).isEmpty()) {
        // The audio of a meeting has an address of its own, but goes by the meeting's name.
        auto room=peers.cend();
        for (auto it=peers.cbegin();it!=peers.cend();++it)
            if (it->multi && it->conferenceKey==key && (room==peers.cend() || it->order>room->order)) room=it;
        if (room!=peers.cend()) title=info(room.key(),*room).value("title").toString();
    }
    if (p.multi && title==(p.meeting ? tr("Meeting") : tr("Group chat"))) title=othersTitle(p);
    // A meeting nobody wrote in is told to be one: its calls are not a message.
    auto said=last;
    if (p.meeting)
        for (auto i=p.items.size()-1; i>=0 && (said.isEmpty() || said.value("notice").toBool()); --i)
            said=carrier(p.items.at(i).toMap()) ? QVariantMap{} : p.items.at(i).toMap();
    const auto preview=p.meeting && (said.isEmpty() || said.value("notice").toBool()) ? tr("Meeting")
        : (said.value("mine").toBool() ? tr("You: %1") : QStringLiteral("%1")).arg(said.value("deleted").toBool() ? tr("Message deleted") : storedText(said.value("text").toString()));
    return {{"uri", id}, {"groups", QStringList(p.groups.values())}, {"photo",p.photo},
            {"fields",p.fields},{"typing",p.typing},{"bizlink",!p.multi && bizlinkUsers.contains(id)},{"skywork",!p.multi && skyworkUsers.contains(id)},{"skype",!p.multi && skypeUsers.contains(id)},{"unknownClient",unknownClient(id,p)},{"multi",p.multi},{"meeting",p.meeting},
            {"members",QStringList(p.members.values())},{"memberTitles",memberTitles(p)},{"attendees",attendees(p)},{"live",p.chat != nullptr || offlineDemo}, {"canReturn",!offlineDemo && canReturn(p)}, {"joinLink",joinLink(p)}, {"leading",p.presenters.contains(user)}, {"locked",p.locked}, {"returning",!returning.isEmpty() && returning==id}, {"title",title},{"audioConference",audioConference},{"status", p.status}, {"lastActive",p.lastActive},
            {"unread", p.unread}, {"contact", !p.groups.isEmpty()}, {"access",id==user?0:p.access}, {"accessAuto",p.accessAuto}, {"hasDraft", !p.draft.isEmpty()},
            {"preview", p.draft.isEmpty() ? preview : tr("Draft · %1").arg(p.draft)},
            {"time", last.value("time").toString()}, {"order", p.order}};
}

QVariantList Client::people() const
{
    QVariantList rows;
    for (auto it = peers.cbegin(); it != peers.cend(); ++it)
        // The blocked are listed too, contacts or not: else there is no way to unblock them.
        if (it->multi || !it->groups.isEmpty() || !it->items.isEmpty() || !it->draft.isEmpty() || it->access==SFB_ACCESS_BLOCKED)
            rows.append(info(it.key(), *it));
    return rows;
}

QVariantList Client::shownPeople() const
{
    if (!peopleShown) peopleShown = people();
    return *peopleShown;
}

QVariantList Client::shownCalls() const
{
    if (!callsShown) callsShown = callHistory();
    return *callsShown;
}

QVariantMap Client::current() const
{
    auto it = peers.constFind(active);
    return it == peers.cend() ? QVariantMap{} : info(active, *it);
}

QVariantList Client::messages() const { return messagesFor(active); }

QVariantList Client::messagesFor(const QString &id) const
{
    const auto person = peers.constFind(id);
    if (person == peers.cend()) return {};
    // Messages that carry a reaction (reactByMessage) or a correction (edit) are not
    // shown: how they fared is told on the message they are about.
    QHash<qint64, QString> carried, corrected;
    for (const auto &row : person->items)
        if (const auto m = row.toMap(); m.contains("reactionFor"))
            carried.insert(m.value("reactionFor").toLongLong(), m.value("receipt").toString());
        else if (m.contains("editFor"))
            corrected.insert(m.value("editFor").toLongLong(), m.value("receipt").toString());
    if (carried.isEmpty() && corrected.isEmpty()) return person->items;
    QVariantList rows;
    for (const auto &row : person->items) {
        auto m = row.toMap();
        if (carrier(m)) continue;
        if (m.value("editState") == "message") {
            const auto receipt = corrected.value(m.value("date").toLongLong());
            m["editState"] = receipt == "failed" || receipt == "unknown" ? receipt : receipt == "pending" ? QStringLiteral("sending") : QStringLiteral("message");
        }
        if (m.value("reactionState") == "message") {
            const auto receipt = carried.value(m.value("date").toLongLong());
            m["reactionState"] = receipt == "failed" ? "failed" : receipt == "pending" ? "sending" : "message";
        }
        rows.append(m);
    }
    return rows;
}

QVariantMap Client::personFor(const QString &id) const
{
    const auto person = peers.constFind(id);
    if (person != peers.cend()) return info(id,*person);
    if (id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive)) return info(id,Person{});
    return {{"uri",id},{"title",id}};
}
QString Client::draft(QString id) const { return peers.value(id).draft; }

void Client::setDraft(QString id, QString text)
{
    if (!peers.contains(id) || peers[id].draft == text) return;
    peers[id].draft = text;
    Q_EMIT draftChanged(id);
    draftPause.start(700);
}

void Client::select(QString id)
{
    if (!peers.contains(id) || active == id) return;
    typing(false);
    active = id;
    if (focused) { peers[id].unread = 0; sendReceipt(id); }
    probe(id);
    if (peers[id].groups.isEmpty()) asking.start(300);
    Q_EMIT selectedChanged();
    Q_EMIT peopleChanged();
    Q_EMIT messagesChanged();
}

// The badge of people we have not talked to yet, or who have changed the client
// since: it is asked for its name, once a session. Nothing shows on their side; Skype for Business on a
// desktop does not answer, its status gives it away.
bool Client::canProbe(const QString &id) const
{
    const auto p=peers.constFind(id);
    if (p==peers.cend() || p->multi || id==user || !id.contains('@') || id.contains(';')) return false;
    if (p->status==0 || p->status==10 || p->status==11) return false;   // unknown, invisible, offline
    return !probed.contains(id);
}

void Client::probe(const QString &id)
{
    if (!client || mode!="online" || !canProbe(id)) return;
    probed.insert(id);
    answered.remove(id);
    sfb_buddy_probe(client,id.toUtf8().constData());
    // The core waits for 10 seconds; a later answer is still taken.
    QTimer::singleShot(12000,this,[this,id] { probeUnanswered(id); });
}

// A phone answered first: the computer may be the first next time.
void Client::probeAgain(const QString &id)
{
    if (!probed.contains(id) || askedAgain.value(id)>=5) return;
    ++askedAgain[id];
    QTimer::singleShot(3000,this,[this,id] {
        if (client && mode=="online" && probed.contains(id) && !bizlinkUsers.contains(id) && !skyworkUsers.contains(id))
            sfb_buddy_probe(client,id.toUtf8().constData());
    });
}

void Client::probeUnanswered(const QString &id)
{
    if (!probed.contains(id) || answered.contains(id)) return;
    if (mode!="online") { probed.remove(id); return; }   // the connection was lost: ask again
    silent.insert(id);
    if (skypeStatus.contains(id) && (bizlinkUsers.contains(id) || skyworkUsers.contains(id))) setClientOf(id,3);
}

// 1 BizLink, 2 SkyWork Business, 3 Skype for Business, 0 another.
void Client::setClientOf(const QString &id, int kind)
{
    if (bizlinkUsers.contains(id)==(kind==1) && skyworkUsers.contains(id)==(kind==2) && skypeUsers.contains(id)==(kind==3)) return;
    bizlinkUsers.remove(id); skyworkUsers.remove(id); skypeUsers.remove(id);
    if (kind==1) bizlinkUsers.insert(id);
    else if (kind==2) skyworkUsers.insert(id);
    else if (kind==3) skypeUsers.insert(id);
    if (kind==1) resendReactions(id);   // waited for this client
    saveSoon();
    if (!refresh.isActive()) refresh.start(50);
}

// The next contact to ask, or an empty string: the unknown first, then those who
// may have changed the client. Others are asked when opened.
QString Client::nextProbe() const
{
    QString known;
    for (auto it=peers.cbegin();it!=peers.cend();++it) {
        if (it->groups.isEmpty() || !canProbe(it.key())) continue;
        if (unknownClient(it.key(),*it)) return it.key();
        if (known.isEmpty()) known=it.key();
    }
    return known;
}

// The open conversation and the people found come first: a request takes 100.
QStringList Client::strangers() const
{
    QStringList ids;
    const auto add=[&](const QString &id) {
        const auto p=peers.constFind(id);
        if (ids.size()<100 && p!=peers.cend() && !p->multi && p->groups.isEmpty() && id!=user && id.contains('@')
            && !id.contains(';') && !id.contains(QChar::Space) && !ids.contains(id)) ids.append(id);
    };
    add(active);
    for (const auto &found:directory) add(found.toMap().value("uri").toString());
    for (auto it=peers.cbegin();it!=peers.cend();++it) add(it.key());
    return ids;
}

void Client::askStrangers()
{
    if (!client || mode!="online") return;
    const auto ids=strangers();
    if (!ids.isEmpty()) sfb_poll_status(client,ids.join('\n').toUtf8().constData());
    asking.start(60000);
}

void Client::append(const QString &id, QString text, bool mine, QString time, QString receipt, QVariantMap fields)
{
    auto &p = peers[id];
    if (time.isEmpty()) time = QTime::currentTime().toString("HH:mm");
    const bool notice=receipt=="notice" || receipt=="error";
    const bool attachment = fields.contains("fileName");
    fields.insert(QVariantMap{{"notice",notice},{"date",QDateTime::currentMSecsSinceEpoch()},{"text", text}, {"mine", mine}, {"time", time}, {"receipt", receipt}});
    p.items.append(fields);
    if (p.items.size() > 200) p.items.removeFirst();
    p.order = ++sequence;
    if (!mine && !notice && (active != id || !focused)) {
        p.unread++;
        if (!offlineDemo && !attachment) Q_EMIT notification(p.name.isEmpty() ? id : p.name, fields.value("important").toBool() ? QStringLiteral("\u2757 ")+text : text, id);
    } else if (!mine && !notice) sendReceipt(id);
    saveSoon();
    Q_EMIT messagesChanged();
    if (!refresh.isActive()) refresh.start(30);
}

QString Client::readMark(const QString &text)
{
    QString compact = text;
    compact.remove(QRegularExpression(R"([\s\x{2028}\x{2029}])"));
    return QString::fromLatin1(QCryptographicHash::hash(compact.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
}

QString Client::textMark(const QVariantMap &message)
{
    const auto first = message.value("mark").toString();
    return first.isEmpty() ? readMark(message.value("text").toString()) : first;
}

void Client::markRead(const QString &id, const QString &receipt)
{
    auto person = peers.find(id);
    if (person == peers.end() || person->multi) return;
    auto &items = person->items;
    auto last = items.size() - 1;
    if (!receipt.isEmpty()) {
        // The newest of my messages with that text; an unknown mark reads everything.
        for (auto i = last; i >= 0; --i) {
            const auto m = items.at(i).toMap();
            if (m.value("mine").toBool() && !m.value("notice").toBool() && textMark(m) == receipt) { last = i; break; }
        }
    }
    bool changed = false;
    for (auto i = last; i >= 0; --i) {
        auto m = items.at(i).toMap();
        if (!m.value("mine").toBool() || m.value("notice").toBool()) continue;
        if (m.value("read").toBool() && (receipt.isEmpty() || m.value("receiptRead").toBool())) break;
        const auto state = m.value("receipt").toString();
        if (receipt.isEmpty() ? state != "ok" : (state != "ok" && state != "pending" && state != "unknown")) continue;
        m["read"] = true;
        if (!receipt.isEmpty()) { m["receiptRead"] = true; m["receipt"] = "ok"; }
        items[i] = m;
        changed = true;
    }
    if (!changed) return;
    saveSoon();
    Q_EMIT messagesChanged();
}

void Client::sendReceipt(const QString &id)
{
    if (!client || mode != "online" || offlineDemo) return;
    auto person = peers.find(id);
    if (person == peers.end() || person->multi || id.contains(";opaque=app:conf:audio-video:", Qt::CaseInsensitive)) return;
    for (auto i = person->items.size() - 1; i >= 0; --i) {
        const auto m = person->items.at(i).toMap();
        if (m.value("mine").toBool() || m.value("notice").toBool() || m.contains("fileName")) continue;
        const auto mark = textMark(m);
        if (mark == person->receiptSent) return;
        person->receiptSent = mark;
        sfb_read_receipt(client, id.toUtf8().constData(), typingTo == id, mark.toUtf8().constData());
        return;
    }
}

QString Client::reactionMark(const QVariantMap &message)
{
    // The two sides word a file line differently, the name is the same.
    return message.contains("fileName") ? readMark("file:" + message.value("fileName").toString()) : textMark(message);
}

QString Client::reactionTarget(const QVariantList &items, int index)
{
    const auto message = items.at(index).toMap();
    const auto mark = reactionMark(message);
    const bool mine = message.value("mine").toBool();
    int newer = 0;
    for (auto i = index + 1; i < items.size(); ++i) {
        const auto m = items.at(i).toMap();
        if (!m.value("notice").toBool() && m.value("mine").toBool() == mine && reactionMark(m) == mark) ++newer;
    }
    return QStringLiteral("%1:%2:%3").arg(mark).arg(newer).arg(mine ? 1 : 0);
}

// From the network: one emoji, never text.
bool Client::validReaction(const QString &emoji)
{
    if (emoji.size() > 12) return false;
    for (const auto c : emoji)
        if (c.unicode() < 0x200d || c.isLetterOrNumber() || c.isSpace() || (c.category() == QChar::Other_Format && c.unicode() != 0x200d)) return false;
    return true;
}

void Client::react(QString id, qint64 date, QString emoji, QString text)
{
    auto person = peers.find(id);
    if (mode != "online" || person == peers.end() || !validReaction(emoji)) return;
    for (const auto &row : std::as_const(person->items))
        if (const auto m = row.toMap(); m.value("date").toLongLong() == date && m.value("deleted").toBool()) return;
    if (person->multi || !bizlinkUsers.contains(id)) { reactByMessage(id, date, emoji, text); return; }
    for (auto &row : person->items) {
        auto m = row.toMap();
        if (m.value("date").toLongLong() != date || m.value("notice").toBool()) continue;
        if (m.value("reaction").toString() == emoji) return;
        m["reaction"] = emoji;
        m["reactionState"] = offlineDemo ? "ok" : "pending";
        row = m;
        saveSoon();
        Q_EMIT messagesChanged();
        sendReaction(id, date);
        return;
    }
}

void Client::reactByMessage(const QString &id, qint64 date, const QString &emoji, const QString &text)
{
    auto &p = peers[id];
    if (emoji.isEmpty() || text.isEmpty() || id.contains(";opaque=app:conf:audio-video:", Qt::CaseInsensitive)) return;
    if (p.multi && !p.chat && !offlineDemo) { warn(tr("The conversation has ended.")); return; }
    int target = -1, failed = -1;
    for (int i = 0; i < p.items.size(); ++i) {
        const auto m = p.items.at(i).toMap();
        if (m.value("reactionFor").toLongLong() == date && m.value("receipt") == "failed") failed = i;
        else if (m.value("date").toLongLong() == date && !m.value("notice").toBool() && !carrier(m)) target = i;
    }
    if (target < 0) return;
    auto m = p.items.at(target).toMap();
    // Sent already: it cannot be taken back, only followed by another one.
    if (m.value("reaction").toString() == emoji && m.value("reactionState") != "pending" && failed < 0) return;
    m["reaction"] = emoji;
    m["reactionState"] = "message";
    p.items[target] = m;
    if (failed >= 0) p.items.removeAt(failed);
    deliver(id, text, {{"reactionFor", date}});
}

// The first attempt may only open the conversation, and a notice can get lost:
// again until the other side confirms, then once more when the person comes online.
void Client::sendReaction(const QString &id, qint64 date, int attempt)
{
    static constexpr int pauses[] = {1500, 3500, 10000};
    const auto person = peers.constFind(id);
    if (!client || mode != "online" || person == peers.cend()) return;
    for (int i = 0; i < person->items.size(); ++i) {
        const auto m = person->items.at(i).toMap();
        if (m.value("date").toLongLong() != date || m.value("reactionState") != "pending") continue;
        const auto emoji = m.value("reaction").toString();
        sfb_reaction(client, id.toUtf8().constData(), typingTo == id,
                     reactionTarget(person->items, i).toUtf8().constData(), emoji.toUtf8().constData(), false);
        if (attempt < int(std::size(pauses)))
            QTimer::singleShot(pauses[attempt], this, [this, id, date, emoji, attempt, g = epoch.load()] {
                if (g != epoch.load() || !peers.contains(id)) return;
                // Changed since: the new one has its own attempts.
                for (const auto &row : std::as_const(peers[id].items)) {
                    const auto now = row.toMap();
                    if (now.value("date").toLongLong() == date && now.value("reaction").toString() == emoji) {
                        sendReaction(id, date, attempt + 1);
                        return;
                    }
                }
            });
        return;
    }
}

void Client::resendReactions(const QString &id)
{
    if (!bizlinkUsers.contains(id)) return;
    const auto since = QDateTime::currentMSecsSinceEpoch() - 7 * 86400000LL;
    const auto items = peers.value(id).items;
    for (const auto &row : items) {
        const auto m = row.toMap();
        if (m.value("date").toLongLong() <= since) continue;
        if (m.value("editState") == "pending") sendEdit(id, m.value("date").toLongLong());
        if (m.value("reactionState") == "pending") sendReaction(id, m.value("date").toLongLong());
    }
}

// A change does not open a conversation (sipe_core_user_edit): it goes out when a message has
// opened one. Two attempts each time: a version without editing never answers.
void Client::resendEdits(const QString &id)
{
    const auto since = QDateTime::currentMSecsSinceEpoch() - 7 * 86400000LL;
    const auto items = peers.value(id).items;
    for (const auto &row : items)
        if (const auto m = row.toMap(); m.value("editState") == "pending" && m.value("date").toLongLong() > since)
            sendEdit(id, m.value("date").toLongLong(), 2);
}

void Client::reactionEvent(const QString &id, const QString &target, const QString &emoji, bool confirmed)
{
    auto person = peers.find(id);
    const auto parts = target.split(':');
    if (person == peers.end() || person->multi || parts.size() != 3 || !validReaction(emoji)) return;
    // A message of the one who reacts: mine in a confirmation of my reaction, theirs otherwise.
    const bool mine = (parts.at(2) == "1") == confirmed;
    int newer = parts.at(1).toInt(), found = -1;
    auto &items = person->items;
    for (auto i = items.size() - 1; i >= 0; --i) {
        auto m = items.at(i).toMap();
        if (m.value("notice").toBool() || m.value("mine").toBool() != mine || reactionMark(m) != parts.at(0)) continue;
        if (confirmed) {
            if (m.value("reactionState") != "pending" || m.value("reaction").toString() != emoji) continue;
            m["reactionState"] = "ok";
            items[i] = m;
            saveSoon();
            Q_EMIT messagesChanged();
            return;
        }
        found = int(i);   // the histories may differ in length: then the oldest there is
        if (newer-- <= 0) break;
    }
    if (confirmed || found < 0) return;
    if (client) sfb_reaction(client, id.toUtf8().constData(), typingTo == id, target.toUtf8().constData(), emoji.toUtf8().constData(), true);
    auto m = items.at(found).toMap();
    if (m.value("deleted").toBool() || m.value("theirReaction").toString() == emoji) return;   // sent again
    m["theirReaction"] = emoji;
    items[found] = m;
    saveSoon();
    Q_EMIT messagesChanged();
    if (!emoji.isEmpty() && (active != id || !focused)) {
        const auto about = m.value("fileName", m.value("text")).toString().simplified();
        Q_EMIT notification(person->name.isEmpty() ? id : person->name,
                            tr("%1 to the message: %2").arg(emoji, about.size() > 80 ? about.left(80) + QStringLiteral("…") : about), id);
    }
}

static constexpr qint64 hourMs = 3600000;
static constexpr int longestMessage = 4000;   // bytes in UTF-8

bool Client::canEdit(QString id, qint64 date) const
{
    const auto person = peers.constFind(id);
    if (mode != "online" || person == peers.cend() || person->multi) return false;
    for (const auto &row : person->items) {
        const auto m = row.toMap();
        if (m.value("date").toLongLong() != date || !m.value("mine").toBool() || m.value("notice").toBool()) continue;
        return m.value("receipt") == "ok" && !m.value("deleted").toBool() && !m.contains("fileName") && !carrier(m)
            && QDateTime::currentMSecsSinceEpoch() - date < hourMs;
    }
    return false;
}

bool Client::editsBoth(QString id, qint64 date) const
{
    if (bizlinkUsers.contains(id)) return true;
    const auto items = peers.value(id).items;
    return std::any_of(items.cbegin(), items.cend(), [date](const QVariant &row) {
        const auto m = row.toMap();
        return m.value("date").toLongLong() == date && m.value("mine").toBool() && m.value("receiptRead").toBool();
    });
}

// The earlier text is not kept, only its mark: both sides know the message by it.
void Client::change(QVariantMap &message, const QString &text, int revision)
{
    message["mark"] = textMark(message);
    message["text"] = text;
    message["revision"] = revision;
    message["edited"] = true;
    if (!text.isEmpty()) return;
    message["deleted"] = true;
    for (const auto *field : {"edited", "important", "reaction", "reactionState", "theirReaction"}) message.remove(field);
}

bool Client::edit(QString id, qint64 date, QString text, QString correction)
{
    text = text.trimmed();
    const bool both = editsBoth(id, date);
    if (!canEdit(id, date) || (!both && (text.isEmpty() || correction.isEmpty()))) { warn(tr("This message can no longer be changed.")); return false; }
    if (qMax(text.toUtf8().size(), both ? 0 : correction.toUtf8().size()) > longestMessage) {
        warn(tr("The message is too long. Split it into parts."));
        return false;
    }
    typing(false, id);
    auto &items = peers[id].items;
    // A correction that was not delivered, or may not have been, gives way to the new one.
    const auto undelivered = items.removeIf([date](const QVariant &row) {
        const auto m = row.toMap();
        return m.value("editFor").toLongLong() == date && (m.value("receipt") == "failed" || m.value("receipt") == "unknown");
    });
    for (auto &row : items) {
        auto m = row.toMap();
        if (m.value("date").toLongLong() != date || !m.value("mine").toBool() || m.value("notice").toBool()) continue;
        if (m.value("text").toString() == text && !undelivered) return true;
        change(m, text, m.value("revision").toInt() + 1);
        m["editState"] = !both ? "message" : offlineDemo ? "ok" : "pending";
        row = m;
        break;
    }
    saveSoon();
    Q_EMIT messagesChanged();
    Q_EMIT peopleChanged();
    if (both) sendEdit(id, date);
    else deliver(id, correction, {{"editFor", date}});
    return true;
}

// Repeated like a reaction, until the other side answers.
void Client::sendEdit(const QString &id, qint64 date, int attempt)
{
    static constexpr int pauses[] = {1500, 3500, 10000};
    const auto person = peers.constFind(id);
    // Another client answers for the person now: resent when the BizLink is back (setClientOf).
    if (!client || mode != "online" || person == peers.cend() || !bizlinkUsers.contains(id)) return;
    for (int i = 0; i < person->items.size(); ++i) {
        const auto m = person->items.at(i).toMap();
        if (m.value("date").toLongLong() != date || m.value("editState") != "pending") continue;
        const int revision = m.value("revision").toInt();
        sfb_edit(client, id.toUtf8().constData(), typingTo == id, reactionTarget(person->items, i).toUtf8().constData(),
                 m.value("text").toString().toUtf8().toBase64().constData(), revision, 0);
        if (attempt < int(std::size(pauses)))
            QTimer::singleShot(pauses[attempt], this, [this, id, date, revision, attempt, g = epoch.load()] {
                if (g != epoch.load() || !peers.contains(id)) return;
                for (const auto &row : std::as_const(peers[id].items)) {
                    const auto now = row.toMap();
                    // Changed since: the new text has its own attempts.
                    if (now.value("date").toLongLong() != date || now.value("revision").toInt() != revision) continue;
                    sendEdit(id, date, attempt + 1);
                    return;
                }
            });
        return;
    }
}

void Client::editEvent(const QString &id, const QString &target, const QByteArray &encoded, int revision, int answer)
{
    auto person = peers.find(id);
    const auto parts = target.split(':');
    if (person == peers.end() || person->multi || parts.size() != 3 || parts.at(2) != "1" || revision < 1) return;
    auto &items = person->items;
    if (answer) {
        for (auto i = items.size() - 1; i >= 0; --i) {
            auto m = items.at(i).toMap();
            if (!m.value("mine").toBool() || m.value("editState") != "pending" || m.value("revision").toInt() != revision
                || reactionMark(m) != parts.at(0)) continue;
            m["editState"] = answer == 1 ? "ok" : "refused";
            items[i] = m;
            saveSoon();
            Q_EMIT messagesChanged();
            return;
        }
        return;
    }
    const auto reply = [&](bool done) {
        if (client) sfb_edit(client, id.toUtf8().constData(), typingTo == id, target.toUtf8().constData(), "", revision, done ? 1 : 2);
    };
    // Only messages of the one who asks, and exactly the one named: a wrong one must not change.
    bool number = false;
    int newer = parts.at(1).toInt(&number), later = 0;
    qsizetype found = -1;
    for (auto i = items.size() - 1; number && i >= 0; --i) {
        const auto m = items.at(i).toMap();
        if (m.value("mine").toBool() || m.value("notice").toBool()) continue;
        if (!m.contains("fileName") && reactionMark(m) == parts.at(0) && newer-- == 0) { found = i; break; }
        if (!m.value("deleted").toBool()) ++later;
    }
    if (found < 0) { reply(false); return; }
    auto m = items.at(found).toMap();
    if (revision <= m.value("revision").toInt()) { reply(true); return; }   // sent again
    const auto text = QString::fromUtf8(QByteArray::fromBase64(encoded)).trimmed();
    // The sender has an hour to change it, then a week to reach a person who is away.
    if (m.value("deleted").toBool() || QDateTime::currentMSecsSinceEpoch() - m.value("date").toLongLong() > (7 * 24 + 1) * hourMs
        || text.toUtf8().size() > longestMessage || (text.isEmpty() && !encoded.isEmpty())) { reply(false); return; }
    change(m, text, revision);
    items[found] = m;
    if (text.isEmpty() && later < person->unread) --person->unread;   // nothing to read any more
    reply(true);
    saveSoon();
    Q_EMIT messagesChanged();
    Q_EMIT peopleChanged();
}

// SIPE hands over the message as HTML: Skype for Business puts bold and italic
// in <b>, <i>, <u>, <s> or a span style. Keep them as the marks the chat draws.
QString Client::markedText(const QString &html, const QString &plain)
{
    static const QRegularExpression styled(R"((<\s*(b|strong|i|em|u|s|strike|del)\b)|font-weight\s*:\s*(bold|[6-9]00)|font-style\s*:\s*italic|text-decoration[^;"]*(underline|line-through))",
                                           QRegularExpression::CaseInsensitiveOption);
    if (html.isEmpty() || !html.contains(styled)) return plain;
    struct Run { QString text; bool bold, italic, underline, strike; };
    QList<Run> runs;
    QList<std::array<int,4>> stack;   // bold, italic, underline, strike added by each open element
    int bold = 0, italic = 0, underline = 0, strike = 0;
    static const QRegularExpression tag(R"(<\s*(/?)\s*([a-zA-Z0-9]+)([^>]*)>)");
    static const QRegularExpression weight(R"(font-weight\s*:\s*(bold|[6-9]00))", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression slant(R"(font-style\s*:\s*italic)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression lined(R"(text-decoration[^;"]*underline)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression crossed(R"(text-decoration[^;"]*line-through)", QRegularExpression::CaseInsensitiveOption);
    static const QStringList voids{"br","img","hr","meta","link","input"};
    const auto add = [&](QString text) {
        if (text.isEmpty()) return;
        if (!runs.isEmpty() && runs.last().bold == (bold > 0) && runs.last().italic == (italic > 0)
            && runs.last().underline == (underline > 0) && runs.last().strike == (strike > 0)) runs.last().text += text;
        else runs.append({text, bold > 0, italic > 0, underline > 0, strike > 0});
    };
    const auto decoded = [](const QString &text) {
        static const QRegularExpression entity(R"(&(#[0-9]+|#[xX][0-9a-fA-F]+|[a-zA-Z]+);)");
        static const QHash<QString,QString> named{{"amp","&"},{"lt","<"},{"gt",">"},{"quot","\""},{"apos","'"},{"nbsp"," "}};
        QString out;
        qsizetype last = 0;
        auto found = entity.globalMatch(text);
        while (found.hasNext()) {
            const auto e = found.next();
            out += text.mid(last, e.capturedStart() - last);
            last = e.capturedEnd();
            const auto name = e.captured(1);
            bool ok = false;
            const uint code = name.startsWith("#x", Qt::CaseInsensitive) ? name.mid(2).toUInt(&ok, 16)
                            : name.startsWith('#') ? name.mid(1).toUInt(&ok) : 0;
            if (ok && code) out += QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1);
            else out += named.value(name.toLower(), e.captured(0));
        }
        out += text.mid(last);
        out.remove('\r');
        return out;
    };
    qsizetype at = 0;
    auto match = tag.globalMatch(html);
    while (match.hasNext()) {
        const auto m = match.next();
        add(decoded(html.mid(at, m.capturedStart() - at)));
        at = m.capturedEnd();
        const auto name = m.captured(2).toLower();
        const bool closing = !m.captured(1).isEmpty();
        if (name == "br" || (closing && (name == "p" || name == "div"))) { add("\n"); continue; }
        if (voids.contains(name) || m.captured(3).trimmed().endsWith('/')) continue;
        if (closing) {
            if (stack.isEmpty()) continue;
            const auto top = stack.takeLast();
            bold -= top[0]; italic -= top[1]; underline -= top[2]; strike -= top[3];
        } else {
            const auto attributes = m.captured(3);
            const int b = name == "b" || name == "strong" || attributes.contains(weight) ? 1 : 0;
            const int i = name == "i" || name == "em" || attributes.contains(slant) ? 1 : 0;
            const int u = name == "u" || attributes.contains(lined) ? 1 : 0;
            const int x = name == "s" || name == "strike" || name == "del" || attributes.contains(crossed) ? 1 : 0;
            stack.append({b, i, u, x});
            bold += b; italic += i; underline += u; strike += x;
        }
    }
    add(decoded(html.mid(at)));
    QString out;
    for (const auto &run : runs) {
        const QString mark = QString(run.bold ? "*" : "") + (run.strike ? "~" : "") + (run.underline ? "__" : "") + (run.italic ? "_" : "");
        QString reversed = mark;
        std::reverse(reversed.begin(), reversed.end());
        const auto lines = run.text.split('\n');
        for (int n = 0; n < lines.size(); ++n) {
            if (n) out += '\n';
            const auto &line = lines.at(n);
            const auto core = line.trimmed();
            if (mark.isEmpty() || core.isEmpty()) { out += line; continue; }
            const auto lead = line.indexOf(core);
            out += line.left(lead) + mark + core + reversed + line.mid(lead + core.size());
        }
    }
    while (out.endsWith('\n')) out.chop(1);
    return out.trimmed().isEmpty() ? plain : out;
}

void Client::resend(QString id, qint64 date)
{
    if (mode != "online" || !peers.contains(id)) return;
    auto &items = peers[id].items;
    for (int i = 0; i < items.size(); ++i) {
        const auto m = items.at(i).toMap();
        if (m.value("date").toLongLong() != date || !m.value("mine").toBool() || m.value("receipt") != "failed") continue;
        // Sent again as a new message, at the end of the conversation.
        items.removeAt(i);
        saveSoon();
        Q_EMIT messagesChanged();
        send(id, m.value("text").toString(), m.value("important").toBool());
        return;
    }
}

bool Client::send(QString id, QString text, bool important)
{
    text = text.trimmed();
    if (mode != "online" || !peers.contains(id) || id.isEmpty() || text.isEmpty() ||
        id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive)) return false;
    if (text.toUtf8().size() > longestMessage) {
        warn(tr("The message is too long. Split it into parts."));
        return false;
    }
    auto &p = peers[id];
    if (p.multi && !p.chat && !offlineDemo) { warn(tr("The conversation has ended.")); return false; }
    // No need to wait for the previous receipt: SIPE queues outgoing messages
    // while the session is being set up and sends them in order. Each answer
    // names its message (see settle).
    typing(false,id);
    setDraft(id,{});
    // Group chats have no importance: the server passes the text only.
    deliver(id, text, important && !p.multi ? QVariantMap{{"important",true}} : QVariantMap{});
    return true;
}

void Client::deliver(const QString &id, const QString &text, const QVariantMap &fields)
{
    auto &p = peers[id];
    append(id, text, true, {}, offlineDemo ? "ok" : p.multi ? "" : "pending", fields);
    if (offlineDemo) {
        if (!carrier(fields)) append(id, tr("Echo · %1").arg(text), false);
    } else if (p.multi) {
        sfb_chat_send(client, p.chat, text.toUtf8().constData());
    } else {
        // The date is also the number the core reports the fate of this message
        // by: two messages of the same millisecond must not share it.
        auto sent=p.items.last().toMap();
        const qint64 stamp=lastSent=qMax(sent.value("date").toLongLong(),lastSent+1);
        sent["date"]=stamp;
        p.items.last()=sent;
        sfb_im_send(client, id.toUtf8().constData(), text.toUtf8().constData(), stamp, fields.value("important").toBool());
        QTimer::singleShot(60000,this,[this,id,stamp,g=epoch.load()]{
            if (g!=epoch.load() || !peers.contains(id)) return;
            settle(id,stamp,"unknown");
        });
    }
}

void Client::settle(const QString &id, qint64 number, const QString &receipt, const QString &failure)
{
    if (!number || !peers.contains(id)) return;
    const auto unconfirmed=tr("No confirmation from the server. The message was not sent again.");
    for (auto &row:peers[id].items) {
        auto m=row.toMap();
        if (m.value("date").toLongLong()!=number || !m.value("mine").toBool()) continue;
        // An answer that comes after the wait still counts; what is known stays.
        const auto state=m.value("receipt");
        if (state!="pending" && (state!="unknown" || receipt=="unknown")) return;
        m["receipt"]=receipt;
        if (!failure.isEmpty()) m["failure"]=failure;
        row=m;
        saveSoon();
        Q_EMIT messagesChanged();
        if (receipt=="unknown") warn(unconfirmed);
        else if (state=="unknown" && problem==unconfirmed) dismiss();
        return;
    }
}

void Client::event(void *data, const sfb_event *e)
{
    auto self = static_cast<Client *>(data);
    // SIPE owns all strings for the duration of this callback. The Apple
    // backend also calls us from its private queue, never touch QML there.
    const auto generation = self->epoch.load();
    QMetaObject::invokeMethod(self, [self,generation,ev=*e,a=QByteArray(e->a),b=QByteArray(e->b),
                                     c=QByteArray(e->c),d=QByteArray(e->d)]() mutable {
        if (generation != self->epoch.load()) return;
        ev.a=a.constData(); ev.b=b.constData(); ev.c=c.constData(); ev.d=d.constData();
        self->handle(ev);
    }, Qt::QueuedConnection);
}

void Client::handle(const sfb_event &e)
{
    if (mode == "closing") return;
    const auto id = address(QString::fromUtf8(e.a));
    const auto b = QString::fromUtf8(e.b);
    switch (e.kind) {
    case SFB_EV_CONNECTED:
        deadline.stop();
        user = id;
        mode = "online";
        present = false;   // a new connection starts without it
        asking.start(5000);   // the contact list comes first
        connected();
        Q_EMIT stateChanged();
        break;
    case SFB_EV_CONNECTION_ERROR: {
        const auto reason = QString::fromUtf8(e.a);
        // SIPE_CONNECTION_ERROR_NETWORK (0) and _INVALID_SETTINGS (2, e.g. DNS) can pass;
        // a rejected password or account will not fix itself.
        const bool network = e.n1 == 0 || e.n1 == 2;
        const auto text = reason.isEmpty() ? tr("The server closed the connection.") : reason;
        if (!network || !signInAgain(text)) lost(text, network);
        break;
    }
    case SFB_EV_SIGN_IN: signInNeeded(QUrl(QString::fromUtf8(e.a)), b); break;
    case SFB_EV_SELF_STATUS:
        ownNote = QString::fromUtf8(e.a); ownStatus = int(e.n1);
        if (resumeStatus) {
            // A new sign-in starts as available: put back what the user had.
            const int previous = resumeStatus;
            resumeStatus = 0;
            const int kept = beforeMirror;
            if (previous != ownStatus || resumeNote != ownNote) status(previous, resumeNote);
            beforeMirror = kept;
            idleAway = resumeIdle;
        }
        break;
    case SFB_EV_BUDDY: {
        auto &p = peers[id];
        const auto group = QString::fromUtf8(e.c);
        if (e.n1) {
            p.groups.insert(group);
            // Some cards have the name with a line break before it.
            const auto name=b.simplified();
            if (!name.isEmpty()) p.name = name;
            if (id==user && !name.isEmpty()) ownName=name;
        } else p.groups.remove(group);
        break;
    }
    case SFB_EV_BUDDY_STATUS: {
        const auto gone=[](int status){ return status==0 || status==10 || status==11; };
        const bool back=gone(peers[id].status) && !gone(int(e.n1));
        if (gone(int(e.n1))) skypeStatus.remove(id);
        peers[id].status = int(e.n1); peers[id].lastActive=e.n2;
        if (back) resendReactions(id);
        peers[id].fields.remove("disabled");   // said again right after, if it still is
        if (!probing.isActive()) probing.start();
        if (id==active) probe(id);
        break;
    }
    case SFB_EV_IM:
        peers[id].typing = false;
        markRead(id);
        append(id, markedText(QString::fromUtf8(e.c), b), false, {}, {}, e.n1 ? QVariantMap{{"important",true}} : QVariantMap{});
        resendEdits(id);
        break;
    case SFB_EV_MESSAGE_INFO:
    case SFB_EV_MESSAGE_ERROR: {
        // The person is offline: the message itself is marked, no line about it in the chat.
        const bool quiet = e.kind == SFB_EV_MESSAGE_ERROR && !e.ptr && e.n2 && undeliveredOffline(b);
        if (!quiet) {
            const auto key=e.ptr?"chat:"+QString::number(quintptr(e.ptr),16):id;
            auto msg=b.isEmpty()?tr("Could not send the message."):b;
            if (peers.contains(key)) append(key,msg,false,{},e.kind==SFB_EV_MESSAGE_INFO?"notice":"error");
            else warn(msg);
            if (e.kind==SFB_EV_MESSAGE_INFO || e.ptr) return;
        }
        settle(id,e.n2,"failed",b);
        break;
    }
    case SFB_EV_IM_ACCEPTED: settle(id,e.n2,"ok"); resendEdits(id); break;
    case SFB_EV_IM_UNCONFIRMED: settle(id,e.n2,"unknown"); break;
    default: handleExtra(e); return;
    }
    if (!refresh.isActive()) refresh.start(50);
}

void Client::startDemo()
{
    if (mode != "login") return;
    dismiss();
    offlineDemo = true;
    user = "alex@example.org";
    ownStatus = 1;
    auto add = [this](const QString &id, const QString &name, int status, const QString &text, const QString &time) {
        QString key = id + "@example.org";
        auto &p = peers[key];
        p.name = name;
        p.status = status;
        p.groups.insert(tr("Team"));
        p.access=SFB_ACCESS_COLLEAGUES; p.accessAuto=true;
        append(key, text, false, time);
        p.unread = 0;
    };
    add("vera", tr("Vera Sokolova"), 11, tr("Thanks for the meeting!"), "09:12");
    add("oleg", tr("Oleg Novikov"), 8, tr("I'll write after lunch"), "09:34");
    add("lena", tr("Elena Kim"), 1, tr("The spreadsheet is in the shared folder"), "10:05");
    add("max", tr("Maxim Morozov"), 4, tr("Shall we call at 12?"), "10:21");
    add("ira", tr("Irina Belova"), 1, tr("I added comments"), "10:32");
    peers["ira@example.org"].unread = 1;
    add("anna", tr("Anna Volkova"), 1, tr("Hi! How is the meeting prep going?"), "10:36");
    const QString a = "anna@example.org";
    append(a, tr("Hi! Almost done. A couple of slides left to check."), true, "10:38", "ok");
    append(a, tr("Great! I updated the chart on slide five."), false, "10:40");
    append(a, "> "+tr("Anna Volkova")+":\n> "+tr("Great! I updated the chart on slide five.")+"\n\n"+tr("I see it, thanks! Do we keep the meeting at 15:00?"), true, "10:41", "ok");
    append(a, "File sent · BizLink.png",true,"10:41","ok");
    auto attachment=peers[a].items.last().toMap();
    attachment["fileName"]="BizLink.png";
    attachment["image"]="qrc:/icon_128x128.png";
    attachment["size"]=QLocale().formattedDataSize(QFileInfo(":/icon_128x128.png").size(),0,QLocale::DataSizeTraditionalFormat);
    peers[a].items.last()=attachment;
    append(a, tr("Yes, I booked the meeting room by the window ☀️"), false, "10:42");
    auto liked=peers[a].items.at(1).toMap();
    liked["theirReaction"]="👍"; peers[a].items[1]=liked;
    bizlinkUsers={a,"lena@example.org"};
    skyworkUsers={"ira@example.org"};
    skypeUsers={"max@example.org"};
    demoExtras();
    select(a);
    mode = "online";
    Q_EMIT stateChanged();
}
