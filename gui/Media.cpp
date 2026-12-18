// GPLv2+
#include "Client.h"
#include "Calendar.h"
#include "FilePolicy.h"
#ifdef Q_OS_WIN
#include "windows/Exchange.h"
#include <QFutureWatcher>
#include <QtConcurrentRun>
#endif
#include <QAuthenticator>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QApplication>
#include <QClipboard>
#include <QBuffer>
#include <QImage>
#include <QColor>
#include <QDateTime>
#include <QFileDialog>
#include <QDesktopServices>
#include <QJsonDocument>
#include <QTemporaryFile>
#include <QImageReader>
#include <QMimeData>
#include <QDir>
#include <QTextDocumentFragment>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QUuid>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(SFB_QT_MEDIA)
#include "gstreamer/devices.h"
#endif

static qint64 now() { return QDateTime::currentSecsSinceEpoch(); }

void Client::demoExtras()
{
    updated=QTime::currentTime().toString("HH:mm");
    ownName="Алексей Орлов";
    peers["anna@example.org"].fields={{"job_title","Аналитик"},{"note","На работе"},{"company","Пример"},{"department","Отдел аналитики"},{"city","Владивосток"},{"country","RU"}};
    peers["oleg@example.org"].lastActive=now()-7200;
    peers["anna@example.org"].groups.insert("Избранное");
    for (int i=0;i<2;++i) {
        auto t=QDate::currentDate().startOfDay().toSecsSinceEpoch()+(i?22*3600:0);
        meetings.append(QVariantMap{{"id",QString::number(i)},{"title",i?"Обсуждение презентации":"Планирование недели"},
            {"organizer","Анна Волкова"},{"start",t},{"end",t+(i?3600:86400)},{"allDay",!i},{"location",""},{"link",i?"":"https://meet.example.org/demo"}});
        recentCalls.append(QVariantMap{{"uri",i?"ira@example.org":"anna@example.org"},{"start",now()-3600*(i+1)},{"kind",i?"Пропущенный":"Исходящий"}});
    }
    recordLog("Деморежим · соединение с сервером отключено");
}

QString Client::callRoomFor(const QString &id) const
{
    if (callRooms.contains(id)) return peers.contains(callRooms[id]) ? callRooms[id] : QString();
    if (!id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive)) return {};
    const auto key=Calendar::conferenceKey(id);
    for (const auto &room:callRooms)
        if (peers.contains(room) && !key.isEmpty() && peers[room].conferenceKey==key) return room;
    return {};
}

void Client::clearCalls(QString id, qint64 start)
{
    // No id: the whole log. An id alone: every call with that person.
    // An id and a start time: just that one entry.
    recentCalls.removeIf([id,start](const QVariant &v){
        const auto m=v.toMap();
        return id.isEmpty() || (m["uri"]==id && (!start || m["start"].toLongLong()==start));
    });
    saveSoon();
    Q_EMIT peopleChanged();
}

QString Client::conferenceTitle(const QString &key) const
{
    if (key.isEmpty()) return {};
    const auto alias=key.section('@',0,0)+"/"+key.section('/',-1);
    const auto calendarTitle=calendarTitles.value(key,calendarTitles.value(alias));
    return calendarTitle.isEmpty() ? conferenceTopics.value(key) : calendarTitle;
}

void Client::setMeetings(QVariantList rows)
{
    meetings.clear();
    const auto today=QDate::currentDate().startOfDay().toSecsSinceEpoch();
    QMap<QString, QString> titles;
    for (const auto &entry:rows) {
        const auto meeting=entry.toMap();
        if (meeting.value("end").toLongLong()>=today) meetings.append(entry);
        const auto title=Calendar::conferenceTitle(meeting.value("title").toString());
        if (title.isEmpty()) continue;
        for (auto field:{"conferenceLink","link"}) {
            const auto key=Calendar::conferenceKey(meeting.value(field).toString());
            if (key.isEmpty()) continue;
            const auto existing=titles.constFind(key);
            if (existing==titles.cend()) titles.insert(key,title);
            else if (*existing!=title) titles[key].clear();
        }
    }
    if (calendarTitles!=titles) {
        calendarTitles=std::move(titles);
        saveSoon();
    }
}

// A transfer whose C handle is gone stays on screen under its own key, so a new
// transfer that reuses the pointer cannot overwrite or act on it.
static void retireTransfer(QMap<QString,QVariantMap> &transfers,const QString &key,const QString &why)
{
    auto f=transfers.take(key);
    if (f.isEmpty()) return;
    if (f["state"].toInt()<SFB_FT_DONE) { f["state"]=int(SFB_FT_FAILED); f["error"]=why; }
    f["live"]=false;
    f["key"]="old-"+QString::number(f["serial"].toLongLong());
    transfers.insert(f["key"].toString(),f);
}

void Client::closeMedia()
{
#ifdef SFB_QT_MAC
    if (client) apple_session(nullptr);
#elif defined(SFB_QT_MEDIA)
    if (client) gst_session(nullptr);
#endif
    for (const auto &key:transfers.keys())
        if (transfers.value(key).value("live").toBool()) retireTransfer(transfers,key,"Отключено от сервера");
    calls.clear(); requests.clear(); cameras.clear();
    delete exchange; exchange=nullptr;
    ++calendarGeneration;
    requestedMeeting.clear(); invitation.clear();
    ews.clear(); updated.clear(); periodic.stop(); nextRefresh=0;
}

void Client::refreshCalendar()
{
    if (!client || mode!="online") return;
    if (ews.isEmpty()) calendarError="Сервер не предоставил адрес Exchange.";
    else {
        calendarError="Обновление…";
        nextRefresh=now()+300;
        requestCalendar();
    }
    Q_EMIT peopleChanged();
}

void Client::meetingDetails(QString id)
{
    requestedMeeting.clear();
    invitation.clear();
    if (mode=="online" && !id.isEmpty()) {
        for (const auto &row:meetings) {
            if (row.toMap()["id"]!=id) continue;
            requestedMeeting=id;
            if (offlineDemo) {
                invitation={{"required",QStringList{"Ирина Белова"}},{"description",id=="0"?"Обсудим задачи команды.":""}};
            } else if (!ews.isEmpty()) {
                invitation["loading"]=true;
                requestCalendar(id);
            } else invitation["error"]="Календарь недоступен";
            break;
        }
    }
    Q_EMIT peopleChanged();
}

void Client::requestCalendar(QString id)
{
#ifdef SFB_QT_MAC
    if (!id.isEmpty()) { apple_details(id.toUtf8()); return; }
    apple_calendar(ews.toUtf8(),(loginName.isEmpty()?profile:loginName).toUtf8(),credential);
#elif defined(Q_OS_WIN)
    if (id.isEmpty()) ++calendarGeneration;
    const auto generation = calendarGeneration;
    auto watcher = new QFutureWatcher<Exchange::Reply>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, id] {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (generation != calendarGeneration || mode != "online") return;
        if (!id.isEmpty()) {
            if (id != requestedMeeting) return;
            invitation = result.error.isEmpty() ? Calendar::parseDetails(result.body)
                                                : QVariantMap{{"error", result.error}};
        } else {
            calendarError = result.error;
            if (calendarError.isEmpty()) {
                auto rows = Calendar::parse(result.body, calendarError);
                if (calendarError.isEmpty()) {
                    setMeetings(std::move(rows));
                    updated = QTime::currentTime().toString("HH:mm");
                }
            }
            if (!requestedMeeting.isEmpty()) meetingDetails(requestedMeeting);
        }
        Q_EMIT peopleChanged();
    });
    const auto body = id.isEmpty() ? Calendar::request(QDate::currentDate()) : Calendar::detailsRequest(id);
    watcher->setFuture(QtConcurrent::run(Exchange::post, QUrl(ews),
                         loginName.isEmpty() ? profile : loginName.trimmed(), credential, body));
#else
    if (id.isEmpty() || !exchange) {
        delete exchange;
        exchange=new QNetworkAccessManager(this);
    }
    const QUrl endpoint(ews);
    QNetworkRequest req(endpoint);
    req.setTransferTimeout(30000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader,"text/xml; charset=utf-8");
    if (id.isEmpty()) connect(exchange,&QNetworkAccessManager::authenticationRequired,exchange,
        [this,endpoint](QNetworkReply *reply,QAuthenticator *auth){
            if (reply->url()!=endpoint || reply->property("offered").toBool()) return;
            reply->setProperty("offered",true);
            auth->setUser(loginName.isEmpty()?profile:loginName);
            auth->setPassword(QString::fromUtf8(credential));
        });
    auto reply=exchange->post(req,id.isEmpty()?Calendar::request(QDate::currentDate()):Calendar::detailsRequest(id));
    connect(reply,&QNetworkReply::readyRead,reply,[reply]{
        if (reply->bytesAvailable()>8*1024*1024) reply->abort();
    });
    connect(reply,&QNetworkReply::finished,exchange,[this,reply,id]{
        reply->deleteLater();
        if (!id.isEmpty()) {
            if (id!=requestedMeeting) return;
            if (reply->error()!=QNetworkReply::NoError)
                invitation={{"error","Exchange · "+reply->errorString()}};
            else invitation=Calendar::parseDetails(reply->readAll());
            Q_EMIT peopleChanged();
            return;
        }
        if (reply->error()!=QNetworkReply::NoError || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)!=200)
            calendarError="Exchange · "+reply->errorString();
        else {
            auto rows=Calendar::parse(reply->readAll(),calendarError);
            if (calendarError.isEmpty()) { setMeetings(std::move(rows)); updated=QTime::currentTime().toString("HH:mm"); }
        }
        if (!requestedMeeting.isEmpty()) meetingDetails(requestedMeeting);
        Q_EMIT peopleChanged();
    });
#endif
}

void Client::activateNotification(QString target)
{
    if (mode!="online") return;
    if (target.startsWith("meeting:")) {
        Q_EMIT openMeeting(target.mid(8));
    } else if (peers.contains(target)) {
        select(target);
        Q_EMIT showChat();
    }
    Q_EMIT raiseWindow();
}

void Client::checkReminders(qint64 timestamp)
{
    for (const auto &v:meetings) {
        const auto m=v.toMap();
        const auto start=m.value("start").toLongLong();
        const auto id=m.value("id").toString();
        const auto key=id+"|"+QString::number(start);
        if (start<=timestamp || start>timestamp+300 || m.value("cancelled").toBool() || reminded.contains(key)) continue;
        reminded.insert(key);
        const auto time=QDateTime::fromSecsSinceEpoch(start).toString("HH:mm");
        Q_EMIT notification("Встреча в "+time,m.value("title").toString(),"meeting:"+id);
    }
}

void Client::tick()
{
    if (mode!="online") return;
    if (now()>=idleCheck) { idleCheck=now()+20; checkIdle(); }
    if (nextRefresh && now()>=nextRefresh) refreshCalendar();
    checkReminders(now());
#ifdef SFB_QT_MAC
    auto raw=apple_events();
    if (!raw) return;
    auto list=QJsonDocument::fromJson(raw).toVariant().toList();
    free(raw);
    for (auto v:list) {
        auto m=v.toMap();
        if (m.contains("open")) activateNotification(m["open"].toString());
        if (m.contains("mic")) {
            auto t=m["mic"].toString();
            mediaAction(t.section('|',0,0),t.section('|',1));
        }
        if (m.contains("details")) {
            if (m["details"]==requestedMeeting) {
                invitation=m;
                invitation["description"]=QTextDocumentFragment::fromHtml(m["html"].toString()).toPlainText().trimmed();
            }
            continue;
        }
        if (m.contains("meetings")) { setMeetings(m["meetings"].toList()); updated=QTime::currentTime().toString("HH:mm"); calendarError.clear(); }
        if (m.contains("calendarError")) calendarError=m["calendarError"].toString();
        if ((m.contains("meetings") || m.contains("calendarError")) && !requestedMeeting.isEmpty())
            meetingDetails(requestedMeeting);
        if (m.contains("displays")) {
            screens=m["displays"].toList();
            screensError=m.value("displaysError").toString();
            screensState="ready";
        }
        if (m.contains("error")) warn(m["error"].toString());
    }
    Q_EMIT peopleChanged();
#endif
}

void Client::meeting(QString link,bool audio)
{
    link=link.trimmed();
    if (!link.startsWith("https://",Qt::CaseInsensitive) && !link.startsWith("conf:",Qt::CaseInsensitive)) {
        warn("Укажите ссылку HTTPS или conf."); return;
    }
    if (offlineDemo) { group("new","anna@example.org",{}); return; }
    media(audio?"joinAudio":"join",link);
}

Client::CallTone Client::callTone() const
{
    if (mode!="online" || offlineDemo) return CallTone::Silent;
    bool outgoing=false;
    for (const auto &call:calls) {
        if (call.value("screen").toBool() || call.value("ending").toBool()) continue;
        const int state=call.value("state").toInt();
        if (state==SFB_CALL_INCOMING) return CallTone::Incoming;
        outgoing|=state==SFB_CALL_OUTGOING;
    }
    return outgoing?CallTone::Ringback:CallTone::Silent;
}

void Client::media(QString action,QString key)
{
    if (mode!="online" || key.isEmpty()) return;
    if (offlineDemo) {
        if (action=="share") {
            calls["demo-share"]={{"key","demo-share"},{"uri",key},{"state",4},{"screen",true},{"started",now()}};
        } else if (action=="hangup" && key=="demo-share") {
            calls.remove(key);
        } else if (action=="hangup") {
            if (calls.contains("demo")) {
                recentCalls.prepend(QVariantMap{{"uri",calls["demo"]["uri"]},{"start",now()},{"kind","Исходящий"}});
                calls.clear();
            }
        }
        else if (action=="mute") calls["demo"]["muted"]=!calls["demo"]["muted"].toBool();
        else if (action=="camera") calls["demo"]["camera"]=!calls["demo"]["camera"].toBool();
        else calls["demo"]={{"key","demo"},{"uri",key},{"state",4},{"screen",action=="share"},{"camera",action=="video"}};
        Q_EMIT peopleChanged();
        return;
    }
#ifdef SFB_QT_MAC
    if (action=="acceptVideo" || action=="audio" || action=="video" || action=="joinAudio" || action=="conference" ||
        (action=="accept" && !calls.value(key).value("screen").toBool())) {
        apple_mic((action+"|"+key).toUtf8()); return;
    }
#endif
    mediaAction(action,key);
}

void Client::listScreens()
{
    screensError.clear();
    if (offlineDemo) {
        // Two pretend displays, so the picker can be tried and tested without a server.
        screens.clear();
        const QList<QStringList> demo={{"1","Встроенный дисплей","1512","982","#2f6fd6"},{"2","DELL U2723QE","2560","1440","#2e9d4f"}};
        for (const auto &d:demo) {
            QImage picture(240,240*d[3].toInt()/d[2].toInt(),QImage::Format_RGB32);
            picture.fill(QColor(d[4]));
            QByteArray jpeg;
            QBuffer buffer(&jpeg);
            buffer.open(QIODevice::WriteOnly);
            picture.save(&buffer,"JPEG",80);
            screens.append(QVariantMap{{"id",d[0].toInt()},{"name",d[1]},{"width",d[2].toInt()},{"height",d[3].toInt()},
                {"main",d[0]=="1"},{"thumb","data:image/jpeg;base64,"+QString::fromLatin1(jpeg.toBase64())}});
        }
        screensState="ready";
    } else {
#ifdef SFB_QT_MAC
        screensState="loading";
        apple_displays();
#else
        // The system asks which screen to show (portal on Wayland) or the main one is shown.
        screens.clear();
        screensState="unsupported";
#endif
    }
    Q_EMIT peopleChanged();
}

void Client::shareScreen(QString key,qint64 display)
{
#ifdef SFB_QT_MAC
    if (!offlineDemo) apple_share_display(quint32(qMax<qint64>(0,display)));
#endif
    media("share",key);
    if (offlineDemo && calls.contains("demo-share")) {
        calls["demo-share"]["display"]=display;
        Q_EMIT peopleChanged();
    }
}

void Client::video(void *call,int action)
{
#ifdef SFB_QT_MAC
    apple_video(call,action);
#elif defined(SFB_QT_MEDIA)
    if (!gst_video_control(call,action)) {
        warn("Ошибка GStreamer. Проверьте устройства, кодеки и разрешения.");
        if (action==3) sfb_call_hangup(client,call);
    }
#endif
}

void Client::mediaAction(QString action,QString key)
{
    if (!client || mode!="online") return;
    if (action=="join") { sfb_conf_join(client,key.toUtf8(),false); return; }
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    auto uri=("sip:"+key).toUtf8();
    if (action=="joinAudio") sfb_conf_join(client,key.toUtf8(),true);
    else if (action=="conference") {
        if (auto chat=peers.value(key).chat) sfb_conf_audio(client,chat);
    } else if (action=="share") sfb_share_start(client,uri);
    else if (action=="audio" && !peers.value(key).multi) {
        // Every call gets a new conversation with the person, never an old one.
        cameras.remove(key);
        callChats.append({key,now()});
        sfb_call_in_new_chat(client,uri);
    } else if (action=="audio" || action=="video") {
        cameras.remove(key);
        if (action=="video") cameras.insert(key);
        sfb_call_start(client,uri,action=="video");
    } else if (calls.contains(key)) {
        auto ptr=reinterpret_cast<void*>(key.toULongLong(nullptr,16));
        auto &c=calls[key];
        if (action=="accept" || action=="acceptVideo") {
            c["camera"]=action=="acceptVideo";
            sfb_call_accept(client,ptr);
            if (action=="acceptVideo" && !c["video"].toBool()) sfb_call_add_video(client,ptr);
        }
        if (action=="hangup") {
            c["ending"]=true;
            sfb_call_hangup(client,ptr);
        }
        if (action=="mute") { c["muted"]=!c["muted"].toBool(); sfb_call_mute(client,ptr,c["muted"].toBool()); }
        if (action=="camera") {
            c["camera"]=!c["camera"].toBool();
            if (c["camera"].toBool() && !c["video"].toBool()) sfb_call_add_video(client,ptr);
            else video(ptr,c["camera"].toBool()?2:4);
        }
        if (action=="view") video(ptr,1);
        Q_EMIT peopleChanged();
    }
#else
    warn("Медиа недоступны в этой сборке.");
#endif
}

void Client::handleMedia(const sfb_event &e)
{
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    auto key=QString::number(quintptr(e.ptr),16);
    auto id=QString::fromUtf8(e.a).toLower();
    if (id.startsWith("sip:")) id.remove(0,4);
    if (e.kind==SFB_EV_FT) {
        if (e.n1==SFB_FT_GONE) { retireTransfer(transfers,key,"Соединение прервано"); return; }
        if (e.n1!=SFB_FT_OFFER && e.n1!=SFB_FT_SENDING && !transfers.contains(key)) return;
        auto &f=transfers[key];
        if (e.n1==SFB_FT_OFFER || e.n1==SFB_FT_SENDING) {
            f={{"key",key},{"serial",++transferSerial},{"live",true},{"done",qint64(0)},
               {"path",QString::fromUtf8(e.c)}};
        }
        f["state"]=int(e.n1);
        if (e.n1<=2) {
            f["incoming"]=e.n1==1; f["uri"]=id; f["name"]=QString::fromUtf8(e.b); f["size"]=qint64(e.n2);
            if (e.n1==1) {
                if (FilePolicy::acceptsAutomatically(!peers.value(id).groups.isEmpty(),e.n2)) {
                    auto name=QFileInfo(f["name"].toString()).fileName().left(120);
                    name.replace(QRegularExpression(R"rx([^- ._()а-яА-ЯёЁa-zA-Z0-9])rx"),"_");
                    auto dir=QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
                    if (!dir.isEmpty() && QDir(dir).mkpath("BizLink")) {
                        auto dest=dir+"/BizLink/"+QUuid::createUuid().toString(QUuid::Id128).left(12)+"-"+name;
                        sfb_ft_accept(client,e.ptr,dest.toUtf8());
                        f["state"]=SFB_FT_PROGRESS;
                    }
                }
                if (f["state"].toInt()==SFB_FT_OFFER)
                    Q_EMIT notification("Входящий файл",id+" · "+f["name"].toString(),id);
            }
        } else if (e.n1==SFB_FT_PROGRESS) {
            f["done"]=qint64(e.n2);
            if (e.c && *e.c) f["path"]=QString::fromUtf8(e.c);
        } else if (e.n1==SFB_FT_DONE) {
            if (e.c && *e.c) f["path"]=QString::fromUtf8(e.c);
            f["done"]=f["size"];
            attachment(f["uri"].toString(),f["incoming"].toBool(),f["name"].toString(),
                       f["path"].toString(),f["size"].toLongLong());
            // The finished row leaves by itself; the file stays as a bubble in the chat.
            const auto serial=f["serial"].toLongLong();
            QTimer::singleShot(10000,this,[this,serial]{
                for (auto it=transfers.begin();it!=transfers.end();++it)
                    if (it->value("serial").toLongLong()==serial && it->value("state").toInt()==SFB_FT_DONE) {
                        transfers.erase(it);
                        Q_EMIT peopleChanged();
                        return;
                    }
            });
        } else if (e.n1==SFB_FT_FAILED || e.n1==SFB_FT_CANCELLED) {
            f["error"]=QString::fromUtf8(e.d);
            if (e.n1==SFB_FT_FAILED && f["uri"].toString()!=active) warn(f["name"].toString()+": "+QString::fromUtf8(e.d));
        }
        return;
    }
    if (e.kind==SFB_EV_CALL_VIDEO) {
        if (!calls.contains(key)) return;
        auto &c=calls[key];
        c["video"]=bool(e.n1);
        if (c["screen"].toBool()) return;
        video(e.ptr,!e.n1?0:c["camera"].toBool()?2:1);
        return;
    }
    auto &c=calls[key];
    if (c.isEmpty()) {
        c={{"key",key},{"uri",id},{"screen",e.n2==1},{"start",now()},{"incoming",e.n1==1},
           {"kind",e.n1==1?"Пропущенный":"Исходящий"},{"camera",e.n1==2 && !e.n2 && cameras.remove(id)}};
        // A call we made in its own new conversation: its notices and chat live there.
        const auto room=e.n1==2 && !e.n2 ? callRoomFor(id) : QString();
        if (!room.isEmpty()) {
            c["chat"]=room;
            c["person"]=callRooms.key(room);
        }
        const auto thread=room.isEmpty()?id:room;
        const bool conferenceAudio=id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive);
        // The audio of a conversation being made for a call: it opens the conversation itself.
        const bool awaited=conferenceAudio && e.n1==2 && room.isEmpty() && !callChats.isEmpty();
        if (awaited) c["awaitingRoom"]=true;
        if (!e.n2 && !id.isEmpty() && (e.n1==1 || e.n1==2) && !awaited) {
            // the conversation's audio may still be refused: say so only for a direct call
            if (room.isEmpty() || !conferenceAudio)
                append(thread,e.n1==1?"Входящий звонок":"Исходящий звонок",false,{},"notice");
            // the call gets its own window; the main window opens the chat with the same person
            select(thread);
            Q_EMIT showChat();
        }
        if (e.n1==1) Q_EMIT notification(e.n2?"Демонстрация экрана":"Входящий звонок",id,id);
    }
    c["state"]=int(e.n1);
    if (e.n1==4) {
        if (!c.contains("started")) c["started"]=now();
        if (c["incoming"].toBool()) c["kind"]="Входящий";
        if (c["screen"].toBool()) video(e.ptr,c["incoming"].toBool()?1:3);
        if (c["camera"].toBool()) video(e.ptr,2);
    }
    if (e.n1==6) warn(QString::fromUtf8(e.b));
    if (e.n1==5) {
        video(e.ptr,0);
        const auto room=c.value("chat").toString();
        const bool conferenceAudio=c["uri"].toString().contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive);
        if ((!room.isEmpty() || c.value("awaitingRoom").toBool()) && conferenceAudio && !c.value("started").toLongLong()) {
            // Refused conversation audio: the person is being called directly instead.
            calls.remove(key);
            Q_EMIT peopleChanged();
            return;
        }
        if (!room.isEmpty()) callRooms.remove(c.value("person").toString());
        if (!c["screen"].toBool()) {
            const auto started=c.value("started").toLongLong();
            const auto ended=now();
            QString note=c["incoming"].toBool()?"Пропущенный звонок":"Звонок не состоялся";
            if (started>0) {
                note="Звонок завершён";
                if (ended>=started)
                    note=finishedCallNotice(ended-started);
            }
            const auto thread=room.isEmpty()?c["uri"].toString():room;
            if (!thread.isEmpty()) append(thread,note,false,{},"notice");
            const auto person=c.value("person",c["uri"]);
            recentCalls.prepend(QVariantMap{{"uri",person},{"start",c["start"]},{"kind",c["kind"]}});
            if (recentCalls.size()>500) recentCalls.removeLast();
            saveSoon();
        }
        calls.remove(key);
    }
#endif
}

void Client::file(QString action,QString key,QUrl path)
{
    if (action=="dismiss") {
        const auto state=transfers.value(key).value("state").toInt();
        if (state>=SFB_FT_DONE) { transfers.remove(key); Q_EMIT peopleChanged(); }
        return;
    }
    if (mode!="online" || key.isEmpty()) return;
    if (offlineDemo) { warn("Деморежим · файлы не отправляются."); return; }
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    auto generation=epoch.load();
    if (action=="send") {
        const auto name=path.isEmpty()?QFileDialog::getOpenFileName(nullptr,"Отправить файл"):path.toLocalFile();
        if (QFileInfo(name).isFile() && generation==epoch.load() && mode=="online" && client)
            sfb_ft_send(client,("sip:"+key).toUtf8(),name.toUtf8());
    } else if (transfers.value(key).value("live").toBool()) {
        auto ptr=reinterpret_cast<void*>(key.toULongLong(nullptr,16));
        if (action=="accept") {
            auto name=QFileInfo(transfers.value(key)["name"].toString()).fileName();
            auto dest=QFileDialog::getSaveFileName(nullptr,"Сохранить файл",QDir::home().filePath(name));
            if (QFileInfo::exists(dest)) { warn("Файл уже существует. Выберите другое имя."); return; }
            if (!dest.isEmpty() && generation==epoch.load() && transfers.contains(key)) sfb_ft_accept(client,ptr,dest.toUtf8());
        } else if (action=="decline") sfb_ft_decline(client,ptr);
        else sfb_ft_cancel(client,ptr);
    }
#endif
}

void Client::attachment(QString id, bool incoming, QString name, QString path, qint64 size)
{
    QVariantMap fields{{"fileName",name},{"file",path},
        {"size",QLocale().formattedDataSize(size,0,QLocale::DataSizeTraditionalFormat)}};
    if (!path.isEmpty()) {
        QImageReader reader(path);
        reader.setDecideFormatFromContent(true);
        static const QList<QByteArray> formats{"jpeg","png","gif","webp","bmp","heif","avif","tiff"};
        if (formats.contains(reader.format())) fields["image"]=QUrl::fromLocalFile(path).toString();
    }
    append(id,(incoming?"Файл получен · ":"Файл отправлен · ")+name,!incoming,{},{},fields);
    if (incoming && !offlineDemo) {
        const auto sender=peers.value(id).name;
        Q_EMIT notification(sender.isEmpty()?id:sender,"Файл получен · "+name,id);
    }
}

void Client::openFile(QString path)
{
    const QFileInfo file(path);
    if (!file.isFile()) { warn("Файл не найден."); return; }
    // Never launch programs, scripts or shortcuts from an incoming transfer.
    static const QStringList documents={"pdf","txt","csv","doc","docx","xls","xlsx","ppt","pptx",
        "odt","ods","odp","rtf","png","jpg","jpeg","bmp","gif","webp","tif","tiff","heic","avif",
        "mp3","mp4","wav","mov","m4a","mkv","ogg","flac","avi"};
    if (file.isSymLink() || !documents.contains(file.suffix().toLower())) {
        reveal(path);
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file.absoluteFilePath())))
        warn("Не удалось открыть файл.");
}

void Client::reveal(QString path)
{
    const QFileInfo file(path);
    if (!file.isFile()) { warn("Файл не найден."); return; }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath())))
        warn("Не удалось открыть папку.");
}

bool Client::pasteImage(QString recipient)
{
    auto clipboard=QApplication::clipboard();
    const auto *mime=clipboard->mimeData();
    if (!mime || !mime->hasImage() || mime->hasUrls()) return false;
    const auto image=clipboard->image();
    if (image.isNull()) return false;
    if (recipient.isEmpty()) recipient=active;
    if (mode!="online" || recipient.isEmpty() || peers.value(recipient).multi) return false;
    if (!peers.contains(recipient)) return true;
    if (offlineDemo) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer,"PNG");
        append(recipient,"Файл отправлен · Снимок.png",true,{},"ok",
               {{"image","data:image/png;base64,"+QString::fromLatin1(png.toBase64())},
                {"fileName","Снимок.png"},{"size",QLocale().formattedDataSize(png.size())}});
        return true;
    }
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    const auto dir=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/Sent";
    QTemporaryFile png(dir+"/BizLink-XXXXXX.png");
    if (!QDir().mkpath(dir) || !png.open() || !image.save(&png,"PNG") || !png.flush()) {
        warn("Не удалось сохранить изображение из буфера обмена.");
        return true;
    }
    png.close();
    png.setAutoRemove(false);
    sfb_ft_send(client,("sip:"+recipient).toUtf8(),png.fileName().toUtf8());
#endif
    return true;
}
