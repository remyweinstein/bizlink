// GPLv2+
#include "Client.h"
#include "Calendar.h"
#include <gio/gio.h>
#include <openssl/crypto.h>
#include <QDateTime>
#include <QRegularExpression>
#include <algorithm>
#include <QSettings>
#include <QCoreApplication>
#include <QFileInfo>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(SFB_QT_MEDIA)
#include "gstreamer/devices.h"
#endif

static QString address(QString s)
{
    s = s.trimmed().toLower();
    return s.startsWith("sip:") ? s.mid(4) : s;
}

Client::Client()
{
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
    refresh.setSingleShot(true);
    connect(&refresh, &QTimer::timeout, this, &Client::peopleChanged);
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, this, [this] {
        lost("Сервер не ответил за 25 секунд.");
    });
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

void Client::warn(const QString &reason)
{
    problem = reason;
    Q_EMIT errorChanged();
}

void Client::dismiss() { warn({}); }

void Client::reset(bool keepLog)
{
    deadline.stop();
    refresh.stop();
    pump.stop();
    saveHistory();
    disconnectCore();
    periodic.stop();
    reconnect.stop();
    persist.stop();
    asleep = wasOnline = idleAway = false;
    attempts = 0;
    historyFile.clear();
    OPENSSL_cleanse(credential.data(), credential.size());
    credential.clear();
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
    readingCallChats.clear();
    callChats.clear();
    callRooms.clear();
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
    if (mode != "login" && mode != "retry") return;
    id = address(id);
    host = host.trimmed();
    port = port.trimmed();
    if (!id.contains(QRegularExpression("^[^@\\s]+@[^@\\s]+$")) || password.isEmpty()) {
        warn("Укажите SIP-адрес и пароль.");
        return;
    }
    if ((!host.isEmpty() && !host.contains(QRegularExpression("^[a-zA-Z0-9.-]+$"))) || !port.toUShort()) {
        warn("Укажите имя сервера без протокола и порт от 1 до 65535.");
        return;
    }
#ifndef SFB_QT_MAC
    if (!g_tls_backend_supports_tls(g_tls_backend_get_default())) {
        warn("Модуль GIO TLS не найден. Проверьте настройку glib-networking.");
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
    auto sip = id.toUtf8(), name = loginName.trimmed().toUtf8(), secret = password.toUtf8();
    auto server = host.toUtf8(), service = port.toUtf8();
    sfb_config cfg{sip.constData(), name.constData(), secret.constData(), server.constData(),
                   service.constData(), SFB_TRANSPORT_TLS, settings().value("auth", 2).toInt(), nullptr, settings().value("debug").toBool()};
    const char *reason = nullptr;
    client = sfb_client_new(&cfg, event, this, &reason);
    OPENSSL_cleanse(secret.data(), secret.size());
    if (!client) {
        if (wasOnline) { lost(reason ? QString::fromUtf8(reason) : QStringLiteral("Не удалось восстановить соединение.")); return; }
        OPENSSL_cleanse(credential.data(),credential.size());
        credential.clear();
        warn(reason ? QString::fromUtf8(reason) : QStringLiteral("Не удалось создать клиент."));
        return;
    }
#ifdef SFB_QT_MAC
    apple_session(client);
#elif defined(SFB_QT_MEDIA)
    gst_session(client);
#endif
    mode = wasOnline ? "retry" : "connecting";
    Q_EMIT stateChanged();
#ifndef SFB_QT_MAC
    pump.start(16);
#endif
    deadline.start(25000);
    sfb_client_connect(client);
}

QVariantMap Client::info(const QString &id, const Person &p) const
{
    auto last = p.items.isEmpty() ? QVariantMap{} : p.items.last().toMap();
    const bool audioConference=id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive);
    const auto key=audioConference ? Calendar::conferenceKey(id) : p.conferenceKey;
    auto title=conferenceTitle(key);
    if (title.isEmpty())
        title=audioConference ? QStringLiteral("Аудиоконференция") : (p.name.isEmpty() ? id : p.name);
    return {{"uri", id}, {"groups", QStringList(p.groups.values())}, {"photo",p.photo},
            {"fields",p.fields},{"typing",p.typing},{"multi",p.multi},{"meeting",p.meeting},
            {"members",QStringList(p.members.values())},{"live",p.chat != nullptr || offlineDemo}, {"title",title},{"audioConference",audioConference},{"status", p.status}, {"lastActive",p.lastActive},
            {"unread", p.unread}, {"contact", !p.groups.isEmpty()}, {"hasDraft", !p.draft.isEmpty()},
            {"preview", p.draft.isEmpty() ? (last.value("mine").toBool() ? "Вы: " : "") + last.value("text").toString() : "Черновик · " + p.draft},
            {"time", last.value("time").toString()}, {"order", p.order}};
}

QVariantList Client::people() const
{
    QVariantList rows;
    for (auto it = peers.cbegin(); it != peers.cend(); ++it)
        if (it->multi || !it->groups.isEmpty() || !it->items.isEmpty() || !it->draft.isEmpty())
            rows.append(info(it.key(), *it));
    return rows;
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
    return person == peers.cend() ? QVariantList{} : person->items;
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
    refresh.start(160);
}

void Client::select(QString id)
{
    if (!peers.contains(id) || active == id) return;
    typing(false);
    active = id;
    if (focused) peers[id].unread = 0;
    Q_EMIT selectedChanged();
    Q_EMIT peopleChanged();
    Q_EMIT messagesChanged();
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
    if (!mine && !notice && (active != id || !focused) && !readingCallChats.values().contains(id)) {
        p.unread++;
        if (!offlineDemo && !attachment) Q_EMIT notification(p.name.isEmpty() ? id : p.name, text, id);
    }
    saveSoon();
    Q_EMIT messagesChanged();
    if (!refresh.isActive()) refresh.start(30);
}

bool Client::send(QString id, QString text)
{
    text = text.trimmed();
    if (mode != "online" || !peers.contains(id) || id.isEmpty() || text.isEmpty() ||
        id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive)) return false;
    if (text.toUtf8().size() > 4000) {
        warn("Сообщение слишком длинное. Разделите его на части.");
        return false;
    }
    auto &p = peers[id];
    if (p.multi && !p.chat && !offlineDemo) { warn("Беседа завершена."); return false; }
    // No need to wait for the previous receipt: SIPE queues outgoing messages
    // while the session is being set up and sends them in order, so the
    // confirmations arrive in order and mark the oldest pending row first.
    typing(false,id);
    setDraft(id,{});
    append(id, text, true, {}, offlineDemo ? "ok" : p.multi ? "" : "pending");
    if (offlineDemo) {
        append(id, "Эхо · " + text, false);
    } else if (p.multi) {
        sfb_chat_send(client, p.chat, text.toUtf8().constData());
    } else {
        auto stamp=p.items.last().toMap().value("date");
        sfb_im_send(client, id.toUtf8().constData(), text.toUtf8().constData());
        QTimer::singleShot(60000,this,[this,id,stamp,g=epoch.load()]{
            if (g!=epoch.load() || !peers.contains(id)) return;
            for (auto &row:peers[id].items) {
                auto msg=row.toMap();
                if (msg.value("date")!=stamp || msg.value("receipt")!="pending") continue;
                msg["receipt"]="unknown"; row=msg;
                saveSoon();
                Q_EMIT messagesChanged();
                warn("Нет подтверждения от сервера. Сообщение не отправлялось повторно.");
                break;
            }
        });
    }
    return true;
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
        connected();
        Q_EMIT stateChanged();
        break;
    case SFB_EV_CONNECTION_ERROR: {
        const auto reason = QString::fromUtf8(e.a);
        // SIPE_CONNECTION_ERROR_NETWORK (0) and _INVALID_SETTINGS (2, e.g. DNS) can pass;
        // a rejected password or account will not fix itself.
        lost(reason.isEmpty() ? "Сервер закрыл соединение." : reason, e.n1 == 0 || e.n1 == 2);
        break;
    }
    case SFB_EV_SELF_STATUS:
        ownNote = QString::fromUtf8(e.a); ownStatus = int(e.n1);
        if (resumeStatus) {
            // A new sign-in starts as available: put back what the user had.
            const int previous = resumeStatus;
            resumeStatus = 0;
            if (previous != ownStatus || resumeNote != ownNote) status(previous, resumeNote);
            idleAway = resumeIdle;
        }
        break;
    case SFB_EV_BUDDY: {
        auto &p = peers[id];
        const auto group = QString::fromUtf8(e.c);
        if (e.n1) {
            p.groups.insert(group);
            if (!b.isEmpty()) p.name = b;
            if (id==user && !b.isEmpty()) ownName=b;
        } else p.groups.remove(group);
        break;
    }
    case SFB_EV_BUDDY_STATUS: peers[id].status = int(e.n1); peers[id].lastActive=e.n2; break;
    case SFB_EV_IM: peers[id].typing = false; append(id, b, false); break;
    case SFB_EV_MESSAGE_INFO:
    case SFB_EV_MESSAGE_ERROR:
    case SFB_EV_IM_ACCEPTED: {
        const bool ok = e.kind == SFB_EV_IM_ACCEPTED;
        if (!ok) {
            const auto key=e.ptr?"chat:"+QString::number(quintptr(e.ptr),16):id;
            auto msg=b.isEmpty()?QStringLiteral("Не удалось отправить сообщение."):b;
            if (peers.contains(key)) append(key,msg,false,{},e.kind==SFB_EV_MESSAGE_INFO?"notice":"error");
            else warn(msg);
            if (e.kind==SFB_EV_MESSAGE_INFO || e.ptr) return;
        }
        if (!peers.contains(id)) break;
        auto &items = peers[id].items;
        for (auto &row : items) {
            auto m = row.toMap();
            if (m.value("receipt") != "pending") continue;
            m["receipt"] = ok ? "ok" : "failed";
            row = m;
            saveSoon();
            Q_EMIT messagesChanged();
            break;
        }
        break;
    }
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
        p.groups.insert("Команда");
        append(key, text, false, time);
        p.unread = 0;
    };
    add("vera", "Вера Соколова", 11, "Спасибо за встречу!", "09:12");
    add("oleg", "Олег Новиков", 8, "Напишу после обеда", "09:34");
    add("lena", "Елена Ким", 1, "Таблица уже в общей папке", "10:05");
    add("max", "Максим Морозов", 4, "Созвонимся в 12?", "10:21");
    add("ira", "Ирина Белова", 1, "Я добавила комментарии", "10:32");
    peers["ira@example.org"].unread = 1;
    add("anna", "Анна Волкова", 1, "Привет! Как идёт подготовка к встрече?", "10:36");
    const QString a = "anna@example.org";
    append(a, "Привет! Почти всё готово. Осталось проверить пару слайдов.", true, "10:38", "ok");
    append(a, "Отлично! Я обновила график на пятом слайде.", false, "10:40");
    append(a, "> Анна Волкова:\n> Отлично! Я обновила график на пятом слайде.\n\nУже вижу, спасибо! Оставляем встречу на 15:00?", true, "10:41", "ok");
    append(a, "Файл отправлен · BizLink.png",true,"10:41","ok");
    auto attachment=peers[a].items.last().toMap();
    attachment["fileName"]="BizLink.png";
    attachment["image"]="qrc:/icon_128x128.png";
    attachment["size"]=QLocale().formattedDataSize(QFileInfo(":/icon_128x128.png").size(),0,QLocale::DataSizeTraditionalFormat);
    peers[a].items.last()=attachment;
    append(a, "Да, я забронировала переговорную у окна ☀️", false, "10:42");
    demoExtras();
    select(a);
    mode = "online";
    Q_EMIT stateChanged();
}
