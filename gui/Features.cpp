// Desktop features shared by the Qt platforms. GPLv2+
#include "Client.h"
#include "LinkScheme.h"
#include "PresenceMark.h"
#include "Calendar.h"
#include <QUuid>
#include <QClipboard>
#include <QFileDialog>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <algorithm>
#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QPointer>
#include <QSaveFile>
#include <QNetworkInformation>
#include <QSettings>
#include <QStandardPaths>
#include <openssl/crypto.h>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(Q_OS_WIN)
#include <windows.h>
#include <wincred.h>
#elif defined(HAVE_SECRET)
#include <libsecret/secret.h>
#endif

static QString normalized(QString id)
{
    id = id.trimmed().toLower();
    return id.startsWith("sip:") ? id.mid(4) : id;
}

static QString token(void *p) { return QString::number(quintptr(p),16); }
static QString hashOf(QString s)
{
    return QCryptographicHash::hash(s.toUtf8(),QCryptographicHash::Sha256).toHex();
}

QString Client::slotFor(const QString &id, const QString &name, const QString &host, const QString &port, bool browser)
{
    return hashOf(id+"\n"+name+"\n"+host+"\n"+port+(browser?"\nbrowser":""));
}

static QByteArray passwordFor(QString account, const QByteArray *save = nullptr)
{
    QByteArray result;
#ifdef SFB_QT_MAC
    if (auto raw = apple_password(account.toUtf8(), save ? save->constData() : nullptr)) {
        result = raw;
        OPENSSL_cleanse(raw,result.size());
        free(raw);
    }
#elif defined(Q_OS_WIN)
    auto name = (QStringLiteral("BizLink/")+account).toStdWString();
    if (save && save->isEmpty()) CredDeleteW(name.c_str(), CRED_TYPE_GENERIC, 0);
    else if (save) {
        CREDENTIALW item{};
        item.Type = CRED_TYPE_GENERIC;
        item.TargetName = name.data();
        item.Persist = CRED_PERSIST_LOCAL_MACHINE;
        item.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(save->constData()));
        item.CredentialBlobSize = DWORD(save->size());
        CredWriteW(&item, 0);
    } else {
        PCREDENTIALW item = nullptr;
        if (CredReadW(name.c_str(), CRED_TYPE_GENERIC, 0, &item)) {
            result = QByteArray(reinterpret_cast<char *>(item->CredentialBlob), item->CredentialBlobSize);
            CredFree(item);
        }
    }
#elif defined(HAVE_SECRET)
    static const SecretSchema schema = {"org.bizlink.Qt", SECRET_SCHEMA_NONE, {{"profile", SECRET_SCHEMA_ATTRIBUTE_STRING}, {nullptr,SECRET_SCHEMA_ATTRIBUTE_STRING}}};
    const auto key = account.toUtf8();
    if (save && save->isEmpty()) secret_password_clear_sync(&schema,nullptr,nullptr,"profile",key.constData(),nullptr);
    else if (save) secret_password_store_sync(&schema,SECRET_COLLECTION_DEFAULT,"BizLink Qt",save->constData(),nullptr,nullptr,"profile",key.constData(),nullptr);
    else if (auto raw=secret_password_lookup_sync(&schema,nullptr,nullptr,"profile",key.constData(),nullptr)) {
        result = raw;
        secret_password_free(raw);
    }
#endif
    return result;
}

QVariantMap Client::settings() const
{
    QSettings prefs;
    QVariantMap map;
    for (auto k : prefs.allKeys()) map[k]=prefs.value(k);
#if defined(SFB_QT_MAC) || defined(Q_OS_WIN) || defined(HAVE_SECRET)
    map["keychain"]=true;
#endif
    map["kerberos"]=sfb_kerberos_supported();
    map["signInWindow"]=SignIn::ownWindow;
#ifdef SFB_QT_MAC
    if (const int links=apple_links(); links>=0) {
        map["openLinksOffered"]=true;
        map["openLinks"]=links==1;
    }
#else
    if (const auto program=LinkScheme::program(); !program.isEmpty()) {
        map["openLinksOffered"]=true;
        map["openLinks"]=LinkScheme::registered()==program;
    }
#endif
    // The protocol log is on until switched off where it goes to a file for bug
    // reports; elsewhere the older "debug" setting is the default.
#if defined(SFB_QT_MAC) || defined(Q_OS_WIN)
    map["protocolLog"]=prefs.value("protocolLog",true);
#else
    map["protocolLog"]=prefs.value("protocolLog",prefs.value("debug",false));
#endif
    return map;
}

void Client::setting(QString key, QVariant value)
{
    if (key=="openLinks") {   // kept by the system
#ifdef SFB_QT_MAC
        apple_open_links(value.toBool(),new QPointer<Client>(this),[](void *context,bool ok) {
            const std::unique_ptr<QPointer<Client>> client(static_cast<QPointer<Client> *>(context));
            if (!*client) return;
            if (!ok) (*client)->warn(Client::tr("Could not change the program for meeting links."));
            Q_EMIT (*client)->settingsChanged();
        });
#else
        if (!LinkScheme::set(value.toBool())) warn(tr("Could not change the program for meeting links."));
        Q_EMIT settingsChanged();
#endif
        return;
    }
    QSettings prefs;
    if (key=="remember" && !value.toBool()) {
        auto slot=prefs.value("slot").toString();
        if (!slot.isEmpty()) { QByteArray empty; passwordFor(slot,&empty); }
        prefs.remove("slot");
        prefs.remove("auto");
    }
    prefs.setValue(key,value);
    if (key=="protocolLog") sfb_set_debug(value.toBool());   // at once, not from the next sign-in
    if (key=="presentingDnd") sfb_set_presenting_dnd(client,value.toBool());
    if (key=="mirroredDnd" || key=="inactiveMinutes" || key=="awayMinutes") idleCheck=0;
    Q_EMIT settingsChanged();
}

void Client::restoreLogin()
{
    auto s=settings();
    if (mode!="login" || !s["auto"].toBool() || !s["remember"].toBool()) return;
    auto id=s["signin"].toString(), name=s["login"].toString(), host=s["host"].toString(), port=s["port"].toString();
    if (s["auth"].toInt()==SFB_AUTH_KERBEROS) { login(id,name,{},host,port); return; }
    const bool page=s["auth"].toInt()==SFB_AUTH_BROWSER;
    auto key=slotFor(id,name,host,port,page);
    if (key!=s["slot"].toString()) return;
    auto pw=passwordFor(key);
    if (page) {   // kept instead of a password; without it the page opens
        pageSignIn.setRefreshToken(pw);
        OPENSSL_cleanse(pw.data(),pw.size());
        login(id,name,{},host,port);
        return;
    }
    if (!pw.isEmpty()) login(id,name,QString::fromUtf8(pw),host,port);
    OPENSSL_cleanse(pw.data(),pw.size());
}

void Client::recordLog(QString text)
{
    journal << QTime::currentTime().toString("HH:mm:ss  ")+text.left(4096);
    while (journal.size()>500) journal.removeFirst();
    Q_EMIT logChanged();
}

void Client::connected()
{
    if (!wasOnline) {
        QSettings prefs;
        prefs.setValue("signin",profile);
        prefs.setValue("login",loginName);
        prefs.setValue("host",hostName);
        prefs.setValue("port",servicePort);
        if (prefs.value("remember").toBool() && kerberos) prefs.setValue("auto",true);
        else if (prefs.value("remember").toBool()) {
            auto slot=slotFor(profile,loginName,hostName,servicePort,browser);
            const auto kept=browser?pageSignIn.refreshToken():credential;
            passwordFor(slot,&kept);
            prefs.setValue("slot",slot);
            prefs.setValue("auto",true);
        }
        loadHistory();
    }
    wasOnline=true;
    attempts=0;
    reconnect.stop();
    periodic.start();
    if (browser) refreshCalendar();   // says why there is none
    recordLog(tr("Signed in · %1").arg(user));
    Q_EMIT settingsChanged();
    Q_EMIT peopleChanged();
}

// The first sign-in failed at once, and it is the network's fault: twice more before the
// user is told. The sign-in page goes on waiting.
bool Client::signInAgain(const QString &reason)
{
    if (wasOnline || mode!="connecting" || attempts>=2 || (credential.isEmpty() && !kerberos && !browser)) return false;
    // Not at once: the addresses were tried for long enough.
    if (deadline.isActive() && deadline.interval()-deadline.remainingTime()>20000) return false;
    disconnectCore();
    recordLog(nativeText(reason));
    reconnect.start(1000<<attempts++);
    return true;
}

// The server wants a token of the organization's sign-in page. Before the sign-in the connection
// would not wait for the user, so it is made anew with the token; later the token is for the next request.
void Client::signInNeeded(const QUrl &page,const QString &resource)
{
    if (!browser || pageSignIn.busy() || (mode=="online" && pageDeclined)) return;
    if (pageSignIn.fresh(resource)) {
        const auto reason=QStringLiteral("The server did not accept the browser sign-in");
        if (mode!="online") lost(reason,false);
        return;
    }
    if (mode!="online") disconnectCore();
    pageSignIn.start(page,resource,profile,settings().value("application").toString());
}

void Client::signedInOnPage(const QString &resource)
{
    // the refresh token may be a new one
    if (wasOnline && settings().value("remember").toBool()) {
        const auto kept=pageSignIn.refreshToken();
        passwordFor(slotFor(profile,loginName,hostName,servicePort,true),&kept);
    }
    if (client) {
        const auto token=pageSignIn.tokens().value(resource);
        if (!token.value.isEmpty())
            sfb_client_set_token(client,resource.toUtf8().constData(),token.value.constData(),token.expires);
    } else if (mode=="connecting" || mode=="retry") retry();
}

void Client::pageFailed(const QString &reason,bool cancelled,bool network)
{
    if (client) {   // online: only what needed the token does not work
        pageDeclined=!network;
        warn(reason);
    } else if (network && wasOnline) lost(reason);
    else if (mode=="connecting" || mode=="retry") {
        recordLog(reason);
        reset(true);
        if (!cancelled) warn(reason);
    }
}

void Client::lost(QString reason,bool retryForever)
{
    reason=nativeText(reason);
    if (!wasOnline || (!retryForever && attempts>=6)) {
        recordLog(reason);
        reset(true);
        warn(reason);
        return;
    }
    if (mode=="online" && ownStatus) { resumeStatus=publishableStatus(ownStatus); resumeNote=ownNote; resumeIdle=idleAway; }
    inactive=false;   // the new connection starts without it
    offlineGrace.stop();
    disconnectCore();
    for (auto &p:peers) { p.chat=nullptr; p.typing=false; p.groups.clear(); }
    mode="retry";
    Q_EMIT messagesChanged();
    // 2, 4, 8 … seconds, then once a minute for as long as it takes.
    int seconds=qMin(60, 2<<qMin(attempts,5));
    ++attempts;
    recordLog(reason);
    reconnect.start(seconds*1000);
    Q_EMIT stateChanged();
    Q_EMIT peopleChanged();
}

void Client::retry()
{
    if (asleep || client || pageSignIn.busy() || (mode!="retry" && mode!="connecting")) return;
    reconnect.stop();
    // No network at all: wait for it to come back (watchNetwork) instead of failing again.
    if (auto net=QNetworkInformation::instance();
        net && net->reachability()==QNetworkInformation::Reachability::Disconnected) {
        if (mode=="connecting") { lost(tr("No network connection")); return; }
        reconnect.start(60000);
        return;
    }
    login(profile,loginName,QString::fromUtf8(credential),hostName,servicePort);
}

QVariantList Client::callHistory() const
{
    QVariantList history;
    history.reserve(recentCalls.size());
    for (const auto &entry:recentCalls) {
        const auto call=entry.toMap();
        const auto uri=call.value("uri").toString();
        auto row=personFor(uri);
        for (auto it=call.cbegin();it!=call.cend();++it) row.insert(it.key(),it.value());
        history.append(row);
    }
    return history;
}

void Client::chooseWallpaper()
{
    const auto image=QFileDialog::getOpenFileName(nullptr,tr("Chat wallpaper"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
        tr("Images")+" (*.png *.jpg *.jpeg *.heic *.webp *.bmp)");
    if (!image.isEmpty() && !useWallpaper(image)) warn(tr("Could not open the wallpaper picture."));
}

QVariantList Client::soundChoices(QString kind) const
{
    const bool ring=kind=="ringtone";
    QVariantList rows;
    const auto add=[&](const QString &id){ rows.append(QVariantMap{{"id",id},{"title",soundName(id)}}); };
    if (ring) { add("classic"); add("melody"); add("phone"); add("loudring"); add("loudmelody"); }
    else { add("system"); add("chime"); add("drop"); add("ping"); add("loud"); add("loudbells"); }
#ifdef Q_OS_MACOS
    // The alert sounds of macOS, under their own names.
    for (const auto &name:QDir("/System/Library/Sounds").entryList({"*.aiff"},QDir::Files,QDir::Name))
        add("file:/System/Library/Sounds/"+name);
#endif
    const auto chosen=QSettings().value(kind).toString();
    if (chosen.startsWith("file:") && !rows.contains(QVariantMap{{"id",chosen},{"title",soundName(chosen)}})) add(chosen);
    add("none");
    return rows;
}

QString Client::soundName(QString id) const
{
    if (id.startsWith("file:")) return QFileInfo(id.mid(5)).completeBaseName();
    static const QMap<QString,const char*> names{
        {"system",QT_TR_NOOP("System sound")},{"none",QT_TR_NOOP("No sound")},
        {"chime",QT_TR_NOOP("Chime")},{"drop",QT_TR_NOOP("Drop")},{"ping",QT_TR_NOOP("Ping")},
        {"loud",QT_TR_NOOP("Loud signal")},{"loudbells",QT_TR_NOOP("Loud two-tone")},
        {"loudring",QT_TR_NOOP("Loud telephone")},{"loudmelody",QT_TR_NOOP("Loud melody")},
        {"classic",QT_TR_NOOP("Classic")},{"melody",QT_TR_NOOP("Melody")},{"phone",QT_TR_NOOP("Telephone")}};
    return names.contains(id)?tr(names.value(id)):id;
}

void Client::chooseSound(QString kind)
{
    if (kind!="notifySound" && kind!="ringtone") return;
    const auto current=QSettings().value(kind).toString();
    const auto start=current.startsWith("file:")?QFileInfo(current.mid(5)).absolutePath()
        :QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    const auto path=QFileDialog::getOpenFileName(nullptr,kind=="ringtone"?tr("Ringtone"):tr("Notification sound"),start,
        tr("Sounds")+" (*.wav *.aiff *.aif *.mp3 *.m4a *.caf *.ogg *.oga *.flac)");
    if (path.isEmpty()) return;
    setting(kind,"file:"+path);
    Q_EMIT soundRequested(kind,"file:"+path);
}

void Client::previewSound(QString kind, QString id)
{
    if (kind=="notifySound" || kind=="ringtone") Q_EMIT soundRequested(kind,id);
}

QString Client::downloadFolder() const
{
    const auto chosen=QSettings().value("downloadDir").toString();
    if (!chosen.isEmpty()) return chosen;
    const auto downloads=QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return downloads.isEmpty()?QString():downloads+"/BizLink";
}

bool Client::saveTranscript(QString file)
{
    const auto word=tr("Word document")+" (*.docx)", plain=tr("Plain text")+" (*.txt)";
    const QDir documents(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    auto kind=word;
    auto to=QFileDialog::getSaveFileName(nullptr,tr("Save the text"),
        documents.filePath(QFileInfo(file).completeBaseName()+".docx"),word+";;"+plain,&kind);
    if (to.isEmpty()) return false;
    const auto end=QFileInfo(to).suffix().toLower();
    if (end!="docx" && end!="txt") {
        to+=kind==plain?".txt":".docx";
        // The dialog has not asked about this name.
        if (QFileInfo::exists(to)) { warn(tr("Could not save %1.").arg(to)); return false; }
    }
    if (recorded.exportText(file,to)) return true;
    warn(tr("Could not save %1.").arg(to));
    return false;
}

void Client::chooseDownloadFolder()
{
    const auto folder=QFileDialog::getExistingDirectory(nullptr,tr("Folder for received files"),downloadFolder());
    if (folder.isEmpty()) return;
    if (!QFileInfo(folder).isWritable()) { warn(tr("BizLink cannot write to this folder.")); return; }
    setting("downloadDir",folder);
}

// Keeps a copy of the picture, so the wallpaper survives the original being moved.
bool Client::useWallpaper(const QString &image)
{
    QImageReader reader(image);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    auto picture=reader.read();
    if (picture.isNull()) return false;
    if (picture.width()>2560 || picture.height()>2560)
        picture=picture.scaled(2560,2560,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    if (!dir.mkpath(".")) return false;
    QSettings prefs;
    const auto old=prefs.value("wallpaperFile").toString();
    // A new name each time, so the view does not show a cached old picture.
    const auto target=dir.filePath(QString("wallpaper-%1.jpg").arg(QDateTime::currentMSecsSinceEpoch()));
    if (!picture.convertToFormat(QImage::Format_RGB32).save(target,"JPEG",88)) return false;
    if (!old.isEmpty() && old!=target && QFileInfo(old).absolutePath()==dir.absolutePath()) QFile::remove(old);
    setting("wallpaperFile",target);
    setting("wallpaperUrl",QUrl::fromLocalFile(target).toString());
    setting("wallpaperName",QFileInfo(image).fileName());
    setting("wallpaper","custom");
    return true;
}

QString Client::dataSize(qint64 bytes) const
{
    static const char *units[]={QT_TR_NOOP("B"),QT_TR_NOOP("KB"),QT_TR_NOOP("MB"),QT_TR_NOOP("GB"),QT_TR_NOOP("TB")};
    double value=qMax<qint64>(0,bytes);
    int unit=0;
    while (value>=1024 && unit<4) { value/=1024; ++unit; }
    const int decimals=unit>0 && value<10?1:0;
    return QLocale().toString(value,'f',decimals)+QString::fromUtf8("\u00a0")+tr(units[unit]);
}

QVariantMap Client::data() const
{
    QVariantList live, files;
    for (auto &v:calls) live.append(v);
    auto rows=transfers.values();
    std::sort(rows.begin(),rows.end(),[](const QVariantMap &a,const QVariantMap &b){
        return a.value("serial").toLongLong()<b.value("serial").toLongLong(); });
    for (auto &v:rows) files.append(v);
    // People found: as they are now, their status comes after the search.
    QVariantList found;
    for (const auto &row:directory) {
        const auto id=row.toMap().value("uri").toString();
        const auto p=peers.constFind(id);
        found.append(p==peers.cend()?row:QVariant(info(id,*p)));
    }
    QVariantMap d{{"name",ownName.isEmpty()?user:ownName},{"note",ownNote},{"meetings",meetings},{"invitation",invitation},{"plan",plan},{"availability",availability},{"reply",reply},
        {"calls",live},{"files",files},{"results",found},
        {"calendarError",calendarError},{"updated",updated},{"photo",peers.value(user).photo},
        {"screens",screens},{"screensState",screensState},{"screensError",screensError}};
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    d["media"]=true;
#else
    d["media"]=offlineDemo;
#endif
#ifdef SFB_RDP
    d["screenControl"]=true;   // our screen can go over RDP, and be controlled then
#endif
    return d;
}

// SIPE publishes only five states as the user's own (OCS 2007+): available,
// busy, do not disturb, be right back and away; any other activity goes out
// as 18500, "Appear offline". The automatic ones (on the phone, in a
// conference, inactive…) must become the nearest of the five, or restoring
// the status after a reconnect during a call signed the user out for everyone.
int Client::publishableStatus(int activity)
{
    switch (activity) {
    case 4: case 5: case 14: return 4;             // busy, busy-idle, in a meeting
    case 6: case 16: case 17: return 6;            // DND, urgent only, presenting
    case 7: return 7;                              // be right back
    case 8: case 9: case 15: return 8;             // away, lunch, out of office
    case 10: case 11: return 11;                   // invisible: the user's own choice
    default: return 1;                             // available, inactive, phone, conference
    }
}

void Client::status(int activity,QString note)
{
    if (mode!="online" || activity<1 || activity>17) return;
    activity=publishableStatus(activity);
    idleAway=inactive=false;
    beforeMirror=0;
    ownStatus=activity;
    ownNote=note;
    if (client) sfb_set_status(client,activity,note.toUtf8());
    Q_EMIT peopleChanged();
}

void Client::activeWindow(bool visible)
{
    focused=visible;
    if (visible && peers.value(active).unread>0) {
        peers[active].unread=0;
        if (!refresh.isActive()) refresh.start(0);
    }
    if (visible && peers.contains(active)) sendReceipt(active);
}

int Client::badgeCount() const
{
    if (offlineDemo || (mode!="online" && mode!="retry")) return 0;
    int count=0;
    for (const auto &person:peers) count+=person.unread;
    for (const auto &transfer:transfers)
        if (transfer.value("incoming").toBool() && transfer.value("state").toInt()==SFB_FT_PROGRESS)
            ++count;
    return count;
}

void Client::typing(bool on,QString recipient)
{
    if (recipient.isEmpty()) recipient=active;
    if (on) typingTo=recipient;
    else if (typingTo==recipient) typingTo.clear();
    if (client && mode=="online" && !recipient.isEmpty() && !peers.value(recipient).multi)
        sfb_typing(client,recipient.toUtf8(),on);
}

void Client::copy(QString text) { QGuiApplication::clipboard()->setText(text); }

void Client::contact(QString action,QString id,QString groupName)
{
    id=normalized(id);
    // The history is local: it can be deleted while offline too.
    if (action=="delete") {
        if (!peers.contains(id)) return;
        auto &p=peers[id];
        p.items.clear(); p.draft.clear(); p.order=0; p.unread=0;
        if (p.multi && !p.chat && !offlineDemo) peers.remove(id);   // finished: nothing is left of it
        if (active==id) { active.clear(); Q_EMIT selectedChanged(); Q_EMIT messagesChanged(); }
        saveHistory();
        Q_EMIT peopleChanged();
        return;
    }
    if (mode!="online") return;
    static const QRegularExpression valid("^[^@\\s<>;]+@[^@\\s<>;]+$");
    if (!valid.match(id).hasMatch()) { warn(tr("Enter an address like user@company.com")); return; }
    auto &p=peers[id];
    if (action=="add") {
        if (groupName.trimmed().isEmpty()) groupName="Other Contacts";
        if (client) sfb_buddy_add(client,id.toUtf8(),groupName.toUtf8());
        else p.groups.insert(groupName);
    } else if (action=="remove") {
        const auto groups=p.groups;
        for (auto &name:groups) if (groupName.isEmpty() || name==groupName) {
            if (client) sfb_buddy_remove(client,id.toUtf8(),name.toUtf8());
            else p.groups.remove(name);
        }
    } else if (action=="open") {
        select(id);
        Q_EMIT showChat();
    } else if (action=="info" && client) {
        sfb_buddy_get_info(client,id.toUtf8());
        probe(id);
        if (peers[id].groups.isEmpty()) asking.start(300);
    }
    Q_EMIT peopleChanged();
}

void Client::privacy(QString id,int level)
{
    id=normalized(id);
    if (mode!="online" || !peers.contains(id) || !peers[id].access) return;
    // Shown once the server has agreed (SFB_EV_ACCESS).
    if (client) { sfb_access_set(client,id.toUtf8().constData(),level); return; }
    peers[id].accessAuto=level==SFB_ACCESS_AUTOMATIC;
    peers[id].access=level==SFB_ACCESS_AUTOMATIC?SFB_ACCESS_COLLEAGUES:level;
    // Not at once: the list is made anew, and with it the menu this was chosen in.
    if (!refresh.isActive()) refresh.start(50);
}

void Client::search(QString query)
{
    directory.clear();
    searchToken=0;
    query=query.trimmed();
    if (query.size()>=2 && mode=="online") {
        if (client) searchToken=sfb_search_text(client,query.toUtf8());
        else if ((tr("Dmitry Levin")+" dmitry@example.org").contains(query,Qt::CaseInsensitive))
        {
            auto &p=peers["dmitry@example.org"];
            p.name=tr("Dmitry Levin");
            directory.append(info("dmitry@example.org",p));
        }
    }
    Q_EMIT peopleChanged();
}

void Client::group(QString action, QString id,QString value)
{
    if (mode!="online" || !peers.contains(id)) return;
    auto &p=peers[id];
    if (action=="new" && !p.multi) {
        if (client) sfb_chat_new_with(client,id.toUtf8());
        else {
            auto key="chat:"+id;
            auto &room=peers[key];
            room.multi=true; room.name=tr("Conversation · %1").arg(p.name);
            room.members={user,id}; room.order=++sequence;
            select(key); Q_EMIT showChat();
        }
    } else if (action=="invite" && p.multi && (p.chat || offlineDemo)) {
        value=normalized(value);
        if (!value.contains(QRegularExpression("^[^@\\s<>;]+@[^@\\s<>;]+$"))) { warn(tr("Check the participant's address.")); return; }
        if (client) sfb_chat_invite(client,p.chat,value.toUtf8());
        else p.members.insert(value);
    } else if (action=="leave" && p.multi) {
        if (p.chat && client) sfb_chat_leave(client,p.chat);
        if (active==id) { active.clear(); Q_EMIT selectedChanged(); Q_EMIT messagesChanged(); }
        peers.remove(id);
        saveSoon();
    }
    Q_EMIT peopleChanged();
}

void Client::addToCall(QString key,QString person)
{
    person=normalized(person);
    if (mode!="online" || !calls.contains(key)) return;
    if (!person.contains(QRegularExpression("^[^@\\s<>;]+@[^@\\s<>;]+$"))) { warn(tr("Check the participant's address.")); return; }
    auto &c=calls[key];
    if (c.value("state").toInt()!=4 || c.value("screen").toBool() || person==c.value("uri").toString() || person==user) return;
    if (offlineDemo) {
        const auto room="chat:call";
        auto &p=peers[room];
        const auto name=[this](const QString &id) { return peers.value(id).name.isEmpty()?id:peers.value(id).name; };
        if (!p.multi) {
            const auto first=c.value("uri").toString();
            p.multi=true; p.members={user,first}; p.order=++sequence;
            p.name=tr("Group call · %1").arg(name(first));
        }
        if (!p.members.contains(person)) { p.members.insert(person); p.name+=", "+name(person); }
        c["chat"]=room; c["person"]=room;
        Q_EMIT peopleChanged();
        return;
    }
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    if (!client) return;
    // In a conference the person is simply invited; the answer comes as an event.
    if (!c.value("uri").toString().contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive)) {
        auto added=c.value("adding").toStringList();
        if (added.contains(person)) return;
        c["adding"]=added+QStringList{person};
    }
    sfb_call_add_person(client,reinterpret_cast<void*>(key.toULongLong(nullptr,16)),("sip:"+person).toUtf8());
    Q_EMIT peopleChanged();
#endif
}

void Client::answer(QString key,bool yes)
{
    if (client && requests.contains(key)) sfb_ask_reply(client,requests.take(key),yes);
}

// The cache uses .img for every format. Decode on receipt and give QML a
// content-specific source so replacing a photo at the same path refreshes it.
QString Client::avatarSource(const QByteArray &picture)
{
    QBuffer source;
    source.setData(picture);
    source.open(QIODevice::ReadOnly);
    QImageReader reader(&source);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    auto size=reader.size();
    if (!size.isValid() || size.isEmpty()) return {};
    constexpr int limit=280; // 140 pt contact portrait at 2x
    if (qMax(size.width(),size.height())>limit)
        reader.setScaledSize(size.scaled(limit,limit,Qt::KeepAspectRatio));
    const auto src=reader.read();
    if (src.isNull()) return {};
    const int side=qMin(src.width(),src.height());
    QImage image(side,side,QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath circle;
    circle.addEllipse(QRectF(0,0,side,side));
    painter.setClipPath(circle);
    painter.drawImage((side-src.width())/2,(side-src.height())/2,src);
    painter.end();
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer,"PNG")) return {};
    return "data:image/png;base64,"+QString::fromLatin1(png.toBase64());
}

// "sip:anna@example.org" in a text for the user: the person's name, or the bare
// address of a stranger. Addresses with parameters (conferences) stay as they are.
QString Client::withNames(const QString &text) const
{
    static const QRegularExpression address(
        QStringLiteral(R"((?<![\w.:/@+-])(?:sip:)?([\w.+'-]++@[\w-]++(?:\.[\w-]++)*+)(?![;:/?@]))"),
        QRegularExpression::CaseInsensitiveOption|QRegularExpression::UseUnicodePropertiesOption);
    QString shown;
    qsizetype from=0;
    for (auto found=address.globalMatch(text); found.hasNext();) {
        const auto match=found.next();
        const auto name=peers.value(normalized(match.captured(1))).name;
        shown+=text.mid(from,match.capturedStart()-from)+(name.isEmpty()?match.captured(1):name);
        from=match.capturedEnd();
    }
    return shown+text.mid(from);
}

// SIPE names a conversation without a subject "Chat #2": that is no name to show.
static QString chatName(const QString &name,const QString &otherwise)
{
    static const QRegularExpression made("^Chat #\\d+$");
    return name.isEmpty() || made.match(name).hasMatch() ? otherwise : name;
}

void Client::handleExtra(const sfb_event &e)
{
    const auto a=QString::fromUtf8(e.a), b=QString::fromUtf8(e.b), c=QString::fromUtf8(e.c);
    const auto id=normalized(a), key=token(e.ptr), room="chat:"+key;
    switch (e.kind) {
    case SFB_EV_NOTIFY_ERROR:
        if (!returning.isEmpty() && a=="Failed to join the conference") { returnFailed(b); return; }
        // The text says the same as this title, and with the name.
        warn(a=="User unavailable" && !b.isEmpty() ? withNames(b) : withNames(a)+" · "+withNames(b));
        if (e.n1==SFB_HELP_MICROPHONE) {
            problemSettings="ms-settings:privacy-microphone";
            noticeTime.stop(); // it has a button to press
            Q_EMIT errorChanged();
        }
        return;
    case SFB_EV_LOG: recordLog(a); return;
    case SFB_EV_READ:
        if (peers.contains(id)) markRead(id,b.isEmpty()?QStringLiteral("-"):b);
        return;
    case SFB_EV_REACTION: reactionEvent(id,b,c,e.n1); return;
    case SFB_EV_EDIT: editEvent(id,b,QByteArray(e.c),int(e.n2),int(e.n1)); return;
    case SFB_EV_CLIENT:
        if (id==user) return;
        // The status is of the computer in use now; what a client said itself weighs
        // more, unless it does not answer any longer.
        if (e.n2==2 && noDevice.contains(id)) {
            // Of a phone and a computer the first to answer is heard, and the status is not of the phone.
            silent.remove(id); answered.insert(id);
            if (bizlinkUsers.contains(id) || skyworkUsers.contains(id)) return;
            probeAgain(id);
        } else if (e.n2==1) {
            skypeStatus.insert(id);
            if ((bizlinkUsers.contains(id) || skyworkUsers.contains(id)) && !silent.contains(id)) return;
        } else { silent.remove(id); answered.insert(id); }
        setClientOf(id,int(e.n1));
        return;
    case SFB_EV_TYPING:
        peers[id].typing=e.n1;
        if (e.n1) markRead(id);
        break;
    case SFB_EV_BUDDY_INFO:
        peers[id].fields[b]=c;
        if (b=="on_mobile") { if (e.n1) noDevice.insert(id); else noDevice.remove(id); }
        if (id==user && b=="display_name") ownName=c.simplified();
        else if (b=="display_name" && peers[id].name.isEmpty()) peers[id].name=c.simplified();
        break;
    case SFB_EV_ACCESS:
        if (a.isEmpty()) {
            for (auto &p:peers) { p.access=0; p.accessAuto=false; }
        } else {
            peers[id].access=int(e.n1);
            peers[id].accessAuto=e.n2;
        }
        break;
    case SFB_EV_PHOTO: {
        QFile file(b);
        const auto source=file.open(QIODevice::ReadOnly)?avatarSource(file.readAll()):QString();
        if (!source.isEmpty()) peers[id].photo=source;
        break;
    }
    case SFB_EV_GROUP_RENAMED:
        for (auto &p:peers) if (p.groups.remove(a)) p.groups.insert(b);
        break;
    case SFB_EV_SEARCH_RESULT:
        if (e.n1==searchToken && !id.isEmpty()) {
            auto &p=peers[id];
            if (!b.trimmed().isEmpty()) p.name=b.simplified();
            p.fields["company"]=c;
            directory.append(info(id,p));
            asking.start(300);
        }
        break;
    case SFB_EV_SEARCH_DONE: if (e.n1==searchToken && e.n2) warn(a); break;
    case SFB_EV_ASK: requests[key]=e.ptr; Q_EMIT question(key,nativeText(a),nativeText(b),nativeText(c)); break;
    case SFB_EV_ASK_CLOSE: requests.remove(key); Q_EMIT questionClosed(key); break;
    case SFB_EV_CHAT_OPEN: {
        // A new conversation (it has an address, a rejoined one does not) may get
        // the handle of a finished one.
        if (!c.isEmpty() && peers.contains(room) && !peers[room].chat && !peers[room].items.isEmpty()) archiveRoom(room);
        // Returned to a conversation of the history: it goes on in the same row.
        const bool back=e.n1==2 && peers.contains(returning) && peers[returning].conferenceKey==Calendar::conferenceKey(c);
        if (back) {
            auto thread=peers.take(returning);
            thread.members.clear();   // the server tells who is there now
            thread.order=++sequence;
            peers[room]=thread;
            for (auto &call:calls) if (call.value("chat").toString()==returning) call["chat"]=room;
            for (auto &chat:callRooms) if (chat==returning) chat=room;
            if (active==returning) { active=room; Q_EMIT selectedChanged(); Q_EMIT messagesChanged(); }
            returning.clear();
            returnWait.stop();
            saveSoon();
        }
        auto &p=peers[room];
        bool fresh=!p.chat && !back;
        p.multi=true; p.chat=e.ptr;
        if (e.n1==2) {
            if (!back) p.meeting=true;
            p.conferenceKey=Calendar::conferenceKey(c);
            p.focus=c;
        }
        p.name=chatName(a,p.name);
        // The conversation made for a call is named after the person called.
        while (fresh && !callChats.isEmpty()) {
            const auto asked=callChats.takeFirst();
            if (QDateTime::currentSecsSinceEpoch()-asked.second>60) continue;
            const auto person=peers.value(asked.first).name;
            p.name=tr("Conversation · %1").arg(person.isEmpty()?asked.first:person);
            p.meeting=false;
            callRooms[asked.first]=room;
            // its audio may have started before the conversation opened
            for (auto &call:calls)
                if (call.value("awaitingRoom").toBool() &&
                    Calendar::conferenceKey(call.value("uri").toString())==p.conferenceKey) {
                    call["chat"]=room; call["person"]=asked.first; call.remove("awaitingRoom");
                }
            break;
        }
        // The conference people are being added to a call through: shown once it takes the call over.
        for (const auto &call:calls) {
            const auto added=call.value("adding").toStringList();
            if (!fresh || added.isEmpty() || !addingRoom.isEmpty()) continue;
            QStringList names;
            for (const auto &who:QStringList{call.value("uri").toString()}+added)
                names+=peers.value(who).name.isEmpty()?who:peers.value(who).name;
            p.name=tr("Group call · %1").arg(names.join(", "));
            p.meeting=false;
            p.order=++sequence;
            addingRoom=room;
            fresh=false;
        }
        if (!addingRoom.isEmpty())
            for (auto &call:calls)
                if (call.value("joining").toBool()) { call["chat"]=addingRoom; call["person"]=addingRoom; }
        if (p.name.isEmpty()) p.name=p.meeting?tr("Meeting"):tr("Group chat");
        if (fresh) { p.order=++sequence; select(room); Q_EMIT showChat(); }
        meetingOpened(room);
        watchCameras();
        break;
    }
    case SFB_EV_CHAT_MEMBER:
        if (e.n1) {
            const auto name=peers.value(id).name;
            auto &p=peers[room];
            p.members.insert(id);
            if (!p.memberNames.contains(id)) p.memberNames[id]=name;   // the chat goes by them after they leave
        } else peers[room].members.remove(id);
        break;
    case SFB_EV_CHAT_ATTENDEE:
        if (!peers.contains(room)) return;
        if (a.isEmpty()) { peers[room].attendees.clear(); peers[room].presenters.clear(); }
        else if (e.n1) peers[room].attendees[id]={b.simplified(),(e.n1&SFB_ATTENDEE_AUDIO)!=0,(e.n1&SFB_ATTENDEE_CAMERA)!=0,
                                                  quint32(quint64(e.n2)>>32),quint32(e.n2),(e.n1&SFB_ATTENDEE_MUTED)!=0};
        else { peers[room].attendees.remove(id); peers[room].presenters.remove(id); }
        if (!b.simplified().isEmpty() && !id.isEmpty()) peers[room].memberNames[id]=b.simplified();
        watchCameras();
        break;
    case SFB_EV_CHAT_ROLE:
        if (!peers.contains(room)) return;
        if (e.n1) peers[room].presenters.insert(id);
        else peers[room].presenters.remove(id);
        break;
    case SFB_EV_CHAT_LOCKED:
        if (!peers.contains(room)) return;
        peers[room].locked=e.n1;
        break;
    case SFB_EV_CHAT_TOPIC:
        if (!a.isEmpty()) {
            auto &p=peers[room];
            p.name=a;
            const auto title=Calendar::conferenceTitle(a);
            if (!p.conferenceKey.isEmpty() && !title.isEmpty()) {
                conferenceTopics[p.conferenceKey]=title;
                saveSoon();
            }
        }
        break;
    case SFB_EV_CONF_PLANNED:
        if (e.n1==planSerial) conferencePlanned(a,b,c);
        break;
    case SFB_EV_CHAT_LINK:
        if (peers.contains(room) && a.startsWith("https://",Qt::CaseInsensitive) && QUrl(a).isValid()) {
            peers[room].link=a;
            saveSoon();
        }
        break;
    case SFB_EV_CHAT_MESSAGE:
        if (id!=user && peers.contains(room)) {
            append(room,markedText(c,b),false);
            auto &items=peers[room].items;
            auto msg=items.last().toMap(); msg["author"]=peers.value(id).name.isEmpty()?id:peers.value(id).name;
            items.last()=msg; Q_EMIT messagesChanged();
        }
        break;
    case SFB_EV_CHAT_CLOSED: if (peers.contains(room)) { peers[room].chat=nullptr; peers[room].attendees.clear(); peers[room].presenters.clear(); peers[room].locked=false; } break;
    case SFB_EV_EWS: {
        if (browser) { refreshCalendar(); break; }   // says why there is none
        QUrl url(a);
        QString domain=profile.section('@',-1);
        if (url.isValid() && url.userInfo().isEmpty() && url.scheme()=="https" && (url.host()==domain || url.host().endsWith("."+domain))) {
            ews=a; refreshCalendar();
            organizationStep();   // a card may be waiting for it
        } else calendarError=tr("The Exchange address does not match the account domain.");
        break;
    }
    case SFB_EV_CALL: case SFB_EV_CALL_ADDING: case SFB_EV_CALL_VIDEO: case SFB_EV_FT: handleMedia(e); break;
    case SFB_EV_CALL_CONTROL: case SFB_EV_CALL_SPEAKER: case SFB_EV_CALL_CAMERA: case SFB_EV_CALL_RECORDING: case SFB_EV_CALL_MUTED: handleMedia(e); break;
    default: return;
    }
    if (!refresh.isActive()) refresh.start(50);
}

void Client::saveSoon()
{
    if (!offlineDemo && !historyFile.isEmpty() && !persist.isActive()) persist.start(500);
}

void Client::archiveRoom(const QString &room)
{
    const auto past="past:"+QUuid::createUuid().toString(QUuid::WithoutBraces);
    peers.insert(past,peers.take(room));
    for (auto &call:calls) if (call.value("chat").toString()==room) call["chat"]=past;
    for (auto &chat:callRooms) if (chat==room) chat=past;
    if (active==room) { active=past; Q_EMIT selectedChanged(); }
    if (returning==room) returning=past;
}

bool Client::canReturn(const Person &p)
{
    return p.multi && !p.chat && (!p.focus.isEmpty() || p.conferenceKey.contains('@'));
}

QString Client::focusOf(const Person &p)
{
    if (!p.focus.isEmpty()) return p.focus;
    // The key is in lower case, the server makes the identifiers in upper case.
    return p.conferenceKey.contains('@')
        ? "sip:"+p.conferenceKey.section('/',0,0)+";gruu;opaque=app:conf:focus:id:"+p.conferenceKey.section('/',1).toUpper() : QString();
}

QString Client::joinLink(const Person &p) const
{
    if (!p.multi) return {};
    if (!p.link.isEmpty()) return p.link;
    const auto alias=p.conferenceKey.section('@',0,0)+"/"+p.conferenceKey.section('/',-1);
    if (!p.conferenceKey.isEmpty())
        for (const auto &entry:meetings) {
            const auto link=entry.toMap().value("link").toString();
            if (link.startsWith("https://",Qt::CaseInsensitive) && Calendar::conferenceKey(link)==alias) return link;
        }
    const auto focus=focusOf(p);
    return focus.isEmpty() || focus.startsWith("conf:",Qt::CaseInsensitive) ? focus : "conf:"+focus;
}

// The address of a meeting begins with that of its organizer.
QString Client::organizerOf(const Person &p)
{
    auto address=focusOf(p);
    if (address.startsWith("conf:",Qt::CaseInsensitive)) address=address.mid(5);
    return normalized(address.section(';',0,0));
}

void Client::manageMeeting(QString room, QString action, QString person)
{
    if (mode!="online" || !peers.contains(room)) return;
    auto &p=peers[room];
    if (!p.presenters.contains(user) || !(p.chat || offlineDemo)) return;
    if (action=="muteAll" || action=="attendAll") {
        const auto organizer=organizerOf(p);
        for (const auto &id:p.attendees.keys()) {
            if (id==user) continue;
            const auto &who=p.attendees[id];
            if (action=="muteAll" && who.audio && !who.muted) manageMeeting(room,"mute",id);
            if (action=="attendAll" && id!=organizer && p.presenters.contains(id)) manageMeeting(room,"attend",id);
        }
        return;
    }
    const bool lock=action=="lock" || action=="unlock";
    if (!lock && (person==user || !p.attendees.contains(person))) return;
    if (offlineDemo) {
        if (lock) p.locked=action=="lock";
        else if (action=="mute") p.attendees[person].muted=true;
        else if (action=="present") p.presenters.insert(person);
        else if (action=="attend") p.presenters.remove(person);
        else if (action=="remove") { p.attendees.remove(person); p.presenters.remove(person); p.members.remove(person); }
        Q_EMIT peopleChanged();
        return;
    }
    if (!client) return;
    const auto who=person.toUtf8();
    if (lock) sfb_conf_lock(client,p.chat,action=="lock");
    else if (action=="mute") sfb_conf_mute(client,p.chat,who);
    else if (action=="present" || action=="attend") sfb_conf_role(client,p.chat,who,action=="present");
    else if (action=="remove") sfb_conf_remove(client,p.chat,who);
}

void Client::returnTo(QString id)
{
    if (mode!="online" || !returning.isEmpty() || !peers.contains(id) || !canReturn(peers[id])) return;
    const auto &p=peers[id];
    for (auto it=peers.cbegin();it!=peers.cend();++it)
        if (it->chat && it->conferenceKey==p.conferenceKey) { select(it.key()); return; }   // already there
    const auto focus=focusOf(p);
    returning=id;
    returnWait.start();
    if (client) sfb_conf_join(client,focus.toUtf8(),false);
    Q_EMIT peopleChanged();
}

void Client::returnFailed(const QString &reason)
{
    returning.clear();
    returnWait.stop();
    const auto text=tr("Could not return: the server may have removed this meeting. Start a new one.");
    warn(reason.isEmpty() || reason=="no reason given" ? text : text+" · "+withNames(reason));
    Q_EMIT peopleChanged();
}

void Client::saveHistory()
{
    if (historyFile.isEmpty() || offlineDemo) return;
    QVariantMap threads;
    QVariantMap titles;
    const auto storeTitle=[&](const QString &uri) {
        const auto key=Calendar::conferenceKey(uri);
        const auto title=conferenceTitle(key);
        if (!title.isEmpty()) {
            titles[key]=title;
            conferenceTopics[key]=title;
        }
    };
    for (auto it=peers.cbegin();it!=peers.cend();++it) {
        if (it->items.isEmpty()) continue;
        QVariantMap row{{"items",it->items},{"name",it->name},{"order",it->order}};
        if (it->multi) {
            row["multi"]=true;
            row["meeting"]=it->meeting;
            row["conference"]=it->conferenceKey;
            row["focus"]=it->focus;
            row["link"]=it->link;
            row["members"]=QStringList(it->members.values());
            row["memberNames"]=it->memberNames;
        }
        threads[it.key()]=row;
        storeTitle(it.key());
    }
    for (const auto &call:recentCalls) storeTitle(call.toMap().value("uri").toString());
    QSaveFile file(historyFile);
    if (!file.open(QIODevice::WriteOnly)) { warn(tr("Could not open the history.")); return; }
    file.setPermissions(QFile::ReadOwner|QFile::WriteOwner);
    file.write(QJsonDocument::fromVariant(QVariantMap{{"threads",threads},{"calls",recentCalls},{"conferenceTitles",titles},{"bizlink",QStringList(bizlinkUsers.values())},{"skywork",QStringList(skyworkUsers.values())},{"skype",QStringList(skypeUsers.values())}}).toJson(QJsonDocument::Compact));
    if (!file.commit()) warn(tr("Could not save the history."));
}

// Notices are kept in the history in English and translated when shown.
// Builds before 0.7 kept them in Russian: those are recognised too.
namespace {
struct StoredText { const char *source; const char *legacy; };
const StoredText storedTexts[]={
    {QT_TR_NOOP("Call ended"),"\u0417\u0432\u043e\u043d\u043e\u043a \u0437\u0430\u0432\u0435\u0440\u0448\u0451\u043d"},
    {QT_TR_NOOP("Incoming call"),"\u0412\u0445\u043e\u0434\u044f\u0449\u0438\u0439 \u0437\u0432\u043e\u043d\u043e\u043a"},
    {QT_TR_NOOP("Outgoing call"),"\u0418\u0441\u0445\u043e\u0434\u044f\u0449\u0438\u0439 \u0437\u0432\u043e\u043d\u043e\u043a"},
    {QT_TR_NOOP("Missed call"),"\u041f\u0440\u043e\u043f\u0443\u0449\u0435\u043d\u043d\u044b\u0439 \u0437\u0432\u043e\u043d\u043e\u043a"},
    {QT_TR_NOOP("The call did not take place"),"\u0417\u0432\u043e\u043d\u043e\u043a \u043d\u0435 \u0441\u043e\u0441\u0442\u043e\u044f\u043b\u0441\u044f"},
    {QT_TR_NOOP("The call was recorded"),"The call was recorded"},
};
// Followed by a duration or a file name.
const StoredText storedPrefixes[]={
    {QT_TR_NOOP("Call ended, %1"),"\u0417\u0432\u043e\u043d\u043e\u043a \u0437\u0430\u0432\u0435\u0440\u0448\u0451\u043d, "},
    {QT_TR_NOOP("File received · %1"),"\u0424\u0430\u0439\u043b \u043f\u043e\u043b\u0443\u0447\u0435\u043d \u00b7 "},
    {QT_TR_NOOP("File sent · %1"),"\u0424\u0430\u0439\u043b \u043e\u0442\u043f\u0440\u0430\u0432\u043b\u0435\u043d \u00b7 "},
};
QString duration(qint64 seconds)
{
    return QStringLiteral("%1:%2").arg(seconds/60).arg(seconds%60,2,10,QChar('0'));
}
}

QString Client::storedText(const QString &text)
{
    for (const auto &known:storedTexts)
        if (text==QString::fromUtf8(known.source) || text==QString::fromUtf8(known.legacy)) return tr(known.source);
    for (const auto &known:storedPrefixes) {
        const auto english=QString::fromUtf8(known.source).chopped(2);
        for (const auto &prefix:{english,QString::fromUtf8(known.legacy)})
            if (text.startsWith(prefix)) return tr(known.source).arg(text.mid(prefix.size()));
    }
    return nativeText(text);
}

bool Client::undeliveredOffline(const QString &text)
{
    static const QRegularExpression english(QStringLiteral("^The message for .* was not delivered: the person is offline$"));
    // As builds before 0.7 kept it.
    static const QRegularExpression legacy(QStringLiteral("^\u0421\u043e\u043e\u0431\u0449\u0435\u043d\u0438\u0435 \u0434\u043b\u044f .* \u043d\u0435 \u0434\u043e\u0441\u0442\u0430\u0432\u043b\u0435\u043d\u043e: \u0441\u043e\u0431\u0435\u0441\u0435\u0434\u043d\u0438\u043a \u043d\u0435 \u0432 \u0441\u0435\u0442\u0438$"));
    return english.match(text).hasMatch() || legacy.match(text).hasMatch();
}

QString Client::finishedCallNotice(qint64 seconds)
{
    return "Call ended, "+duration(seconds);
}

bool Client::repairCallNotice(QVariantMap &message)
{
    const auto text=message.value("text").toString();
    if (!message.value("notice").toBool()) return false;
    QString rest;
    for (const auto &prefix:{QStringLiteral("Call ended, "),QString::fromUtf8(storedPrefixes[0].legacy)})
        if (text.startsWith(prefix)) rest=text.mid(prefix.size());
    if (rest.isEmpty()) return false;
    const qint64 ended=message.value("date").toLongLong()/1000;
    if (ended<86400) return false;
    // Older builds stored the Unix timestamp as duration for unconnected calls.
    // The notice timestamp is captured just after the calculation.
    if (rest!=duration(ended) && rest!=duration(ended-1))
        return false;
    message["text"]=QStringLiteral("Call ended");
    return true;
}

// Builds before 0.12.2 kept the duration of a call only in the notice of its chat.
bool Client::recoverCallDurations()
{
    constexpr qint64 longestRinging=180;
    struct Ended { qint64 answered, seconds; };
    const auto endedIn=[](const Person &p) {
        static const QRegularExpression length(QStringLiteral("^(\\d+):(\\d\\d)$"));
        QList<Ended> list;
        for (const auto &item:p.items) {
            const auto message=item.toMap();
            if (!message.value("notice").toBool()) continue;
            const auto text=message.value("text").toString();
            for (const auto &prefix:{QStringLiteral("Call ended, "),QString::fromUtf8(storedPrefixes[0].legacy)}) {
                if (!text.startsWith(prefix)) continue;
                const auto match=length.match(text.mid(prefix.size()));
                if (!match.hasMatch()) continue;
                const qint64 seconds=match.captured(1).toLongLong()*60+match.captured(2).toLongLong();
                list.append({message.value("date").toLongLong()/1000-seconds,seconds});
            }
        }
        return list;
    };
    QHash<QString,QList<Ended>> notices;   // by the person, and by the conference for group calls
    for (auto it=peers.cbegin();it!=peers.cend();++it) {
        const auto list=endedIn(*it);
        if (list.isEmpty()) continue;
        notices[it.key()]+=list;
        if (!it->conferenceKey.isEmpty()) notices[it->conferenceKey]+=list;
    }
    bool found=false;
    for (auto &entry:recentCalls) {
        auto call=entry.toMap();
        if (call.contains("duration")) continue;
        const auto uri=call.value("uri").toString();
        const auto start=call.value("start").toLongLong();
        auto list=notices.value(uri);
        const auto conference=Calendar::conferenceKey(uri);
        if (!conference.isEmpty() && conference!=uri) list+=notices.value(conference);
        // Only when a single notice fits: a wrong duration is worse than none.
        QList<Ended> fitting;
        for (const auto &one:std::as_const(list))
            if (one.answered>=start-1 && one.answered<=start+longestRinging) fitting.append(one);
        if (fitting.size()!=1) continue;
        call["duration"]=fitting.first().seconds;
        entry=call;
        found=true;
    }
    return found;
}

void Client::loadHistory()
{
    const QString dir=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/History";
    QDir().mkpath(dir);
    historyFile=dir+"/"+hashOf(user)+".json";
    recorded.setFolder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/Recordings/"+hashOf(user));
    QFile file(historyFile);
    if (!file.open(QIODevice::ReadOnly)) return;
    auto data=QJsonDocument::fromJson(file.readAll());
    if (!data.isObject()) { historyFile.clear(); warn(tr("The history file is damaged. Overwriting it is off."),true); return; }
    auto root=data.toVariant().toMap();
    recentCalls=root.value("calls").toList();
    for (const auto &id:root.value("bizlink").toStringList()) bizlinkUsers.insert(id);
    for (const auto &id:root.value("skywork").toStringList()) skyworkUsers.insert(id);
    for (const auto &id:root.value("skype").toStringList()) skypeUsers.insert(id);
    const auto titles=root.value("conferenceTitles").toMap();
    for (auto it=titles.cbegin();it!=titles.cend();++it)
        conferenceTopics.insert(it.key(),it.value().toString());
    const auto threads=root.value("threads").toMap();
    bool repaired=false;
    for (auto it=threads.cbegin();it!=threads.cend();++it) {
        auto row=it.value().toMap();
        const bool multi=row["multi"].toBool();
        auto &p=peers[multi && it.key().startsWith("chat:")?"past:"+QUuid::createUuid().toString(QUuid::WithoutBraces):it.key()];
        p.multi=multi;
        p.meeting=row["meeting"].toBool();
        p.conferenceKey=row["conference"].toString();
        p.focus=row["focus"].toString();
        p.link=row["link"].toString();
        const auto members=row["members"].toStringList();
        p.members=QSet<QString>(members.cbegin(),members.cend());
        p.memberNames=row["memberNames"].toMap();
        p.name=row["name"].toString().simplified();   // 0.8.2 kept line breaks
        if (multi) p.name=chatName(p.name,p.meeting?tr("Meeting"):tr("Group chat"));
        p.items=row["items"].toList();
        p.order=row["order"].toLongLong();
        sequence=qMax(sequence,p.order);
        for (int i=0;i<p.items.size();++i) {
            auto &entry=p.items[i];
            auto msg=entry.toMap();
            if (msg.value("receipt")=="error" && undeliveredOffline(msg.value("text").toString())) {
                // Older builds put a line in the chat: now the message itself is marked.
                for (int j=i-1;j>=0;--j) {
                    auto mine=p.items.at(j).toMap();
                    if (!mine.value("mine").toBool() || mine.value("notice").toBool()) continue;
                    if (mine.value("receipt")!="ok") {
                        mine["receipt"]="failed";
                        mine["failure"]=msg.value("text");
                        p.items[j]=mine;
                    }
                    break;
                }
                p.items.removeAt(i--);
                repaired=true;
                continue;
            }
            if (repairCallNotice(msg)) {
                entry=msg;
                repaired=true;
            } else if (msg.value("receipt")=="pending") {
                msg["receipt"]="unknown";
                entry=msg;
            }
        }
    }
    if (recoverCallDurations()) repaired=true;
    if (repaired) saveSoon();
}

QString Client::presenceTone(int status) const { return PresenceMark::tone(status); }
QString Client::presenceGlyph(int status) const { return PresenceMark::glyph(status); }

QString Client::presenceImage(QString color, QString mark, bool dark) const
{
#ifdef SFB_QT_MAC
    static QMap<QString,QString> icons;
    const auto key=color+mark+(dark?"dark":"light");
    if (!icons.contains(key)) {
        const QByteArray glyph=mark=="tick"?QByteArray("checkmark"):mark=="back"?QByteArray("arrow.left"):mark.toUtf8();
        auto png=apple_presence(QColor(color).rgba(),glyph.constData(),dark);
        icons.insert(key,QString::fromLatin1(png));
        free(png);
    }
    return icons.value(key);
#else
    return {};
#endif
}

QString Client::symbol(QString name,QString color) const
{
#ifdef SFB_QT_MAC
    static QMap<QString,QString> icons;
    const auto key=name+color;
    if (!icons.contains(key)) {
        auto png=apple_symbol(name.toUtf8(),QColor(color).rgba());
        icons.insert(key,QString::fromLatin1(png));
        free(png);
    }
    return icons.value(key);
#else
    return {};
#endif
}
