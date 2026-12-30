// GPLv2+
#include "Client.h"
#include <QCryptographicHash>
#include <QSettings>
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
#include <algorithm>
#include <cstring>
#include <utility>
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

// Messages of the core (C) and of the native (Swift) side come in English:
// shown in the interface language. Line by line, and each part of "a · b".
QString Client::nativeText(const QString &text)
{
    static const char *const known[]={
        // Swift
        QT_TR_NOOP("No access to the camera"),
        QT_TR_NOOP("No screen to share"),
        QT_TR_NOOP("No access to the microphone"),
        QT_TR_NOOP("Windows does not let BizLink use the microphone"),
        QT_TR_NOOP("The other person does not hear you. Allow desktop apps to use the microphone, then call again."),
        QT_TR_NOOP("The other person does not hear you. Check the microphone in the system sound and privacy settings."),
        QT_TR_NOOP("No access to screen recording. Allow BizLink in System Settings → Privacy & Security → Screen & System Audio Recording."),
        QT_TR_NOOP("Allow notifications for BizLink in the macOS settings."),
        QT_TR_NOOP("Badges are off for BizLink: turn on \"Badge application icon\" in System Settings → Notifications → BizLink to see the unread count on the Dock icon."),
        QT_TR_NOOP("Exchange did not accept the login or password"),
        QT_TR_NOOP("Exchange did not accept the Kerberos sign-in"),
        QT_TR_NOOP("Could not read the Exchange answer"),
        QT_TR_NOOP("Exchange answered with error %1"),
        // network
        QT_TR_NOOP("The server certificate failed verification (%1). Install the organization's root certificate in Keychain and mark it as trusted."),
        QT_TR_NOOP("TLS error (%1)"),
        QT_TR_NOOP("The server was not found in DNS (%1)"),
        QT_TR_NOOP("The server refused the connection"),
        QT_TR_NOOP("The server does not answer"),
        QT_TR_NOOP("No network connection"),
        QT_TR_NOOP("Wrong login or password"),
        QT_TR_NOOP("No valid Kerberos ticket. Sign in to the domain or get a ticket with kinit."),
        QT_TR_NOOP("The server did not accept the Kerberos sign-in"),
        QT_TR_NOOP("The server did not accept the browser sign-in"),
        QT_TR_NOOP("The server does not offer sign-in through a browser"),
        QT_TR_NOOP("This build has no Kerberos support"),
        // files
        QT_TR_NOOP("Could not open the file"),
        QT_TR_NOOP("Could not write the file to disk"),
        QT_TR_NOOP("Could not read the file"),
        QT_TR_NOOP("The transfer channel is closed"),
        QT_TR_NOOP("No file is chosen to save to"),
        QT_TR_NOOP("The transfer was interrupted"),
        QT_TR_NOOP("The other person cancelled the transfer"),
        QT_TR_NOOP("The other person declined the file"),
        QT_TR_NOOP("The other person did not accept the file. Try sending it again"),
        QT_TR_NOOP("The time to accept the file has run out"),
        QT_TR_NOOP("The connection was lost"),
        QT_TR_NOOP("The offer was withdrawn"),
        QT_TR_NOOP("The file is unavailable"),
        QT_TR_NOOP("Could not start the file transfer"),
        QT_TR_NOOP("Could not create the file"),
        QT_TR_NOOP("Declined"),
        QT_TR_NOOP("Cancelled"),
        QT_TR_NOOP("The sender uses an old file transfer protocol that does not work through NAT. Ask them to send it again."),
        // calls and screen sharing
        QT_TR_NOOP("Screen sharing"),
        QT_TR_NOOP("%1 shares the screen with the old protocol (RDP), BizLink accepts only video screen sharing"),
        QT_TR_NOOP("Could not open the screen shared over RDP"),
        QT_TR_NOOP("Could not prepare the media streams"),
        QT_TR_NOOP("To let others control the screen, allow BizLink in System Settings → Privacy & Security → Accessibility. Then the person can ask again."),
        QT_TR_NOOP("Could not set up the media connection (ICE)"),
        QT_TR_NOOP("The other person does not accept video screen sharing (RDP only)"),
        QT_TR_NOOP("The other person shares the screen only over RDP"),
        QT_TR_NOOP("Video"),
        QT_TR_NOOP("Could not turn on video in the call"),
        QT_TR_NOOP("GStreamer: could not open the sound device"),
        QT_TR_NOOP("Meeting audio is unavailable"),
        QT_TR_NOOP("The recording could not be written to the disk"),
        QT_TR_NOOP("The server does not allow computer audio in meetings you organize: AllowIPAudio is off in your Conferencing Policy. Ask the Skype administrators to turn it on. You can join the meeting by phone."),
        QT_TR_NOOP("The server does not allow computer audio in this meeting: AllowIPAudio is off in its organizer's Conferencing Policy. You can join the meeting by phone."),
        QT_TR_NOOP("(error 3110)"),
        // messages
        QT_TR_NOOP("The message was not delivered: it contains a link or other content blocked by the administrator"),
        QT_TR_NOOP("The message for %1 was not delivered: the service is unavailable"),
        QT_TR_NOOP("The message for %1 was not delivered: the person asked not to be disturbed"),
        QT_TR_NOOP("The message for %1 was not delivered: their program does not support such messages"),
        QT_TR_NOOP("The message for %1 was not delivered: the person is offline"),
        QT_TR_NOOP("The message for %1 was not delivered: the server does not allow messages to this person"),
        QT_TR_NOOP("The message for %1 was not delivered: the server does not know this person"),
        QT_TR_NOOP("The message for %1 was not delivered: the server has no connection with the person's organization"),
        QT_TR_NOOP("No confirmation from the server. The message was not sent again."),
        // questions of the core
        QT_TR_NOOP("%1 wants to invite you to a conference call"),
        QT_TR_NOOP("%1 wants to start presenting"),
        QT_TR_NOOP("Sharing desktop with %1"),
        QT_TR_NOOP("Accept"),
        QT_TR_NOOP("Decline"),
        QT_TR_NOOP("Stop presenting"),
        // adding people to a call
        QT_TR_NOOP("Could not add a participant"),
        QT_TR_NOOP("The server did not create a conference for the call. The call continues."),
        QT_TR_NOOP("The server does not allow computer audio in conferences you organize. The call continues."),
        QT_TR_NOOP("Conference calls are not supported on this server."),
        QT_TR_NOOP("Invitation"),
        QT_TR_NOOP("%1 declined the invitation or is unavailable"),
        // privacy levels
        QT_TR_NOOP("Could not change the privacy level"),
        QT_TR_NOOP("The levels were changed on another device. Try again."),
        // failed calls and meetings
        QT_TR_NOOP("User unavailable"),
        QT_TR_NOOP("User %1 is not available"),
        QT_TR_NOOP("%1 does not want to be disturbed"),
        QT_TR_NOOP("Call rejected"),
        QT_TR_NOOP("User %1 rejected call"),
        QT_TR_NOOP("Call with %1 failed"),
        QT_TR_NOOP("Unable to establish a call"),
        QT_TR_NOOP("Encryption settings of peer are incompatible with ours."),
        QT_TR_NOOP("Unsupported media type"),
        QT_TR_NOOP("Error occurred"),
        QT_TR_NOOP("Couldn't create stream"),
        QT_TR_NOOP("Connection timed out"),
        QT_TR_NOOP("Request timed out"),
        QT_TR_NOOP("Call could not be answered"),
        QT_TR_NOOP("Error creating audio stream"),
        QT_TR_NOOP("Error creating video stream"),
        QT_TR_NOOP("Media error"),
        QT_TR_NOOP("Error while reading from stream"),
        QT_TR_NOOP("Invalid phone number"),
        QT_TR_NOOP("Audio Test Service is not available."),
        QT_TR_NOOP("Join conference call"),
        QT_TR_NOOP("Failed to create the conversation for the call."),
        QT_TR_NOOP("Failed to join the conference"),
        QT_TR_NOOP("Could not start the meeting"),
        QT_TR_NOOP("The meeting was not changed"),
        QT_TR_NOOP("You are not allowed to do this in the meeting."),
        QT_TR_NOOP("no reason given"),
        QT_TR_NOOP("Can't find a conference URI on this page:"),
        QT_TR_NOOP("\"%1\" is not a valid conference URI"),
        QT_TR_NOOP("Incomplete conference information provided"),
    };
    static const auto patterns=[]{
        QList<QPair<QRegularExpression,const char *>> list;
        for (const char *source:known) {
            auto pattern=QRegularExpression::escape(QString::fromUtf8(source));
            // The name stays within its part: "title · User %1 …" is two texts.
            pattern.replace(QStringLiteral("\\%1"),QStringLiteral("((?:(?! · ).)*)"));
            list.append({QRegularExpression("^"+pattern+"$"),source});
        }
        return list;
    }();
    const auto one=[](const QString &part)->QString {
        for (const auto &[pattern,source]:patterns)
            if (const auto match=pattern.match(part); match.hasMatch())
                return match.lastCapturedIndex()?tr(source).arg(match.captured(1)):tr(source);
        return {};
    };
    QStringList lines=text.split('\n');
    for (auto &line:lines) {
        if (const auto whole=one(line); !whole.isEmpty()) { line=whole; continue; }
        auto parts=line.split(QStringLiteral(" · "));
        for (auto &part:parts)
            if (const auto shown=one(part); !shown.isEmpty()) part=shown;
        line=parts.join(QStringLiteral(" · "));
    }
    return lines.join('\n');
}

void Client::demoExtras()
{
    updated=QTime::currentTime().toString("HH:mm");
    ownName=tr("Alexey Orlov");
    peers["anna@example.org"].fields={{"job_title",tr("Analyst")},{"note",tr("At work")},{"company",tr("Example")},{"department",tr("Analytics")},{"city",tr("Vladivostok")},{"country","RU"}};
    peers["oleg@example.org"].fields["on_mobile"]="1";
    const auto employee=[this](const QString &id,const QString &job,const QString &manager,const QStringList &reports={}) {
        auto &p=staff[id];
        p.email=id; p.job=job;
        if (!manager.isEmpty()) p.manager={{},manager};
        for (const auto &report:reports) p.reports.append({{},report});
    };
    employee("vera@example.org",tr("Director"),{},{"oleg@example.org"});
    employee("oleg@example.org",tr("Head of department"),"vera@example.org",
             {"anna@example.org","ira@example.org","lena@example.org","max@example.org"});
    for (const auto id:{"anna@example.org","ira@example.org","lena@example.org","max@example.org"})
        employee(id,tr("Analyst"),"oleg@example.org");
    peers["oleg@example.org"].lastActive=now()-7200;
    peers["anna@example.org"].groups.insert("Favorites");
    for (int i=0;i<2;++i) {
        auto t=QDate::currentDate().startOfDay().toSecsSinceEpoch()+(i?22*3600:0);
        meetings.append(QVariantMap{{"id",QString::number(i)},{"title",i?tr("Presentation review"):tr("Week planning")},
            {"organizer",tr("Anna Volkova")},{"start",t},{"end",t+(i?3600:86400)},{"allDay",!i},{"isMeeting",true},{"location",""},{"link",i?"":"https://meet.example.org/demo"}});
        QVariantMap call{{"uri",i?"ira@example.org":"anna@example.org"},{"start",now()-3600*(i+1)},{"kind",i?"missed":"outgoing"}};
        if (!i) call["duration"]=325;
        recentCalls.append(call);
    }
    recordLog(tr("Demo mode · no connection to the server"));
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

QString Client::meetingRoomFor(const QString &id) const
{
    const auto key=Calendar::conferenceKey(id);
    for (auto it=peers.cbegin();!key.isEmpty() && it!=peers.cend();++it)
        if (it->multi && it->meeting && it->chat && it->conferenceKey==key) return it.key();
    return {};
}

// The audio of a meeting starts before its chat opens and gets a thread of its own:
// the chat takes it over, one meeting is one row in the list.
void Client::meetingOpened(const QString &room)
{
    const auto key=peers.value(room).conferenceKey;
    if (key.isEmpty() || !peers.value(room).meeting) return;
    const auto same=[&key](const QString &uri) {
        return uri.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive) && Calendar::conferenceKey(uri)==key;
    };
    for (auto &call:calls)
        if (same(call.value("uri").toString()) && !call.contains("chat")) {
            call["chat"]=room;
            call["inMeeting"]=true;
        }
    for (const auto &uri:peers.keys()) {
        if (!same(uri)) continue;
        const auto thread=peers.take(uri);
        auto &p=peers[room];
        p.items=thread.items+p.items;
        p.order=qMax(p.order,thread.order);
        if (active==uri) { active=room; Q_EMIT selectedChanged(); Q_EMIT messagesChanged(); }
    }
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

// Somebody in the conference has a camera on: the server is asked for the picture, once a call.
void Client::watchCameras()
{
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    const auto wanted=[this](const QVariantMap &call) {
        if (call.value("state").toInt()!=SFB_CALL_ACTIVE || call.value("screen").toBool() || call.value("video").toBool()
            || call.value("camera").toBool() || call.value("ending").toBool() || call.value("videoAsked").toBool()
            || !call.value("uri").toString().contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive)) return false;
        const auto room=peers.constFind(call.value("chat").toString());
        if (room==peers.cend()) return false;
        for (auto it=room->attendees.cbegin();it!=room->attendees.cend();++it)
            if (it->camera && it.key()!=user) return true;
        return false;
    };
    for (const auto &key:calls.keys()) {
        if (!wanted(calls[key]) || calls[key].value("videoWaits").toBool()) continue;
        calls[key]["videoWaits"]=true;
        // The call has only just been connected, let it settle.
        QTimer::singleShot(1500,this,[this,key,wanted]{
            if (!calls.contains(key)) return;
            calls[key].remove("videoWaits");
            if (!client || !wanted(calls[key])) return;
            calls[key]["videoAsked"]=true;
            sfb_call_conference_video(client,reinterpret_cast<void*>(key.toULongLong(nullptr,16)),false);
        });
    }
#endif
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
        if (title.isEmpty()) {
            if (!meetings.isEmpty() && meetings.last().toMap().value("id")==meeting.value("id")) {
                auto shown=meeting;
                shown["title"]=tr("No subject");
                meetings.last()=shown;
            }
            continue;
        }
        for (auto field:{"conferenceLink","link"}) {
            const auto key=Calendar::conferenceKey(meeting.value(field).toString());
            if (key.isEmpty()) continue;
            const auto existing=titles.constFind(key);
            if (existing==titles.cend()) titles.insert(key,title);
            else if (*existing!=title) titles[key].clear();
        }
    }
    if (!replied.isEmpty()) {
        // After an answer the meeting may come back under another id: the open card goes on with it.
        const auto was=std::exchange(replied,{});
        QString next;
        for (const auto &entry:meetings) {
            const auto row=entry.toMap();
            if (row["id"]==was["id"]) { next.clear(); break; }
            if (row["start"]==was["start"] && row["title"]==was["title"]) next=row["id"].toString();
        }
        if (!next.isEmpty()) Q_EMIT meetingMoved(was["id"].toString(),next);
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
    overlays.clear();
    if (client) gst_session(nullptr);
#endif
    for (const auto &key:transfers.keys())
        if (transfers.value(key).value("live").toBool()) retireTransfer(transfers,key,tr("Disconnected from the server"));
    calls.clear(); requests.clear(); cameras.clear();
    delete exchange; exchange=nullptr;
    delete staffNet; staffNet=nullptr;
    exchangeAnswers.clear();
    availability.clear();
    reply.clear(); replied.clear();
    if (plan.value("state")=="busy") {
        const bool sent=planned.isEmpty();
        planFailed(tr("Disconnected from the server")+(sent ? "\n"+
            tr("Exchange did not confirm the meeting. Look in the calendar before trying again: the invitations may have been sent.") : QString()));
    }
    staff.clear(); staffPhotos.clear(); staffAsked.clear(); staffFailed.clear(); staffOf.clear();
    Q_EMIT organizationChanged();
    ++calendarGeneration;
    requestedMeeting.clear(); invitation.clear();
    askPictures({});
    ews.clear(); updated.clear(); periodic.stop(); nextRefresh=0;
}

void Client::refreshCalendar()
{
    if (!client || mode!="online") return;
    if (browser) calendarError=tr("With the sign-in through a browser Exchange is not available yet.");
    else if (ews.isEmpty()) calendarError=tr("The server did not give an Exchange address.");
    else {
        calendarError=tr("Updating…");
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
                invitation={{"required",QStringList{tr("Irina Belova")}},{"description",id=="0"?tr("Let's go over the team's tasks."):""}};
            } else if (!ews.isEmpty()) {
                invitation["loading"]=true;
                requestCalendar(id);
            } else invitation["error"]=tr("The calendar is unavailable");
            break;
        }
    }
    askPictures(offlineDemo || ews.isEmpty() ? QString() : requestedMeeting);
    Q_EMIT peopleChanged();
}

// The calendar is read again every five minutes: the pictures stay as long as the meeting is open.
void Client::askPictures(const QString &id)
{
    if (id==picturesOf) return;
    picturesOf=id;
    if (!pictures.isEmpty()) { pictures.clear(); Q_EMIT invitationPicturesChanged(); }
    if (id.isEmpty()) return;
    askExchange(Calendar::picturesRequest(id),[this,id](const QByteArray &body) {
        if (id!=picturesOf) return;
        if (body.isEmpty()) { picturesOf.clear(); return; }   // asked again with the next reading
        const auto ids=Calendar::parsePictures(body);
        if (ids.isEmpty()) return;
        askExchange(Calendar::attachmentsRequest(ids),[this,id](const QByteArray &answer) {
            if (id!=picturesOf) return;
            if (answer.isEmpty()) { picturesOf.clear(); return; }
            for (const auto &file:Calendar::parseAttachments(answer))
                if (const auto source=pictureSource(file); !source.isEmpty()) pictures.append(source);
            if (!pictures.isEmpty()) Q_EMIT invitationPicturesChanged();
        });
    });
}

QString Client::pictureSource(const QByteArray &file)
{
    QBuffer buffer;
    buffer.setData(file);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    // Whoever sends an invitation chooses the file: only plain pictures, of a sane size.
    static const QList<QByteArray> known{"jpeg","jpg","png","gif","bmp","webp"};
    const auto size=reader.size();
    if (!known.contains(reader.format()) || !size.isValid() || qint64(size.width())*size.height()>50000000) return {};
    if (size.width()>1440 || size.height()>4096) reader.setScaledSize(size.scaled(1440,4096,Qt::KeepAspectRatio));
    const auto image=reader.read();
    if (image.isNull()) return {};
    const bool clear=image.hasAlphaChannel();
    QByteArray data;
    QBuffer out(&data);
    out.open(QIODevice::WriteOnly);
    if (!image.save(&out,clear?"PNG":"JPEG",clear?-1:90)) return {};
    return QString("data:image/%1;base64,").arg(clear?"png":"jpeg")+QString::fromLatin1(data.toBase64());
}

void Client::requestCalendar(QString id)
{
#ifdef SFB_QT_MAC
    if (!id.isEmpty()) { apple_details(id.toUtf8()); return; }
    // without a password: the Kerberos ticket of the system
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
    const QUrl endpoint(ews);
    if (id.isEmpty() || !exchange) {
        delete exchange;
        exchange=exchangeManager(endpoint);
    }
    auto reply=postExchange(exchange,endpoint,id.isEmpty()?Calendar::request(QDate::currentDate()):Calendar::detailsRequest(id));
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

#if !defined(SFB_QT_MAC) && !defined(Q_OS_WIN)
QNetworkAccessManager *Client::exchangeManager(const QUrl &endpoint)
{
    auto net=new QNetworkAccessManager(this);
    if (!kerberos) connect(net,&QNetworkAccessManager::authenticationRequired,net,
        [this,endpoint](QNetworkReply *reply,QAuthenticator *auth){
            if (reply->url()!=endpoint || reply->property("offered").toBool()) return;
            reply->setProperty("offered",true);
            auth->setUser(loginName.isEmpty()?profile:loginName);
            auth->setPassword(QString::fromUtf8(credential));
        });
    return net;
}

QNetworkReply *Client::postExchange(QNetworkAccessManager *net,const QUrl &endpoint,const QByteArray &body)
{
    QNetworkRequest req(endpoint);
    req.setTransferTimeout(30000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader,"text/xml; charset=utf-8");
    if (kerberos) {
        if (char *header=sfb_kerberos_http_header(endpoint.host().toUtf8())) {
            req.setRawHeader("Authorization",header);
            free(header);
        }
    }
    auto reply=net->post(req,body);
    connect(reply,&QNetworkReply::readyRead,reply,[reply]{
        if (reply->bytesAvailable()>8*1024*1024) reply->abort();
    });
    return reply;
}
#endif

void Client::askExchange(const QByteArray &body,ExchangeAnswer done)
{
    const int serial=++exchangeSerial;
    exchangeAnswers[serial]=std::move(done);
#ifdef SFB_QT_MAC
    apple_ews(serial,body);   // the answer comes in tick()
#elif defined(Q_OS_WIN)
    auto watcher=new QFutureWatcher<Exchange::Reply>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,serial]{
        const auto result=watcher->result();
        watcher->deleteLater();
        exchangeAnswered(serial,result.body,result.error);
    });
    watcher->setFuture(QtConcurrent::run(Exchange::post,QUrl(ews),
                         loginName.isEmpty()?profile:loginName.trimmed(),credential,body));
#else
    const QUrl endpoint(ews);
    if (!staffNet) staffNet=exchangeManager(endpoint);
    auto reply=postExchange(staffNet,endpoint,body);
    connect(reply,&QNetworkReply::finished,staffNet,[this,reply,serial]{
        reply->deleteLater();
        const auto body=reply->readAll();
        QString problem;
        if (reply->error()!=QNetworkReply::NoError) {
            problem=Calendar::fault(body);
            problem="Exchange · "+(problem.isEmpty()?reply->errorString():problem);
        }
        exchangeAnswered(serial,body,problem);
    });
#endif
}

void Client::exchangeAnswered(int serial,const QByteArray &body,const QString &problem)
{
    const auto answer=exchangeAnswers.take(serial);
    if (!answer) return;
    exchangeProblem=problem;
    answer(problem.isEmpty()?body:QByteArray());
    exchangeProblem.clear();
}

// First the conference, then the calendar: an invitation without a link would be of no use, while a conference
// that nobody was invited to just expires.
void Client::planMeeting(QVariantMap meeting)
{
    if (mode!="online" || plan.value("state")=="busy") return;
    const auto start=meeting.value("start").toLongLong(),end=meeting.value("end").toLongLong();
    const auto title=meeting.value("title").toString().trimmed();
    if (title.isEmpty() || end<=start || end<=now()) return;
    QStringList people;
    for (const auto &id:meeting.value("people").toStringList())
        if (const auto address=staffKey(id); !people.contains(address,Qt::CaseInsensitive)) people.append(address);
    meeting["people"]=people;
    if (offlineDemo) {
        const bool skype=meeting.value("skype").toBool();
        const auto link=skype?QStringLiteral("https://meet.example.org/demo/PLANNED"):QString();
        auto place=meeting.value("location").toString().trimmed();
        meetings.append(QVariantMap{{"id","planned"+QString::number(++planSerial)},{"title",title},{"organizer",ownName},
            {"start",start},{"end",end},{"allDay",false},{"recurring",!meeting.value("repeat").toString().isEmpty()},{"isMeeting",!people.isEmpty()},{"location",place.isEmpty() && skype?tr("Skype meeting"):place},{"link",link}});
        if (const auto minutes=meeting.value("reminder",15).toInt(); minutes>=0) {
            auto row=meetings.last().toMap();
            row["reminder"]=minutes;
            meetings.last()=row;
        }
        std::sort(meetings.begin(),meetings.end(),[](const QVariant &a,const QVariant &b){
            return a.toMap()["start"].toLongLong()<b.toMap()["start"].toLongLong();
        });
        plan={{"state","done"},{"link",link}};
        Q_EMIT peopleChanged();
        return;
    }
    if (ews.isEmpty()) { planFailed(browser?tr("With the sign-in through a browser Exchange is not available yet."):tr("The server did not give an Exchange address.")); return; }
    plan={{"state","busy"}};
    if (!meeting.value("skype").toBool()) {
        sendPlan(meeting);
        Q_EMIT peopleChanged();
        return;
    }
    planned=meeting;
    const auto token=++planSerial;
    // The link works for two weeks more, for those who come back to the notes or move the meeting.
    auto last=end;
    if (const auto until=QDate::fromString(meeting.value("until").toString(),Qt::ISODate); !meeting.value("repeat").toString().isEmpty() && until.isValid())
        last=qMax(last,until.endOfDay().toSecsSinceEpoch());
    sfb_conf_plan(client,title.toUtf8(),last+14*86400,token);
    QTimer::singleShot(45000,this,[this,token]{
        if (token==planSerial && !planned.isEmpty())
            planFailed(tr("Could not create the Skype meeting")+" · "+tr("The server does not answer"));
    });
    Q_EMIT peopleChanged();
}

void Client::forgetPlan()
{
    if (plan.isEmpty() || plan.value("state")=="busy") return;
    plan.clear();
    Q_EMIT peopleChanged();
}

void Client::checkPeople(QStringList people,double from,double to)
{
    const auto start=qint64(from);
    if (mode!="online") people.clear();
    if (people.isEmpty() || start!=availabilityFrom) {
        if (people.isEmpty() && availability.isEmpty()) return;
        availability.clear();
        availabilityFrom=start;
    }
    QStringList asked,addresses;
    for (const auto &id:people) {
        if (availability.contains(id)) continue;
        asked.append(id);
        addresses.append(staffKey(id));
        availability[id]=QVariantMap{{"state",ews.isEmpty()?"unknown":"checking"}};
        if (offlineDemo) availability[id]=QVariantMap{{"state","known"},{"slots",QVariantList{
            QVariantMap{{"start",start+13*3600},{"end",start+14*3600},{"kind","busy"}},
            QVariantMap{{"start",start+16*3600},{"end",start+17*3600},{"kind","tentative"}}}}};
    }
    if (!asked.isEmpty() && !offlineDemo && !ews.isEmpty())
        askExchange(Calendar::availabilityRequest(addresses,start,qint64(to)),[this,asked,start](const QByteArray &body) {
            if (start!=availabilityFrom) return;
            const auto rows=Calendar::parseAvailability(body,start);
            for (int i=0;i<asked.size();++i)
                if (availability.contains(asked[i]))
                    availability[asked[i]]=rows.size()==asked.size()?rows[i]:QVariant(QVariantMap{{"state","unknown"}});
            Q_EMIT peopleChanged();
        });
    Q_EMIT peopleChanged();
}

void Client::planFailed(const QString &reason)
{
    planned.clear();
    plan={{"state","failed"},{"error",reason}};
    Q_EMIT peopleChanged();
}

void Client::conferencePlanned(const QString &uri,const QString &link,const QString &reason)
{
    if (planned.isEmpty()) return;
    const auto web=link.trimmed();
    if (!reason.isEmpty() || uri.isEmpty()) {
        planFailed(tr("Could not create the Skype meeting")+" · "+nativeText(withNames(reason)));
        return;
    }
    if (!web.startsWith("https://",Qt::CaseInsensitive) || !QUrl(web).isValid()) {
        planFailed(tr("The server did not give a link to the meeting, so nobody was invited."));
        return;
    }
    auto meeting=std::exchange(planned,{});
    meeting["link"]=web;
    meeting["conference"]=uri;
    sendPlan(meeting);
}

// From here on Exchange has it: "planned" is empty while the plan is busy.
void Client::sendPlan(const QVariantMap &meeting)
{
    askExchange(Calendar::createRequest(meeting),[this,web=meeting.value("link").toString()](const QByteArray &body) {
        QString error;
        if (Calendar::created(body,error)) {
            plan={{"state","done"},{"link",web}};
        } else {
            // Exchange may have done it all the same: a second try could invite everybody twice.
            if (error.isEmpty()) error=(exchangeProblem.isEmpty()?QString():exchangeProblem+"\n")
                +tr("Exchange did not confirm the meeting. Look in the calendar before trying again: the invitations may have been sent.");
            plan={{"state","failed"},{"error",error}};
        }
        refreshCalendar();
        Q_EMIT peopleChanged();
    });
}

void Client::answerMeeting(QString id,QString answer,QString text)
{
    if (mode!="online" || reply.value("state")=="busy" || !QStringList{"accept","tentative","decline"}.contains(answer)) return;
    if (std::none_of(meetings.cbegin(),meetings.cend(),[&](const QVariant &m){ return m.toMap()["id"]==id; })) return;
    const auto fail=[this,id](const QString &reason) {
        reply={{"id",id},{"state","failed"},{"error",reason}};
        Q_EMIT peopleChanged();
    };
    if (offlineDemo) { meetingAnswered(id,answer); return; }
    if (ews.isEmpty()) { fail(tr("The server did not give an Exchange address.")); return; }
    reply={{"id",id},{"state","busy"}};
    Q_EMIT peopleChanged();
    askExchange(Calendar::changeKeyRequest(id),[this,id,answer,text,fail](const QByteArray &body) {
        const auto key=Calendar::changeKey(body);
        if (key.isEmpty()) {   // nothing is sent yet
            QString error;
            Calendar::created(body,error);
            fail(tr("Could not send the answer")+(!error.isEmpty()?"\n"+error:exchangeProblem.isEmpty()?QString():"\n"+exchangeProblem));
            return;
        }
        askExchange(Calendar::answerRequest(id,key,answer,text),[this,id,answer,fail](const QByteArray &body) {
            QString error;
            if (Calendar::created(body,error)) meetingAnswered(id,answer);
            else fail(!error.isEmpty()?tr("Could not send the answer")+"\n"+error:(exchangeProblem.isEmpty()?QString():exchangeProblem+"\n")
                +tr("Exchange did not confirm the answer. The organizer may have got it: look in the calendar before trying again."));
            refreshCalendar();
        });
    });
}

void Client::meetingAnswered(const QString &id,const QString &answer)
{
    reply.clear();
    for (auto &entry:meetings) {
        auto row=entry.toMap();
        if (row["id"]!=id) continue;
        row["response"]=answer;
        entry=row;
        if (!offlineDemo) replied=row;
    }
    Q_EMIT peopleChanged();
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

// Once, at the time set for the meeting in Exchange; without a reminder there, not at all.
void Client::checkReminders(qint64 timestamp)
{
    for (const auto &v:meetings) {
        const auto m=v.toMap();
        if (!m.contains("reminder") || m.value("cancelled").toBool()) continue;
        const auto start=m.value("start").toLongLong();
        const auto due=start-m.value("reminder").toLongLong()*60;
        // Missed while BizLink was closed, it still comes before the start. One set for the start itself has five minutes.
        if (timestamp<due || timestamp>=qMax(start,due+300)) continue;
        const auto id=m.value("id").toString();
        const auto key=QString::fromLatin1(QCryptographicHash::hash((id+"|"+QString::number(start)+"|"+QString::number(due)).toUtf8(),
            QCryptographicHash::Sha1).toHex());
        if (reminded.contains(key)) continue;
        reminded.insert(key);
        if (!offlineDemo) {
            // Kept, so that a restart does not repeat it.
            QSettings prefs;
            auto kept=prefs.value("reminded").toMap();
            if (kept.contains(key)) continue;
            for (auto it=kept.begin();it!=kept.end();)
                if (it.value().toLongLong()+86400<timestamp) it=kept.erase(it); else ++it;
            kept.insert(key,start);
            prefs.setValue("reminded",kept);
        }
        const auto when=QDateTime::fromSecsSinceEpoch(start);
        const auto time=when.toString(when.date()==QDateTime::fromSecsSinceEpoch(timestamp).date()?"HH:mm":"dd.MM HH:mm");
        Q_EMIT notification(tr("Meeting at %1").arg(time),m.value("title").toString(),"meeting:"+id);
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
        if (m.contains("ews")) {
            exchangeAnswered(m["ews"].toInt(),m["body"].toString().toUtf8(),nativeText(m["error"].toString()));
            continue;
        }
        if (m.contains("details")) {
            if (m["details"]==requestedMeeting) {
                invitation=m;
                invitation["description"]=QTextDocumentFragment::fromHtml(m["html"].toString()).toPlainText()
                    .remove(QChar::ObjectReplacementCharacter).trimmed();   // it stands for a picture
            }
            continue;
        }
        if (m.contains("meetings")) { setMeetings(m["meetings"].toList()); updated=QTime::currentTime().toString("HH:mm"); calendarError.clear(); }
        if (m.contains("calendarError")) calendarError=nativeText(m["calendarError"].toString());
        if ((m.contains("meetings") || m.contains("calendarError")) && !requestedMeeting.isEmpty())
            meetingDetails(requestedMeeting);
        if (m.contains("displays")) {
            screens=m["displays"].toList();
            for (auto &row:screens) {
                auto screen=row.toMap();
                if (screen.value("name").toString().isEmpty()) screen["name"]=tr("Screen %1").arg(screen.value("number").toInt());
                row=screen;
            }
            screensError=nativeText(m.value("displaysError").toString());
            screensState="ready";
        }
        if (m.contains("error")) warn(nativeText(m["error"].toString()));
    }
    Q_EMIT peopleChanged();
#endif
}

bool Client::canJoin(const QString &link) const
{
    return mode=="online" && link.startsWith("https://",Qt::CaseInsensitive) && !Calendar::conferenceKey(link).isEmpty();
}

void Client::openLink(const QUrl &url)
{
    // Pages add "?required-media=audio" to the address, often as "%3F".
    const auto link=QUrl::fromPercentEncoding(url.toEncoded()).section('?',0,0).trimmed();
    Q_EMIT raiseWindow();
    if (!link.startsWith("conf:",Qt::CaseInsensitive) || Calendar::conferenceKey(link).isEmpty()) {
        warn(tr("This link does not lead to a Skype meeting."));
        return;
    }
    waitingLink=link;
    Q_EMIT linkOpened();
}

QString Client::takeLink()
{
    return mode=="online" ? std::exchange(waitingLink,QString()) : QString();
}

// A web link has only the name of the organizer, the address of a meeting has the domain too.
QString Client::joinedRoomFor(const QString &link) const
{
    const auto key=Calendar::conferenceKey(link);
    if (key.isEmpty() || key.contains('@')) return meetingRoomFor(link);
    for (auto it=peers.cbegin();it!=peers.cend();++it)
        if (it->multi && it->chat && it->conferenceKey.section('@',0,0)==key.section('/',0,0)
            && it->conferenceKey.section('/',1)==key.section('/',1)) return it.key();
    return {};
}

void Client::meeting(QString link,bool audio)
{
    link=link.trimmed();
    if (!link.startsWith("https://",Qt::CaseInsensitive) && !link.startsWith("conf:",Qt::CaseInsensitive)) {
        warn(tr("Enter an HTTPS or conf link.")); return;
    }
    if (offlineDemo) { group("new","anna@example.org",{}); return; }
    // Already there: a second join would make a second row of the same meeting.
    if (const auto room=joinedRoomFor(link); !room.isEmpty()) {
        select(room);
        Q_EMIT showChat();
        const bool heard=std::any_of(calls.cbegin(),calls.cend(),[&room](const QVariantMap &call) {
            return call.value("chat").toString()==room && !call.value("ending").toBool();
        });
        if (audio && !heard) media("conference",room);
        return;
    }
    media(audio?"joinAudio":"join",link);
}

void Client::startMeeting(bool audio)
{
    if (mode!="online") return;
    if (offlineDemo) {
        const auto key=QStringLiteral("chat:meeting");
        auto &room=peers[key];
        room.multi=true; room.meeting=true; room.name=tr("Meeting");
        room.members={user}; room.order=++sequence;
        room.attendees={{user,{ownName,audio}}}; room.presenters={user}; room.locked=false;
        select(key); Q_EMIT showChat();
        Q_EMIT peopleChanged();
        return;
    }
    media(audio?"meetAudio":"meet","new");
}

Client::CallTone Client::callTone() const
{
    if (mode!="online" || offlineDemo) return CallTone::Silent;
    bool outgoing=false;
    for (const auto &call:calls) {
        if (call.value("screen").toBool() || call.value("ending").toBool() || call.value("joining").toBool()) continue;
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
        if (action=="share" || action=="shareControl") {
            calls["demo-share"]={{"key","demo-share"},{"uri",key},{"state",4},{"screen",true},{"started",now()},{"rdp",action=="shareControl"}};
        } else if (action=="hangup" && key=="demo-share") {
            calls.remove(key);
        } else if (action=="hangup") {
            if (calls.contains("demo")) {
                recentCalls.prepend(QVariantMap{{"uri",calls["demo"]["uri"]},{"start",now()},{"kind","outgoing"}});
                calls.clear();
            }
        }
        else if (action=="mute") calls["demo"]["muted"]=!calls["demo"]["muted"].toBool();
        else if (action=="record") calls["demo"]["recording"]=!calls["demo"]["recording"].toBool();
        else if (action=="camera") calls["demo"]["camera"]=!calls["demo"]["camera"].toBool();
        else calls["demo"]={{"key","demo"},{"uri",key},{"state",4},{"screen",action=="share"},{"camera",action=="video"}};
        Q_EMIT peopleChanged();
        return;
    }
#ifdef SFB_QT_MAC
    if (action=="acceptVideo" || action=="audio" || action=="video" || action=="joinAudio" || action=="meetAudio" || action=="conference" ||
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
        const QList<QStringList> demo={{"1",tr("Built-in display"),"1512","982","#2f6fd6"},{"2","DELL U2723QE","2560","1440","#2e9d4f"}};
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

void Client::shareScreen(QString key,qint64 display,bool control)
{
#ifdef SFB_QT_MAC
    if (!offlineDemo) apple_share_display(quint32(qMax<qint64>(0,display)));
#endif
#if defined(SFB_QT_MEDIA)
    gst_offer_control(control);
#endif
    media(control?"shareControl":"share",key);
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
    if (!action) overlays.erase(QString::number(quintptr(call),16));
    if (!gst_video_control(call,action)) {
        warn(tr("GStreamer error. Check the devices, codecs and permissions."));
        if (action==3) sfb_call_hangup(client,call);
    }
#endif
}

#if defined(SFB_QT_MEDIA)
void Client::screenShown(void *self,void *call,int area,int x,int y)
{
    auto that=static_cast<Client*>(self);
    const auto key=QString::number(quintptr(call),16);
    if (!that->calls.contains(key) || that->calls[key].value("ending").toBool()) return;
    that->overlays[key]=ShareOverlay::open(ShareOverlay::Area(area),{x,y},[that,key]{
        // The call may have ended by itself in the meantime.
        if (that->overlays.count(key)) that->mediaAction("hangup",key);
    },[that,key](bool yes){
        const auto shown=that->overlays.find(key);
        if (shown==that->overlays.end() || !that->client) return;
        const auto ptr=reinterpret_cast<void*>(key.toULongLong(nullptr,16));
        const bool may=gst_let_control(ptr,yes) && yes;
        if (yes && !may) {
            gst_let_control(ptr,false);
            that->warn(tr("The screen cannot be controlled as it is shown now. Share it again with “The other person may ask for control (over RDP)” ticked."));
        }
        shown->second->control(may?SFB_CONTROL_GRANTED:SFB_CONTROL_AVAILABLE,{});
        sfb_screen_control(that->client,ptr,may);
    });
}
#endif

void Client::screenInput(QString key,int kind,int x,int y,int value)
{
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    if (client && calls.value(key).value("control").toInt()==SFB_CONTROL_GRANTED)
        sfb_screen_input(client,reinterpret_cast<void*>(key.toULongLong(nullptr,16)),sfb_input(kind),x,y,value);
#else
    Q_UNUSED(key) Q_UNUSED(kind) Q_UNUSED(x) Q_UNUSED(y) Q_UNUSED(value)
#endif
}

void Client::mediaAction(QString action,QString key)
{
    if (!client || mode!="online") return;
    if (action=="join") { sfb_conf_join(client,key.toUtf8(),false); return; }
    if (action=="meet") { sfb_conf_new(client,false); return; }
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    auto uri=("sip:"+key).toUtf8();
    if (action=="joinAudio") sfb_conf_join(client,key.toUtf8(),true);
    else if (action=="meetAudio") sfb_conf_new(client,true);
    else if (action=="conference") {
        if (auto chat=peers.value(key).chat) sfb_conf_audio(client,chat);
    } else if (action=="share" || action=="shareControl") sfb_share_start(client,uri,action=="shareControl");
    else if (action=="audio" || action=="video") {
        // Straight to the person. A call through a new conference
        // (sfb_call_in_new_chat) is refused its audio by some servers first.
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
#if defined(SFB_QT_MEDIA)
            overlays.erase(key);
#endif
            sfb_call_hangup(client,ptr);
        }
        if (action=="mute") { c["muted"]=!c["muted"].toBool(); sfb_call_mute(client,ptr,c["muted"].toBool()); }
        if (action=="record") record(key,!c.contains("recordFile"));
        if (action=="camera") {
            c["camera"]=!c["camera"].toBool();
            const bool conference=c["uri"].toString().contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive);
            if (conference) sfb_call_conference_video(client,ptr,c["camera"].toBool());
            if (c["camera"].toBool() && !c["video"].toBool()) { if (!conference) sfb_call_add_video(client,ptr); }
            else video(ptr,c["camera"].toBool()?2:4);
        }
        if (action=="view") video(ptr,1);
        // asked for, taken back or given up: the answer is SFB_EV_CALL_CONTROL
        if (action=="control") {
            const bool ours=!c["incoming"].toBool();   // our screen: here it is only taken back
#ifdef SFB_QT_MAC
            if (ours) apple_control(ptr,SFB_CONTROL_AVAILABLE,nullptr);
#else
            if (ours) {
                gst_let_control(ptr,false);
                if (const auto shown=overlays.find(key); shown!=overlays.end()) shown->second->control(SFB_CONTROL_AVAILABLE,{});
            }
#endif
            sfb_screen_control(client,ptr,!ours && c["control"].toInt()==SFB_CONTROL_AVAILABLE);
        }
        Q_EMIT peopleChanged();
    }
#else
    warn(tr("Media are not available in this build."));
#endif
}

void Client::record(const QString &key,bool on)
{
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    auto &c=calls[key];
    const auto ptr=reinterpret_cast<void*>(key.toULongLong(nullptr,16));
    if (!on) {
        c.remove("recordOn");
        sfb_call_record(client,ptr,nullptr);
        return;
    }
    if (c.value("state").toInt()!=SFB_CALL_ACTIVE || c.value("screen").toBool()) return;
    const auto who=c.value("person",c.value("chat",c.value("uri"))).toString();
    const auto file=recorded.prepare(who,personFor(who).value("title").toString(),
        c.value("uri").toString().contains(";opaque=app:conf:",Qt::CaseInsensitive));
    if (file.isEmpty()) { warn(tr("Could not create the folder for recordings.")); return; }
    c["recordOn"]=true;
    c["recordFile"]=file;   // SFB_EV_CALL_RECORDING says when it has begun
    sfb_call_record(client,ptr,file.toUtf8());
#else
    Q_UNUSED(key) Q_UNUSED(on)
#endif
}

void Client::tellOfRecording(const QVariantMap &call,bool on)
{
    const auto id=call.value("chat",call.value("uri")).toString();
    const auto chat=peers.constFind(id);
    if (chat==peers.cend() || (chat->multi && !chat->chat) || id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive)) {
        if (on) warn(tr("The call has no chat, so the others were not told of the recording. Tell them yourself."));
        return;
    }
    deliver(id,on?tr("I am recording this call."):tr("The recording has been stopped."),{});
}

QString Client::voiceOf(const QVariantMap &call,quint32 source) const
{
    const auto room=peers.constFind(call.value("chat",call.value("uri")).toString());
    if (!source || room==peers.cend()) return {};
    for (const auto &row:attendees(*room)) {
        const auto who=row.toMap();
        if (who["audioId"].toUInt()==source) return who["me"].toBool()?QString():who["title"].toString();
    }
    return {};
}

void Client::noteVoice(QVariantMap &call)
{
    if (!call.value("recording").toBool()) return;
    const auto source=call.value("speaker").toUInt();
    auto voices=call.value("voices").toList();
    voices.append(QVariantMap{{"at",QDateTime::currentMSecsSinceEpoch()-call.value("recordBegan").toLongLong()},
        {"id",source},{"who",voiceOf(call,source)}});
    call["voices"]=voices;
}

void Client::deleteRecording(QString file)
{
    for (const auto &call:calls) if (call.value("recordFile")==file) return;
    if (!recorded.remove(file)) warn(tr("Could not delete the recording."));
}

void Client::handleMedia(const sfb_event &e)
{
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    auto key=QString::number(quintptr(e.ptr),16);
    auto id=QString::fromUtf8(e.a).toLower();
    if (id.startsWith("sip:")) id.remove(0,4);
    if (e.kind==SFB_EV_FT) {
        if (e.n1==SFB_FT_GONE) { retireTransfer(transfers,key,tr("The connection was lost")); return; }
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
                    name.replace(QRegularExpression(R"rx([^- ._()\x{0430}-\x{044f}\x{0410}-\x{042f}\x{0451}\x{0401}a-zA-Z0-9])rx"),"_");
                    const auto dir=downloadFolder();
                    if (!dir.isEmpty() && QDir().mkpath(dir)) {
                        auto dest=dir+"/"+QUuid::createUuid().toString(QUuid::Id128).left(12)+"-"+name;
                        sfb_ft_accept(client,e.ptr,dest.toUtf8());
                        f["state"]=SFB_FT_PROGRESS;
                    }
                }
                if (f["state"].toInt()==SFB_FT_OFFER)
                    Q_EMIT notification(tr("Incoming file"),id+" · "+f["name"].toString(),id);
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
            f["error"]=nativeText(QString::fromUtf8(e.d));
            if (e.n1==SFB_FT_FAILED && f["uri"].toString()!=active) warn(f["name"].toString()+": "+f["error"].toString());
        }
        return;
    }
    if (e.kind==SFB_EV_CALL_ADDING) {
        if (e.n1) return;   // calls[key]["adding"] is set when the person is chosen
        // Nobody was added: the direct call goes on, the empty conversation is not needed.
        if (calls.contains(key)) calls[key].remove("adding");
        if (!addingRoom.isEmpty() && peers.value(addingRoom).items.isEmpty() && active!=addingRoom) peers.remove(addingRoom);
        addingRoom.clear();
        return;
    }
    if (e.kind==SFB_EV_CALL_VIDEO) {
        if (!calls.contains(key)) return;
        auto &c=calls[key];
        c["video"]=bool(e.n1);
        c.remove("videoSource");
        c.remove("cameraOff");
        if (c["screen"].toBool()) return;
        if (!e.n1 && e.n2 && c["camera"].toBool()) {
            // The button must not say that the others see us.
            c["camera"]=false;
            warn(tr("The other side did not accept the video. The call continues without it."));
        }
        video(e.ptr,!e.n1?0:c["camera"].toBool()?2:1);
        return;
    }
    if (e.kind==SFB_EV_CALL_RECORDING) {
        const auto file=QString::fromUtf8(e.a), why=nativeText(QString::fromUtf8(e.b));
        recorded.forget(file);   // if there is no such file
        if (calls.contains(key)) {
            auto &c=calls[key];
            const bool was=c.value("recording").toBool();
            c["recording"]=bool(e.n1);
            if (e.n1) {
                c["recordBegan"]=QDateTime::currentMSecsSinceEpoch();
                if (c.value("speaker").toUInt()) noteVoice(c);
                tellOfRecording(c,true);
            } else {
                // The list of the people may have come after somebody began to speak.
                auto voices=c.take("voices").toList();
                for (auto &row:voices) {
                    auto voice=row.toMap();
                    const auto id=voice.take("id").toUInt();
                    if (voice["who"].toString().isEmpty()) voice["who"]=voiceOf(c,id);
                    row=voice;
                }
                recorded.setVoices(file,voices);
                c.remove("recordFile");
                const auto thread=c.value("chat",c.value("uri")).toString();
                if (was && !thread.isEmpty()) append(thread,"The call was recorded",false,{},"notice",{{"recording",true}});
                // The end of the call ends it too: that needs no words.
                if (was && (!c.contains("recordOn") || !why.isEmpty())) tellOfRecording(c,false);
            }
        }
        if (!why.isEmpty()) {
            if (calls.contains(key)) calls[key].remove("recordOn");
            warn(tr("The call is not being recorded: %1").arg(why));
        }
        recorded.refresh();
        Q_EMIT peopleChanged();
        return;
    }
    if (e.kind==SFB_EV_CALL_CAMERA) {
        if (!calls.contains(key)) return;
        calls[key]["cameraOff"]=!e.n1;
        if (!e.n1) video(e.ptr,5);
        else if (client) sfb_video_request_keyframe(client,e.ptr);
        return;
    }
    if (e.kind==SFB_EV_CALL_MUTED) {
        if (!calls.contains(key)) return;
        calls[key]["muted"]=true;
        warn(e.n1?tr("The meeting does not allow you to turn the microphone on.")
                 :tr("Your microphone was turned off in the meeting."));
        Q_EMIT peopleChanged();
        return;
    }
    if (e.kind==SFB_EV_CALL_SPEAKER) {
        if (calls.contains(key)) {
            calls[key][e.n1?"videoSource":"speaker"]=quint32(e.n2);
            if (!e.n1) noteVoice(calls[key]);
        }
        return;
    }
    if (e.kind==SFB_EV_CALL_CONTROL) {
        if (!calls.contains(key)) return;
        auto &c=calls[key];
        const bool refused=e.n1==SFB_CONTROL_REFUSED;
        c["control"]=refused?int(SFB_CONTROL_AVAILABLE):int(e.n1);
        // said until the next request
        if (refused) c["controlRefused"]=true;
        else if (e.n1!=SFB_CONTROL_AVAILABLE) c.remove("controlRefused");
        c["picture"]=QSize(int(e.n2>>16),int(e.n2&0xffff));
        if (!c["incoming"].toBool()) {   // our own screen: the panel on it asks the user
            const auto uri=c["uri"].toString();
            const auto who=personFor(uri).value("title").toString();
#ifdef SFB_QT_MAC
            apple_control(e.ptr,int(e.n1),who.toUtf8());
#else
            if (e.n1!=SFB_CONTROL_GRANTED) gst_let_control(e.ptr,false);
            if (const auto shown=overlays.find(key); shown!=overlays.end()) shown->second->control(int(e.n1),who);
#endif
            if (e.n1==SFB_CONTROL_REQUESTED)
                Q_EMIT notification(tr("Screen sharing"),tr("%1 asks for control of the screen").arg(who),uri);
        }
        Q_EMIT peopleChanged();
        return;
    }
    // The screen of a meeting has an address of its own; here it belongs to the meeting's call.
    id.replace(";opaque=app:conf:applicationsharing:",";opaque=app:conf:audio-video:");
    auto &c=calls[key];
    if (c.isEmpty()) {
        c={{"key",key},{"uri",id},{"screen",e.n2==1},{"start",now()},{"incoming",e.n1==1},
           {"kind",e.n1==1?"missed":"outgoing"},{"camera",e.n1==2 && !e.n2 && cameras.remove(id)}};
        // A call we made in its own new conversation: its notices and chat live there.
        const auto room=e.n1==2 && !e.n2 ? callRoomFor(id) : QString();
        if (!room.isEmpty()) {
            c["chat"]=room;
            c["person"]=callRooms.key(room);
        }
        const bool conferenceAudio=id.contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive);
        // The call of a meeting belongs to the meeting's chat; see also meetingOpened().
        const auto meeting=room.isEmpty() && conferenceAudio ? meetingRoomFor(id) : QString();
        if (!meeting.isEmpty()) { c["chat"]=meeting; c["inMeeting"]=true; }
        const auto thread=!room.isEmpty()?room:!meeting.isEmpty()?meeting:id;
        // The audio of a conversation being made for a call: it opens the conversation itself.
        const bool awaited=conferenceAudio && e.n1==2 && room.isEmpty() && !callChats.isEmpty();
        // The conference that is to replace a direct call stays out of sight until it does.
        const bool joining=conferenceAudio && e.n1==2 && std::any_of(calls.cbegin(),calls.cend(),
            [](const QVariantMap &call) {
                // added by us, or by the person we talk to: a second call is made for nothing else
                return !call.value("adding").toStringList().isEmpty()
                    || (call.value("state").toInt()==SFB_CALL_ACTIVE && !call.value("screen").toBool()
                        && !call.value("uri").toString().contains(";opaque=app:conf:",Qt::CaseInsensitive));
            });
        if (joining) {
            c["joining"]=true;
            if (!addingRoom.isEmpty()) { c["chat"]=addingRoom; c["person"]=addingRoom; }
        }
        // It is a call to a person all the same: the window shows who is called.
        if (awaited) { c["awaitingRoom"]=true; c["person"]=callChats.first().first; }
        if (!e.n2 && !id.isEmpty() && (e.n1==1 || e.n1==2) && !awaited && !joining) {
            // the conversation's audio may still be refused: say so only for a direct call
            if (room.isEmpty() || !conferenceAudio)
                append(thread,e.n1==1?"Incoming call":"Outgoing call",false,{},"notice");
            // a call is shown in its chat, see callHome() in Main.qml
            select(thread);
            Q_EMIT showChat();
        }
        if (e.n1==1 && qstrcmp(e.b,"again")) Q_EMIT notification(e.n2?tr("Screen sharing"):tr("Incoming call"),
            id.contains(";opaque=app:conf:") ? personFor(id).value("title").toString() : id,id);
    }
    // A screen alone, from somebody not talked to before, needs a chat to be shown in.
    if (!id.isEmpty() && !c.contains("chat") && !peers.contains(id) && e.n2 && e.n1<SFB_CALL_ACTIVE) peers[id].order=++sequence;
    // A call that goes on is not connecting again, whatever is agreed on in it (the camera).
    if (e.n1==SFB_CALL_CONNECTING && c.value("state").toInt()==SFB_CALL_ACTIVE) return;
    c["state"]=int(e.n1);
    if (e.n1==4) {
        if (c.contains("joining")) {
            c.remove("joining");
            const auto room=c.value("chat").toString();
            addingRoom.clear();
            if (!room.isEmpty()) {
                append(room,"Outgoing call",false,{},"notice");
                select(room);
                Q_EMIT showChat();
            }
        }
        if (!c.contains("started")) c["started"]=now();
        if (c["incoming"].toBool()) c["kind"]="incoming";
        if (c["screen"].toBool()) video(e.ptr,c["incoming"].toBool()?1:3);
        if (c["camera"].toBool()) video(e.ptr,2);
        watchCameras();
        // it replaces a call that was being recorded
        if (c.value("recordOn").toBool() && !c.contains("recordFile")) record(key,true);
    }
    if (e.n1==6) warn(QString::fromUtf8(e.b));
    if (e.n1==5) {
        video(e.ptr,0);
        const auto room=c.value("chat").toString();
        const bool conferenceAudio=c["uri"].toString().contains(";opaque=app:conf:audio-video:",Qt::CaseInsensitive);
        if (!conferenceAudio)   // the call that replaces this one keeps its muted microphone
            for (auto &call:calls) if (call.value("joining").toBool()) {
                if (c.value("muted").toBool()) call["muted"]=true;
                if (c.value("recordOn").toBool()) call["recordOn"]=true;   // and is recorded, if this one was
            }
        if ((!room.isEmpty() || c.value("awaitingRoom").toBool() || c.value("joining").toBool()) && !c.value("inMeeting").toBool()
            && conferenceAudio && !c.value("started").toLongLong()) {
            // Refused conversation audio: the person is being called directly instead.
            calls.remove(key);
            Q_EMIT peopleChanged();
            return;
        }
        if (!room.isEmpty()) callRooms.remove(c.value("person").toString());
        if (!c["screen"].toBool()) {
            const auto started=c.value("started").toLongLong();
            const auto ended=now();
            QString note=c["incoming"].toBool()?"Missed call":"The call did not take place";
            QVariantMap entry{{"start",c["start"]},{"kind",c["kind"]}};
            if (started>0) {
                note="Call ended";
                if (ended>=started) {
                    note=finishedCallNotice(ended-started);
                    entry["duration"]=ended-started;
                }
            }
            const auto thread=room.isEmpty()?c["uri"].toString():room;
            if (!thread.isEmpty()) append(thread,note,false,{},"notice");
            // a group call is listed by its conference, not by the room, whose key is reused
            entry["uri"]=conferenceAudio && peers.value(room).multi && !callRooms.values().contains(room)
                ? c["uri"] : c.value("person",c["uri"]);
            recentCalls.prepend(entry);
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
    if (offlineDemo) { warn(tr("Demo mode · files are not sent.")); return; }
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    auto generation=epoch.load();
    if (action=="send") {
        const auto name=path.isEmpty()?QFileDialog::getOpenFileName(nullptr,tr("Send a file")):path.toLocalFile();
        if (QFileInfo(name).isFile() && generation==epoch.load() && mode=="online" && client)
            sfb_ft_send(client,("sip:"+key).toUtf8(),name.toUtf8());
    } else if (transfers.value(key).value("live").toBool()) {
        auto ptr=reinterpret_cast<void*>(key.toULongLong(nullptr,16));
        if (action=="accept") {
            auto name=QFileInfo(transfers.value(key)["name"].toString()).fileName();
            auto dest=QFileDialog::getSaveFileName(nullptr,tr("Save the file"),QDir(downloadFolder()).exists()?QDir(downloadFolder()).filePath(name):QDir::home().filePath(name));
            if (QFileInfo::exists(dest)) { warn(tr("The file already exists. Choose another name.")); return; }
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
    append(id,(incoming?"File received · ":"File sent · ")+name,!incoming,{},{},fields);
    if (incoming && !offlineDemo) {
        const auto sender=peers.value(id).name;
        Q_EMIT notification(sender.isEmpty()?id:sender,tr("File received · %1").arg(name),id);
    }
}

void Client::openFile(QString path)
{
    const QFileInfo file(path);
    if (!file.isFile()) { warn(tr("The file was not found.")); return; }
    // Never launch programs, scripts or shortcuts from an incoming transfer.
    static const QStringList documents={"pdf","txt","csv","doc","docx","xls","xlsx","ppt","pptx",
        "odt","ods","odp","rtf","png","jpg","jpeg","bmp","gif","webp","tif","tiff","heic","avif",
        "mp3","mp4","wav","mov","m4a","mkv","ogg","flac","avi"};
    if (file.isSymLink() || !documents.contains(file.suffix().toLower())) {
        reveal(path);
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file.absoluteFilePath())))
        warn(tr("Could not open the file."));
}

void Client::reveal(QString path)
{
    const QFileInfo file(path);
    if (!file.isFile()) { warn(tr("The file was not found.")); return; }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath())))
        warn(tr("Could not open the folder."));
}

QString Client::showLog()
{
    const auto folder=QString::fromUtf8(sfb_log_dir());
    if (folder.isEmpty()) return tr("The log is not written to a file on this system.");
    if (QFileInfo::exists(folder+"/sipe.log") || QFileInfo::exists(folder+"/sipe.prev.log"))
        return QDesktopServices::openUrl(QUrl::fromLocalFile(folder))?QString():tr("Could not open the folder.");
    if (const int error=sfb_log_error())
        return tr("Could not create the log in %1: %2").arg(QDir::toNativeSeparators(folder),QString::fromLocal8Bit(strerror(error)));
    if (!settings().value("protocolLog").toBool()) return tr("There is no log yet: it is switched off.");
    return tr("There is no log yet: it appears when you sign in.");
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
        append(recipient,"File sent · "+tr("Picture")+".png",true,{},"ok",
               {{"image","data:image/png;base64,"+QString::fromLatin1(png.toBase64())},
                {"fileName",tr("Picture")+".png"},{"size",QLocale().formattedDataSize(png.size())}});
        return true;
    }
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
    const auto dir=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/Sent";
    QTemporaryFile png(dir+"/BizLink-XXXXXX.png");
    if (!QDir().mkpath(dir) || !png.open() || !image.save(&png,"PNG") || !png.flush()) {
        warn(tr("Could not save the picture from the clipboard."));
        return true;
    }
    png.close();
    png.setAutoRemove(false);
    sfb_ft_send(client,("sip:"+recipient).toUtf8(),png.fileName().toUtf8());
#endif
    return true;
}
