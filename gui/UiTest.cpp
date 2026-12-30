// Offline interaction checks. GPLv2+
#include "Client.h"
#include "LinkWatch.h"
#include "LinkPass.h"
#include "Tones.h"
#include "LinkScheme.h"
#include "VideoSurface.h"
#include "RichText.h"
#include "ThreadModel.h"
#include "GlyphImageProvider.h"
#include "EmojiFont.h"
#include "PresenceMark.h"
#include "Calendar.h"
#include "FilePolicy.h"
#include "Updates.h"
#include "Dictation.h"
#include "I18n.h"
#include "ShareOverlay.h"
#include <QBuffer>
#include <QLabel>
#include <QAbstractButton>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QProcess>
#include <QThread>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTest>
#include <QClipboard>
#include <QApplication>
#include <QMessageBox>
#include <QMimeData>
#include <QDesktopServices>
#include <QSignalSpy>
#include <QJsonDocument>
#include <QSettings>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QtEndian>
#include <cmath>
#include <QTcpServer>
#include <QTcpSocket>

class UrlReceiver : public QObject {
    Q_OBJECT
public:
    QUrl last;
    Q_SLOT void record(QUrl url) { last=url; }
};

class UiTest : public QObject {
    Q_OBJECT
    QTemporaryDir logs;
    std::unique_ptr<Languages> language;
private Q_SLOTS:
    void statusOnIcon()
    {
        QVERIFY(PresenceMark::image(0,64).isNull());
        QPixmap blue(64,64); blue.fill(QColor("#0000ff"));
        const QIcon icon(blue);
        const auto at=[](const QIcon &i,int size,double x,double y){
            return i.pixmap(QSize(size,size),1.0).toImage().pixelColor(int(x*size),int(y*size)); };
        for (int size:{16,32,64}) {
            // The tone shows beside the glyph; the rest of the icon stays.
            for (auto [status,tone]:{std::pair{1,"#5cb838"},{4,"#db382e"},{6,"#990000"},{8,"#fabd1a"},{10,"#808080"}}) {
                const auto marked=PresenceMark::over(icon,status);
                QCOMPARE(at(marked,size,.2,.2),QColor("#0000ff"));
                if (size==64) QCOMPARE(at(marked,size,.57,.6).name(),QString(tone));
                QVERIFY(at(marked,size,.72,.72)!=QColor("#0000ff"));
            }
            QCOMPARE(at(PresenceMark::over(icon,0),size,.72,.72),QColor("#0000ff"));
            // Unread messages take the place of the status, known or not.
            for (int status:{0,1}) for (int count:{1,9,10}) {
                const auto marked=PresenceMark::over(icon,status,count);
                QCOMPARE(at(marked,size,.2,.2),QColor("#0000ff"));
                if (size==64) QCOMPARE(at(marked,size,.65,.36).name(),QString("#ff3b30"));
            }
        }
        QVERIFY(PresenceMark::unread(0,16).isNull());
        QVERIFY(PresenceMark::unread(1,16)!=PresenceMark::unread(2,16));
        QCOMPARE(PresenceMark::unread(10,16),PresenceMark::unread(250,16));
        if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) {
            QImage sheet(8*140,140,QImage::Format_ARGB32); sheet.fill(QColor("#1f3350"));
            QPainter p(&sheet);
            const QIcon app(":/icon_128x128.png");
            int x=0;
            for (int status:{1,4,6,8,10}) {
                PresenceMark::over(app,status).paint(&p,x+4,8,64,64);
                PresenceMark::over(app,status).paint(&p,x+80,20,32,32);
                PresenceMark::over(app,status).paint(&p,x+80,70,16,16);
                x+=140;
            }
            for (int count:{1,8,12}) {
                const auto marked=PresenceMark::over(app,1,count);
                marked.paint(&p,x+4,8,64,64);
                marked.paint(&p,x+80,20,32,32);
                marked.paint(&p,x+80,70,16,16);
                p.drawImage(x+104,70,PresenceMark::unread(count,16));
                x+=140;
            }
            p.end();
            QVERIFY(sheet.save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/status-icon.png"));
        }
    }
    void initTestCase()
    {
        // Keep the user's sipe.log, history and wallpapers out of the tests.
        QVERIFY(logs.isValid());
        qputenv("BIZLINK_LOG_DIR",logs.path().toUtf8());
        qputenv("BIZLINK_NO_UPDATE_CHECK","1");
        // The checks read the Russian texts.
        if (!qEnvironmentVariableIsSet("BIZLINK_LANGUAGE")) qputenv("BIZLINK_LANGUAGE","ru");
        QStandardPaths::setTestModeEnabled(true);
        QQuickStyle::setStyle("Basic");
        preferColorEmoji();
        language=std::make_unique<Languages>();
    }

    // The frame and the drawing panel of Windows and Linux.
    void shareOverlay()
    {
        const auto find=[](const char *name)->QWidget* {
            for (auto top:QApplication::topLevelWidgets()) {
                if (top->objectName()==name) return top;
                if (auto child=top->findChild<QWidget*>(name)) return child;
            }
            return nullptr;
        };
        const auto visible=[]{
            QList<QWidget*> list;
            for (auto top:QApplication::topLevelWidgets()) if (top->isVisible()) list.append(top);
            return list;
        };
        int stops=0;
        const auto screen=QGuiApplication::primaryScreen()->geometry();
        {
            QList<bool> answers;
            ShareOverlay overlay(ShareOverlay::Primary,{},[&]{ ++stops; },[&](bool yes){ answers.append(yes); });
            QCOMPARE(visible().size(),5); // four sides and the panel, no canvas yet
            auto draw=qobject_cast<QAbstractButton*>(find("drawButton"));
            auto undo=find("undoButton"), clear=find("clearButton");
            QVERIFY(draw && undo && clear);
            QVERIFY(!undo->isEnabled());
            QTest::mouseClick(find("pen3"),Qt::LeftButton);
            QVERIFY(draw->isChecked());
            QCOMPARE(visible().size(),6);
            QWidget *canvas=nullptr;
            for (auto top:visible()) if (top->geometry()==screen) canvas=top;
            QVERIFY(canvas);
            const auto pixel=[&](QPoint at){
                QImage image(canvas->size(),QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                canvas->render(&image,{},{},QWidget::RenderFlags{});
                return image.pixelColor(at);
            };
            const auto stroke=[&](int y){
                QTest::mousePress(canvas,Qt::LeftButton,{},QPoint(100,y));
                QTest::mouseMove(canvas,QPoint(200,y));
                QMouseEvent move(QEvent::MouseMove,QPointF(300,y),canvas->mapToGlobal(QPointF(300,y)),Qt::NoButton,Qt::LeftButton,{});
                QApplication::sendEvent(canvas,&move);
                QTest::mouseRelease(canvas,Qt::LeftButton,{},QPoint(300,y));
            };
            stroke(200); stroke(300);
            QCOMPARE(pixel({250,200}),QColor(0x00,0x7a,0xff));
            QCOMPARE(pixel({250,300}),QColor(0x00,0x7a,0xff));
            QVERIFY(undo->isEnabled());
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(find("sharePanel")->grab().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/share-panel.png"));
            QTest::keyClick(canvas,Qt::Key_Z,Qt::ControlModifier);
            QVERIFY(pixel({250,300}).alpha()<=1);
            QTest::keyClick(canvas,Qt::Key_Escape);
            QVERIFY(!draw->isChecked());
            QVERIFY(canvas->isVisible()); // the drawing stays, clicks go to the windows below
#ifndef Q_OS_WIN
            QVERIFY(canvas->windowHandle()->flags().testFlag(Qt::WindowTransparentForInput));
#endif
            QCOMPARE(pixel({250,300}).alpha(),0);
            QTest::mouseClick(draw,Qt::LeftButton);
            QVERIFY(draw->isChecked());
            QTest::mouseClick(canvas,Qt::RightButton);
            QVERIFY(!draw->isChecked());
            QTest::mouseClick(clear,Qt::LeftButton);
            QVERIFY(!canvas->isVisible());
            QVERIFY(!undo->isEnabled());
            // Somebody asks for the control of the screen.
            overlay.control(1,"Анна");
            QVERIFY(!find("allowControl"));
            QTest::mouseClick(draw,Qt::LeftButton);
            QVERIFY(draw->isChecked());
            overlay.control(2,"Анна <b>");
            QVERIFY(find("allowControl") && find("declineControl"));
            const auto text=find("askPanel")->findChild<QLabel*>();
            QCOMPARE(text->text(),QString("Анна <b> просит управление экраном"));
            QCOMPARE(text->textFormat(),Qt::PlainText);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(find("askPanel")->grab().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/share-ask.png"));
            QTest::mouseClick(find("declineControl"),Qt::LeftButton);
            QTRY_COMPARE(answers,QList<bool>{false});
            overlay.control(1,{});
            QVERIFY(!find("askPanel"));
            overlay.control(2,{});
            QTest::mouseClick(find("allowControl"),Qt::LeftButton);
            QTRY_COMPARE(answers,(QList<bool>{false,true}));
            overlay.control(3,{});
            QVERIFY(!draw->isChecked()); // the clicks are for the windows below
            QVERIFY(!find("allowControl"));
            QTest::mouseClick(find("takeBack"),Qt::LeftButton);
            QTRY_COMPARE(answers,(QList<bool>{false,true,false}));
            overlay.control(1,{});
            QTest::mouseClick(find("stopButton"),Qt::LeftButton);
            QTest::mouseClick(find("stopButton"),Qt::LeftButton);
            QCOMPARE(stops,0);
            QTRY_COMPARE(stops,1);
        }
        QVERIFY(visible().isEmpty());
        // A single window is shown: nothing to frame or to draw on.
        ShareOverlay window(ShareOverlay::Window,{},[]{});
        QCOMPARE(visible().size(),1);
        QVERIFY(!find("drawButton") && find("stopButton"));
    }

    void translations()
    {
        JsonTranslator russian, chinese;
        QVERIFY(russian.load("ru"));
        QVERIFY(chinese.load("zh_CN"));
        QCOMPARE(russian.translate("Main","Settings…",nullptr,-1),QString("Настройки…"));
        QCOMPARE(chinese.translate("Main","Settings…",nullptr,-1),QString("设置…"));
        QCOMPARE(russian.translate("Main","%n minute(s)",nullptr,1),QString("%n минуту"));
        QCOMPARE(russian.translate("Main","%n minute(s)",nullptr,3),QString("%n минуты"));
        QCOMPARE(russian.translate("Main","%n minute(s)",nullptr,11),QString("%n минут"));
        QCOMPARE(russian.translate("Main","%n minute(s)",nullptr,21),QString("%n минуту"));
        QVERIFY(russian.translate("Main","no such text",nullptr,-1).isNull());
        QCOMPARE(JsonTranslator::pluralForm("en",1),0);
        QCOMPARE(JsonTranslator::pluralForm("en",2),1);
        QCOMPARE(JsonTranslator::pluralForm("zh_CN",5),0);
        QCOMPARE(JsonTranslator::pluralForm("de",0),1);
        QCOMPARE(JsonTranslator::pluralForm("fr",0),0);
        QCOMPARE(JsonTranslator::pluralForm("pt_BR",2),1);
        for (const auto &language:Languages::available()) {
            JsonTranslator any;
            QVERIFY2(any.load(language),qPrintable(language));
            QVERIFY(QLocale(language).language()!=QLocale::C);
        }
        // Notices kept in the history: in English now, in Russian from older builds.
        const QByteArray forced=qgetenv("BIZLINK_LANGUAGE");
        qputenv("BIZLINK_LANGUAGE","ru");
        {
            Languages languages;
            QCOMPARE(languages.current(),QString("ru"));
            QCOMPARE(Client::storedText("Call ended, 1:05"),QString("Звонок завершён, 1:05"));
            QCOMPARE(Client::storedText("Звонок завершён, 1:05"),QString("Звонок завершён, 1:05"));
            QCOMPARE(Client::storedText("File sent · a.png"),QString("Файл отправлен · a.png"));
            QCOMPARE(Client::storedText("Пропущенный звонок"),QString("Пропущенный звонок"));
            QCOMPARE(Client::nativeText("The message for bob@example.org was not delivered: the person is offline"),
                     QString("Сообщение для bob@example.org не доставлено: собеседник не в сети"));
            QCOMPARE(Client::nativeText("The message for Bob was not delivered: the server has no connection with the person's organization"),
                     QString("Сообщение для Bob не доставлено: у сервера нет связи с организацией собеседника"));
            QCOMPARE(Client::nativeText("The message for Bob was not delivered: the server does not allow messages to this person"),
                     QString("Сообщение для Bob не доставлено: сервер не разрешает писать этому человеку"));
            QCOMPARE(Client::nativeText("Screen sharing · Could not prepare the media streams"),
                     QString("Презентация · Не удалось подготовить медиапотоки"));
            QCOMPARE(Client::nativeText("Meeting audio is unavailable · text\n(error 3110)"),
                     QString("Звук собрания недоступен · text\n(ошибка 3110)"));
            QCOMPARE(Client::nativeText("TLS error (5)"),QString("Ошибка TLS (5)"));
            QCOMPARE(Client::nativeText("User unavailable · User sip:bob@example.org is not available"),
                     QString("Пользователь недоступен · Пользователь sip:bob@example.org сейчас недоступен"));
            QCOMPARE(Client::nativeText("Invitation · bob@example.org declined the invitation or is unavailable"),
                     QString("Приглашение · bob@example.org не принимает приглашение или недоступен"));
            {
                // A failed call names the person, not the address.
                Client failed;
                failed.peers["bob@example.org"].name="Борис Ким";
                const auto notice=[&](const char *title,const char *text) {
                    failed.handleExtra({SFB_EV_NOTIFY_ERROR,title,text,nullptr,nullptr,0,0,nullptr});
                    return failed.error();
                };
                QCOMPARE(notice("User unavailable","User sip:Bob@example.org is not available"),
                         QString("Пользователь Борис Ким сейчас недоступен"));
                QCOMPARE(notice("Call with sip:bob@example.org failed","Media error"),
                         QString("Не удался звонок: Борис Ким · Ошибка медиапотока"));
                QCOMPARE(notice("User unavailable","User sip:eve@example.org is not available"),
                         QString("Пользователь eve@example.org сейчас недоступен"));
                QVERIFY(notice("Failed to join the conference","\"sip:bob@example.org;gruu;opaque=app\" is not a valid conference URI")
                        .contains("«sip:bob@example.org;gruu;opaque=app»"));
                QVERIFY(!failed.peers.contains("eve@example.org"));
                // It goes away by itself, but not from the sign-in page and not with a button to press.
                QCOMPARE(failed.noticeTime.interval(),20000);
                failed.noticeTime.setInterval(20);
                failed.mode="online";
                notice("User unavailable","User sip:bob@example.org is not available");
                QTRY_VERIFY_WITH_TIMEOUT(failed.error().isEmpty(),1000);
                failed.handleExtra({SFB_EV_NOTIFY_ERROR,"Media error","Media error",nullptr,nullptr,SFB_HELP_MICROPHONE,0,nullptr});
                QTest::qWait(80);
                QVERIFY(!failed.error().isEmpty());
                failed.mode="login";
                failed.warn("Sign-in failed");
                QTest::qWait(80);
                QVERIFY(!failed.error().isEmpty());
            }
            {
                // A question of the core and its buttons.
                Client asked;
                QSignalSpy questions(&asked,&Client::question);
                asked.handleExtra({SFB_EV_ASK,"Анна Белова wants to invite you to a conference call","Accept","Decline",nullptr,0,0,reinterpret_cast<void *>(1)});
                QCOMPARE(questions.size(),1);
                QCOMPARE(questions[0][1].toString(),QString("Анна Белова приглашает вас в аудиоконференцию"));
                QCOMPARE(questions[0][2].toString(),QString("Принять"));
                QCOMPARE(questions[0][3].toString(),QString("Отклонить"));
            }
            // The hint apple_alerts gives when macOS hides the Dock badge.
            QVERIFY(Client::nativeText("Badges are off for BizLink: turn on \"Badge application icon\" in System Settings → Notifications → BizLink to see the unread count on the Dock icon.")
                    .startsWith("Наклейки BizLink выключены"));
            QCOMPARE(Client::nativeText("something else"),QString("something else"));
        }
        qputenv("BIZLINK_LANGUAGE","zh_CN");
        {
            Languages languages;
            QCOMPARE(Client::storedText("Звонок завершён, 1:05"),QString("通话已结束，1:05"));
            QCOMPARE(Client::storedText("Missed call"),QString("未接来电"));
            QCOMPARE(Client::nativeText("User unavailable · User sip:bob@example.org is not available"),
                     QString("用户不可用 · 用户 sip:bob@example.org 当前不可用"));
        }
        qputenv("BIZLINK_LANGUAGE","en");
        {
            Languages languages;
            QCOMPARE(Client::storedText("Файл получен · a.png"),QString("File received · a.png"));
        }
        qputenv("BIZLINK_LANGUAGE",forced);
    }

    // Typing does not rebuild the lists for every letter, and a rebuild makes them once.
    void typingLeavesListsAlone()
    {
        Client client;
        const QString id="bob@example.org";
        client.peers[id].groups={"Team"};
        client.peers[id].name="Bob";
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("biz",&client);
        Q_EMIT client.peopleChanged();
        QCOMPARE(client.shownPeople().size(),1);
        QCOMPARE(client.shownPeople().constData(),client.shownPeople().constData());
        QQmlComponent component(&engine);
        component.setData("import QtQml\nQtObject { property string title:biz.people[0].title }",{});
        std::unique_ptr<QObject> bound(component.create());
        QVERIFY(bound);
        QCOMPARE(bound->property("title").toString(),QString("Bob"));

        QSignalSpy changes(&client,&Client::peopleChanged);
        for (const auto text:{"h","he","hel","hell","hello"}) {
            client.setDraft(id,text);
            QTest::qWait(200);
        }
        QCOMPARE(changes.count(),0);
        QTRY_COMPARE(changes.count(),1);
        QVERIFY(client.shownPeople().first().toMap()["hasDraft"].toBool());

        client.peers[id].name="Robert";
        Q_EMIT client.peopleChanged();
        QCOMPARE(bound->property("title").toString(),QString("Robert"));
    }

    // The whole window in each language, and switching it in Settings.
    void languages()
    {
        const QByteArray forced=qgetenv("BIZLINK_LANGUAGE");
        QTemporaryDir preferences;
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
        QCoreApplication::setOrganizationName("BizLinkLanguageTest");
        qmlRegisterType<VideoSurface>("BizLink",1,0,"VideoSurface");
        qmlRegisterType<ThreadModel>("BizLink",1,0,"ThreadModel");
        qmlRegisterType<RichText>("BizLink",1,0,"RichText");
        const QMap<QString,QString> demo{{"en","BizLink · Demo"},{"de","BizLink · Demo"},{"es","BizLink · Demo"},{"fr","BizLink · Démo"},{"pt_BR","BizLink · Demonstração"},{"ru","BizLink · Демо"},{"zh_CN","BizLink · 演示"}};
        for (const auto &language:Languages::available()) {
            qputenv("BIZLINK_LANGUAGE",language.toUtf8());
            Languages languages;
            Client client;
            client.setting("look","light");
            Updates updates;
            Dictation dictation;
            QQmlApplicationEngine engine;
            engine.addImageProvider("glyphs", new GlyphImageProvider);
            engine.rootContext()->setContextProperty("biz", &client);
            engine.rootContext()->setContextProperty("updates", &updates);
            engine.rootContext()->setContextProperty("dictation", &dictation);
            engine.rootContext()->setContextProperty("languages", &languages);
            languages.setEngine(&engine);
            engine.load(QUrl("qrc:/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window);
            std::function<QQuickItem*(QQuickItem*,QString)> findItem = [&](QQuickItem *node,QString name) -> QQuickItem* {
                if (node->objectName()==name) return node;
                for (auto child:node->childItems())
                    if (auto match=findItem(child,name)) return match;
                return nullptr;
            };
            auto item = [&](QString name) { return findItem(window->contentItem(),name); };
            auto capture = [window,&language](const char *name) {
                QTest::qWait(150);
                if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                    QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/"+name+"-"+language+".png"));
            };
            window->resize(1348,848);
            QTRY_VERIFY(item("login"));
            capture("login");
            client.startDemo();
            QTRY_VERIFY(item("compose"));
            QTRY_COMPARE(window->title(),demo[language]);
            QTRY_VERIFY(item("preview4") && item("preview4")->isVisible());
            capture("chats");
            // The pictures of the README (docs/images), taken with QT_SCALE_FACTOR=2.
            client.setting("chatTheme","night");
            capture("chats-night");
            client.setting("chatTheme","");
            auto settings=item("settingsButton");
            QVERIFY(settings);
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,settings->mapToScene(settings->boundingRect().center()).toPoint());
            QTRY_VERIFY(item("language_system") && item("language_system")->isVisible());
            QVERIFY(item("language_system")->property("checked").toBool());
            capture("settings");
            if (language=="ru") {
                // Switched in Settings, the window follows at once.
                qunsetenv("BIZLINK_LANGUAGE");
                auto english=item("language_en");
                QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,english->mapToScene(english->boundingRect().center()).toPoint());
                QTRY_COMPARE(languages.current(),QString("en"));
                QCOMPARE(QSettings().value("language").toString(),QString("en"));
                QTRY_COMPARE(window->title(),demo["en"]);
                QTRY_VERIFY(item("language_en")->property("checked").toBool());
                languages.choose("zh_CN");
                QTRY_COMPARE(window->title(),demo["zh_CN"]);
                languages.choose("system");
                QCOMPARE(languages.current(),Languages::systemLanguage());
                qputenv("BIZLINK_LANGUAGE",language.toUtf8());
            }
            client.logout(false);
        }
        qputenv("BIZLINK_LANGUAGE",forced);
    }

#ifdef SFB_QT_MAC
    void nativeOnlineBadgeKeepsCompactCheckmark()
    {
        Client client;
        const auto render = [&client](const QString &mark) {
            const auto payload = client.presenceImage("#5cb838", mark, false).section(',', 1);
            return QImage::fromData(QByteArray::fromBase64(payload.toLatin1()));
        };
        const auto badge = render("tick");
        const auto background = render("");
        QVERIFY(!badge.isNull());
        QCOMPARE(badge.size(), background.size());
        QRect checkmark;
        for (int y = 0; y < badge.height(); ++y) {
            for (int x = 0; x < badge.width(); ++x) {
                if (badge.pixel(x, y) != background.pixel(x, y))
                    checkmark |= QRect(x, y, 1, 1);
            }
        }
        QVERIFY(checkmark.width() >= 20 && checkmark.width() <= 34);
        QVERIFY(checkmark.height() >= 20 && checkmark.height() <= 34);
    }
#endif

    void callHistoryNamesConferenceEndpoints()
    {
        Client client;
        const QString user="owner@example.org";
        const QString conference=user+";gruu;opaque=app:conf:audio-video:id:abc";
        client.peers[user].name="Анна";
        client.recentCalls={QVariantMap{{"uri",conference},{"start",123},{"kind","Исходящий"}},
                            QVariantMap{{"uri",user},{"start",456},{"kind","Входящий"}}};
        const auto rows=client.callHistory();
        QCOMPARE(rows.size(),2);
        const auto first=rows.at(0).toMap();
        QCOMPARE(first.value("title").toString(),QString("Собрание"));
        QVERIFY(first.value("audioConference").toBool());
        QCOMPARE(first.value("uri").toString(),conference);
        QCOMPARE(first.value("start").toInt(),123);
        const auto second=rows.at(1).toMap();
        QCOMPARE(second.value("title").toString(),QString("Анна"));
        QVERIFY(!second.value("audioConference").toBool());

        client.append(conference,"Исходящий звонок",false,{},"notice");
        QCOMPARE(client.personFor(conference).value("title").toString(),QString("Собрание"));
        const auto focus=("conf:sip:"+user+";gruu;opaque=app:conf:focus:id:ABC").toUtf8();
        auto *room=reinterpret_cast<void *>(1);
        client.handleExtra({SFB_EV_CHAT_OPEN,"Собрание",nullptr,focus.constData(),nullptr,2,0,room});
        client.handleExtra({SFB_EV_CHAT_TOPIC,"Совещание с командой",nullptr,nullptr,nullptr,0,0,room});
        QCOMPARE(client.callHistory().first().toMap().value("title").toString(),QString("Совещание с командой"));
        QCOMPARE(client.personFor(conference).value("title").toString(),QString("Совещание с командой"));
        QCOMPARE(client.current().value("title").toString(),QString("Совещание с командой"));

        QCOMPARE(Calendar::conferenceKey(conference),QString("owner@example.org/abc"));
        QCOMPARE(Calendar::conferenceKey("https://meet.example.org/owner/ABC"),QString("owner/abc"));
        client.setMeetings({QVariantMap{{"link","https://meet.example.org/owner/ABC"},{"title","Планёрка"}}});
        QCOMPARE(client.calendarTitles.value("owner/abc"),QString("Планёрка"));
        QCOMPARE(client.callHistory().first().toMap().value("title").toString(),QString("Планёрка"));
        QCOMPARE(client.personFor(conference).value("title").toString(),QString("Планёрка"));
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        client.historyFile=temp.filePath("history.json");
        client.saveHistory();
        QFile saved(client.historyFile);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto titles=QJsonDocument::fromJson(saved.readAll()).toVariant().toMap().value("conferenceTitles").toMap();
        QCOMPARE(titles.value("owner@example.org/abc").toString(),QString("Планёрка"));
        client.setMeetings({});
        QCOMPARE(client.personFor(conference).value("title").toString(),QString("Планёрка"));
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        // The screen shown in the meeting goes to the window of its audio, under the meeting's name.
        QSignalSpy told(&client,&Client::notification);
        client.handleMedia({SFB_EV_CALL,"sip:owner@example.org;gruu;opaque=app:conf:applicationsharing:id:ABC",
                            nullptr,nullptr,nullptr,SFB_CALL_INCOMING,1,reinterpret_cast<void *>(7)});
        QCOMPARE(client.calls.first().value("uri").toString(),conference);
        QVERIFY(client.calls.first().value("screen").toBool());
        QCOMPARE(told.size(),1);
        QCOMPARE(told.first().at(1).toString(),QString("Планёрка"));
        client.calls.clear();
#endif
        client.clearCalls(conference);
        QCOMPARE(client.recentCalls.size(),1);
        QCOMPARE(client.recentCalls.at(0).toMap().value("uri").toString(),user);
    }

    void meetingIsOneRow()
    {
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        // Invited to a meeting: its audio starts, then its chat opens, without a subject.
        const QByteArray audio="sip:owner@example.org;gruu;opaque=app:conf:audio-video:id:ROW1";
        const QByteArray focus="conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:ROW1";
        auto *chat=reinterpret_cast<void *>(7), *mcu=reinterpret_cast<void *>(1);
        for (const bool audioFirst:{true,false}) for (const bool answered:{true,false}) {
            Client client;
            const auto call=[&](int state) {
                client.handleMedia({SFB_EV_CALL,audio.constData(),nullptr,nullptr,nullptr,state,0,mcu});
            };
            if (audioFirst) call(SFB_CALL_OUTGOING);
            client.handleExtra({SFB_EV_CHAT_OPEN,"Chat #2",nullptr,focus.constData(),nullptr,2,0,chat});
            if (!audioFirst) call(SFB_CALL_OUTGOING);
            QCOMPARE(client.people().size(),1);
            QCOMPARE(client.people().first().toMap().value("title").toString(),QString("Нет других участников"));
            QCOMPARE(client.people().first().toMap().value("preview").toString(),QString("Собрание"));
            QCOMPARE(client.selected(),QString("chat:7"));
            QCOMPARE(client.messagesFor("chat:7").size(),1);
            QCOMPARE(client.calls.first().value("chat").toString(),QString("chat:7"));
            const auto audioTitle=[&] { return client.personFor(QString::fromUtf8(audio.mid(4))).value("title").toString(); };
            QCOMPARE(audioTitle(),QString("Нет других участников"));   // the call goes by the meeting's name
            client.peers["anna@example.org"].name="Анна Белова";
            client.handleExtra({SFB_EV_CHAT_MEMBER,"sip:anna@example.org",nullptr,nullptr,nullptr,1,0,chat});
            QCOMPARE(audioTitle(),QString("Анна Белова"));
            if (answered) call(SFB_CALL_ACTIVE);
            call(SFB_CALL_ENDED);
            QCOMPARE(client.people().size(),1);
            QCOMPARE(client.callHistory().first().toMap().value("title").toString(),QString("Анна Белова"));
            QVERIFY(client.messagesFor("chat:7").last().toMap()["text"].toString()
                    .startsWith(answered?"Call ended":"The call did not take place"));
            QCOMPARE(client.recentCalls.size(),1);
            QCOMPARE(client.recentCalls.first().toMap().value("uri").toString(),QString::fromUtf8(audio.mid(4)).toLower());
        }
#endif
    }

    // The link of a meeting we are in shows it, instead of joining a second time.
    void meetingLinks()
    {
        Client client;
        const QString link="https://meet.example.org/owner/LINK1";
        QVERIFY(!client.canJoin(link));   // not connected
        client.mode="online";
        QVERIFY(client.canJoin(link));
        QVERIFY(client.canJoin("https://pool.example.org/meet/owner/LINK1"));
        for (const char *other:{"http://meet.example.org/owner/LINK1","https://example.org/docs/page","https://meet.example.org/","mailto:a@example.org"})
            QVERIFY(!client.canJoin(other));
        client.handleExtra({SFB_EV_CHAT_OPEN,"Chat #2",nullptr,"conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:LINK1",nullptr,2,0,reinterpret_cast<void *>(7)});
        client.append("anna@example.org","Привет",false);
        client.select("anna@example.org");
        QSignalSpy shown(&client,&Client::showChat);
        client.meeting("https://meet.example.org/owner/OTHER",false);
        client.meeting("https://meet.example.org/another/LINK1",false);
        QCOMPARE(shown.size(),0);
        QCOMPARE(client.selected(),QString("anna@example.org"));
        client.meeting(link,false);
        QCOMPARE(shown.size(),1);
        QCOMPARE(client.selected(),QString("chat:7"));
    }

    // What is copied to invite others: the web address when somebody told it, else the address of the server.
    void meetingLinkToCopy()
    {
        Client client;
        client.mode="online";
        auto *chat=reinterpret_cast<void *>(7);
        const auto link=[&]{ return client.personFor("chat:7")["joinLink"].toString(); };
        client.handleExtra({SFB_EV_CHAT_OPEN,"Chat #2",nullptr,"sip:owner@example.org;gruu;opaque=app:conf:focus:id:COPY1",nullptr,2,0,chat});
        QCOMPARE(link(),QString("conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:COPY1"));
        client.setMeetings({QVariantMap{{"link","https://meet.example.org/owner/COPY1"},{"title","План"},
                                        {"end",QDateTime::currentSecsSinceEpoch()+3600}}});
        QCOMPARE(link(),QString("https://meet.example.org/owner/COPY1"));
        client.handleExtra({SFB_EV_CHAT_LINK,"javascript:alert(1)",nullptr,nullptr,nullptr,0,0,chat});
        QCOMPARE(link(),QString("https://meet.example.org/owner/COPY1"));
        client.handleExtra({SFB_EV_CHAT_LINK,"https://join.example.org/meet/owner/COPY1",nullptr,nullptr,nullptr,0,0,chat});
        QCOMPARE(link(),QString("https://join.example.org/meet/owner/COPY1"));
        Client::Person old;   // of the history of an older version
        old.multi=true; old.conferenceKey="owner@example.org/old1";
        QCOMPARE(client.joinLink(old),QString("conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:OLD1"));
        QVERIFY(client.personFor("anna@example.org")["joinLink"].toString().isEmpty());
    }

    // A link opened in the browser waits until there is a connection to join through.
    void linkFromAnotherProgram()
    {
        Client client;
        QSignalSpy raised(&client,&Client::raiseWindow), opened(&client,&Client::linkOpened);
        LinkWatch links([&client](const QUrl &url){ client.openLink(url); });
        qApp->installEventFilter(&links);
        const auto open=[](const char *address){
            QFileOpenEvent event(QUrl(QString::fromLatin1(address)));
            QCoreApplication::sendEvent(qApp,&event);
        };
        const QString meeting="conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:WEB1";
        open("conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:WEB1%3Frequired-media=audio");
        QCOMPARE(raised.size(),1);
        QCOMPARE(opened.size(),1);
        QVERIFY(client.takeLink().isEmpty());   // not signed in
        client.mode="online";
        QCOMPARE(client.takeLink(),meeting);
        QVERIFY(client.takeLink().isEmpty());   // asked about once
        open("conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:WEB1?required-media=audio");
        QCOMPARE(client.takeLink(),meeting);
        QVERIFY(client.error().isEmpty());
        open("conf:sip:owner@example.org");
        QVERIFY(client.takeLink().isEmpty());
        QVERIFY(!client.error().isEmpty());
        QCOMPARE(opened.size(),2);
    }

    // Windows and Linux: the copy started for a link gives it to the one that runs.
    void linkIsPassedOn()
    {
        char program[]="bizlink", demo[]="--demo", link[]="CONF:sip:a@example.org;x", slipped[]="-platformpluginpath", place[]="/tmp";
        char *arguments[]={program,demo,link,slipped,place,nullptr};
        int count=5;
        QCOMPARE(LinkPass::takeFrom(count,arguments),QByteArray("CONF:sip:a@example.org;x"));
        QCOMPARE(count,2);
        QVERIFY(!arguments[2]);
        QVERIFY(LinkPass::takeFrom(count,arguments).isEmpty());
        QCOMPARE(count,2);
        QVERIFY(LinkPass::nameFor(true)!=LinkPass::nameFor(false));

        const auto name=LinkPass::nameFor(true)+"-t"+QString::number(QCoreApplication::applicationPid());
#ifdef Q_OS_MACOS
        QVERIFY(QDir().mkpath(QFileInfo(name).path()));   // of the test mode: a new computer has none
#endif
        QVERIFY(!LinkPass::send(name,"conf:one"));   // nobody there
        QList<QPair<QByteArray,QByteArray>> got;
        LinkPass first([&](const QByteArray &a,const QByteArray &b){ got.append({a,b}); });
        QVERIFY(first.listen(name));
        const auto pass=[&](const QByteArray &a,const QByteArray &b) {
            bool sent=false;
            auto *copy=QThread::create([&]{ sent=LinkPass::send(name,a,b); });
            copy->start();
            const bool ended=QTest::qWaitFor([&]{ return copy->isFinished(); },8000);
            copy->wait();
            delete copy;
            return ended && sent;
        };
        QVERIFY(pass("conf:one","token"));
        QVERIFY(pass("conf:two",{}));
        QVERIFY(pass({},"token"));   // a second start without a link
        QCOMPARE(got.size(),3);
        QCOMPARE(got[2],qMakePair(QByteArray(),QByteArray("token")));
        QCOMPARE(got[0],qMakePair(QByteArray("conf:one"),QByteArray("token")));
        QCOMPARE(got[1],qMakePair(QByteArray("conf:two"),QByteArray()));
        QVERIFY(!LinkPass::send(name,"conf:one\ntwo"));
#ifndef Q_OS_WIN
        LinkPass second([](const QByteArray &,const QByteArray &){});
        QVERIFY(!second.listen(name));   // the first one keeps it
        // What a crash leaves does not stop the next start.
        const auto stale=name+"-s";
        QFile file(stale); QVERIFY(file.open(QIODevice::WriteOnly)); file.close();
        QVERIFY(second.listen(stale));
#endif
        // Two copies started at once: the later one does not sign in, even before the other listens.
        using Place=LinkPass::Place;
        const auto early=name+"-e";
        {
            Place one(early), two(early);
            QCOMPARE(one.take(early,{},{}),Place::Mine);
            QCOMPARE(two.take(early,{},{},300),Place::Silent);
            int shown=0;
            LinkPass running([&](const QByteArray &,const QByteArray &){ ++shown; });
            auto answer=Place::Mine;
            auto *copy=QThread::create([&]{ answer=two.take(early,{},{}); });
            copy->start();
            QTest::qWait(300);   // the first one is slow to start
            const bool listening=running.listen(early);
            const bool ended=QTest::qWaitFor([&]{ return copy->isFinished(); },12000);
            copy->wait();
            delete copy;
            QVERIFY(listening && ended);
            QCOMPARE(answer,Place::Passed);
            QCOMPARE(shown,1);
        }
        Place next(early);
        QCOMPARE(next.take(early,{},{}),Place::Mine);   // the first one has quit
    }

    // Registered for the links, and back, with the program that was there before.
    void linkProgram()
    {
        using namespace LinkScheme;
        QTemporaryDir dir;
#ifdef Q_OS_WIN
        const QString base="HKEY_CURRENT_USER\\Software\\BizLinkUiTest-links";
        QSettings software(base,QSettings::NativeFormat);
#else
        QSettings software(dir.filePath("software.ini"),QSettings::IniFormat);
#endif
        software.clear();
        const QString program="C:/Program Files/BizLink/BizLink.exe", moved="D:/BizLink/BizLink.exe";
        const auto command=[&]{ return software.value(commandKey).toString(); };
        QVERIFY(ownProgram(software).isEmpty());
        add(software,program);
        QCOMPARE(command(),commandFor(program));
        QVERIFY(command().endsWith("BizLink.exe\" \"%1\""));
        QCOMPARE(QDir::fromNativeSeparators(ownProgram(software)),program);
        add(software,moved);
        QCOMPARE(QDir::fromNativeSeparators(ownProgram(software)),moved);
        drop(software);
        QVERIFY(software.allKeys().isEmpty());

        const QString other="\"C:\\Skype\\lync.exe\" \"%1\"";
        software.setValue(commandKey,other);
        add(software,program);
        add(software,moved);
        QCOMPARE(QDir::fromNativeSeparators(ownProgram(software)),moved);
        drop(software);
        QCOMPARE(command(),other);
        add(software,program);
        software.setValue(commandKey,"lync.exe %1");   // installed after BizLink
        QVERIFY(ownProgram(software).isEmpty());
        drop(software);
        QCOMPARE(command(),QString("lync.exe %1"));
        software.clear();

        const QString image=QString::fromUtf8("/home/a/Мои $файлы/100% \"Biz\\Link\".AppImage");
        const auto entry=desktopEntry(image);
        QCOMPARE(entryProgram(entry),image);
        QVERIFY(entryProgram("[Desktop Entry]\nExec=other %u\n").isEmpty());
        QVERIFY(entry.contains(QString::fromUtf8("\nExec=\"/home/a/Мои \\\\$файлы/100%% \\\\\"Biz\\\\\\\\Link\\\\\".AppImage\" %u\n").toUtf8()));
    }

    // A meeting of the history is joined again: the same row, with its messages.
    void returningToAMeeting()
    {
        Client client;
        client.mode="online";
        auto *first=reinterpret_cast<void *>(7), *second=reinterpret_cast<void *>(8);
        const char *focus="conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:BACK1";
        const char *other="conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:OTHER";
        const auto open=[&](const char *address,void *chat) {
            client.handleExtra({SFB_EV_CHAT_OPEN,"Chat #2",nullptr,address,nullptr,2,0,chat});
        };
        const auto row=[&](const char *id) { return client.personFor(id); };
        open(focus,first);
        client.handleExtra({SFB_EV_CHAT_MEMBER,"sip:anna@example.org",nullptr,nullptr,nullptr,1,0,first});
        client.append("chat:7","Привет",false);
        QVERIFY(!row("chat:7")["canReturn"].toBool());      // still there
        client.returnTo("chat:7");
        QVERIFY(client.returning.isEmpty());
        client.handleExtra({SFB_EV_CHAT_CLOSED,nullptr,nullptr,nullptr,nullptr,0,0,first});
        QVERIFY(row("chat:7")["canReturn"].toBool());
        QCOMPARE(client.peers["chat:7"].focus,QString::fromUtf8(focus));

        // Refused: said so, and it can be tried again.
        client.returnTo("chat:7");
        QVERIFY(row("chat:7")["returning"].toBool());
        client.handleExtra({SFB_EV_NOTIFY_ERROR,"Failed to join the conference","no reason given",nullptr,nullptr,0,0,nullptr});
        QVERIFY(client.error().startsWith("Не удалось вернуться"));
        QVERIFY(!row("chat:7")["returning"].toBool() && row("chat:7")["canReturn"].toBool());
        // No answer at all.
        client.dismiss();
        client.returnWait.setInterval(20);
        client.returnTo("chat:7");
        QTRY_VERIFY(!client.error().isEmpty());
        QVERIFY(client.returning.isEmpty());
        client.returnWait.setInterval(20000);

        // Another meeting that opens meanwhile, even with the handle of this one, is not it.
        client.returnTo("chat:7");
        open(other,first);
        QVERIFY(client.returning.startsWith("past:"));
        QCOMPARE(client.messagesFor("chat:7").size(),0);
        QCOMPARE(client.people().size(),2);
        client.select(client.returning);
        open(focus,second);
        QVERIFY(client.returning.isEmpty() && !client.returnWait.isActive());
        QCOMPARE(client.people().size(),2);
        QCOMPARE(client.selected(),QString("chat:8"));
        QCOMPARE(client.messagesFor("chat:8").size(),1);
        QVERIFY(row("chat:8")["live"].toBool() && !row("chat:8")["canReturn"].toBool());
        QVERIFY(client.peers["chat:8"].members.isEmpty());
        QCOMPARE(row("chat:8")["title"].toString(),QString("anna@example.org"));   // who was there

        // History of older builds has the key only; a chat without an address cannot be joined.
        Client::Person old;
        old.multi=true;
        QVERIFY(!Client::canReturn(old));
        old.conferenceKey="owner/abc";
        QVERIFY(!Client::canReturn(old));
        old.conferenceKey="owner@example.org/abc";
        QVERIFY(Client::canReturn(old));
        client.peers["past:old"]=old;
        client.returnTo("past:old");
        open("conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:ABC",reinterpret_cast<void *>(9));
        QVERIFY(!client.peers.contains("past:old"));
        QVERIFY(client.peers["chat:9"].multi && !client.peers["chat:9"].meeting);   // a group chat stays one
    }

    void meetingRowIsNamedAfterPeople()
    {
        Client client;
        client.user="me@example.org";
        client.peers["anna@example.org"].name="Анна Белова";
        auto *chat=reinterpret_cast<void *>(7);
        const auto row=[&](const char *key) { return client.personFor("chat:7").value(key).toString(); };
        const auto there=[&](const char *uri,const char *name,int in) {
            client.handleExtra({SFB_EV_CHAT_ATTENDEE,uri,name,nullptr,nullptr,in,0,chat});
        };
        client.handleExtra({SFB_EV_CHAT_OPEN,"",nullptr,"sip:owner@example.org;gruu;opaque=app:conf:focus:id:ROW2",nullptr,2,0,chat});
        there("sip:me@example.org","Я",1);
        QCOMPARE(row("title"),QString("Нет других участников"));
        QCOMPARE(row("preview"),QString("Собрание"));
        there("sip:oleg@example.org","Олег Громов",1);
        there("sip:anna@example.org","A. Belova",1);
        QCOMPARE(row("title"),QString("Анна Белова, Олег Громов"));
        client.append("chat:7","Всем привет",false,{},"ok");
        client.append("chat:7","Call ended",false,{},"notice");
        QCOMPARE(row("preview"),QString("Всем привет"));
        client.handleExtra({SFB_EV_CHAT_CLOSED,nullptr,nullptr,nullptr,nullptr,0,0,chat});
        QCOMPARE(row("title"),QString("Анна Белова, Олег Громов"));   // who was there is remembered
        client.handleExtra({SFB_EV_CHAT_TOPIC,"Планёрка",nullptr,nullptr,nullptr,0,0,chat});
        QCOMPARE(row("title"),QString("Планёрка"));
    }

    void groupChatIsNamedAfterPeople()
    {
        Client client;
        client.user="me@example.org";
        client.peers["anna@example.org"].name="Анна Белова";
        client.peers["oleg@example.org"].name="Олег Громов";
        auto *chat=reinterpret_cast<void *>(7);
        const auto title=[&] { return client.personFor("chat:7").value("title").toString(); };
        const auto member=[&](const char *uri,int in) {
            client.handleExtra({SFB_EV_CHAT_MEMBER,uri,nullptr,nullptr,nullptr,in,0,chat});
        };
        client.handleExtra({SFB_EV_CHAT_OPEN,"Chat #3",nullptr,"id",nullptr,1,0,chat});
        member("sip:me@example.org",1);
        QCOMPARE(title(),QString("Нет других участников"));
        member("sip:anna@example.org",1);
        member("sip:oleg@example.org",1);
        QCOMPARE(title(),QString("Анна Белова, Олег Громов"));
        member("sip:oleg@example.org",0);
        QCOMPARE(title(),QString("Анна Белова"));
        member("sip:anna@example.org",0);
        QCOMPARE(title(),QString("Анна Белова, Олег Громов"));   // all left: those who were there
        client.handleExtra({SFB_EV_CHAT_TOPIC,"Отдел продаж",nullptr,nullptr,nullptr,0,0,chat});
        QCOMPARE(title(),QString("Отдел продаж"));
    }

    void meetingTellsWhoIsThere()
    {
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        Client client;
        client.user="me@example.org";
        client.peers["anna@example.org"].name="Анна Белова";
        auto *chat=reinterpret_cast<void *>(7);
        const auto told=[&](const char *uri,const char *name,int there,int audio) {
            client.handleExtra({SFB_EV_CHAT_ATTENDEE,uri,name,nullptr,nullptr,there,audio,chat});
        };
        const auto titles=[&] {
            QStringList names;
            for (const auto &row:client.personFor("chat:7").value("attendees").toList()) names+=row.toMap()["title"].toString();
            return names;
        };
        client.handleExtra({SFB_EV_CHAT_OPEN,"",nullptr,"sip:owner@example.org;gruu;opaque=app:conf:focus:id:WHO1",nullptr,2,0,chat});
        QVERIFY(titles().isEmpty());
        told("sip:me@example.org","Аааа",3,1);
        told("sip:+79990000000@example.org;user=phone","Телефон",3,1);   // has no chat
        told("sip:anna@example.org","A. Belova",1,0);
        QCOMPARE(titles(),QStringList({"Анна Белова","Телефон","Аааа"}));   // the user is the last
        QVERIFY(!client.personFor("chat:7").value("attendees").toList().first().toMap()["audio"].toBool());
        client.handleExtra({SFB_EV_CHAT_ATTENDEE,"sip:anna@example.org","A. Belova",nullptr,nullptr,
                            SFB_ATTENDEE_THERE|SFB_ATTENDEE_AUDIO|SFB_ATTENDEE_CAMERA,(qint64(5)<<32)|6,chat});
        const auto anna=client.personFor("chat:7").value("attendees").toList().first().toMap();
        QVERIFY(anna["audio"].toBool() && anna["camera"].toBool());
        QVERIFY(!anna["muted"].toBool());
        QCOMPARE(anna["audioId"].toUInt(),5u);
        QCOMPARE(anna["videoId"].toUInt(),6u);
        told("sip:anna@example.org","A. Belova",SFB_ATTENDEE_THERE|SFB_ATTENDEE_AUDIO|SFB_ATTENDEE_MUTED,0);
        QVERIFY(client.personFor("chat:7").value("attendees").toList().first().toMap()["muted"].toBool());
        told("sip:anna@example.org",nullptr,0,0);
        QCOMPARE(titles(),QStringList({"Телефон","Аааа"}));
        // Roles and the lock come with the roster and go with it.
        const auto role=[&](const char *uri,int presenter) { client.handleExtra({SFB_EV_CHAT_ROLE,uri,nullptr,nullptr,nullptr,presenter,0,chat}); };
        QVERIFY(!client.personFor("chat:7").value("leading").toBool());
        role("sip:me@example.org",1);
        QVERIFY(client.personFor("chat:7").value("leading").toBool());
        role("sip:me@example.org",0);
        QVERIFY(!client.personFor("chat:7").value("leading").toBool());
        role("sip:me@example.org",1);
        client.handleExtra({SFB_EV_CHAT_LOCKED,nullptr,nullptr,nullptr,nullptr,1,0,chat});
        QVERIFY(client.personFor("chat:7").value("locked").toBool());
        QCOMPARE(Client::organizerOf(client.peers["chat:7"]),QString("owner@example.org"));
        told(nullptr,nullptr,0,0);
        QVERIFY(titles().isEmpty() && !client.personFor("chat:7").value("leading").toBool());
        told("sip:anna@example.org","A. Belova",1,1);
        // The members are shown by name, also when the meeting is over; an address only for the unnamed.
        client.ownName="Я сам";
        told("sip:petr@example.org","Пётр Ильин",1,0);
        for (const auto who:{"sip:me@example.org","sip:petr@example.org","sip:anna@example.org","sip:zed@example.org"})
            client.handleExtra({SFB_EV_CHAT_MEMBER,who,nullptr,nullptr,nullptr,1,0,chat});
        const QStringList members{"zed@example.org","Анна Белова","Пётр Ильин","Я сам"};
        const auto shown=[&]{ auto all=client.personFor("chat:7").value("memberTitles").toStringList(); all.sort(); return all; };
        QCOMPARE(shown(),members);
        QCOMPARE(client.personFor("chat:7").value("memberTitles").toStringList().last(),QString("Я сам"));
        client.handleExtra({SFB_EV_CHAT_CLOSED,nullptr,nullptr,nullptr,nullptr,0,0,chat});
        QCOMPARE(shown(),members);
        QVERIFY(titles().isEmpty());
#endif
    }

    void callInNewConversation()
    {
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        // The call asks for a new conversation; its audio starts before the conversation opens.
        Client client;
        const QString person="anna@example.org";
        client.peers[person].name="Анна";
        client.append(person,"Старая переписка",false);
        client.callChats.append({person,QDateTime::currentSecsSinceEpoch()});
        const QByteArray audio="sip:owner@example.org;gruu;opaque=app:conf:audio-video:id:NEW1";
        const QByteArray focus="sip:owner@example.org;gruu;opaque=app:conf:focus:id:NEW1";
        auto *mcu=reinterpret_cast<void *>(1);
        client.handleMedia({SFB_EV_CALL,audio.constData(),nullptr,nullptr,nullptr,SFB_CALL_OUTGOING,0,mcu});
        // Until the conversation opens the call is already shown as one to Анна, not as a conference.
        QCOMPARE(client.calls.value(QString::number(quintptr(mcu),16)).value("person").toString(),person);
        auto *chat=reinterpret_cast<void *>(7);
        client.handleExtra({SFB_EV_CHAT_OPEN,"",nullptr,focus.constData(),nullptr,2,0,chat});
        const QString room="chat:7";
        QCOMPARE(client.selected(),room);
        QCOMPARE(client.current().value("title").toString(),QString("Беседа · Анна"));
        QCOMPARE(client.calls.value(QString::number(quintptr(mcu),16)).value("chat").toString(),room);
        // The server refuses the conversation audio: no notice, no log entry for it.
        client.handleMedia({SFB_EV_CALL,audio.constData(),nullptr,nullptr,nullptr,SFB_CALL_ENDED,0,mcu});
        QVERIFY(client.recentCalls.isEmpty());
        QVERIFY(client.messagesFor(room).isEmpty());
        // The direct call that replaces it belongs to the new conversation, not the old chat.
        auto *direct=reinterpret_cast<void *>(2);
        const QByteArray peer="sip:"+person.toUtf8();
        client.handleMedia({SFB_EV_CALL,peer.constData(),nullptr,nullptr,nullptr,SFB_CALL_OUTGOING,0,direct});
        QCOMPARE(client.selected(),room);
        QCOMPARE(client.messagesFor(room).last().toMap()["text"].toString(),QString("Outgoing call"));
        QCOMPARE(client.messagesFor(person).size(),1);
        client.handleMedia({SFB_EV_CALL,peer.constData(),nullptr,nullptr,nullptr,SFB_CALL_ACTIVE,0,direct});
        // The camera is agreed on in a call that goes on: it stays active, or the window hides the picture.
        client.handleMedia({SFB_EV_CALL,peer.constData(),nullptr,nullptr,nullptr,SFB_CALL_CONNECTING,0,direct});
        QVERIFY(std::any_of(client.calls.cbegin(),client.calls.cend(),[](const QVariantMap &call) { return call["state"].toInt()==SFB_CALL_ACTIVE; }));
        client.handleMedia({SFB_EV_CALL,peer.constData(),nullptr,nullptr,nullptr,SFB_CALL_ENDED,0,direct});
        QVERIFY(client.messagesFor(room).last().toMap()["text"].toString().startsWith("Call ended"));
        QCOMPARE(client.recentCalls.size(),1);
        QCOMPARE(client.recentCalls.at(0).toMap().value("uri").toString(),person);
        // The next call is not tied to that conversation any more.
        QVERIFY(client.callRooms.isEmpty());
        // Only one new row in the chats: the conversation, no thread of its audio.
        const QString audioThread=QString::fromUtf8(audio).mid(4).toLower();
        QVERIFY(!client.peers.contains(audioThread) || client.peers[audioThread].items.isEmpty());
        int rows=0;
        for (const auto &p:client.peers) if (p.order) ++rows;
        QCOMPARE(rows,2); // the old chat with Анна and the new conversation
#endif
    }

    void addingAPersonToACall()
    {
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        const QString anna="anna@example.org", boris="boris@example.org";
        const QByteArray peer="sip:anna@example.org";
        const QByteArray audio="sip:owner@example.org;gruu;opaque=app:conf:audio-video:id:NEW2";
        const QByteArray focus="sip:owner@example.org;gruu;opaque=app:conf:focus:id:NEW2";
        auto *direct=reinterpret_cast<void *>(1);
        auto *mcu=reinterpret_cast<void *>(2);
        auto *chat=reinterpret_cast<void *>(9);
        const QString room="chat:9";
        for (const bool allowed:{true,false}) {
            Client client;
            client.mode="online";
            client.peers[anna].name="Анна";
            client.peers[boris].name="Борис";
            auto call=[&](const QByteArray &who,int state,void *ptr) {
                client.handleMedia({SFB_EV_CALL,who.constData(),nullptr,nullptr,nullptr,state,0,ptr});
            };
            call(peer,SFB_CALL_OUTGOING,direct);
            call(peer,SFB_CALL_ACTIVE,direct);
            client.calls["1"]["adding"]=QStringList{boris};
            client.calls["1"]["muted"]=true;
            client.handleExtra({SFB_EV_CHAT_OPEN,"",nullptr,focus.constData(),nullptr,2,0,chat});
            call(audio,SFB_CALL_OUTGOING,mcu);
            // Until the conference takes over it is not shown, does not ring and changes nothing on the screen.
            QVERIFY(client.calls["2"]["joining"].toBool());
            QCOMPARE(client.callTone(),Client::CallTone::Silent);
            QCOMPARE(client.selected(),anna);
            if (allowed) {
                call(peer,SFB_CALL_ENDED,direct);
                QVERIFY(client.calls["2"]["muted"].toBool()); // a microphone that was off stays off
                call(audio,SFB_CALL_ACTIVE,mcu);
                QCOMPARE(client.calls.size(),1);
                QVERIFY(!client.calls["2"].contains("joining"));
                QCOMPARE(client.selected(),room);
                QCOMPARE(client.personFor(client.calls["2"]["person"].toString()).value("title").toString(),
                         QString("Групповой звонок · Анна, Борис"));
                call(audio,SFB_CALL_ENDED,mcu);
                QCOMPARE(client.recentCalls.size(),2);
                QVERIFY(client.recentCalls.first().toMap().value("uri").toString().contains("app:conf:audio-video"));
                QVERIFY(client.messagesFor(room).last().toMap()["text"].toString().startsWith("Call ended"));
            } else {
                call(audio,SFB_CALL_ENDED,mcu);
                client.handleExtra({SFB_EV_CHAT_CLOSED,nullptr,nullptr,nullptr,nullptr,0,0,chat});
                client.handleMedia({SFB_EV_CALL_ADDING,peer.constData(),nullptr,nullptr,nullptr,0,0,direct});
                // The direct call goes on, nothing is left of the conference.
                QCOMPARE(client.calls.size(),1);
                QCOMPARE(client.calls["1"]["state"].toInt(),int(SFB_CALL_ACTIVE));
                QVERIFY(!client.calls["1"].contains("adding"));
                QVERIFY(!client.peers.contains(room));
                QVERIFY(client.recentCalls.isEmpty());
                QCOMPARE(client.selected(),anna);
            }
        }
        QCOMPARE(Client::nativeText("Could not add a participant"),QString("Не удалось добавить участника"));
        QCOMPARE(Client::nativeText("boris@example.org declined the invitation or is unavailable"),
                 QString("boris@example.org не принимает приглашение или недоступен"));
#endif
    }

    void callHistoryDuration()
    {
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        Client client;
        const char *peer="sip:test@example.org";
        const QString id="test@example.org";
        auto *call=reinterpret_cast<void *>(1);
        QSignalSpy chatShown(&client,&Client::showChat);
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_OUTGOING,0,call});
        // a call opens the chat with the same person in the main window
        QCOMPARE(client.selected(),id);
        QCOMPARE(chatShown.count(),1);
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_CONNECTING,0,call});
        QCOMPARE(chatShown.count(),1);
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_ENDED,0,call});
        QCOMPARE(client.messagesFor(id).last().toMap()["text"].toString(),QString("The call did not take place"));
        const char *other="sip:other@example.org";
        client.handleMedia({SFB_EV_CALL,other,nullptr,nullptr,nullptr,SFB_CALL_INCOMING,0,reinterpret_cast<void *>(2)});
        QCOMPARE(client.selected(),QString("other@example.org"));
        QCOMPARE(chatShown.count(),2);
        client.handleMedia({SFB_EV_CALL,other,nullptr,nullptr,nullptr,SFB_CALL_ENDED,0,reinterpret_cast<void *>(2)});
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_INCOMING,0,call});
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_ENDED,0,call});
        QCOMPARE(client.messagesFor(id).last().toMap()["text"].toString(),QString("Missed call"));
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_OUTGOING,0,call});
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_ACTIVE,0,call});
        client.handleMedia({SFB_EV_CALL,peer,nullptr,nullptr,nullptr,SFB_CALL_ENDED,0,call});
        QVERIFY(client.messagesFor(id).last().toMap()["text"].toString().startsWith("Call ended, 0:"));
        QVERIFY(client.recentCalls.at(0).toMap().contains("duration"));
        QVERIFY(!client.recentCalls.at(1).toMap().contains("duration"));   // the missed one
#endif
        constexpr qint64 ended=29958050LL*60+40;
        QVariantMap old={{"notice",true},{"date",ended*1000},{"text","Звонок завершён, 29958050:40"}};
        auto valid=old;
        valid["text"]="Звонок завершён, 0:10";
        QVERIFY(Client::repairCallNotice(old));
        QCOMPARE(old["text"].toString(),QString("Call ended"));
        QVERIFY(!Client::repairCallNotice(old));
        QVERIFY(!Client::repairCallNotice(valid));
    }

    // Older logs have no durations: they are taken from the notices in the chats.
    void durationsOfOlderCalls()
    {
        Client client;
        const auto notice=[](qint64 at,const char *text){ return QVariantMap{{"notice",true},{"date",at*1000},{"text",text}}; };
        client.peers["anna@example.org"].items={notice(100210,"Call ended, 3:20"),notice(200075,"Звонок завершён, 1:05"),
                                              notice(300020,"Call ended, 0:10"),notice(300050,"Call ended, 0:10")};
        const QString conference="owner@example.org;gruu;opaque=app:conf:audio-video:id:abc";
        client.peers["past:1"].conferenceKey=Calendar::conferenceKey(conference);
        client.peers["past:1"].items={notice(504000,"Call ended, 66:40")};
        const auto call=[](const QString &uri,qint64 start){ return QVariantMap{{"uri",uri},{"start",start},{"kind","outgoing"}}; };
        client.recentCalls={call(conference,499998),call("anna@example.org",400000),call("anna@example.org",300000),
                            call("anna@example.org",200000),call("anna@example.org",100000)};
        QVERIFY(client.recoverCallDurations());
        const auto length=[&](int i){ return client.recentCalls.at(i).toMap().value("duration"); };
        QCOMPARE(length(0).toInt(),4000);
        QVERIFY(!length(1).isValid());   // no notice
        QVERIFY(!length(2).isValid());   // two notices fit
        QCOMPARE(length(3).toInt(),65);
        QCOMPARE(length(4).toInt(),200);
        QVERIFY(!client.recoverCallDurations());
    }

    void undeliveredToOfflinePerson()
    {
        Client client;
        client.mode="online";
        const QString id="bob@example.org";
        client.peers[id].name="Bob";
        client.append(id,"Привет",true,{},"pending");
        sfb_event error{};
        error.kind=SFB_EV_MESSAGE_ERROR; error.a="sip:bob@example.org";
        error.b="The message for sip:bob@example.org was not delivered: the person is offline";
        const auto number=[&](int i){ return client.peers[id].items.at(i).toMap()["date"].toLongLong(); };
        error.n2=number(0);
        client.handle(error);
        // No line about it in the chat: the message itself is marked.
        QCOMPARE(client.messagesFor(id).size(),1);
        auto row=client.messagesFor(id).last().toMap();
        QCOMPARE(row["receipt"].toString(),QString("failed"));
        QCOMPARE(client.shown(row["failure"].toString()),QString("Сообщение для sip:bob@example.org не доставлено: собеседник не в сети"));
        // Other reasons still get their line.
        client.append(id,"Ещё",true,{},"pending");
        error.b="The message for sip:bob@example.org was not delivered: the service is unavailable";
        error.n2=number(1);
        client.handle(error);
        QCOMPARE(client.messagesFor(id).size(),3);
        QCOMPARE(client.messagesFor(id).last().toMap()["receipt"].toString(),QString("error"));
        // Sent again: the failed one goes, the text comes back at the end.
        client.offlineDemo=true;
        client.resend(id,row["date"].toLongLong());
        const auto rows=client.messagesFor(id);
        QCOMPARE(rows.size(),4);
        QCOMPARE(rows.at(0).toMap()["text"].toString(),QString("Ещё"));
        QCOMPARE(rows.at(2).toMap()["text"].toString(),QString("Привет"));
        QCOMPARE(rows.at(2).toMap()["receipt"].toString(),QString("ok"));
    }

    // Each answer marks the message it names, not the oldest one waiting.
    void messageFates()
    {
        Client client;
        client.mode="online";
        const QString id="bob@example.org";
        client.peers[id].name="Bob";
        for (int i=0;i<3;++i) {
            client.append(id,"Да",true,{},"pending");
            auto m=client.peers[id].items[i].toMap(); m["date"]=1001+i; client.peers[id].items[i]=m;
        }
        const auto fate=[&](int i){ return client.messagesFor(id).at(i).toMap()["receipt"].toString(); };
        const auto tell=[&](sfb_event_kind kind,int number,const char *text=nullptr){
            sfb_event event{};
            event.kind=kind; event.a="sip:Bob@example.org"; event.b=text; event.n2=number;
            client.handle(event);
        };
        const char *offline="The message for Bob was not delivered: the person is offline";
        tell(SFB_EV_IM_ACCEPTED,1002);                 // the second one is answered first
        QCOMPARE(fate(0),QString("pending"));
        QCOMPARE(fate(1),QString("ok"));
        tell(SFB_EV_MESSAGE_ERROR,1001,offline);
        QCOMPARE(fate(0),QString("failed"));
        QCOMPARE(fate(1),QString("ok"));
        QCOMPARE(fate(2),QString("pending"));
        // No answer is not a failure, and a late answer still counts.
        tell(SFB_EV_IM_UNCONFIRMED,1003);
        QCOMPARE(fate(2),QString("unknown"));
        QVERIFY(!client.error().isEmpty());
        client.resend(id,1003);                        // only a failed one can be sent again
        QCOMPARE(client.messagesFor(id).size(),3);
        tell(SFB_EV_IM_ACCEPTED,1003);
        QCOMPARE(fate(2),QString("ok"));
        QVERIFY(client.error().isEmpty());
        // What is known stays.
        tell(SFB_EV_IM_UNCONFIRMED,1003);
        tell(SFB_EV_MESSAGE_ERROR,1003,offline);
        QCOMPARE(fate(2),QString("ok"));
        // An error that is not about a message is a line of its own.
        client.append(id,"Ещё",true,{},"pending");
        tell(SFB_EV_MESSAGE_ERROR,0,"Failed to invite Bob");
        QCOMPARE(fate(3),QString("pending"));
        QCOMPARE(fate(4),QString("error"));
    }

    void conversationsStayInHistory()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        Client client;
        client.user="rooms@example.org";
        client.loadHistory(); // finds where the history of this account is kept
        const auto path=client.historyFile;
        auto *handle=reinterpret_cast<void *>(0x7);
        const char *focus="conf:sip:rooms@example.org;gruu;opaque=app:conf:focus:id:ONE";
        const char *focus2="conf:sip:rooms@example.org;gruu;opaque=app:conf:focus:id:TWO";
        client.handleExtra({SFB_EV_CHAT_OPEN,"Беседа · Анна",nullptr,focus,nullptr,2,0,handle});
        client.handleExtra({SFB_EV_CHAT_MEMBER,"sip:anna@example.org",nullptr,nullptr,nullptr,1,0,handle});
        client.peers["chat:7"].memberNames["anna@example.org"]="Анна Белова";
        client.append("chat:7","Call ended, 0:40",false,{},"notice");
        client.handleExtra({SFB_EV_CHAT_CLOSED,nullptr,nullptr,nullptr,nullptr,0,0,handle});
        // A rejoined conversation goes on, a new one with the same handle does not get its messages.
        client.handleExtra({SFB_EV_CHAT_OPEN,"Беседа · Анна",nullptr,nullptr,nullptr,0,0,handle});
        QCOMPARE(client.messagesFor("chat:7").size(),1);
        client.handleExtra({SFB_EV_CHAT_CLOSED,nullptr,nullptr,nullptr,nullptr,0,0,handle});
        client.handleExtra({SFB_EV_CHAT_OPEN,"Беседа · Ира",nullptr,focus2,nullptr,2,0,handle});
        QCOMPARE(client.messagesFor("chat:7").size(),0);
        QCOMPARE(client.selected(),QString("chat:7"));
        client.append("chat:7","Привет",false);
        client.saveHistory();
        client.persist.stop();

        Client next;
        next.user="rooms@example.org";
        next.loadHistory();
        QStringList names;
        QString past;
        for (auto it=next.peers.cbegin();it!=next.peers.cend();++it) {
            QVERIFY(it.key().startsWith("past:"));
            QVERIFY(it->multi && it->meeting && !it->chat);
            QCOMPARE(it->items.size(),1);
            names << it->name;
            if (it->name.endsWith("Анна")) {
                past=it.key();
                QVERIFY(it->members.contains("anna@example.org"));
                QCOMPARE(next.memberTitles(*it),QStringList{"Анна Белова"});
                QCOMPARE(it->conferenceKey,QString("rooms@example.org/one"));
                QCOMPARE(it->focus,QString::fromUtf8(focus));
            }
        }
        names.sort();
        QCOMPARE(names,QStringList({"Беседа · Анна","Беседа · Ира"}));
        QCOMPARE(next.people().size(),2);
        QVERIFY(!next.personFor(past)["live"].toBool());
        // The key stays the same from now on, and a deleted conversation is gone.
        next.saveHistory();
        next.contact("delete",past,{});
        QVERIFY(!next.peers.contains(past));
        next.persist.stop();
        Client last;
        last.user="rooms@example.org";
        last.loadHistory();
        QCOMPARE(last.peers.size(),1);
        QCOMPARE(last.peers.firstKey(),next.peers.firstKey());
        last.persist.stop();
        // Clients save when they go: nothing is to be left for the next run.
        for (auto *one:{&client,&next,&last}) one->historyFile.clear();
        QVERIFY(QFile::remove(path));
    }

    void undeliveredLinesLeaveHistory()
    {
        // Older builds put "not delivered: offline" in the chat as a line of its own.
        Client client;
        client.user="history@example.org";
        client.loadHistory(); // finds where the history of this account is kept
        const QVariantList items{
            QVariantMap{{"text","Привет"},{"mine",true},{"receipt","failed"},{"date",1000}},
            QVariantMap{{"text","Сообщение для Дрюпин Иван не доставлено: собеседник не в сети"},{"notice",true},{"receipt","error"},{"date",1001}},
            QVariantMap{{"text","Ответ"},{"mine",false},{"date",1002}},
            QVariantMap{{"text","Сообщение для Дрюпин Иван не доставлено: служба недоступна"},{"notice",true},{"receipt","error"},{"date",1003}},
        };
        QFile file(client.historyFile);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument::fromVariant(QVariantMap{{"threads",QVariantMap{{"ivan@example.org",QVariantMap{{"items",items},{"name","\nДрюпин Иван"}}}}}}).toJson());
        file.close();
        client.loadHistory();
        const auto rows=client.messagesFor("ivan@example.org");
        QCOMPARE(client.peers["ivan@example.org"].name,QString("Дрюпин Иван"));
        QCOMPARE(rows.size(),3);
        QCOMPARE(rows.at(0).toMap()["receipt"].toString(),QString("failed"));
        QCOMPARE(rows.at(0).toMap()["failure"].toString(),QString("Сообщение для Дрюпин Иван не доставлено: собеседник не в сети"));
        QCOMPARE(rows.at(1).toMap()["text"].toString(),QString("Ответ"));
        QCOMPARE(rows.at(2).toMap()["receipt"].toString(),QString("error"));
        client.persist.stop();
        QFile::remove(file.fileName());
    }

    void callSoundFollowsCallPhase()
    {
        Client client;
        using Tone=Client::CallTone;
        client.mode="online";
        QCOMPARE(client.callTone(),Tone::Silent);
        client.calls["out"]={{"state",SFB_CALL_OUTGOING}};
        QCOMPARE(client.callTone(),Tone::Ringback);
        client.calls["in"]={{"state",SFB_CALL_INCOMING}};
        QCOMPARE(client.callTone(),Tone::Incoming);
        client.calls["in"]["state"]=SFB_CALL_CONNECTING;
        QCOMPARE(client.callTone(),Tone::Ringback);
        client.calls["out"]["ending"]=true;
        QCOMPARE(client.callTone(),Tone::Silent);
        client.calls["in"]["state"]=SFB_CALL_ACTIVE;
        client.calls["screen"]={{"state",SFB_CALL_INCOMING},{"screen",true}};
        QCOMPARE(client.callTone(),Tone::Silent);
        client.calls["out"]={{"state",SFB_CALL_ERROR}};
        QCOMPARE(client.callTone(),Tone::Silent);
        client.calls["in"]["state"]=SFB_CALL_INCOMING;
        client.mode="retry";
        QCOMPARE(client.callTone(),Tone::Silent);
    }

    void firstSignInIsTriedAgain()
    {
        Client client;
        const auto fails=[&](int why) {
            sfb_event e{};
            e.kind=SFB_EV_CONNECTION_ERROR; e.a="Read error"; e.n1=why;
            client.handle(e);
        };
        const auto begin=[&]{ client.mode="connecting"; client.profile="me@example.org"; client.credential="local-test-password"; };
        begin();
        for (int i=1;i<=2;++i) {
            fails(0);
            QCOMPARE(client.state(),QString("connecting"));
            QVERIFY(client.error().isEmpty());
            QCOMPARE(client.credential,QByteArray("local-test-password"));
            QCOMPARE(client.reconnect.interval(),i*1000);
            client.reconnect.stop();
        }
        fails(0);
        QCOMPARE(client.state(),QString("login"));
        QVERIFY(!client.error().isEmpty());
        QVERIFY(client.credential.isEmpty());
        // A rejected password is told at once: a repeated one may lock the account.
        begin();
        fails(1);
        QCOMPARE(client.state(),QString("login"));
        QVERIFY(!client.reconnect.isActive());
        // With a Kerberos ticket there is no password, and the network fails the same way.
        begin();
        client.credential.clear(); client.kerberos=true;
        fails(0);
        QCOMPARE(client.state(),QString("connecting"));
        client.reconnect.stop();
        client.reset();
        QVERIFY(!client.kerberos);
    }

    void browserSignIn()
    {
        // The page of the organization and its answer.
        SignIn signIn;
        QUrl page("https://sts.example.org/adfs/oauth2/authorize?wa=1");
        QUrl shown;
        QStringList done, failures;
        connect(&signIn,&SignIn::showPage,this,[&](const QUrl &address){ shown=address; });
        connect(&signIn,&SignIn::done,this,[&](const QString &resource){ done<<resource; });
        connect(&signIn,&SignIn::failed,this,[&](const QString &reason,bool,bool){ failures<<reason; });
        signIn.start(page,"https://web.example.org/","anna+1@example.org","own-application");
        QVERIFY(signIn.busy() && shown.isValid());
        const QUrlQuery asked(shown);
        QCOMPARE(shown.host(),QString("sts.example.org"));
        QCOMPARE(asked.queryItemValue("wa"),QString("1"));
        QCOMPARE(asked.queryItemValue("client_id"),QString("own-application"));
        QCOMPARE(asked.queryItemValue("resource",QUrl::FullyDecoded),QString("https://web.example.org/"));
        QVERIFY(shown.query(QUrl::FullyEncoded).contains("anna%2B1"));
        QCOMPARE(asked.queryItemValue("code_challenge").toLatin1(),
            QCryptographicHash::hash(signIn.verifier,QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals));
        QTcpSocket stranger;
        stranger.connectToHost(QHostAddress::LocalHost,SignIn::answerPort);
        stranger.write("GET /?code=stolen&state=wrong HTTP/1.1\r\nHost: localhost\r\n\r\n");
        QTRY_COMPARE(stranger.state(),QAbstractSocket::UnconnectedState);
        QVERIFY(stranger.readAll().startsWith("HTTP/1.1 404"));
        QVERIFY(signIn.busy() && failures.isEmpty());
        // The page says no, in words of its own.
        QTcpSocket refusal;
        refusal.connectToHost(QHostAddress::LocalHost,SignIn::answerPort);
        refusal.write("GET /?error=server_error&error_description=No+<b>second</b>+factor&state="+signIn.state+" HTTP/1.1\r\nHost: localhost\r\n\r\n");
        QTRY_COMPARE(failures.size(),1);
        QCOMPARE(failures.first(),QString("No &lt;b&gt;second&lt;/b&gt; factor"));
        QVERIFY(!signIn.busy() && !signIn.server);
        failures.clear();
        // Only an encrypted page is opened.
        shown.clear();
        signIn.start(QUrl("http://sts.example.org/adfs/oauth2/authorize"),"https://web.example.org/","a@example.org","own");
        QVERIFY(shown.isEmpty() && failures.size()==1);
        // Without an application ID a window of ours is needed.
        failures.clear();
        signIn.ownPage=false;
        signIn.start(page,"https://web.example.org/","a@example.org",{});
        QVERIFY(shown.isEmpty() && failures.size()==1);
        QVERIFY(done.isEmpty() && signIn.tokens().isEmpty());
        signIn.given["https://web.example.org/"]={{"secret",QDateTime::currentSecsSinceEpoch()+60},QDateTime::currentSecsSinceEpoch()};
        signIn.given["https://old.example.org/"]={{"secret",QDateTime::currentSecsSinceEpoch()-1},0};
        QCOMPARE(signIn.tokens().keys(),QStringList{"https://web.example.org/"});
        QVERIFY(signIn.fresh("https://web.example.org/") && !signIn.fresh("https://old.example.org/"));
        signIn.clear();
        QVERIFY(signIn.tokens().isEmpty());
    }

    void browserTokens()
    {
        // The code becomes a token, and then the refresh token does: ADFS is a server here.
        QTcpServer sts;
        QVERIFY(sts.listen(QHostAddress::LocalHost));
        QList<QByteArray> asked;
        QByteArray reply;
        int status=200;
        connect(&sts,&QTcpServer::newConnection,this,[&]{
            auto socket=sts.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,this,[&,socket]{
                const auto text=socket->property("text").toByteArray()+socket->readAll();
                socket->setProperty("text",text);
                const auto end=text.indexOf("\r\n\r\n");
                static const QRegularExpression length("content-length: (\\d+)",QRegularExpression::CaseInsensitiveOption);
                if (end<0 || text.size()<end+4+length.match(text).captured(1).toInt()) return;
                asked<<text.left(text.indexOf(' ',5))+"?"+text.mid(end+4);
                socket->write("HTTP/1.1 "+QByteArray::number(status)+" X\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                    +QByteArray::number(reply.size())+"\r\n\r\n"+reply);
                socket->disconnectFromHost();
            });
        });
        struct Here : QNetworkAccessManager {
            quint16 port;
            QNetworkReply *createRequest(Operation op,const QNetworkRequest &request,QIODevice *data) override {
                auto here=request;
                auto url=request.url();
                if (url.scheme()!="https" || url.host()!="sts.example.org") qFatal("a token asked for elsewhere");
                url.setScheme("http"); url.setHost("127.0.0.1"); url.setPort(port);
                here.setUrl(url);
                return QNetworkAccessManager::createRequest(op,here,data);
            }
        } here;
        here.port=sts.serverPort();
        SignIn signIn;
        signIn.net=&here;
        const QUrl page("https://sts.example.org/adfs/oauth2/authorize");
        const QString web("https://web.example.org/");
        int pages=0;
        QStringList done, failures;
        connect(&signIn,&SignIn::showPage,this,[&]{ ++pages; });
        connect(&signIn,&SignIn::done,this,[&](const QString &resource){ done<<resource; });
        connect(&signIn,&SignIn::failed,this,[&](const QString &reason,bool,bool){ failures<<reason; });
        signIn.start(page,web,"a@example.org","own");
        QCOMPARE(pages,1);
        const auto verifier=signIn.verifier;
        reply=R"({"access_token":"first","refresh_token":"later","expires_in":"3600"})";
        signIn.answered(QUrl("http://localhost:47815/?code=a%2Bb&state="+QString(signIn.state)));
        QTRY_COMPARE(done,QStringList{web});
        QCOMPARE(signIn.tokens().value(web).value,QByteArray("first"));
        QVERIFY(!signIn.busy());
        QVERIFY(asked[0].startsWith("POST /adfs/oauth2/token?"));
        for (const QByteArray &part:{QByteArray("grant_type=authorization_code"),QByteArray("code=a%2Bb"),"code_verifier="+verifier,
                                     QByteArray("client_id=own"),QByteArray("resource=https%3A%2F%2Fweb.example.org%2F")})
            QVERIFY2(asked[0].contains(part),part);
        // The next one needs nobody.
        reply=R"({"access_token":"second","expires_in":60})";
        signIn.start(page,"https://pool.example.org/","a@example.org","own");
        QTRY_COMPARE(done.size(),2);
        QCOMPARE(pages,1);
        QVERIFY(asked[1].contains("grant_type=refresh_token") && asked[1].contains("refresh_token=later"));
        QCOMPARE(signIn.refreshToken(),QByteArray("later"));
        // Too old: the page again. A server that is out of order: the token stays.
        status=503; reply.clear();
        signIn.start(page,web,"a@example.org","own");
        QTRY_COMPARE(failures.size(),1);
        QCOMPARE(signIn.refreshToken(),QByteArray("later"));
        status=400; reply=R"({"error":"invalid_grant","error_description":"expired"})";
        signIn.start(page,web,"a@example.org","own");
        QTRY_COMPARE(pages,2);
        QVERIFY(signIn.busy() && signIn.refreshToken().isEmpty());
    }

    void browserSignInOfClient()
    {
        Client client;
        const auto needed=[&] {
            sfb_event e{};
            e.kind=SFB_EV_SIGN_IN; e.a="https://sts.example.org/adfs/oauth2/authorize"; e.b="https://web.example.org/";
            client.handle(e);
        };
        client.mode="connecting"; client.profile="me@example.org";
        needed();
        QVERIFY(!client.pageSignIn.busy());   // not asked for: nothing opens by itself
        client.browser=true;
        // The server does not like the token it was given: no endless circle.
        client.pageSignIn.given["https://web.example.org/"]={{"secret",QDateTime::currentSecsSinceEpoch()+60},QDateTime::currentSecsSinceEpoch()};
        needed();
        QCOMPARE(client.state(),QString("login"));
        QCOMPARE(client.error(),QString("Сервер не принял вход через браузер"));
        QVERIFY(!client.browser && client.pageSignIn.tokens().isEmpty());
        // The user closed the page: back to the sign-in page without a complaint.
        client.dismiss();
        client.mode="connecting"; client.browser=true;
        client.pageFailed("cancelled",true,false);
        QCOMPARE(client.state(),QString("login"));
        QVERIFY(client.error().isEmpty());
        // A lost network after a good sign-in is waited out.
        client.mode="retry"; client.browser=client.wasOnline=true;
        client.pageFailed("network",false,true);
        QCOMPARE(client.state(),QString("retry"));
        QVERIFY(client.reconnect.isActive());
    }

#ifdef SFB_QT_MAC
    void screenIsControlled()
    {
        // The picture is 1000x500 in a square of 400: bands of 100 above and below.
        QQuickWindow window;
        window.resize(400,400);
        VideoSurface surface(window.contentItem());
        surface.setSize({400,400});
        surface.setProperty("picture",QSize(1000,500));
        QSignalSpy input(&surface,&VideoSurface::input);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto taken=[&]{
            QStringList all;
            for (const auto &one:input) {
                QStringList n;
                for (const auto &value:one) n << value.toString();
                all << n.join(',');
            }
            input.clear();
            return all.join(' ');
        };
        QTest::mouseClick(&window,Qt::LeftButton,{},{200,200});
        QTest::keyClick(&window,Qt::Key_A);
        QCOMPARE(taken(),QString());
        surface.setControlling(true);
        QTest::mousePress(&window,Qt::LeftButton,{},{200,50});   // a band
        QTest::mouseRelease(&window,Qt::LeftButton,{},{200,50});
        input.clear();
        QVERIFY(!surface.hasActiveFocus());
        QTest::mousePress(&window,Qt::RightButton,{},{200,200});
        QVERIFY(surface.hasActiveFocus());
        QVERIFY(taken().contains("2,500,250,1"));
        QTest::mouseMove(&window,{200,390});                      // dragged off the picture
        QVERIFY(taken().contains("0,500,499,0"));
        QTest::mouseRelease(&window,Qt::RightButton,{},{200,200});
        QVERIFY(taken().contains("2,500,250,0"));
        const auto key=[&](QEvent::Type type,int code,quint32 native) {
            QKeyEvent e(type,code,{},0,native,0);
            QCoreApplication::sendEvent(&surface,&e);
        };
        input.clear();
        key(QEvent::KeyPress,Qt::Key_Control,0x37);
        key(QEvent::KeyPress,Qt::Key_C,8);
        key(QEvent::KeyRelease,Qt::Key_Control,0x37);             // C is let go with it
        QCOMPARE(taken(),QString("6,55,0,1 6,8,0,1 6,55,0,0 7,0,0,1"));
        QKeyEvent shortcut(QEvent::ShortcutOverride,Qt::Key_W,Qt::ControlModifier);
        shortcut.ignore();
        QCoreApplication::sendEvent(&surface,&shortcut);
        QVERIFY(shortcut.isAccepted());
        for (int i=0;i<3;++i) {
            QWheelEvent wheel(QPointF(200,200),QPointF(200,200),{},QPoint(0,-50),{},{},Qt::NoScrollPhase,false);
            QCoreApplication::sendEvent(&surface,&wheel);
        }
        QCOMPARE(taken(),QString("4,500,250,-120"));
        surface.setControlling(false);
        QCOMPARE(taken(),QString("7,0,0,0"));
        key(QEvent::KeyPress,Qt::Key_C,8);
        QCOMPARE(taken(),QString());
    }

    void controlOfTheScreenIsTold()
    {
        Client client;
        client.mode="online"; client.user="me@example.org";
        auto call=reinterpret_cast<void*>(quintptr(0x77));
        const auto told=[&](int state) {
            sfb_event e{};
            e.kind=SFB_EV_CALL_CONTROL; e.ptr=call; e.n1=state; e.n2=qint64(1000)<<16|600;
            client.handle(e);
        };
        told(SFB_CONTROL_AVAILABLE);
        QVERIFY(client.calls.isEmpty());   // not a call of ours
        client.calls["77"]={{"key","77"},{"screen",true},{"incoming",true},{"state",4}};
        auto &c=client.calls["77"];
        told(SFB_CONTROL_AVAILABLE);
        QCOMPARE(c["control"].toInt(),int(SFB_CONTROL_AVAILABLE));
        QCOMPARE(c["picture"].toSize(),QSize(1000,600));
        told(SFB_CONTROL_REQUESTED);
        told(SFB_CONTROL_REFUSED);
        told(SFB_CONTROL_AVAILABLE);
        QCOMPARE(c["control"].toInt(),int(SFB_CONTROL_AVAILABLE));
        QVERIFY(c["controlRefused"].toBool());
        told(SFB_CONTROL_REQUESTED);
        QVERIFY(!c.contains("controlRefused"));
        told(SFB_CONTROL_GRANTED);
        QCOMPARE(c["control"].toInt(),int(SFB_CONTROL_GRANTED));
        // Our own screen: the user is told who asks, once.
        client.peers["ann@example.org"].name="Ann";
        client.calls["77"]={{"key","77"},{"uri","ann@example.org"},{"screen",true},{"incoming",false},{"state",4}};
        QSignalSpy notified(&client,&Client::notification);
        told(SFB_CONTROL_AVAILABLE);
        QCOMPARE(notified.size(),0);
        told(SFB_CONTROL_REQUESTED);
        QCOMPARE(notified.size(),1);
        QVERIFY(notified[0][1].toString().startsWith("Ann "));
        told(SFB_CONTROL_GRANTED);
        QCOMPARE(notified.size(),1);
        QCOMPARE(client.calls["77"]["control"].toInt(),int(SFB_CONTROL_GRANTED));
    }
#endif

    void reconnectKeepsTrying()
    {
        Client client;
        client.mode="online"; client.wasOnline=true; client.user="me@example.org";
        client.ownStatus=6; client.ownNote="Совещание";
        client.lost("Read error");
        QCOMPARE(client.mode,QString("retry"));
        QCOMPARE(client.resumeStatus,6);
        // A long outage: never back to the sign-in screen, at most a minute between tries.
        for (int i=0;i<12;++i) client.lost("Сервер не отвечает");
        QCOMPARE(client.mode,QString("retry"));
        QCOMPARE(client.reconnect.interval(),60000);
        // Signed in again: the server starts as available, the user's own status comes back.
        client.mode="online";
        sfb_event status{};
        status.kind=SFB_EV_SELF_STATUS; status.a=""; status.n1=1;
        client.handle(status);
        QCOMPARE(client.ownStatus,6);
        QCOMPARE(client.ownNote,QString("Совещание"));
        QCOMPARE(client.resumeStatus,0);
        // Dropped during a call: "on the phone" is not a status the user can
        // publish (SIPE sends it as "Appear offline"), so they come back available.
        client.mode="online"; client.attempts=0;
        client.ownStatus=12; client.ownNote="";
        client.lost("Read error");
        QCOMPARE(client.resumeStatus,1);
        QCOMPARE(Client::publishableStatus(13),1);
        QCOMPARE(Client::publishableStatus(14),4);
        QCOMPARE(Client::publishableStatus(11),11);
        client.resumeStatus=0;
        // A rejected password does not fix itself: give up after a few tries.
        client.attempts=0;
        for (int i=0;i<7 && client.mode!="login";++i) client.lost("Ошибка входа",false);
        QCOMPARE(client.mode,QString("login"));
        client.reconnect.stop();
    }

    void automaticFileReceipt()
    {
        constexpr qint64 limit=100*1024*1024;
        QVERIFY(FilePolicy::acceptsAutomatically(true,1));
        QVERIFY(FilePolicy::acceptsAutomatically(true,limit));
        QVERIFY(!FilePolicy::acceptsAutomatically(true,limit+1));
        QVERIFY(!FilePolicy::acceptsAutomatically(true,0));
        QVERIFY(!FilePolicy::acceptsAutomatically(true,-1));
        QVERIFY(!FilePolicy::acceptsAutomatically(false,1));
    }

    void readMarksAndFormatting()
    {
        Client client;
        client.mode="online";
        const QString id="bob@example.org";
        client.peers[id].name="Bob";
        client.append(id,"Первое",true,{},"ok");
        client.append(id,"Второе",true,{},"pending");
        // Typing counts as having read what was delivered; the pending one waits.
        sfb_event typing{};
        typing.kind=SFB_EV_TYPING; typing.a="sip:bob@example.org"; typing.n1=1;
        client.handle(typing);
        QVERIFY(client.messagesFor(id).at(0).toMap()["read"].toBool());
        QVERIFY(!client.messagesFor(id).at(1).toMap()["read"].toBool());
        auto rows=client.peers[id].items;
        auto second=rows[1].toMap(); second["receipt"]="ok"; client.peers[id].items[1]=second;
        // An answer: the rest is read too, and its bold and italic come as marks.
        sfb_event im{};
        im.kind=SFB_EV_IM; im.a="sip:bob@example.org"; im.b="Да, отлично";
        im.c="<span style=\"font-family:Segoe UI\">Да, <span style=\"font-weight:bold\">отлично</span> <i>и быстро </i>&amp; так</span>";
        client.handle(im);
        QVERIFY(client.messagesFor(id).at(1).toMap()["read"].toBool());
        QCOMPARE(client.messagesFor(id).last().toMap()["text"].toString(),QString("Да, *отлично* _и быстро_ & так"));
        QCOMPARE(Client::markedText("<b>Жирно</b><br><b><i>оба</i></b>","x"),QString("*Жирно*\n*_оба_*"));
        QCOMPARE(Client::markedText("<u>под</u> <s>было</s> <span style=\"text-decoration: underline line-through\">всё</span>","x"),
                 QString("__под__ ~было~ ~__всё__~"));
        QCOMPARE(Client::markedText("<span style=\"color:red\">просто</span>","просто"),QString("просто"));
        // A read receipt from BizLink: read up to the message it names, the newer one waits.
        client.append(id,"Третье\nсообщение",true,{},"pending");
        client.append(id,"Четвёртое",true,{},"ok");
        QCOMPARE(Client::readMark("Третье\r\n сообщение"),Client::readMark("Третье\nсообщение"));
        const auto mark=Client::readMark("Третье сообщение").toUtf8();
        sfb_event read{};
        read.kind=SFB_EV_READ; read.a="sip:bob@example.org"; read.b=mark.constData();
        client.handle(read);
        const auto after=client.messagesFor(id);
        QVERIFY(after.at(after.size()-2).toMap()["receiptRead"].toBool());
        QCOMPARE(after.at(after.size()-2).toMap()["receipt"].toString(),QString("ok"));
        QVERIFY(!after.last().toMap()["read"].toBool());
        QVERIFY(after.at(1).toMap()["receiptRead"].toBool());
        // The client the person writes from: BizLink until another one is seen.
        const auto badge=[&]{ return client.info(id,client.peers[id]).value("bizlink").toBool(); };
        QVERIFY(!badge());
        sfb_event agent{};
        agent.kind=SFB_EV_CLIENT; agent.a="sip:Bob@example.org"; agent.n1=1;
        client.handle(agent);
        QVERIFY(badge());
        const auto skywork=[&]{ return client.info(id,client.peers[id]).value("skywork").toBool(); };
        QVERIFY(!skywork());
        agent.n1=2;                               // one badge at a time
        client.handle(agent);
        QVERIFY(skywork() && !badge());
        agent.n1=3; agent.n2=1;                   // the status does not outweigh the client's own word
        client.handle(agent);
        QVERIFY(skywork());
        client.skyworkUsers.clear();
        client.handle(agent);
        QVERIFY(client.skypeUsers.contains(id));
        agent.n2=0;
        const auto unknown=[&](const QString &who){ return client.info(who,client.peers.value(who)).value("unknownClient").toBool(); };
        QVERIFY(!unknown(id));
        QVERIFY(unknown("stranger@example.org"));
        QVERIFY(!unknown(client.user) && !unknown("room@example.org;opaque=app:conf"));
        const auto skype=[&]{ return client.info(id,client.peers[id]).value("skype").toBool(); };
        agent.n1=3;
        client.handle(agent);
        QVERIFY(skype() && !badge() && !skywork());
        agent.n1=0;
        client.handle(agent);
        QVERIFY(!badge() && !skywork() && !skype() && unknown(id));
        // Contacts online are asked for their client, once each; not strangers, not those offline or known.
        QCOMPARE(client.nextProbe(),QString());
        client.peers[id].groups.insert("Team");
        QCOMPARE(client.nextProbe(),QString());   // no status yet
        sfb_event status{};
        status.kind=SFB_EV_BUDDY_STATUS; status.a="sip:bob@example.org"; status.n1=11;
        client.handle(status);
        QCOMPARE(client.nextProbe(),QString());
        status.n1=1;
        client.handle(status);
        QVERIFY(client.probing.isActive());
        QCOMPARE(client.nextProbe(),id);
        for (auto *known:{&client.bizlinkUsers,&client.skyworkUsers,&client.skypeUsers}) {
            *known={id};                          // may have changed it since
            QCOMPARE(client.nextProbe(),id);
            client.peers["yan@example.org"].status=1;
            client.peers["yan@example.org"].groups={"Team"};
            QCOMPARE(client.nextProbe(),QString("yan@example.org"));   // the unknown go first
            client.peers.remove("yan@example.org");
            known->clear();
        }
        client.probed.insert(id);
        QCOMPARE(client.nextProbe(),QString());
        // BizLink is silent now, and the status is of Skype on a computer: moved to Skype.
        const auto mode=client.mode;
        client.mode="online";
        const auto says=[&](int kind,int guess) { agent.n1=kind; agent.n2=guess; client.handle(agent); };
        says(1,0);
        client.answered.clear();                  // as probe() does
        says(3,1);
        QVERIFY(badge());                         // no answer yet, but there may be one
        client.probeUnanswered(id);
        QVERIFY(skype() && !badge());
        says(1,0);                                // a late answer
        QVERIFY(badge());
        client.probeUnanswered(id);               // it did answer
        QVERIFY(badge());
        client.answered.clear();
        status.n1=11;                             // the status of Skype is gone with it
        client.handle(status);
        status.n1=1;
        client.handle(status);
        client.probeUnanswered(id);
        QVERIFY(badge());                         // silence alone tells nothing
        says(3,1);
        QVERIFY(skype());                         // the status came after the silence
        client.probeUnanswered(id);
        client.mode="retry";
        client.probeUnanswered(id);
        QVERIFY(!client.probed.contains(id));     // asked again when the connection is back
        client.mode=mode;
        client.probed.insert(id);
        // BizLink on a computer and Skype on a phone: the server lets the first of them answer.
        sfb_event device{};
        device.kind=SFB_EV_BUDDY_INFO; device.a="sip:bob@example.org"; device.b="on_mobile"; device.c="";
        device.n1=1;                              // the status names no device: not of Skype
        client.handle(device);
        says(1,0);
        says(3,2);
        QVERIFY(badge());
        QVERIFY(!client.askedAgain.contains(id));
        says(0,0);
        for (int i=0;i<9;++i) says(3,2);
        QVERIFY(skype());
        QCOMPARE(client.askedAgain.value(id),5);  // asked again, but not for ever
        says(1,0);
        QVERIFY(badge());
        device.c="1"; device.n1=0;                // the phone alone
        client.handle(device);
        says(3,2);
        QVERIFY(skype() && !client.noDevice.contains(id));
        client.askedAgain.clear();
        says(0,0);
        // The search for the next one is quick in a long list.
        const auto before=client.peers;
        for (int i=0;i<5000;++i) {
            const auto who=QString("p%1@example.org").arg(i);
            client.peers[who].status=1;
            client.peers[who].groups={"Team"};
            client.probed.insert(who);
        }
        QElapsedTimer spent;
        spent.start();
        for (int i=0;i<10;++i) QCOMPARE(client.nextProbe(),QString());
        qInfo("nextProbe, 5000 contacts: %.2f ms",spent.nsecsElapsed()/1e7);
        QVERIFY(spent.elapsed()<1000);
        client.peers=before;
        // People outside the contact list are asked for their status; contacts tell it themselves.
        QVERIFY(!client.strangers().contains(id));
        client.peers["zoe@example.org"].status=0;
        client.peers["found@example.org"].status=0;
        client.peers["room@example.org;opaque=app:conf"].status=0;
        client.directory={client.info("found@example.org",client.peers["found@example.org"])};
        client.active="zoe@example.org";
        QCOMPARE(client.strangers().mid(0,2),QStringList({"zoe@example.org","found@example.org"}));
        QVERIFY(!client.strangers().contains("room@example.org;opaque=app:conf"));
        // The answer reaches the search results and names a nameless person.
        status.a="sip:found@example.org"; status.n1=4;
        client.handle(status);
        const auto results=client.data().value("results").toList();
        QCOMPARE(results.size(),1);
        QCOMPARE(results.first().toMap()["status"].toInt(),4);
        sfb_event named{};
        named.kind=SFB_EV_BUDDY_INFO; named.a="sip:zoe@example.org"; named.b="display_name"; named.c="\nZoe Z";
        client.handle(named);
        QCOMPARE(client.peers["zoe@example.org"].name,QString("Zoe Z"));
        // A disabled account: said in words, no client to look for; a status takes it back.
        status.n1=11; client.handle(status);
        named.a="sip:found@example.org"; named.b="disabled"; named.c="1";
        client.handle(named);
        QVERIFY(client.info("found@example.org",client.peers["found@example.org"])["fields"].toMap().contains("disabled"));
        QVERIFY(!client.unknownClient("found@example.org",client.peers["found@example.org"]));
        status.n1=1; client.handle(status);
        QVERIFY(!client.peers["found@example.org"].fields.contains("disabled"));
        client.peers.remove("zoe@example.org"); client.peers.remove("found@example.org");
        client.peers.remove("room@example.org;opaque=app:conf");
        client.directory.clear(); client.active=id;
        // Reactions: mine waits for the confirmation, theirs finds the message by its text.
        {
            client.peers[id].items.clear();
            client.append(id,"Да",false); client.append(id,"Да",false); client.append(id,"Готово\nуже",true,{},"ok");
            for (int i=0;i<3;++i) { auto m=client.peers[id].items[i].toMap(); m["date"]=1000+i; client.peers[id].items[i]=m; }
            const auto at=[&](int i,const char *key){ return client.messagesFor(id).at(i).toMap()[key].toString(); };
            client.bizlinkUsers.clear();
            // Another client gets a message; here it is not shown, only the reaction with its fate.
            client.peers[id].unread=0;
            client.react(id,1000,"👍","> Bob:\n> Да\n\n👍");
            QCOMPARE(client.messagesFor(id).size(),3);
            QCOMPARE(client.peers[id].items.size(),4);
            QCOMPARE(at(0,"reaction"),QString("👍"));
            QCOMPARE(at(0,"reactionState"),QString("sending"));
            QVERIFY(client.info(id,client.peers[id])["preview"].toString().contains("Готово"));
            client.react(id,1000,"👍","> Bob:\n> Да\n\n👍");   // once is enough
            QCOMPARE(client.peers[id].items.size(),4);
            sfb_event fate{};
            fate.kind=SFB_EV_MESSAGE_ERROR; fate.a="sip:bob@example.org";
            fate.b="The message for bob@example.org was not delivered: the person is offline";
            fate.n2=client.peers[id].items.last().toMap()["date"].toLongLong();
            client.handle(fate);
            QCOMPARE(at(0,"reactionState"),QString("failed"));
            client.react(id,1000,"👍","> Bob:\n> Да\n\n👍");   // again, in place of the failed one
            QCOMPARE(client.peers[id].items.size(),4);
            QCOMPARE(at(0,"reactionState"),QString("sending"));
            fate.kind=SFB_EV_IM_ACCEPTED; fate.b="MESSAGE";
            fate.n2=client.peers[id].items.last().toMap()["date"].toLongLong();
            client.handle(fate);
            QCOMPARE(at(0,"reactionState"),QString("message"));
            client.peers[id].items.removeLast();
            { auto m=client.peers[id].items[0].toMap(); m.remove("reaction"); m.remove("reactionState"); client.peers[id].items[0]=m; }
            client.bizlinkUsers={id};
            client.react(id,1000,"👍");
            QCOMPARE(at(0,"reaction"),QString("👍"));
            QCOMPARE(at(1,"reaction"),QString());
            QCOMPARE(at(0,"reactionState"),QString("pending"));
            const auto target=Client::reactionTarget(client.peers[id].items,0);
            QCOMPARE(target,Client::readMark("Да")+":1:0");
            sfb_event event{};
            const auto say=[&](const QString &what,const char *emoji,bool confirm){
                const auto bytes=what.toUtf8();
                event.kind=SFB_EV_REACTION; event.a="sip:Bob@example.org"; event.b=bytes.constData(); event.c=emoji; event.n1=confirm;
                client.handle(event);
            };
            say(target,"❤️",true);                     // of an earlier choice
            QCOMPARE(at(0,"reactionState"),QString("pending"));
            say(target,"👍",true);
            QCOMPARE(at(0,"reactionState"),QString("ok"));
            client.react(id,1000,"");
            QCOMPARE(at(0,"reaction"),QString());
            QCOMPARE(at(0,"reactionState"),QString("pending"));
            // Bob reacts to my message, to his own first "Да", then takes it back.
            QSignalSpy told(&client,&Client::notification);
            client.focused=false;
            say(Client::readMark("Готово уже")+":0:0","🔥",false);
            QCOMPARE(at(2,"theirReaction"),QString("🔥"));
            QCOMPARE(told.size(),1);
            say(Client::readMark("Готово уже")+":0:0","🔥",false);
            QCOMPARE(told.size(),1);                   // sent again
            say(Client::readMark("Да")+":1:1","😂",false);
            QCOMPARE(at(0,"theirReaction"),QString("😂"));
            QCOMPARE(at(1,"theirReaction"),QString());
            say(Client::readMark("Готово уже")+":0:0","",false);
            QCOMPARE(at(2,"theirReaction"),QString());
            QCOMPARE(told.size(),2);
            for (const char *bad:{"<b>","текст"," ","👍👍👍👍👍👍👍"}) say(Client::readMark("Да")+":0:1",bad,false);
            say("junk","👍",false); say(Client::readMark("нет такого")+":0:0","👍",false);
            QCOMPARE(at(1,"theirReaction"),QString());
            QCOMPARE(at(2,"theirReaction"),QString());
            client.focused=true;
            client.bizlinkUsers.clear();
        }
        // Editing and deleting: mine waits for the answer, theirs changes exactly the message named.
        {
            client.bizlinkUsers={id};
            auto &items=client.peers[id].items;
            items.clear(); client.peers[id].unread=0;
            const auto now=QDateTime::currentMSecsSinceEpoch();
            const auto row=[&](const QString &text,bool mine,qint64 date){
                items.append(QVariantMap{{"notice",false},{"date",date},{"text",text},{"mine",mine},{"time","10:00"},{"receipt",mine?"ok":""}});
            };
            const auto at=[&](int i,const char *key){ return client.peers[id].items.at(i).toMap().value(key); };
            row("Привет",true,now-4000); row("Да",false,now-3000); row("Да",false,now-2000); row("Старое",true,now-61*60000LL);
            const auto say=[&](const QString &target,const char *text,int revision,int answer){
                const auto bytes=target.toUtf8(), code=QByteArray(text).toBase64();
                sfb_event event{};
                event.kind=SFB_EV_EDIT; event.a="sip:Bob@example.org"; event.b=bytes.constData(); event.c=code.constData(); event.n1=answer; event.n2=revision;
                client.handle(event);
            };
            QVERIFY(client.canEdit(id,now-4000));
            QVERIFY(!client.canEdit(id,now-3000));            // not mine
            QVERIFY(!client.canEdit(id,now-61*60000LL));    // more than an hour
            QVERIFY(!client.edit(id,now-3000,"x"));
            // Another client gets a message, not shown here; a failed one gives way to the next.
            client.bizlinkUsers.clear();
            row("Опечтка",true,now-1000);
            const auto fate=[&]{ return client.messagesFor(id).last().toMap()["editState"].toString(); };
            QVERIFY(client.canEdit(id,now-1000));
            QVERIFY(!client.edit(id,now-1000,"","Исправление: "));   // nothing can be deleted there
            QVERIFY(client.edit(id,now-1000,"Опечатка","Исправление: Опечатка"));
            QCOMPARE(client.peers[id].items.size(),6);
            QCOMPARE(at(5,"text").toString(),QString("Исправление: Опечатка"));
            QCOMPARE(client.messagesFor(id).size(),5);
            QCOMPARE(client.messagesFor(id).last().toMap()["text"].toString(),QString("Опечатка"));
            QCOMPARE(client.personFor(id).value("preview").toString(),Client::tr("You: %1").arg("Опечатка"));
            QCOMPARE(fate(),QString("sending"));
            QVERIFY(!client.canEdit(id,at(5,"date").toLongLong()));
            client.settle(id,at(5,"date").toLongLong(),"failed");
            QCOMPARE(fate(),QString("failed"));
            QVERIFY(client.edit(id,now-1000,"Опечатка","Исправление: Опечатка"));   // the same text, once more
            QCOMPARE(client.peers[id].items.size(),6);
            QCOMPARE(fate(),QString("sending"));
            client.settle(id,at(5,"date").toLongLong(),"ok");
            QCOMPARE(fate(),QString("message"));
            QVERIFY(client.edit(id,now-1000,"Опечатка","Исправление: Опечатка"));   // nothing new to tell
            QCOMPARE(client.peers[id].items.size(),6);
            // No answer from the server: not told to be delivered, and can be sent again.
            QVERIFY(client.edit(id,now-1000,"Опечатки","Исправление: Опечатки"));
            client.settle(id,client.peers[id].items.last().toMap()["date"].toLongLong(),"unknown");
            QCOMPARE(fate(),QString("unknown"));
            const auto carriers=client.peers[id].items.size();
            QVERIFY(client.edit(id,now-1000,"Опечатки","Исправление: Опечатки"));
            QCOMPARE(client.peers[id].items.size(),carriers);
            QCOMPARE(fate(),QString("sending"));
            // Her BizLink has read the message, and now a phone with Skype answers for her:
            // the change waits for the BizLink, no message goes out.
            client.skypeUsers={id};
            QVERIFY(!client.editsBoth(id,now-1000));
            { auto read=client.peers[id].items[4].toMap(); read["receiptRead"]=true; client.peers[id].items[4]=read; }
            QVERIFY(client.editsBoth(id,now-1000));
            const auto before=client.peers[id].items.size();
            QVERIFY(client.edit(id,now-1000,"Уже без опечаток","Исправление: Уже без опечаток"));
            QCOMPARE(client.peers[id].items.size(),before);
            QCOMPARE(fate(),QString("pending"));
            client.skypeUsers.clear();
            while (items.size()>4) items.removeLast();
            client.bizlinkUsers={id};
            const auto mark=Client::readMark("Привет");
            QVERIFY(client.edit(id,now-4000,"Привет!\nКак дела?"));
            QCOMPARE(at(0,"text").toString(),QString("Привет!\nКак дела?"));
            QVERIFY(at(0,"edited").toBool());
            QCOMPARE(at(0,"editState").toString(),QString("pending"));
            QCOMPARE(Client::reactionTarget(client.peers[id].items,0),mark+":0:1");   // still known by the first text
            QVERIFY(client.edit(id,now-4000,"Ещё раз"));
            say(mark+":0:1","",1,1);                          // of the earlier change
            QCOMPARE(at(0,"editState").toString(),QString("pending"));
            say(mark+":0:1","",2,2);
            QCOMPARE(at(0,"editState").toString(),QString("refused"));
            QVERIFY(client.edit(id,now-4000,""));
            QVERIFY(at(0,"deleted").toBool() && !at(0,"edited").toBool() && at(0,"text").toString().isEmpty());
            say(mark+":0:1","",3,1);
            QCOMPARE(at(0,"editState").toString(),QString("ok"));
            QVERIFY(!client.canEdit(id,now-4000));
            client.react(id,now-4000,"👍");
            QVERIFY(!at(0,"reaction").isValid());
            // Bob changes the first "Да", then deletes the second.
            const auto yes=Client::readMark("Да");
            client.peers[id].unread=2;
            say(yes+":1:1","Да, <b>готово</b>\nсейчас",1,0);
            QCOMPARE(at(1,"text").toString(),QString("Да, <b>готово</b>\nсейчас"));
            QCOMPARE(at(2,"text").toString(),QString("Да"));
            QCOMPARE(client.peers[id].unread,2);
            say(yes+":1:1","старая правка",1,0);              // sent again
            QCOMPARE(at(1,"text").toString(),QString("Да, <b>готово</b>\nсейчас"));
            say(yes+":0:1","",1,0);
            QVERIFY(at(2,"deleted").toBool());
            QCOMPARE(client.peers[id].unread,1);
            say(yes+":0:1","вернулось",2,0);
            QVERIFY(at(2,"text").toString().isEmpty());
            // Not his message, one that is not there, a wrong target, too long.
            say(Client::readMark("Старое")+":0:1","чужое",1,0);
            QCOMPARE(at(3,"text").toString(),QString("Старое"));
            say(Client::readMark("Старое")+":0:0","чужое",1,0);
            say(yes+":7:1","мимо",5,0); say(yes+":x:1","мимо",5,0); say("junk","мимо",5,0);
            say(yes+":1:1",QByteArray(5000,'x').constData(),5,0);
            QCOMPARE(at(3,"text").toString(),QString("Старое"));
            QCOMPARE(at(1,"text").toString(),QString("Да, <b>готово</b>\nсейчас"));
            // A message of long ago stays as it was.
            row("Давно",false,now-9*86400000LL);
            say(Client::readMark("Давно")+":0:1","иначе",1,0);
            QCOMPARE(at(4,"text").toString(),QString("Давно"));
            QCOMPARE(client.personFor(id).value("preview").toString(),QString("Давно"));
            client.peers[id].items.removeLast(); client.peers[id].items.removeLast();
            QCOMPARE(client.personFor(id).value("preview").toString(),Client::tr("Message deleted"));
            client.bizlinkUsers.clear();
        }
        // Group chats have no receipts to mark.
        client.peers["chat:1"].multi=true;
        client.append("chat:1","Всем",true,{},"ok");
        client.markRead("chat:1");
        QVERIFY(!client.messagesFor("chat:1").last().toMap()["read"].toBool());
    }

    void soundAndFolderSettings()
    {
        Client client;
        QSettings().remove("downloadDir");
        QVERIFY(client.downloadFolder().endsWith("/BizLink"));
        client.setting("downloadDir","/tmp/Полученные");
        QCOMPARE(client.downloadFolder(),QString("/tmp/Полученные"));
        client.setting("downloadDir","");
        QVERIFY(client.downloadFolder().endsWith("/BizLink"));
        QStringList ids;
        for (const auto &row:client.soundChoices("ringtone")) ids << row.toMap()["id"].toString();
        QCOMPARE(ids.mid(0,3),QStringList({"classic","melody","phone"}));
        QCOMPARE(ids.last(),QString("none"));
        // The loud ones of calls are their own, and end with a pause: they are repeated.
        QVERIFY(!ids.contains("loud") && !ids.contains("loudbells"));
        const auto ringtones=ids;
        for (const char *id:{"loudring","loudmelody"}) QVERIFY(Tones::builtIn(id).endsWith(QByteArray(Tones::sampleRate,'\0')));
        ids.clear();
        client.setting("notifySound","file:/tmp/мой звук.wav");
        for (const auto &row:client.soundChoices("notifySound")) ids << row.toMap()["id"].toString();
        QCOMPARE(ids.first(),QString("system"));
        QVERIFY(ids.contains("file:/tmp/мой звук.wav"));
        QCOMPARE(client.soundName("file:/tmp/мой звук.wav"),QString("мой звук"));
        QCOMPARE(client.soundName("chime"),QString("Колокольчик"));
        // For people hard of hearing: far louder than the usual ones, and not distorted.
        const auto level=[](const QString &id) {
            const auto pcm=Tones::builtIn(id);
            double sum=0; int peak=0, sounding=0;
            for (qsizetype i=0;i+1<pcm.size();i+=2) {
                const int v=qint16(quint16(quint8(pcm[i])|quint8(pcm[i+1])<<8));
                peak=std::max(peak,std::abs(v)); sum+=double(v)*v;
                if (v) ++sounding;
            }
            return std::pair(sounding?20*std::log10(std::sqrt(sum/sounding)/32768):-100.,peak);
        };
        const double usual=std::max({level("chime").first,level("drop").first,level("ping").first});
        for (const char *id:{"loud","loudbells","loudring","loudmelody"}) {
            const auto [loudness,peak]=level(id);
            qInfo("%s %.1f dB, the usual %.1f dB, peak %d",id,loudness,usual,peak);
            QCOMPARE(ids.contains(id),!ringtones.contains(id));
            QVERIFY(client.soundName(id)!=id);
            QVERIFY(loudness>usual+10);
            QVERIFY(peak<32767);
        }
        QSignalSpy played(&client,&Client::soundRequested);
        client.previewSound("ringtone","melody");
        client.previewSound("other","melody");
        QCOMPARE(played.size(),1);
        QSettings().remove("notifySound");
    }

    void recordingsAreKept()
    {
        QTemporaryDir place;
        Recordings list;
        QVERIFY(list.prepare("anna@example.org","Анна").isEmpty());   // nobody is signed in
        list.setFolder(place.path()+"/calls");
        const auto at=QDateTime(QDate(2026,12,24),QTime(15,30));
        const auto write=[](const QString &file,int seconds) {
            QFile wav(file);
            return wav.open(QIODevice::WriteOnly) && wav.write(QByteArray(44+seconds*64000,'\0'))>0;
        };
        const auto first=list.prepare("anna@example.org","Анна: ../План?",false,at);
        QCOMPARE(QFileInfo(first).absolutePath(),QDir(list.folder()).absolutePath());
        QCOMPARE(QFileInfo(first).fileName(),QString("2026-12-24 15-30-00 Анна_ ___План_.wav"));
        QVERIFY(write(first,65));
        // The same moment and person: another file.
        const auto second=list.prepare("anna@example.org","Анна: ../План?",false,at);
        QVERIFY(second!=first);
        list.forget(second);   // it did not begin
        const auto third=list.prepare("oleg@example.org","Олег",false,at.addSecs(3600));
        QVERIFY(write(third,1));
        list.refresh();
        QCOMPARE(list.items().size(),2);
        QCOMPARE(list.items().at(0).toMap()["title"].toString(),QString("Олег"));
        QCOMPARE(list.items().at(1).toMap()["title"].toString(),QString("Анна: ../План?"));
        QCOMPARE(list.items().at(1).toMap()["seconds"].toInt(),65);
        QCOMPARE(list.size(),qint64(88+66*64000));
        // Nothing but the recordings can be deleted.
        const auto other=place.path()+"/other.wav";
        QVERIFY(write(other,1));
        QVERIFY(!list.remove(other) && QFile::exists(other));
        QVERIFY(list.remove(first));
        QCOMPARE(QDir(list.folder()).entryList(QDir::Files).size(),2);   // the other sound and its note
    }

    // Where there is speech in a sound, and whose words these are.
    void speechIsFound()
    {
        std::vector<float> loudness(1000,.001f);
        const auto talk=[&](int from,int to) { std::fill(loudness.begin()+from,loudness.begin()+to,.1f); };
        QVERIFY(Transcriber::speech(loudness,{}).empty());
        QVERIFY(Transcriber::speech(std::vector<float>(100,0.f),{}).empty());
        loudness[50]=.1f;            // a click
        talk(100,120); talk(124,140);   // a breath between
        talk(200,300);
        auto found=Transcriber::speech(loudness,{});
        QCOMPARE(int(found.size()),2);
        QCOMPARE(found[0].from,97); QCOMPARE(found[0].to,143);
        QCOMPARE(found[1].from,197); QCOMPARE(found[1].to,303);
        // Another one begins to speak at once: cut at the quietest place near.
        loudness[252]=.05f;
        found=Transcriber::speech(loudness,{250});
        QCOMPARE(int(found.size()),3);
        QCOMPARE(found[1].to,252); QCOMPARE(found[2].from,252);
        // A long talk goes in pieces, nothing is lost between them.
        loudness.assign(2000,.1f);
        for (int i=0;i<2000;i+=10) loudness[size_t(i)]=.001f;
        found=Transcriber::speech(loudness,{});
        QVERIFY(found.size()>=4);
        for (size_t i=0;i<found.size();++i) {
            QVERIFY(found[i].to-found[i].from<=600);
            if (i) QCOMPARE(found[i].from,found[i-1].to);
        }
        QVERIFY(found.back().to>=1990);

        const auto rows=Transcriber::joined({{0,2000,true,{},"Привет."},{9000,12000,true,{},"Начнём."},
            {2500,4000,false,{},"Здравствуйте."},{4100,6000,false,{},"Я тут."},{6200,8000,false,{},"И я."}},
            {{0,"Анна"},{6100,"Борис"},{8100,""}});
        QCOMPARE(rows.size(),4);
        QCOMPARE(rows[1].toMap()["text"].toString(),QString("Здравствуйте. Я тут."));
        QCOMPARE(rows[1].toMap()["who"].toString(),QString("Анна"));
        QCOMPARE(rows[2].toMap()["who"].toString(),QString("Борис"));
        QVERIFY(rows[3].toMap()["mine"].toBool() && !rows[3].toMap().contains("who"));
    }

    // A recorded call with a real model, when they are given: a WAV file, 16 kHz stereo, and the folder of the models.
    void transcription()
    {
        const auto wav=qEnvironmentVariable("BIZLINK_TEST_CALL"), models=qEnvironmentVariable("BIZLINK_TEST_MODELS");
        if (!Dictation::available() || wav.isEmpty() || models.isEmpty()) QSKIP("BIZLINK_TEST_CALL and BIZLINK_TEST_MODELS are not set");
        QTemporaryDir place;
        Recordings list;
        list.setFolder(place.path());
        const auto file=list.prepare("room","Планёрка",true);
        QVERIFY(QFile::copy(wav,file));
        list.setVoices(file,QJsonDocument::fromJson(qgetenv("BIZLINK_TEST_VOICES")).array().toVariantList());
        QSignalSpy done(&list,&Recordings::transcribed), steps(&list,&Recordings::progressed);
        for (const auto *model:{"small","base"}) {
            QElapsedTimer time; time.start();
            list.transcribe(file,models+"/ggml-"+model+"-q5_1.bin","ru");
            QTRY_VERIFY_WITH_TIMEOUT(list.working().isEmpty(),120000);
            QCOMPARE(list.error(),QString());
            QCOMPARE(done.count(),1);
            done.clear();
            qInfo("%s, %lld ms, %d steps\n%s",model,time.elapsed(),int(steps.count()),qPrintable(list.plainText(file)));
            QVERIFY(list.text(file).size()>1);
        }
        // Cancelled: nothing comes, and the next one goes on.
        list.transcribe(file,models+"/ggml-small-q5_1.bin","ru");
        QTest::qWait(700);
        list.cancel(file);
        QVERIFY(list.working().isEmpty());
        QTest::qWait(1500);
        QCOMPARE(done.count(),0);
        QVERIFY(list.remove(file));
        QVERIFY(QDir(place.path()).entryList(QDir::Files).isEmpty());
    }

    // A method that is declared private is there for C++ but not for QML: the button does nothing.
    void methodsForQml()
    {
        for (const auto *type:{&Client::staticMetaObject,&Dictation::staticMetaObject,&Recordings::staticMetaObject,&Updates::staticMetaObject})
            for (int i=type->methodOffset();i<type->methodCount();++i) {
                const auto method=type->method(i);
                if (method.methodType()==QMetaMethod::Method)
                    QVERIFY2(method.access()==QMetaMethod::Public,method.methodSignature().constData());
            }
    }

    // The same through the window: the button of a recording, and its text.
    void transcriptionFromTheList()
    {
        const auto wav=qEnvironmentVariable("BIZLINK_TEST_CALL"), models=qEnvironmentVariable("BIZLINK_TEST_MODELS");
        if (!Dictation::available() || wav.isEmpty() || models.isEmpty()) QSKIP("BIZLINK_TEST_CALL and BIZLINK_TEST_MODELS are not set");
        QCoreApplication::setOrganizationName("BizLinkTranscriptionTest");
        QSettings().clear();
        const auto speech=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/Speech";
        QVERIFY(QDir().mkpath(speech));
        const auto model=speech+"/ggml-base-q5_1.bin";
        QFile::remove(model);
        QVERIFY(QFile::copy(models+"/ggml-base-q5_1.bin",model));
        QSettings().setValue("dictationModel","base");
        QTemporaryDir place;
        Client client;
        Updates updates;
        Dictation dictation;
        Languages languages;
        client.startDemo();
        client.recorded.setFolder(place.path());
        const auto file=client.recorded.prepare("room","Планёрка",true);
        QVERIFY(QFile::copy(wav,file));
        qmlRegisterType<VideoSurface>("BizLink",1,0,"VideoSurface");
        qmlRegisterType<ThreadModel>("BizLink",1,0,"ThreadModel");
        qmlRegisterType<RichText>("BizLink",1,0,"RichText");
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyphs",new GlyphImageProvider);
        engine.rootContext()->setContextProperty("biz",&client);
        engine.rootContext()->setContextProperty("updates",&updates);
        engine.rootContext()->setContextProperty("dictation",&dictation);
        engine.rootContext()->setContextProperty("languages",&languages);
        languages.setEngine(&engine);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        const auto inPopup=[&](const QString &name) {
            std::function<QQuickItem*(QQuickItem*)> find=[&](QQuickItem *node)->QQuickItem* {
                if (node->objectName()==name && node->isVisible()) return node;
                for (auto child:node->childItems()) if (auto match=find(child)) return match;
                return nullptr;
            };
            return find(window->contentItem()->parentItem()?window->contentItem()->parentItem():window->contentItem());
        };
        const auto click=[&](QQuickItem *button) {
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
        };
        QVERIFY(QMetaObject::invokeMethod(window,"openRecordings"));
        QTRY_VERIFY(inPopup("recordingTranscribe0"));
        QTest::qWait(400);
        const auto shot=[&](const char *name) {
            QTest::qWait(150);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/"+name));
        };
        shot("recording-ready.png");
        click(inPopup("recordingTranscribe0"));
        QCOMPARE(client.recorded.working(),file);
        QTRY_VERIFY(inPopup("recordingStop0"));
        shot("recording-working.png");
        QTRY_VERIFY_WITH_TIMEOUT(client.recorded.working().isEmpty(),120000);
        QCOMPARE(client.recorded.error(),QString());
        QVERIFY(!client.recorded.text(file).isEmpty());
        QTRY_VERIFY(inPopup("recordingText0"));
        shot("recording-done.png");
        QFile::remove(model);
    }

    void callIsRecorded()
    {
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        const QByteArray peer="sip:anna@example.org";
        const QByteArray audio="sip:me@example.org;gruu;opaque=app:conf:audio-video:id:rec";
        auto *direct=reinterpret_cast<void *>(1);
        auto *mcu=reinterpret_cast<void *>(2);
        QTemporaryDir place;
        Client client;
        client.mode="online";
        client.recorded.setFolder(place.path());
        client.peers["anna@example.org"].name="Анна";
        const auto call=[&](const QByteArray &who,int state,void *ptr) {
            client.handleMedia({SFB_EV_CALL,who.constData(),nullptr,nullptr,nullptr,state,0,ptr});
        };
        const auto told=[&](const QString &file,int on,const char *why,void *ptr) {
            const auto path=file.toUtf8();
            client.handleMedia({SFB_EV_CALL_RECORDING,path.constData(),why,nullptr,nullptr,on,0,ptr});
        };
        call(peer,SFB_CALL_OUTGOING,direct);
        client.setDraft("anna@example.org","Черновик");
        client.record("1",true);   // not before somebody answers
        QVERIFY(!client.calls["1"].contains("recordFile"));
        call(peer,SFB_CALL_ACTIVE,direct);
        client.record("1",true);
        auto file=client.calls["1"]["recordFile"].toString();
        QVERIFY(file.startsWith(place.path()) && file.endsWith("Анна.wav"));
        // It could not begin: the user is told, nothing is left.
        told(file,0,"No space left",direct);
        QVERIFY(!client.calls["1"]["recording"].toBool() && !client.calls["1"].contains("recordOn"));
        QVERIFY(client.error().contains("No space left"));
        QVERIFY(QDir(place.path()).entryList(QDir::Files).isEmpty());
        client.dismiss();
        client.record("1",true);
        file=client.calls["1"]["recordFile"].toString();
        told(file,1,nullptr,direct);
        QVERIFY(client.calls["1"]["recording"].toBool());
        // The other one is told in the chat, what is being typed there stays.
        const auto mine=[&](const QString &id) {
            QStringList all;
            for (const auto &row:client.messagesFor(id)) if (const auto m=row.toMap(); m["mine"].toBool()) all+=m["text"].toString();
            return all;
        };
        const QString begun=client.tr("I am recording this call."), stopped=client.tr("The recording has been stopped.");
        QCOMPARE(mine("anna@example.org"),QStringList{begun});
        QCOMPARE(client.draft("anna@example.org"),QString("Черновик"));
        client.deleteRecording(file);   // not while it is being made
        QVERIFY(client.error().isEmpty());
        // A person is added: the conference goes on being recorded.
        client.calls["1"]["adding"]=QStringList{"boris@example.org"};
        call(audio,SFB_CALL_OUTGOING,mcu);
        told(file,0,nullptr,direct);
        QCOMPARE(client.messagesFor("anna@example.org").last().toMap()["text"].toString(),QString("The call was recorded"));
        QCOMPARE(mine("anna@example.org"),QStringList{begun});   // the call has ended it, not the user
        call(peer,SFB_CALL_ENDED,direct);
        QVERIFY(!client.calls["2"].contains("recordFile"));
        call(audio,SFB_CALL_ACTIVE,mcu);
        QVERIFY(client.calls["2"].contains("recordFile"));
        // Who speaks is kept with the recording, also when the list of the people comes later.
        file=client.calls["2"]["recordFile"].toString();
        QFile wav(file);
        QVERIFY(wav.open(QIODevice::WriteOnly) && wav.write(QByteArray(64044,'\0'))==64044);
        wav.close();
        told(file,1,nullptr,mcu);
        // Turned off by somebody in the meeting.
        client.calls["2"].remove("muted");
        client.handleMedia({SFB_EV_CALL_MUTED,audio.constData(),nullptr,nullptr,nullptr,0,0,mcu});
        QVERIFY(client.calls["2"]["muted"].toBool());
        const auto speaks=[&](int source) { client.handleMedia({SFB_EV_CALL_SPEAKER,audio.constData(),nullptr,nullptr,nullptr,0,source,mcu}); };
        speaks(7); speaks(0); speaks(9);
        QCOMPARE(client.calls["2"]["voices"].toList().size(),3);
        const auto room=client.calls["2"].value("chat",client.calls["2"]["uri"]).toString();
        client.peers[room].attendees["anna@example.org"].audioId=7;
        client.peers[room].attendees["boris@example.org"]={"Борис",true,false,9,0};
        told(file,0,nullptr,mcu);
        const auto voices=Recordings::note(file)["voices"].toArray();
        QCOMPARE(voices.size(),3);
        QCOMPARE(voices.at(0).toObject()["who"].toString(),QString("Анна"));
        QCOMPARE(voices.at(1).toObject()["who"].toString(),QString());
        QCOMPARE(voices.at(2).toObject()["who"].toString(),QString("Борис"));
        QVERIFY(Recordings::note(file)["group"].toBool());
        call(audio,SFB_CALL_ACTIVE,mcu);
        // Stopped by the user: it does not begin again by itself.
        client.record("2",false);
        told(client.calls["2"]["recordFile"].toString(),0,nullptr,mcu);
        call(audio,SFB_CALL_ACTIVE,mcu);
        QVERIFY(!client.calls["2"].contains("recordFile"));
        // A conference without a chat: there is nowhere to write, the user is told.
        client.dismiss();
        client.tellOfRecording({{"uri",audio.mid(4)}},true);
        QVERIFY(!client.error().isEmpty());
        // In a direct call both the beginning and the stop are told.
        client.dismiss();
        auto *again=reinterpret_cast<void *>(3);
        call(peer,SFB_CALL_OUTGOING,again);
        call(peer,SFB_CALL_ACTIVE,again);
        client.record("3",true);
        file=client.calls["3"]["recordFile"].toString();
        told(file,1,nullptr,again);
        client.record("3",false);
        told(file,0,nullptr,again);
        QCOMPARE(mine("anna@example.org"),QStringList({begun,begun,stopped}));
        QVERIFY(client.error().isEmpty());
#endif
    }

    void notificationsAndFiles()
    {
        QTemporaryDir dir;
        Client client;
        client.mode="online";
        client.historyFile=dir.filePath("history.json");
        const QString id="test@example.org";
        QSignalSpy alerts(&client,&Client::notification);
        QSignalSpy opened(&client,&Client::openMeeting);
        // main.cpp sets the Dock badge to badgeCount() on peopleChanged.
        QSignalSpy people(&client,&Client::peopleChanged);
        client.append(id,"Привет",false);
        QCOMPARE(alerts.size(),1);
        QCOMPARE(client.badgeCount(),1);
        QTRY_VERIFY_WITH_TIMEOUT(!people.isEmpty(),1000);
        people.clear();
        client.activateNotification(alerts.first().last().toString());
        QCOMPARE(client.selected(),id);
        client.activeWindow(true);
        QCOMPARE(client.badgeCount(),0);
        QTRY_VERIFY_WITH_TIMEOUT(!people.isEmpty(),1000);
        client.append(id,"В открытом чате",false);
        QCOMPARE(alerts.size(),1);
        client.activeWindow(false);
        client.append(id,"В фоне",false);
        QCOMPARE(alerts.size(),2);
        auto path=dir.filePath("Фото 1.PNG");
        QImage photo(48,48,QImage::Format_RGB32);
        photo.fill(Qt::blue);
        QVERIFY(photo.save(path));
        for (bool incoming:{false,true}) {
            client.attachment(id,incoming,"Фото 1.PNG",path,QFileInfo(path).size());
            auto row=client.messages().last().toMap();
            QCOMPARE(row["mine"].toBool(),!incoming);
            QCOMPARE(row["file"].toString(),path);
            QCOMPARE(row["image"].toUrl().toLocalFile(),path);
            QVERIFY(!row["size"].toString().isEmpty());
        }
        QCOMPARE(alerts.size(),3);
        QCOMPARE(client.badgeCount(),2);
        client.transfers["test"]={{"incoming",true},{"state",SFB_FT_PROGRESS}};
        QCOMPARE(client.badgeCount(),3);
        client.transfers.clear();
        client.bizlinkUsers={id};
        client.skyworkUsers={"sky@example.org"};
        client.skypeUsers={"ms@example.org"};
        client.saveHistory();
        QFile saved(client.historyFile);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(saved.readAll()).toVariant().toMap()["bizlink"].toStringList(),QStringList{id});
        saved.seek(0);
        QCOMPARE(QJsonDocument::fromJson(saved.readAll()).toVariant().toMap()["skywork"].toStringList(),QStringList{"sky@example.org"});
        saved.seek(0);
        QCOMPARE(QJsonDocument::fromJson(saved.readAll()).toVariant().toMap()["skype"].toStringList(),QStringList{"ms@example.org"});
        saved.seek(0);
        auto threads=QJsonDocument::fromJson(saved.readAll()).toVariant().toMap()["threads"].toMap();
        QCOMPARE(threads[id].toMap()["items"].toList().at(client.messages().size()-2).toMap()["file"].toString(),path);
        UrlReceiver receiver;
        QDesktopServices::setUrlHandler("file",&receiver,"record");
        client.openFile(path);
        auto file=receiver.last;
        client.reveal(path);
        QDesktopServices::unsetUrlHandler("file");
        QCOMPARE(file.toLocalFile(),path);
        QCOMPARE(receiver.last.toLocalFile(),dir.path());
        QSettings().remove("reminded");   // left by a run that failed half way
        client.meetings={QVariantMap{{"id","1"},{"start",1300},{"title","План"},{"reminder",5}},
                         QVariantMap{{"id","2"},{"start",1200},{"reminder",5},{"cancelled",true}}};
        client.checkReminders(999);
        QCOMPARE(alerts.size(),3);
        client.checkReminders(1000);
        client.checkReminders(1100);
        QCOMPARE(alerts.size(),4);
        client.activateNotification(alerts.last().last().toString());
        QCOMPARE(opened.first().first().toString(),QString("1"));
        // Only as set in Exchange: once, at its time, and not at all without a reminder.
        client.meetings={QVariantMap{{"id","3"},{"start",10000},{"title","План"},{"reminder",15}},
                         QVariantMap{{"id","4"},{"start",10000}},
                         QVariantMap{{"id","5"},{"start",20000},{"reminder",0}}};
        client.checkReminders(9099);
        QCOMPARE(alerts.size(),4);
        client.checkReminders(9100);
        client.checkReminders(9700);
        client.checkReminders(9999);
        QCOMPARE(alerts.size(),5);
        QCOMPARE(alerts.last().last().toString(),QString("meeting:3"));
        client.reminded.clear();   // as after a restart
        client.checkReminders(9200);
        client.checkReminders(19999);
        QCOMPARE(alerts.size(),5);
        client.checkReminders(20000);
        client.checkReminders(20001);
        QCOMPARE(alerts.size(),6);
        QSettings().remove("reminded");
    }

    void rejectPlaintext()
    {
        QSettings().remove("protocolLog");   // left by a run that failed half way
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Client client;
        const auto port=server.serverPort();
        client.login("test@example.org",{},"local-test-password","127.0.0.1",QString::number(port));
        QVERIFY2(client.state()=="connecting",qPrintable(client.error()));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),5000);
        auto socket=server.nextPendingConnection();
        QTRY_VERIFY_WITH_TIMEOUT(socket->bytesAvailable()>0,5000);
        auto hello=socket->readAll();
        QCOMPARE(hello.at(0),char(0x16));
        QVERIFY(!hello.contains("REGISTER"));
        QVERIFY(!hello.contains("local-test-password"));
        socket->write("SIP/2.0 200 OK\r\nContent-Length: 0\r\n\r\n");
        socket->disconnectFromHost();
        // The network may be to blame: tried again, and nobody answers any more.
        QTRY_VERIFY_WITH_TIMEOUT(client.attempts==1,5000);
        server.close();
        QCOMPARE(client.state(),QString("connecting"));
        QVERIFY(client.error().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(client.state(),QString("login"),9000);
        QVERIFY(!client.error().isEmpty());
        QVERIFY(!client.error().contains("local-test-password"));
#if defined(SFB_QT_MAC) || defined(Q_OS_WIN)
        // The Mac and Windows clients write a redacted protocol log for bug reports.
        QFile log(QDir(logs.path()).filePath("sipe.log"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        const auto text=log.readAll();
        QVERIFY(!text.isEmpty());
        QVERIFY(!text.contains("local-test-password"));
#ifdef SFB_QT_MAC
        QVERIFY(QFileInfo(log).permissions()==(QFile::ReadOwner|QFile::WriteOwner|QFile::ReadUser|QFile::WriteUser));
#endif
        log.close();
        // Switched off: nothing more is written, not even by a new sign-in. On again while connecting: it continues.
        const auto size=[&log]{ return QFileInfo(log.fileName()).size(); };
        const auto before=size();
        client.setting("protocolLog",false);
        QVERIFY(server.listen(QHostAddress::LocalHost,port));
        client.login("test@example.org",{},"local-test-password","127.0.0.1",QString::number(port));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(),5000);
        auto second=server.nextPendingConnection();
        QTRY_VERIFY_WITH_TIMEOUT(second->bytesAvailable()>0,5000);
        QCOMPARE(size(),before);
        client.setting("protocolLog",true);
        second->write("SIP/2.0 200 OK\r\nContent-Length: 0\r\n\r\n");
        second->disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(client.attempts==1,5000);
        server.close();
        QTRY_COMPARE_WITH_TIMEOUT(client.state(),QString("login"),7000);
        QVERIFY(size()>before);
        QSettings().remove("protocolLog");
#endif
    }

    void calendar()
    {
        QString error;
        auto xml=Calendar::request(QDate(2026,1,7));
        QVERIFY(xml.contains("CalendarView"));
        QVERIFY(!xml.contains("%1"));
        auto rows=Calendar::parse(R"xml(<m:FindItemResponse xmlns:m="urn:m" xmlns:t="urn:t">
            <m:ResponseCode>NoError</m:ResponseCode><t:CalendarItem>
            <t:ItemId Id="example"/><t:Subject>План &amp; бюджет</t:Subject><t:IsMeeting>true</t:IsMeeting>
            <t:MyResponseType>NoResponseReceived</t:MyResponseType><t:CalendarItemType>Occurrence</t:CalendarItemType>
            <t:IsResponseRequested>false</t:IsResponseRequested>
            <t:ReminderIsSet>true</t:ReminderIsSet><t:ReminderMinutesBeforeStart>15</t:ReminderMinutesBeforeStart>
            <t:Start>2026-01-08T10:00:00Z</t:Start><t:End>2026-01-08T11:00:00Z</t:End>
            <t:Organizer><t:Mailbox><t:Name>Анна</t:Name></t:Mailbox></t:Organizer>
            <t:ExtendedProperty><t:Value>https://meet.example.org/test</t:Value></t:ExtendedProperty>
            </t:CalendarItem></m:FindItemResponse>)xml",error);
        QVERIFY(error.isEmpty());
        QCOMPARE(rows.size(),1);
        auto m=rows.first().toMap();
        QCOMPARE(m["title"].toString(),QString("План & бюджет"));
        QCOMPARE(m["organizer"].toString(),QString("Анна"));
        QVERIFY(m["isMeeting"].toBool());
        QCOMPARE(m["response"].toString(),QString("noResponseReceived"));
        QVERIFY(m["recurring"].toBool());
        QVERIFY(!m["wanted"].toBool());
        QCOMPARE(m["reminder"].toInt(),15);
        QVERIFY(xml.contains("item:ReminderMinutesBeforeStart"));
        auto silent=Calendar::parse("<R><ResponseCode>NoError</ResponseCode><CalendarItem><ItemId Id=\"1\"/><ReminderIsSet>false</ReminderIsSet>"
            "<ReminderMinutesBeforeStart>15</ReminderMinutesBeforeStart><Start>2026-01-08T10:00:00Z</Start><End>2026-01-08T11:00:00Z</End></CalendarItem></R>",error);
        QCOMPARE(silent.size(),1);
        QVERIFY(!silent.first().toMap().contains("reminder"));
        QCOMPARE(m["link"].toString(),QString("https://meet.example.org/test"));
        QCOMPARE(m["end"].toLongLong()-m["start"].toLongLong(),3600);
        QVERIFY(Calendar::parse("<ResponseCode>ErrorAccessDenied</ResponseCode>",error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(Calendar::detailsRequest("A&B").contains("A&amp;B"));
        auto details=Calendar::parseDetails(R"xml(<Response><ResponseCode>NoError</ResponseCode>
            <CalendarItem><Body>План &amp; бюджет</Body><RequiredAttendees>
            <Attendee><Mailbox><Name>Анна</Name></Mailbox></Attendee></RequiredAttendees>
            <OptionalAttendees><Attendee><Mailbox><EmailAddress>m@example.org</EmailAddress>
            </Mailbox></Attendee></OptionalAttendees></CalendarItem></Response>)xml");
        QCOMPARE(details["description"].toString(),QString("План & бюджет"));
        QCOMPARE(details["required"].toStringList(),QStringList{"Анна"});
        QCOMPARE(details["optional"].toStringList(),QStringList{"m@example.org"});
        QVERIFY(Calendar::parseDetails("<broken").contains("error"));
        QVERIFY(Calendar::parse("<broken",error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void plannedMeeting()
    {
        const QStringList people{"anna@example.org","m&m@example.org"};
        QVariantMap meeting{{"title","План %1 & <бюджет>"},{"start",1767261600},{"end",1767263400},{"html","<div>Раз<br>&lt;b&gt;два&lt;/b&gt; %2</div>"},
            {"link","https://meet.example.org/test/AB?x=1&y=2"},{"conference","sip:test@example.org;gruu;opaque=app:conf:focus:id:AB"},{"people",people}};
        // What Exchange reads: the element names in their order, and the texts of the last one of each name.
        const auto read=[](const QByteArray &body,QStringList &order,QMap<QString,QStringList> &texts) {
            QXmlStreamReader xml(body);
            bool inside=false;
            while (!xml.atEnd()) {
                xml.readNext();
                if (!xml.isStartElement()) continue;
                const auto name=xml.name().toString();
                for (const auto &a:xml.attributes()) texts["@"+a.name().toString()].append(a.value().toString());
                if (name=="CalendarItem") { inside=true; continue; }
                if (!inside) continue;
                if (!order.contains(name)) order.append(name);
                if (QStringList{"ExtendedProperty","RequiredAttendees","Attendee","Mailbox"}.contains(name)) continue;
                texts[name].append(xml.readElementText());
            }
            return !xml.hasError();
        };
        QStringList order;
        QMap<QString,QStringList> texts;
        QVERIFY(read(Calendar::createRequest(meeting),order,texts));
        QCOMPARE(order,(QStringList{"Subject","Body","ReminderIsSet","ReminderMinutesBeforeStart","ExtendedProperty","ExtendedFieldURI","Value","Start","End",
            "LegacyFreeBusyStatus","Location","IsResponseRequested","RequiredAttendees","Attendee","Mailbox","EmailAddress"}));
        QCOMPARE(texts["Subject"],QStringList{"План %1 & <бюджет>"});
        QCOMPARE(texts["Start"],QStringList{"2026-01-01T10:00:00Z"});
        QCOMPARE(texts["End"],QStringList{"2026-01-01T10:30:00Z"});
        QCOMPARE(texts["EmailAddress"],people);
        QCOMPARE(texts["@SendMeetingInvitations"],QStringList{"SendToAllAndSaveCopy"});
        QCOMPARE(texts["Value"],(QStringList{meeting["link"].toString(),"conf:"+meeting["conference"].toString()}));
        QCOMPARE(Calendar::conferenceKey(texts["Value"].last()),QString("test@example.org/ab"));
        QVERIFY(!texts["Location"].first().isEmpty());
        const auto html=texts["Body"].first();
        QVERIFY(html.contains("Раз<br>&lt;b&gt;два&lt;/b&gt; %2"));
        QVERIFY(html.contains("href=\"https://meet.example.org/test/AB?x=1&amp;y=2\""));
        QCOMPARE(texts["IsResponseRequested"],QStringList{"true"});
        meeting["wanted"]=false;
        order.clear(); texts.clear();
        QVERIFY(read(Calendar::createRequest(meeting),order,texts));
        QCOMPARE(texts["IsResponseRequested"],QStringList{"false"});
        // Nobody to invite: only the calendar.
        meeting.remove("people"); meeting["location"]="Переговорная";
        order.clear(); texts.clear();
        QVERIFY(read(Calendar::createRequest(meeting),order,texts));
        QVERIFY(!order.contains("RequiredAttendees") && !order.contains("IsResponseRequested"));
        QCOMPARE(texts["@SendMeetingInvitations"],QStringList{"SendToNone"});
        QCOMPARE(texts["Location"],QStringList{"Переговорная"});
        {
            // Without Skype nothing speaks of it.
            auto plain=meeting;
            plain.remove("link"); plain.remove("conference");
            order.clear(); texts.clear();
            QVERIFY(read(Calendar::createRequest(plain),order,texts));
            QVERIFY(!order.contains("ExtendedProperty"));
            QCOMPARE(texts["Location"],QStringList{"Переговорная"});
            QCOMPARE(texts["ReminderIsSet"],QStringList{"true"});
            QCOMPARE(texts["Body"],QStringList{"<div style=\"font-family:Calibri,Arial,sans-serif;font-size:11pt\"><div>Раз<br>&lt;b&gt;два&lt;/b&gt; %2</div></div>"});
            QCOMPARE(texts["ReminderMinutesBeforeStart"],QStringList{"15"});
            QCOMPARE(texts["LegacyFreeBusyStatus"],QStringList{"Busy"});
            QVERIFY(!order.contains("Sensitivity"));
            plain["reminder"]=-1; plain["show"]="oof"; plain["private"]=true;
            order.clear(); texts.clear();
            QVERIFY(read(Calendar::createRequest(plain),order,texts));
            QCOMPARE(texts["ReminderIsSet"],QStringList{"false"});
            QVERIFY(!order.contains("ReminderMinutesBeforeStart") && !order.contains("Recurrence"));
            QCOMPARE(texts["Sensitivity"],QStringList{"Private"});
            QCOMPARE(order.mid(0,3),(QStringList{"Subject","Sensitivity","Body"}));
            QCOMPARE(texts["LegacyFreeBusyStatus"],QStringList{"OOF"});
            plain.remove("location"); plain.remove("html");
            order.clear(); texts.clear();
            QVERIFY(read(Calendar::createRequest(plain),order,texts));
            QCOMPARE(texts["Location"],QStringList{""});
            QCOMPARE(texts["Body"],QStringList{""});
        }

        {
            // A series: after the people, with its last day and the clocks it goes by.
            auto series=meeting;
            series["people"]=people; series["until"]="2026-03-31";
            const auto noon=QDateTime(QDate(2026,1,1),QTime(12,0));   // a Thursday
            series["start"]=noon.toSecsSinceEpoch(); series["end"]=noon.toSecsSinceEpoch()+1800;
            for (const auto &[repeat,pattern]:{std::pair<QString,QByteArray>{"daily","<t:DailyRecurrence><t:Interval>1</t:Interval></t:DailyRecurrence>"},
                    {"workdays","<t:DaysOfWeek>Monday Tuesday Wednesday Thursday Friday</t:DaysOfWeek>"},{"weekly","<t:Interval>1</t:Interval><t:DaysOfWeek>Thursday</t:DaysOfWeek>"},
                    {"fortnightly","<t:Interval>2</t:Interval><t:DaysOfWeek>Thursday</t:DaysOfWeek>"},{"monthly","<t:DayOfMonth>1</t:DayOfMonth></t:AbsoluteMonthlyRecurrence>"},
                    {"yearly","<t:DayOfMonth>1</t:DayOfMonth><t:Month>January</t:Month>"}}) {
                series["repeat"]=repeat;
                const auto body=Calendar::createRequest(series);
                QVERIFY2(body.contains(pattern),body.constData());
                QVERIFY(body.contains("<t:EndDateRecurrence><t:StartDate>2026-01-01</t:StartDate><t:EndDate>2026-03-31</t:EndDate></t:EndDateRecurrence></t:Recurrence>"));
                QVERIFY(body.indexOf("</t:RequiredAttendees>")<body.indexOf("<t:Recurrence>"));
                QXmlStreamReader xml(body);
                while (!xml.atEnd()) xml.readNext();
                QVERIFY(!xml.hasError());
            }
        }

        QString error;
        QVERIFY(Calendar::created("<R><ResponseCode>NoError</ResponseCode><Items/></R>",error));
        QVERIFY(!Calendar::created("<R><MessageText>Нет прав</MessageText><ResponseCode>ErrorAccessDenied</ResponseCode></R>",error));
        QCOMPARE(error,QString("Exchange · Нет прав"));
        QVERIFY(!Calendar::created("",error));
        QVERIFY(error.isEmpty());
        QCOMPARE(Calendar::fault("<s:E xmlns:s=\"u\"><s:Fault><faultstring xml:lang=\"en\">Bad zone</faultstring></s:Fault></s:E>"),QString("Bad zone"));

        // From the answer of the conference on: nobody is invited without a link, and a doubtful answer says so.
        Client client;
        client.mode="online"; client.plan={{"state","busy"}}; client.planned=meeting; client.planSerial=3;
        client.handleExtra({SFB_EV_CONF_PLANNED,"sip:x",nullptr,"old",nullptr,2,0,nullptr});   // of another request
        QCOMPARE(client.plan["state"].toString(),QString("busy"));
        client.handleExtra({SFB_EV_CONF_PLANNED,"sip:x",nullptr,nullptr,nullptr,3,0,nullptr});
        QCOMPARE(client.plan["state"].toString(),QString("failed"));
        QVERIFY(client.exchangeAnswers.isEmpty());
        client.planned=meeting; client.plan={{"state","busy"}};
        client.handleExtra({SFB_EV_CONF_PLANNED,nullptr,nullptr,"No more meetings",nullptr,3,0,nullptr});
        QVERIFY(client.plan["error"].toString().endsWith("No more meetings"));
        QVERIFY(client.exchangeAnswers.isEmpty() && client.planned.isEmpty());
        for (const auto &[body,problem,state]:{std::tuple<QByteArray,QString,QString>{"<R><ResponseCode>NoError</ResponseCode></R>","","done"},
                                               {"","Exchange · timeout","failed"},{"<R><ResponseCode>ErrorQuotaExceeded</ResponseCode></R>","","failed"}}) {
            client.planned=meeting; client.plan={{"state","busy"}};
            client.handleExtra({SFB_EV_CONF_PLANNED,"sip:x","https://meet.example.org/test/AB",nullptr,nullptr,3,0,nullptr});
            QCOMPARE(client.exchangeAnswers.size(),1);
            QCOMPARE(client.plan["state"].toString(),QString("busy"));
            client.exchangeAnswered(client.exchangeSerial,body,problem);
            QCOMPARE(client.plan["state"].toString(),state);
            if (!problem.isEmpty()) QVERIFY(client.plan["error"].toString().startsWith(problem+"\n"));
        }
        // An ordinary one goes straight to Exchange.
        client.plan.clear();
        client.ews="https://mail.example.org/ews";
        client.planMeeting({{"title","Обед"},{"start",QDateTime::currentSecsSinceEpoch()+3600},{"end",QDateTime::currentSecsSinceEpoch()+7200},{"location","Кафе"}});
        QCOMPARE(client.planSerial,3);   // no conference was asked for
        QCOMPARE(client.exchangeAnswers.size(),1);
        client.exchangeAnswered(client.exchangeSerial,"<R><ResponseCode>NoError</ResponseCode></R>");
        QCOMPARE(client.plan["state"].toString(),QString("done"));
        QVERIFY(client.plan["link"].toString().isEmpty());
        // Cut off while Exchange was at it.
        client.plan={{"state","busy"}};
        client.closeMedia();
        QCOMPARE(client.plan["state"].toString(),QString("failed"));
        QVERIFY(client.plan["error"].toString().contains('\n'));
        client.mode="login";
    }

    void peopleAvailability()
    {
        const qint64 day=1767225600;   // 2026-01-01T00:00:00Z
        const auto body=Calendar::availabilityRequest({"a&b@example.org","c@example.org"},day,day+86400);
        QVERIFY(body.contains("<t:Address>a&amp;b@example.org</t:Address>"));
        QVERIFY(body.contains("<t:StartTime>2026-01-01T00:00:00</t:StartTime><t:EndTime>2026-01-02T00:00:00</t:EndTime>"));
        const QByteArray ok="<ResponseMessage><ResponseCode>NoError</ResponseCode></ResponseMessage>";
        const QByteArray answer="<R><FreeBusyResponse>"+ok+"<FreeBusyView><FreeBusyViewType>FreeBusyMerged</FreeBusyViewType><MergedFreeBusy>0022</MergedFreeBusy><CalendarEventArray>"
            "<CalendarEvent><StartTime>2026-01-01T10:00:00</StartTime><EndTime>2026-01-01T11:00:00</EndTime><BusyType>Busy</BusyType></CalendarEvent>"
            "<CalendarEvent><StartTime>2026-01-01T12:00:00</StartTime><EndTime>2026-01-01T13:00:00</EndTime><BusyType>Free</BusyType></CalendarEvent>"
            "</CalendarEventArray><WorkingHours><TimeZone><StandardTime><Time>00:00:00</Time></StandardTime></TimeZone></WorkingHours></FreeBusyView></FreeBusyResponse>"
            "<FreeBusyResponse><ResponseMessage><ResponseCode>ErrorMailRecipientNotFound</ResponseCode></ResponseMessage><FreeBusyView><FreeBusyViewType>None</FreeBusyViewType></FreeBusyView></FreeBusyResponse>"
            "<FreeBusyResponse>"+ok+"<FreeBusyView><FreeBusyViewType>MergedOnly</FreeBusyViewType><MergedFreeBusy>0130</MergedFreeBusy></FreeBusyView></FreeBusyResponse></R>";
        const auto rows=Calendar::parseAvailability(answer,day);
        QCOMPARE(rows.size(),3);
        QCOMPARE(rows[0].toMap()["state"].toString(),QString("known"));
        QCOMPARE(rows[0].toMap()["slots"].toList(),(QVariantList{QVariantMap{{"start",day+36000},{"end",day+39600},{"kind","busy"}}}));
        QCOMPARE(rows[1].toMap()["state"].toString(),QString("unknown"));
        QCOMPARE(rows[2].toMap()["slots"].toList(),(QVariantList{QVariantMap{{"start",day+900},{"end",day+1800},{"kind","tentative"}},
            QVariantMap{{"start",day+1800},{"end",day+2700},{"kind","oof"}}}));
        QVERIFY(Calendar::parseAvailability("<broken",day).isEmpty());

        Client client;
        const auto done=qScopeGuard([&]{ client.exchangeAnswers.clear(); client.mode="login"; });
        client.mode="online"; client.ews="https://127.0.0.1:1/";
        const auto state=[&](const char *who) { return client.availability.value(who).toMap()["state"].toString(); };
        client.checkPeople({"a","b","c"},day,day+86400);
        QCOMPARE(state("a"),QString("checking"));
        client.checkPeople({"a","b","c","d"},day,day+86400);   // only the new one is asked about
        QCOMPARE(client.exchangeAnswers.size(),2);
        client.exchangeAnswered(client.exchangeAnswers.firstKey(),answer);
        QCOMPARE(state("a"),QString("known")); QCOMPARE(state("b"),QString("unknown")); QCOMPARE(state("d"),QString("checking"));
        client.exchangeAnswered(client.exchangeAnswers.firstKey(),{},"Exchange · timeout");
        QCOMPARE(state("d"),QString("unknown"));
        // An answer about another day comes too late.
        client.checkPeople({"a"},day,day+86400*2);
        client.checkPeople({"a","b","c"},day+86400,day+86400*2);
        client.exchangeAnswered(client.exchangeAnswers.firstKey(),answer);
        QCOMPARE(state("a"),client.exchangeAnswers.isEmpty()?QString("known"):QString("checking"));
        client.checkPeople({},0,0);
        QVERIFY(client.availability.isEmpty());
    }

    void richText()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { textFormat:TextEdit.RichText }",{});
        const std::unique_ptr<QObject> edit(component.create());
        QVERIFY(edit);
        RichText rich;
        rich.setDocument(edit->property("textDocument").value<QQuickTextDocument*>());
        auto text=rich.document()->textDocument();
        const auto select=[&](int from,int to) {
            rich.setProperty("selectionStart",from); rich.setProperty("selectionEnd",to); rich.setProperty("cursor",to);
        };
        const auto type=[&](const QString &words) {
            QTextCursor cursor(text);
            cursor.movePosition(QTextCursor::End);
            cursor.insertText(words);
            const int end=text->characterCount()-1;
            select(end,end);
        };
        QCOMPARE(rich.html(),QString());
        type("Раз <b> &  два");
        QCOMPARE(rich.html(),QString("<div>Раз &lt;b&gt; &amp;\u00a0 два</div>"));
        select(0,3); rich.toggle("bold"); rich.put("color","#e03131");
        QVERIFY(rich.state()["bold"].toBool());
        QVERIFY(rich.html().startsWith("<div><span style=\"color:#e03131;\"><b>Раз</b></span> &lt;b&gt;"));
        rich.put("color",""); rich.toggle("bold"); rich.put("size",17);
        QVERIFY(rich.html().startsWith("<div><span style=\"font-size:14pt;\">Раз</span> &lt;"));
        text->clear(); select(0,0);
        // With nothing selected: for what is typed next.
        type("a");
        rich.toggle("italic");
        QVERIFY(rich.state()["italic"].toBool());
        type("b"); type("c");
        QCOMPARE(rich.html(),QString("<div>a<i>b</i><i>c</i></div>").replace("</i><i>",""));
        rich.toggle("italic"); type("d");
        QCOMPARE(rich.html(),QString("<div>a<i>bc</i>d</div>"));
        // Lists, one inside another.
        text->clear(); select(0,0);
        type("one\ntwo\nthree\nafter\n\n");
        select(0,12); rich.toggle("numbers");
        QCOMPARE(rich.html(),QString("<ol><li>one</li><li>two</li><li>three</li></ol><div>after</div>"));
        select(5,5); rich.indent(1); rich.toggle("bullets");
        QCOMPARE(rich.html(),QString("<ol><li>one<ul><li>two</li></ul></li><li>three</li></ol><div>after</div>"));
        rich.indent(-1); rich.toggle("numbers");
        QCOMPARE(rich.html(),QString("<ol><li>one</li><li>two</li><li>three</li></ol><div>after</div>"));
        select(0,12); rich.toggle("numbers");
        QCOMPARE(rich.html(),QString("<div>one</div><div>two</div><div>three</div><div>after</div>"));
        select(0,0); rich.indent(1);
        QVERIFY(rich.html().startsWith("<div style=\"margin-left:40px\">one</div>"));
        // Nothing of a page but the words and their look.
        QTextDocument page;
        page.setHtml("<style>p{color:red}</style><script>x()</script><p>Text <img src='https://example.org/spy.png'><a href='javascript:x()'>bad</a> <a href=\"https://example.org/?a=1&amp;b=2\">good</a></p>");
        const auto clean=RichText::clean(page,false);
        QVERIFY(!clean.contains("img") && !clean.contains("script") && !clean.contains("spy"));
        QVERIFY2(clean.contains("<a href=\"https://example.org/?a=1&amp;b=2\">good</a>"),qPrintable(clean));
    }

    void meetingAnswer()
    {
        // The request: the kind of the answer, the comment before the reference to the meeting.
        const auto body=Calendar::answerRequest("A&B","K1","decline"," Занят %1 <весь день> ");
        QXmlStreamReader xml(body);
        QStringList names;
        QString comment,id,key,how;
        while (!xml.atEnd()) {
            if (xml.readNext()!=QXmlStreamReader::StartElement) continue;
            const auto name=xml.name().toString();
            names+=name;
            if (name=="CreateItem") how=xml.attributes().value("MessageDisposition").toString();
            if (name=="ReferenceItemId") { id=xml.attributes().value("Id").toString(); key=xml.attributes().value("ChangeKey").toString(); }
            if (name=="Body" && names.contains("DeclineItem")) comment=xml.readElementText();
        }
        QVERIFY(!xml.hasError());
        QCOMPARE(names.mid(names.indexOf("DeclineItem")),(QStringList{"DeclineItem","Body","ReferenceItemId"}));
        QCOMPARE(comment,QString("Занят %1 <весь день>"));
        QCOMPARE(id,QString("A&B")); QCOMPARE(key,QString("K1")); QCOMPARE(how,QString("SendAndSaveCopy"));
        QVERIFY(Calendar::answerRequest("1","K","accept",{}).contains("<t:AcceptItem><t:ReferenceItemId"));
        QVERIFY(Calendar::answerRequest("1","K","tentative",{}).contains("<t:TentativelyAcceptItem>"));
        QVERIFY(Calendar::answerRequest("1","K","other",{}).isEmpty());

        const QByteArray version="<R><ResponseCode>NoError</ResponseCode><ItemId Id=\"1\" ChangeKey=\"K\"/></R>", good="<R><ResponseCode>NoError</ResponseCode></R>";
        const auto start=QDateTime::currentSecsSinceEpoch()+3600;
        const auto row=[&](const char *id,const char *response) {
            return QVariantMap{{"id",id},{"title","План"},{"start",start},{"end",start+3600},{"isMeeting",true},{"response",response}};
        };
        Client client;
        client.mode="online"; client.ews="https://mail.example.org/ews";
        client.meetings={row("1","noResponseReceived")};
        const auto response=[&]{ return client.meetings.first().toMap()["response"].toString(); };
        client.answerMeeting("2","accept");
        client.answerMeeting("1","perhaps");
        QVERIFY(client.exchangeAnswers.isEmpty());
        // No version of the meeting: nothing is sent.
        client.answerMeeting("1","accept");
        client.exchangeAnswered(client.exchangeSerial,{},"Exchange · timeout");
        QCOMPARE(client.reply["state"].toString(),QString("failed"));
        QVERIFY(client.reply["error"].toString().endsWith("Exchange · timeout"));
        QVERIFY(client.exchangeAnswers.isEmpty());
        // Sent, but doubtful, then refused.
        for (const auto &[body,problem]:{std::pair<QByteArray,QString>{"","Exchange · timeout"},{"<R><ResponseCode>ErrorAccessDenied</ResponseCode></R>",""}}) {
            client.answerMeeting("1","accept");
            QCOMPARE(client.reply["state"].toString(),QString("busy"));
            client.answerMeeting("1","decline");   // one at a time
            QCOMPARE(client.exchangeAnswers.size(),1);
            client.exchangeAnswered(client.exchangeSerial,version);
            QCOMPARE(client.exchangeAnswers.size(),1);
            client.exchangeAnswered(client.exchangeSerial,body,problem);
            QCOMPARE(client.reply["state"].toString(),QString("failed"));
            QCOMPARE(response(),QString("noResponseReceived"));
        }
        client.answerMeeting("1","accept");
        client.exchangeAnswered(client.exchangeSerial,version);
        client.exchangeAnswered(client.exchangeSerial,good);
        QVERIFY(client.reply.isEmpty());
        QCOMPARE(response(),QString("accept"));
        // The calendar gives the meeting another id: the card follows it, once.
        QSignalSpy moved(&client,&Client::meetingMoved);
        client.setMeetings({row("new","accept")});
        QCOMPARE(moved.size(),1);
        QCOMPARE(moved.first().at(1).toString(),QString("new"));
        client.setMeetings({row("newer","accept")});
        QCOMPARE(moved.size(),1);
        // Cut off on the way.
        client.answerMeeting("newer","tentative");
        client.closeMedia();
        QVERIFY(client.reply.isEmpty());
        client.mode="login";
    }

    void invitationPictures()
    {
        const auto file=[](const char *id,const char *cid,const char *type,int size,bool isInline) {
            return QString("<t:FileAttachment><t:AttachmentId Id=\"%1\"/><t:Name>image001.jpg</t:Name><t:ContentType>%3</t:ContentType>"
                           "<t:ContentId>%2</t:ContentId><t:Size>%4</t:Size><t:IsInline>%5</t:IsInline></t:FileAttachment>")
                .arg(id,cid,type).arg(size).arg(isInline?"true":"false");
        };
        const auto item=[](const QString &files,const QString &html) {
            return QString("<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" xmlns:t=\"urn:t\"><s:Body><t:CalendarItem>"
                           "<t:Body BodyType=\"HTML\">%2</t:Body><t:Attachments>%1</t:Attachments></t:CalendarItem></s:Body></s:Envelope>")
                .arg(files,html.toHtmlEscaped()).toUtf8();
        };
        const auto files=file("old","image001.jpg@1","image/jpeg",10,true)+file("two","image002.jpg@2","image/jpeg",10,true)
            +file("one","image001.jpg@2","application/octet-stream",10,true)+file("photo","","image/png",10,false)
            +file("text","","text/plain",10,false)+file("huge","","image/png",6*1024*1024,false);
        // In the order of the text, each once; the leftovers of an earlier text are not shown.
        QCOMPARE(Calendar::parsePictures(item(files,"<p>Текст</p><img width=5 src=\"cid:image001.jpg@2\"><IMG SRC='cid:image002.jpg%402'>"
                                                    "<img src=\"cid:image001.jpg@2\"><img src=\"https://example.org/pixel.png\">")),
                 (QStringList{"one","two","photo"}));
        QVERIFY(Calendar::parsePictures(item({},"Текст")).isEmpty());
        QVERIFY(Calendar::parsePictures("<broken").isEmpty());
        QVERIFY(Calendar::picturesRequest("A&B").contains("A&amp;B"));
        QVERIFY(Calendar::attachmentsRequest({"A&B","C"}).contains("<t:AttachmentId Id=\"A&amp;B\"/><t:AttachmentId Id=\"C\"/>"));

        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        QImage wide(2880,100,QImage::Format_RGB32);
        wide.fill(Qt::red);
        QVERIFY(wide.save(&buffer,"PNG"));
        const auto source=Client::pictureSource(png);
        QVERIFY(source.startsWith("data:image/jpeg;base64,"));
        QCOMPARE(QImage::fromData(QByteArray::fromBase64(source.section(',',1).toLatin1())).size(),QSize(1440,50));
        QVERIFY(Client::pictureSource("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"9\" height=\"9\"/>").isEmpty());
        QVERIFY(Client::pictureSource("not a picture").isEmpty());

        // The answers are given here instead of a server.
        Client client;
        client.ews="https://127.0.0.1:1/";
        const auto detach=qScopeGuard([&]{ client.exchangeAnswers.clear(); });
        const auto reply=[&](const QByteArray &body) {
            const auto done=client.exchangeAnswers.take(client.exchangeAnswers.firstKey());
            done(body);
        };
        const QByteArray content="<R><Content>"+png.toBase64()+"</Content><Content>YWJj</Content></R>";
        client.askPictures("a");
        reply(item(files,"<img src=\"cid:image001.jpg@2\">"));
        reply(content);
        QCOMPARE(client.invitationPictures(),QStringList{source});
        client.askPictures("a");   // the calendar was read again
        QVERIFY(client.exchangeAnswers.isEmpty());
        QCOMPARE(client.invitationPictures().size(),1);
        client.askPictures("b");
        QVERIFY(client.invitationPictures().isEmpty());
        client.askPictures("c");
        reply(item(files,"<img src=\"cid:image001.jpg@2\">"));   // of "b", too late
        QCOMPARE(client.exchangeAnswers.size(),1);
        reply({});   // an error: asked again next time
        client.askPictures("c");
        QCOMPARE(client.exchangeAnswers.size(),1);
    }

    void organization()
    {
        QVERIFY(Organization::request("smtp:a&b@example.org").contains("smtp:a&amp;b@example.org"));
        const auto answer=[](const QString &name,const QString &job,const QString &address,const QString &manager,const QStringList &reports) {
            QString list;
            for (const auto &r:reports) list+="<t:Mailbox><t:Name>"+r+"</t:Name><t:EmailAddress>"+r+"@example.org</t:EmailAddress></t:Mailbox>";
            return QString(R"xml(<m:R xmlns:m="urn:m" xmlns:t="urn:t"><m:ResponseCode>NoError</m:ResponseCode><m:ResolutionSet><t:Resolution>
                <t:Mailbox><t:Name>%1</t:Name><t:EmailAddress>%3@example.org</t:EmailAddress><t:RoutingType>SMTP</t:RoutingType></t:Mailbox>
                <t:Contact><t:DisplayName>%1</t:DisplayName>
                <t:EmailAddresses><t:Entry Key="EmailAddress1">SMTP:%3@example.org</t:Entry><t:Entry Key="EmailAddress2">sip:%3@sip.example.org</t:Entry></t:EmailAddresses>
                <t:PhysicalAddresses><t:Entry Key="Business"><t:City>Город</t:City></t:Entry></t:PhysicalAddresses>
                <t:PhoneNumbers><t:Entry Key="BusinessPhone">123</t:Entry></t:PhoneNumbers>
                <t:JobTitle>%2</t:JobTitle><t:Manager>%4</t:Manager>%6
                <t:DirectReports>%5</t:DirectReports></t:Contact></t:Resolution></m:ResolutionSet></m:R>)xml")
                .arg(name,job,address,manager,list,manager.isEmpty()?QString():"<t:ManagerMailbox><t:Mailbox><t:Name>"+manager+"</t:Name><t:EmailAddress>"+manager+"@example.org</t:EmailAddress></t:Mailbox></t:ManagerMailbox>").toUtf8();
        };
        bool ok=false;
        auto found=Organization::parse(answer("Анна","Аналитик","anna","oleg",{"max"}),ok);
        QVERIFY(ok);
        QCOMPARE(found.size(),1);
        QCOMPARE(found[0].name,QString("Анна"));
        QCOMPARE(found[0].job,QString("Аналитик"));
        QCOMPARE(found[0].email,QString("anna@example.org"));
        QCOMPARE(found[0].id(),QString("anna@sip.example.org"));
        QCOMPARE(found[0].manager.address,QString("oleg@example.org"));
        QCOMPARE(found[0].reports.size(),1);
        QCOMPARE(found[0].reports[0].name,QString("max"));
        QCOMPARE(Organization::match(found,"anna@example.org","anna@example.org"),0);
        QCOMPARE(Organization::match(found,"anya@example.org","anya@example.org"),-1);   // a namesake
        QVERIFY(Organization::parse("<R><ResponseCode>ErrorNameResolutionNoResults</ResponseCode></R>",ok).isEmpty());
        QVERIFY(ok);
        QVERIFY(Organization::parse("<R><ResponseCode>ErrorAccessDenied</ResponseCode></R>",ok).isEmpty());
        QVERIFY(!ok);
        QVERIFY(Organization::parse("<broken",ok).isEmpty());
        QVERIFY(!ok);
        QCOMPARE(Organization::parsePhoto("<R><PictureData>YWJj</PictureData></R>"),QByteArray("abc"));

        // What is asked, step by step; the answers are given here instead of a server.
        Client client;
        client.mode="online"; client.ews="https://127.0.0.1:1/";
        client.client=reinterpret_cast<sfb_client *>(&client);   // never called
        const auto detach=qScopeGuard([&]{ client.client=nullptr; client.closeMedia(); });
        const auto reply=[&](const QByteArray &body) {
            const auto done=client.exchangeAnswers.take(client.exchangeAnswers.firstKey());
            done(body);
        };
        const auto person=[&](const QString &key,const QByteArray &body) {
            QVERIFY2(client.staffAsked.contains(key),qPrintable(key));
            while (client.staffAsked.contains(key)) reply(body);   // photos are asked for in between
        };
        client.organization("anna@example.org",false);
        QCOMPARE(client.exchangeAnswers.size(),1);
        reply("<R><ResponseCode>ErrorNameResolutionNoResults</ResponseCode></R>");
        QVERIFY(client.staffAsked.contains("anna@example.org"));   // tried by the SIP address
        person("anna@example.org",answer("Анна","Аналитик","anna","oleg",{}));
        person("oleg@example.org",answer("Олег","Начальник","oleg","vera",{"max","anna"}));
        QVERIFY(client.staffAsked.isEmpty());   // no more until the list is opened
        auto shown=client.organizationInfo();
        QCOMPARE(shown["manager"].toMap()["title"].toString(),QString("Олег"));
        QCOMPARE(shown["manager"].toMap()["uri"].toString(),QString("oleg@sip.example.org"));
        QVERIFY(!shown.contains("people"));
        client.organization("anna@example.org",true);
        QCOMPARE(client.staffAsked,(QSet<QString>{"vera@example.org","max@example.org"}));
        client.exchangeAnswers.clear(); client.staffAsked.clear();
        client.staffFailed.insert("max@example.org");   // the name is known without an answer
        client.organizationStep();
        person("vera@example.org",answer("Вера","Директор","vera","vera",{"oleg"}));
        QVERIFY(client.staffAsked.isEmpty());
        shown=client.organizationInfo();
        QCOMPARE(shown["chain"].toList().size(),2);
        QCOMPARE(shown["chain"].toList()[0].toMap()["title"].toString(),QString("Вера"));
        // Everybody the manager leads, without the manager; the person is marked.
        const auto peers=shown["peers"].toList();
        QCOMPARE(peers.size(),2);
        QVERIFY(std::none_of(peers.cbegin(),peers.cend(),[](const QVariant &p) { return p.toMap()["title"]=="Олег"; }));
        QCOMPARE(std::count_if(peers.cbegin(),peers.cend(),[](const QVariant &p) { return p.toMap()["self"].toBool(); }),1);
        QVERIFY(shown["people"].toList().isEmpty());
        // The only one under a manager has no colleagues to show.
        client.organization("oleg@example.org",true);
        shown=client.organizationInfo();
        QCOMPARE(shown["chain"].toList().size(),1);
        QVERIFY(shown["peers"].toList().isEmpty());
        QCOMPARE(shown["people"].toList().size(),2);
        client.exchangeAnswers.clear(); client.staffAsked.clear();   // of "max", asked anew
        // The head leads themself in Active Directory; the card knows them by the SIP address,
        // Exchange by the mail address. Shown once.
        client.organization("boss@sip.example.org",true);
        person("boss@sip.example.org",answer("Глава","Директор","boss","boss",{"boss","max"}));
        shown=client.organizationInfo();
        QVERIFY(!shown.contains("manager"));
        QCOMPARE(shown["person"].toMap()["job"].toString(),QString("Директор"));
        QVERIFY(shown["chain"].toList().isEmpty());
        QVERIFY(shown["peers"].toList().isEmpty());
        QCOMPARE(shown["people"].toList().size(),1);
        QCOMPARE(shown["people"].toList()[0].toMap()["title"].toString(),QString("max"));
        client.exchangeAnswers.clear(); client.staffAsked.clear();
        // An error is not asked about again and again.
        client.organization("ghost@example.org",true);
        person("ghost@example.org",{});
        QVERIFY(client.staffAsked.isEmpty());
        QVERIFY(!client.organizationInfo()["known"].toBool());
    }

    void fileTransferProgress()
    {
        Client client;
#if defined(SFB_QT_MAC) || defined(SFB_QT_MEDIA)
        const char *peer="sip:test@example.org";
        auto *xfer=reinterpret_cast<void *>(0x10);
        const QString key=QString::number(quintptr(xfer),16);
        auto rows=[&]{ return client.data().value("files").toList(); };
        auto row=[&]{ return rows().value(0).toMap(); };
        client.handleMedia({SFB_EV_FT,peer,"report.pdf","/tmp/report.pdf",nullptr,SFB_FT_SENDING,100,xfer});
        QCOMPARE(row()["state"].toInt(),int(SFB_FT_SENDING));
        QCOMPARE(row()["uri"].toString(),QString("test@example.org"));
        QVERIFY(row()["live"].toBool());
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,nullptr,SFB_FT_PROGRESS,40,xfer});
        QCOMPARE(row()["state"].toInt(),int(SFB_FT_PROGRESS));
        QCOMPARE(row()["done"].toLongLong(),40LL);
        client.file("dismiss",key,{});
        QCOMPARE(rows().size(),1);
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,nullptr,SFB_FT_DONE,100,xfer});
        QCOMPARE(row()["state"].toInt(),int(SFB_FT_DONE));
        QCOMPARE(row()["done"].toLongLong(),100LL);
        QCOMPARE(client.messagesFor("test@example.org").last().toMap()["file"].toString(),QString("/tmp/report.pdf"));
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,nullptr,SFB_FT_GONE,100,xfer});
        QCOMPARE(row()["state"].toInt(),int(SFB_FT_DONE));
        QVERIFY(!row()["live"].toBool());
        // The same pointer starts a new transfer next to the finished one.
        client.handleMedia({SFB_EV_FT,peer,"second.zip",nullptr,nullptr,SFB_FT_SENDING,10,xfer});
        QCOMPARE(rows().size(),2);
        QCOMPARE(rows().at(1).toMap()["name"].toString(),QString("second.zip"));
        client.file("dismiss",row()["key"].toString(),{});
        QCOMPARE(rows().size(),1);
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,nullptr,SFB_FT_PROGRESS,5,xfer});
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,nullptr,SFB_FT_GONE,5,xfer});
        QCOMPARE(row()["state"].toInt(),int(SFB_FT_FAILED));
        QCOMPARE(row()["error"].toString(),QString("Соединение прервано"));
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,nullptr,SFB_FT_PROGRESS,6,xfer});
        QCOMPARE(row()["done"].toLongLong(),5LL);
        client.file("dismiss",row()["key"].toString(),{});
        QVERIFY(rows().isEmpty());
        // Nobody took the file: the row says so, and the notice too while another chat is open.
        client.handleMedia({SFB_EV_FT,peer,"third.png",nullptr,nullptr,SFB_FT_SENDING,10,xfer});
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,"The other person did not accept the file. Try sending it again",SFB_FT_FAILED,0,xfer});
        client.handleMedia({SFB_EV_FT,peer,nullptr,nullptr,nullptr,SFB_FT_GONE,0,xfer});
        QCOMPARE(row()["error"].toString(),QString("Собеседник не принял файл. Попробуйте отправить ещё раз"));
        QCOMPARE(client.error(),QString("third.png: Собеседник не принял файл. Попробуйте отправить ещё раз"));
        client.file("dismiss",row()["key"].toString(),{});
#endif
        QCOMPARE(client.dataSize(512),QString::fromUtf8("512\u00a0Б"));
        QCOMPARE(client.dataSize(1536).section(QChar(0x00a0),1),QString("КБ"));
        QCOMPARE(client.dataSize(5LL*1024*1024*1024).section(QChar(0x00a0),1),QString("ГБ"));
    }

    void updateCheck()
    {
        QCOMPARE(Updates::compare("0.6.5","0.6.5"),0);
        QCOMPARE(Updates::compare("v0.6.10","0.6.9"),1);
        QCOMPARE(Updates::compare("0.7","0.6.9"),1);
        QCOMPARE(Updates::compare("1.0.0-beta","1.0.1"),-1);
        QCOMPARE(Updates::debSuffix("x86_64","ID=ubuntu\nVERSION_CODENAME=noble\nUBUNTU_CODENAME=noble\n"),QString("_amd64.deb"));
        QCOMPARE(Updates::debSuffix("x86_64","ID=ubuntu\nVERSION_CODENAME=resolute\nUBUNTU_CODENAME=resolute\n"),QString("_amd64-ubuntu26.04.deb"));
        QCOMPARE(Updates::debSuffix("x86_64","VERSION_CODENAME=trixie\nID=debian\n"),QString("_amd64-debian13.deb"));
        QCOMPARE(Updates::debSuffix("x86_64","ID=linuxmint\nVERSION_CODENAME=gigi\nDEBIAN_CODENAME=trixie\n"),QString("_amd64-debian13.deb"));
        QCOMPARE(Updates::debSuffix("x86_64",QString()),QString("_amd64.deb"));

        QTemporaryDir preferences;
        QVERIFY(preferences.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
        QCoreApplication::setOrganizationName("BizLinkUpdateTest");
        Updates updates;
        QVERIFY(updates.automatic());
        auto release=[](QString tag) {
            QJsonArray assets;
            for (auto name:{"BizLink-%1-macos-arm64.zip","BizLink-%1-macos-x86_64.zip","BizLink-%1-windows-x64.zip","bizlink_%1_amd64-debian13.deb","bizlink_%1_amd64-ubuntu26.04.deb","bizlink_%1_amd64.deb","bizlink_%1_arm64.deb","BizLink-%1-x86_64.AppImage"}) {
                auto file=QString(name).arg(tag.mid(1));
                assets.append(QJsonObject{{"name",file},{"browser_download_url","https://example.org/"+file}});
            }
            return QJsonObject{{"tag_name",tag},{"html_url","https://example.org/"+tag},{"assets",assets}};
        };
        updates.apply(release("v"+updates.current()));
        QCOMPARE(updates.state(),QString("latest"));
        QVERIFY(!updates.banner());

        updates.apply(release("v99.0.0"));
        QCOMPARE(updates.state(),QString("available"));
        QCOMPARE(updates.latest(),QString("99.0.0"));
        QVERIFY(updates.asset().endsWith(Updates::platformSuffix()));
        QVERIFY(updates.asset().contains("99.0.0"));
        QVERIFY(updates.banner());
        updates.dismiss();
        QVERIFY(!updates.banner());
        updates.apply(release("v99.0.1"));
        QVERIFY(updates.banner());

        // A release without a file for this system still counts, the page opens instead.
        updates.apply(QJsonObject{{"tag_name","v100.0.0"},{"html_url","https://example.org/r"}});
        QCOMPARE(updates.state(),QString("available"));
        QVERIFY(updates.asset().isEmpty());
        updates.setAutomatic(false);
        QVERIFY(!updates.automatic());

        // The installer was started, but the older version runs again: say so.
        QSettings().setValue("updates/installing","99.0.0");
        Updates again;
        QCOMPARE(again.state(),QString("error"));
        QVERIFY(again.error().contains("update.log"));
        again.apply(release("v99.0.0"));
        QCOMPARE(again.state(),QString("available"));
        QVERIFY(again.error().contains("update.log"));
        QSettings().setValue("updates/installing",again.current());
        Updates installed;
        QCOMPARE(installed.state(),QString("idle"));
        QVERIFY(installed.error().isEmpty());
    }

#ifdef Q_OS_WIN
    // The installer replaces the folder even when BizLink was started from it, that is,
    // with the application folder as its working directory.
    void updateWindowsHelper()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto app=root.path()+"/My Apps/BizLink", work=root.path()+"/My Apps/.BizLink-update";
        const auto staged=work+"/new/BizLink", log=root.path()+"/data/update.log";
        const auto program=qEnvironmentVariable("SystemRoot")+"/System32/whoami.exe";
        for (auto dir:{app,staged}) {
            QVERIFY(QDir().mkpath(dir));
            QVERIFY(QFile::copy(program,dir+"/BizLink.exe"));
            QFile mark(dir+"/mark");
            QVERIFY(mark.open(QIODevice::WriteOnly));
            mark.write(dir==app?"old":"new");
        }
        auto read=[](QString name){ QFile f(name); return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray(); };

        QProcess running; // stands for the BizLink that is about to end
        running.setWorkingDirectory(app);
        running.start("cmd",{"/c","pause"});
        QVERIFY(running.waitForStarted());
        const auto before=QDir::currentPath();
        QVERIFY(QDir::setCurrent(app));
        const bool started=Updates::startWindowsHelper(running.processId(),staged,app,work,log);
        QVERIFY(QDir::setCurrent(before));
        QVERIFY(started);
        QTRY_VERIFY_WITH_TIMEOUT(read(log).contains("Updating"),30000);
        QCOMPARE(read(app+"/mark"),QByteArray("old")); // it waits for the process
        running.write("\n");
        running.closeWriteChannel();
        QVERIFY(running.waitForFinished());

        QTRY_VERIFY2_WITH_TIMEOUT(!QFileInfo::exists(work),read(log).constData(),60000);
        QCOMPARE(read(app+"/mark"),QByteArray("new"));
        QVERIFY2(read(log).contains("Installed"),read(log).constData());
        QVERIFY(!read(log).contains("Could not"));
        QVERIFY(!QFileInfo::exists(app+".old"));
    }
#endif

#ifdef Q_OS_LINUX
    // An AppImage is one file: the new one takes its place, and only after the checksum.
    void updateAppImage()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto app=root.path()+"/My BizLink";
        auto read=[&]{ QFile f(app); return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray(); };
        {
            QFile f(app);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("old");
        }
        QVERIFY(QFile::setPermissions(app,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner|QFile::ReadGroup|QFile::ExeGroup));
        // Variables left by another AppImage do not make this process one.
        qputenv("APPIMAGE",app.toUtf8());
        qputenv("APPDIR",root.path().toUtf8());
        QVERIFY(Updates::appImage().isEmpty());
        QVERIFY(Updates::platformSuffix().endsWith(".deb"));
        qputenv("APPDIR",QFileInfo(QCoreApplication::applicationDirPath()).path().toUtf8());
        QCOMPARE(Updates::appImage(),app);
#ifdef Q_PROCESSOR_X86_64
        QCOMPARE(Updates::platformSuffix(),QString("-x86_64.AppImage"));
#else
        QVERIFY(Updates::platformSuffix().endsWith(".AppImage"));
#endif

        const auto mark=root.path()+"/started";
        const QByteArray image="#!/bin/sh\necho new > '"+mark.toUtf8()+"'\n";
        const QString sum=QCryptographicHash::hash(image,QCryptographicHash::Sha256).toHex();
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const auto base=QString("http://127.0.0.1:%1").arg(server.serverPort());
        QByteArray release;
        connect(&server,&QTcpServer::newConnection,&server,[&] {
            auto socket=server.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket] {
                const auto body=socket->readAll().startsWith("GET /release")?release:image;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: "+QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);
                socket->disconnectFromHost();
            });
        });
        auto publish=[&](QString digest) {
            QJsonArray assets;
            for (auto name:{QString("bizlink_99.0.0_amd64.deb"),"BizLink-99.0.0"+Updates::platformSuffix()})
                assets.append(QJsonObject{{"name",name},{"browser_download_url",base+"/file"},{"digest","sha256:"+digest}});
            release=QJsonDocument(QJsonObject{{"tag_name","v99.0.0"},{"html_url",base},{"assets",assets}}).toJson();
        };
        qputenv("BIZLINK_UPDATE_URL",(base+"/release").toUtf8());
        Updates updates;
        QSignalSpy restart(&updates,&Updates::restartRequested);
        publish(QString(64,'0'));
        updates.check();
        QTRY_COMPARE(updates.state(),QString("available"));
        QVERIFY(updates.asset().endsWith(".AppImage"));
        QVERIFY(updates.canInstall());
        updates.install();
        QTRY_VERIFY(updates.error().contains("контрольная сумма"));
        QCOMPARE(read(),QByteArray("old"));
        QCOMPARE(restart.count(),0);

        publish(sum);
        updates.check();
        QTRY_COMPARE(updates.state(),QString("available"));
        updates.install();
        QTRY_COMPARE(restart.count(),1);
        QCOMPARE(read(),image);
        QVERIFY(QFileInfo(app).isExecutable());
        QVERIFY(!QFileInfo::exists(root.path()+"/.BizLink-update"));
        QVERIFY(!QFileInfo::exists(mark));   // it waits for this process to end
        for (auto name:{"APPIMAGE","APPDIR","BIZLINK_UPDATE_URL"}) qunsetenv(name);
    }
#endif

    // A package installed as root is downloaded where no other user can replace it.
    void updatePrivateFolder()
    {
        const auto first=Updates::privateFolder(), second=Updates::privateFolder();
        QVERIFY(QFileInfo(first).isDir());
        QVERIFY(QFileInfo(second).isDir());
        QVERIFY(first!=second);
#ifdef Q_OS_UNIX
        const auto others=QFile::ReadGroup|QFile::WriteGroup|QFile::ExeGroup|QFile::ReadOther|QFile::WriteOther|QFile::ExeOther;
        QVERIFY(!(QFile::permissions(first)&others));
#endif
        QVERIFY(QDir().rmdir(first));
        QVERIFY(QDir().rmdir(second));
    }

#ifdef Q_OS_LINUX
    // The .deb goes past a folder somebody has made in advance under the known name.
    void updateDeb()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto temp=root.path()+"/tmp", bin=root.path()+"/bin", trap=temp+"/BizLink-update", seen=root.path()+"/seen";
        QVERIFY(QDir().mkpath(trap));
        QVERIFY(QDir().mkpath(bin));
        // Stands for pkexec: notes what it was given and the mode of its folder, then "cancelled".
        for (auto name:{"pkexec","apt-get"}) {
            QFile tool(bin+"/"+name);
            QVERIFY(tool.open(QIODevice::WriteOnly));
            tool.write(("#!/bin/sh\nfor file; do :; done\n{ echo \"$file\"; stat -c %a \"$(dirname \"$file\")\"; cat \"$file\"; } > '"+seen+"'\nexit 126\n").toUtf8());
            tool.close();
            QVERIFY(tool.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        }
        const QByteArray package="a package";
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const auto base=QString("http://127.0.0.1:%1").arg(server.serverPort());
        const QString sum=QCryptographicHash::hash(package,QCryptographicHash::Sha256).toHex();
        const QJsonObject asset{{"name","bizlink_99.0.0"+Updates::platformSuffix()},{"browser_download_url",base+"/file"},{"digest","sha256:"+sum}};
        const auto release=QJsonDocument(QJsonObject{{"tag_name","v99.0.0"},{"html_url",base},{"assets",QJsonArray{asset}}}).toJson();
        connect(&server,&QTcpServer::newConnection,&server,[&] {
            auto socket=server.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket] {
                const auto body=socket->readAll().startsWith("GET /release")?release:package;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: "+QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);
                socket->disconnectFromHost();
            });
        });
        const auto path=qgetenv("PATH"), oldTemp=qgetenv("TMPDIR");
        const auto restore=qScopeGuard([&] {
            qputenv("PATH",path);
            if (oldTemp.isEmpty()) qunsetenv("TMPDIR"); else qputenv("TMPDIR",oldTemp);
            qunsetenv("BIZLINK_UPDATE_URL");
            qunsetenv("BIZLINK_UPDATE_TARGET");
        });
        qputenv("PATH",bin.toUtf8()+":"+path);
        qputenv("TMPDIR",temp.toUtf8());
        qputenv("BIZLINK_UPDATE_URL",(base+"/release").toUtf8());
        qputenv("BIZLINK_UPDATE_TARGET","/usr/bin/bizlink");
        Updates updates;
        updates.check();
        QTRY_COMPARE(updates.state(),QString("available"));
        QVERIFY(updates.canInstall());
        updates.install();
        QTRY_VERIFY(!updates.error().isEmpty());
        QFile notes(seen);
        QVERIFY(notes.open(QIODevice::ReadOnly));
        const auto lines=notes.readAll().split('\n');
        QCOMPARE(lines.size(),3);
        QVERIFY(lines[0].startsWith((temp+"/BizLink-update-").toUtf8()));
        QCOMPARE(lines[1],QByteArray("700"));
        QCOMPARE(lines[2],package);
        // Nothing is left behind, and the folder of the other one is not touched.
        QCOMPARE(QDir(temp).entryList(QDir::AllEntries|QDir::NoDotAndDotDot),QStringList{"BizLink-update"});
        QVERIFY(QDir(trap).isEmpty());
    }
#endif

#ifdef Q_OS_MACOS
    // Download, checksum, unpack and hand-over to the installer, against a local "GitHub".
    void updateInstall()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        auto bundle=[&](QString dir,QString mark) {
            QDir().mkpath(dir+"/BizLink.app/Contents/MacOS");
            QFile exe(dir+"/BizLink.app/Contents/MacOS/BizLink");
            QVERIFY(exe.open(QIODevice::WriteOnly));
            exe.write(("#!/bin/sh\necho "+mark+"\n").toUtf8());
        };
        bundle(root.path()+"/Apps","old");
        bundle(root.path()+"/build","new");
        const auto zip=root.filePath("BizLink-99.0.0"+Updates::platformSuffix());
        QCOMPARE(QProcess::execute("/usr/bin/ditto",{"-c","-k","--keepParent",root.path()+"/build/BizLink.app",zip}),0);
        QFile zipFile(zip);
        QVERIFY(zipFile.open(QIODevice::ReadOnly));
        const auto archive=zipFile.readAll();
        QString sum=QCryptographicHash::hash(archive,QCryptographicHash::Sha256).toHex();

        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const auto base=QString("http://127.0.0.1:%1").arg(server.serverPort());
        QByteArray release;
        connect(&server,&QTcpServer::newConnection,&server,[&] {
            auto socket=server.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket] {
                const auto request=socket->readAll();
                const auto body=request.startsWith("GET /release")?release:archive;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: "+QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);
                socket->disconnectFromHost();
            });
        });
        auto publish=[&](QString digest) {
            QJsonObject asset{{"name","BizLink-99.0.0"+Updates::platformSuffix()},{"browser_download_url",base+"/file"},{"digest","sha256:"+digest}};
            release=QJsonDocument(QJsonObject{{"tag_name","v99.0.0"},{"html_url",base},{"assets",QJsonArray{asset}}}).toJson();
        };
        qputenv("BIZLINK_UPDATE_URL",(base+"/release").toUtf8());
        qputenv("BIZLINK_UPDATE_TARGET",(root.path()+"/Apps/BizLink.app").toUtf8());
        Updates updates;
        QSignalSpy restart(&updates,&Updates::restartRequested);

        // A file that does not match the published checksum is not installed.
        publish(QString(64,'0'));
        updates.check();
        QTRY_COMPARE(updates.state(),QString("available"));
        QVERIFY(updates.canInstall());
        updates.install();
        QTRY_VERIFY(updates.error().contains("контрольная сумма"));
        QCOMPARE(updates.state(),QString("available"));
        QVERIFY(!QFileInfo::exists(root.path()+"/Apps/.BizLink-update"));
        QCOMPARE(restart.count(),0);

        publish(sum);
        updates.check();
        QTRY_COMPARE(updates.state(),QString("available"));
        updates.install();
        QTRY_COMPARE_WITH_TIMEOUT(restart.count(),1,10000);
        QCOMPARE(updates.state(),QString("installing"));
        QVERIFY(QFileInfo::exists(root.path()+"/Apps/.BizLink-update/new/BizLink.app/Contents/MacOS/BizLink"));
        QVERIFY(QFileInfo::exists(root.path()+"/Apps/.BizLink-update/install.sh"));
        qunsetenv("BIZLINK_UPDATE_URL");
        qunsetenv("BIZLINK_UPDATE_TARGET");
        // The installer waits for this test process; keep its files for the shell check, if asked.
        root.setAutoRemove(!qEnvironmentVariableIsSet("BIZLINK_KEEP_UPDATE_TEST"));
        if (!root.autoRemove()) qInfo("update test files: %s", qPrintable(root.path()));
    }
#endif

    // The speech model: downloaded, checked, deleted. Then the button, the bar and where the text goes.
    void dictation()
    {
        if (!Dictation::available()) QSKIP("Built without voice input");
        QTemporaryDir preferences;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
        QCoreApplication::setOrganizationName("BizLinkDictationTest");
        const QByteArray file(300000,'m');
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server,&QTcpServer::newConnection,&server,[&] {
            auto socket=server.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket] {
                const bool found=socket->readAll().startsWith("GET /model.bin ");
                socket->write(found?"HTTP/1.1 200 OK\r\n":"HTTP/1.1 404 Not Found\r\n");
                socket->write("Content-Length: "+QByteArray::number(found?file.size():0)+"\r\nConnection: close\r\n\r\n");
                if (found) socket->write(file);
                socket->disconnectFromHost();
            });
        });
        qputenv("BIZLINK_SPEECH_URL",QString("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
        Languages languages;
        Client client;
        Updates updates;
        Dictation dictation;
        QDir(Dictation::folder()).removeRecursively();   // of the test mode, not the user's
        dictation.catalogue={{"small","model.bin",QString(64,'0'),file.size()},{"base","missing.bin",{},5}};
        const auto left=[]{ return QDir(Dictation::folder()).entryList(QDir::Files); };
        QCOMPARE(dictation.model(),QString("small"));
        QVERIFY(!dictation.installed());
        dictation.start("anyone","ru");
        QCOMPARE(dictation.state(),QString("idle"));

        dictation.download();
        QCOMPARE(dictation.state(),QString("downloading"));
        QTRY_VERIFY(dictation.error().contains("контрольная сумма"));
        QVERIFY(!dictation.installed() && left().isEmpty());
        dictation.setModel("base");
        dictation.download();
        QTRY_COMPARE(dictation.state(),QString("idle"));
        QVERIFY(!dictation.error().isEmpty() && left().isEmpty());
        dictation.setModel("small");
        dictation.catalogue[0].digest=QCryptographicHash::hash(file,QCryptographicHash::Sha256).toHex();
        dictation.download();
        dictation.cancel();
        QCOMPARE(dictation.state(),QString("idle"));
        QVERIFY(dictation.error().isEmpty() && left().isEmpty());

        qmlRegisterType<VideoSurface>("BizLink",1,0,"VideoSurface");
        qmlRegisterType<ThreadModel>("BizLink",1,0,"ThreadModel");
        qmlRegisterType<RichText>("BizLink",1,0,"RichText");
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyphs", new GlyphImageProvider);
        engine.rootContext()->setContextProperty("biz", &client);
        engine.rootContext()->setContextProperty("updates", &updates);
        engine.rootContext()->setContextProperty("dictation", &dictation);
        engine.rootContext()->setContextProperty("languages", &languages);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        std::function<QQuickItem*(QQuickItem*,QString)> findItem=[&](QQuickItem *node,QString name)->QQuickItem* {
            if (node->objectName()==name) return node;
            for (auto child:node->childItems())
                if (auto match=findItem(child,name)) return match;
            return nullptr;
        };
        const auto item=[&](QString name) { return findItem(window->contentItem(),name); };
        const auto click=[&](QString name) {
            auto button=item(name);
            QVERIFY2(button && button->isVisible(),qPrintable(name));
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
        };
        const auto capture=[&](const char *name) {
            QTest::qWait(150);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/"+name+".png"));
        };
        client.setting("look","light");
        window->resize(1348,848);
        client.startDemo();
        QTRY_VERIFY(item("dictate") && item("dictate")->isVisible());
        auto compose=item("compose");
        QTRY_VERIFY(compose->property("text").toString()==client.draft(client.selected()));
        QVERIFY(!item("voiceBar")->isVisible());

        // Without the model the button offers to download it.
        click("dictate");
        QTRY_VERIFY(item("speechDownload") && item("speechDownload")->isVisible());
        capture("voice-model");
        click("speechDownload");
        QTRY_VERIFY(dictation.installed());
        QCOMPARE(left(),QStringList{"model.bin"});
        QTRY_VERIFY(!item("voiceBar")->isVisible());

        // The bar while recording: Enter ends it and does not send, Escape drops it.
        const auto sent=client.messages().size();
        const auto recording=[&]{ dictation.target=client.selected(); dictation.heardSamples=16000*7; dictation.loudness=.6; dictation.set("recording"); };
        compose->setProperty("text","черновик");
        recording();
        QTRY_VERIFY(item("voiceDone")->isVisible());
        QVERIFY(item("voiceStatus")->property("text").toString().contains("0:07"));
        capture("voice-recording");
        QMetaObject::invokeMethod(compose,"forceActiveFocus");
        QTest::keyClick(window,Qt::Key_Escape);
        QTRY_COMPARE(dictation.state(),QString("idle"));
        QCOMPARE(client.messages().size(),sent);
        QVERIFY(!item("voiceBar")->isVisible());

        // The text goes to the cursor, with a capital letter where a sentence begins.
        compose->setProperty("text","");
        Q_EMIT dictation.recognized(client.selected(),"добрый день.");
        QCOMPARE(compose->property("text").toString(),QString("Добрый день."));
        Q_EMIT dictation.recognized(client.selected(),"до связи");
        QCOMPARE(compose->property("text").toString(),QString("Добрый день. До связи"));
        compose->setProperty("cursorPosition",6);
        Q_EMIT dictation.recognized(client.selected(),"всем");
        QCOMPARE(compose->property("text").toString(),QString("Добрый всем день. До связи"));
        QCOMPARE(client.draft(client.selected()),QString("Добрый всем день. До связи"));
        QCOMPARE(client.messages().size(),sent);
        // To the chat it was spoken for, also when another one is open.
        const auto keys=client.peers.keys();
        const auto other=keys.first()==client.selected()?keys.last():keys.first();
        client.setDraft(other,"Привет,");
        Q_EMIT dictation.recognized(other,"как дела");
        QCOMPARE(client.draft(other),QString("Привет, как дела"));
        QCOMPARE(compose->property("text").toString(),QString("Добрый всем день. До связи"));

        // Silence is not given to the model: it would make up a phrase.
        dictation.recognize(std::vector<float>(32000,0.f));
        QCOMPARE(dictation.state(),QString("idle"));
        QCOMPARE(dictation.error(),QString("Речи не слышно."));
        QTRY_VERIFY(item("voiceBar")->isVisible());
        capture("voice-error");
        click("voiceCancel");
        QTRY_VERIFY(!item("voiceBar")->isVisible());
        // The file is not a model.
        std::vector<float> tone(32000);
        for (size_t i=0;i<tone.size();++i) tone[i]=.2f*float(std::sin(double(i)*.2));
        dictation.recognize(tone);
        QCOMPARE(dictation.state(),QString("recognizing"));
        QTRY_VERIFY_WITH_TIMEOUT(dictation.error().contains("прочитать модель"),30000);
        dictation.dismiss();

        // No voice input during a call.
        QVERIFY(item("dictate")->isEnabled());
        client.media("audio",client.selected());
        QTRY_VERIFY(!client.data()["calls"].toList().isEmpty());
        QTRY_VERIFY(!item("dictate") || !item("dictate")->isEnabled() || !item("dictate")->isVisible());
        client.media("hangup","demo");

        QMetaObject::invokeMethod(window,"openSettings");
        QTRY_VERIFY(item("speech_small") && item("speech_small")->property("checked").toBool());
        QTest::qWait(300);
        for (auto parent=item("speech_small")->parentItem();parent;parent=parent->parentItem())
            if (parent->inherits("QQuickFlickable")) {
                parent->setProperty("contentY",item("speech_small")->mapToItem(parent,QPointF()).y()-60);
                break;
            }
        capture("voice-settings");
        click("speechRemove_small");
        QTRY_VERIFY(!dictation.installed());
        QVERIFY(left().isEmpty());
        client.logout(false);
        qunsetenv("BIZLINK_SPEECH_URL");
    }

    // Real speech with a real model, when they are given: a WAV file, 16 kHz mono, and the folder of the models.
    void speech()
    {
        const auto wav=qEnvironmentVariable("BIZLINK_TEST_SPEECH"), models=qEnvironmentVariable("BIZLINK_TEST_MODELS");
        if (!Dictation::available() || wav.isEmpty() || models.isEmpty()) QSKIP("BIZLINK_TEST_SPEECH and BIZLINK_TEST_MODELS are not set");
        QFile file(wav);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes=file.readAll().mid(44);
        std::vector<float> sound(size_t(bytes.size()/2));
        for (size_t i=0;i<sound.size();++i) sound[i]=qFromLittleEndian<qint16>(bytes.constData()+i*2)/32768.f;
        for (const auto *id:{"small","base"}) {
            Dictation dictation;
            dictation.setModel(id);
            const auto at=Dictation::path(dictation.chosen());
            QFile::remove(at);
            qputenv("BIZLINK_SPEECH_URL",QUrl::fromLocalFile(models).toEncoded());
            dictation.download();
            QTRY_COMPARE_WITH_TIMEOUT(dictation.state(),QString("idle"),30000);
            qunsetenv("BIZLINK_SPEECH_URL");
            QCOMPARE(dictation.error(),QString());
            QVERIFY(dictation.installed());
            QSignalSpy said(&dictation,&Dictation::recognized);
            for (const auto *language:{"ru","auto"}) {
                dictation.target="someone"; dictation.language=language;
                QElapsedTimer time; time.start();
                dictation.recognize(sound);
                QTRY_COMPARE_WITH_TIMEOUT(dictation.state(),QString("idle"),60000);
                QCOMPARE(dictation.error(),QString());
                QCOMPARE(said.count(),1);
                const auto text=said.takeFirst().at(1).toString();
                qInfo("%s, %s, %lld ms: %s",id,language,time.elapsed(),qPrintable(text));
                QVERIFY(text.contains("список открытых вопросов"));
            }
            // Through the microphone: the command plays the speech into it.
            if (qEnvironmentVariableIsSet("BIZLINK_TEST_MICROPHONE") && dictation.model()=="small") {
                dictation.start("someone","ru");
                QTRY_COMPARE(dictation.state(),QString("recording"));
                QCOMPARE(QProcess::execute("/bin/sh",{"-c",qEnvironmentVariable("BIZLINK_TEST_MICROPHONE")}),0);
                QTest::qWait(500);
                qInfo("microphone: %d s",dictation.seconds());
                dictation.stop();
                QTRY_COMPARE_WITH_TIMEOUT(dictation.state(),QString("idle"),60000);
                QCOMPARE(dictation.error(),QString());
                const auto text=said.takeFirst().at(1).toString();
                qInfo("microphone: %s",qPrintable(text));
                QVERIFY(text.contains("список открытых вопросов"));
            }
            // Cancelled: no text comes.
            dictation.recognize(sound);
            dictation.cancel();
            QTest::qWait(1500);
            QCOMPARE(said.count(),0);
            QFile::remove(at);
        }
    }

    void interaction()
    {
        QTemporaryDir preferences;
        QVERIFY(preferences.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
        QCoreApplication::setOrganizationName("BizLinkUiTest");
        Languages languages;
        Client client;
        client.setting("look","light");
        qmlRegisterType<VideoSurface>("BizLink",1,0,"VideoSurface");
        qmlRegisterType<ThreadModel>("BizLink",1,0,"ThreadModel");
        qmlRegisterType<RichText>("BizLink",1,0,"RichText");
        Updates updates; // outlives the QML engine that uses it
        Dictation dictation;
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyphs", new GlyphImageProvider);
        engine.rootContext()->setContextProperty("biz", &client);
        engine.rootContext()->setContextProperty("updates", &updates);
        engine.rootContext()->setContextProperty("dictation", &dictation);
        engine.rootContext()->setContextProperty("languages", &languages);
        languages.setEngine(&engine);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        std::function<QQuickItem*(QQuickItem*,QString)> findItem = [&](QQuickItem *node,QString name) -> QQuickItem* {
            if (node->objectName()==name) return node;
            for (auto child:node->childItems())
                if (auto match=findItem(child,name)) return match;
            return nullptr;
        };
        auto item = [&](QString name) { return findItem(window->contentItem(),name); };
        auto capture = [window](const char *name) {
            QTest::qWait(150);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS") + "/" + name + ".png"));
        };
        auto click = [window](QQuickItem *button) {
            QVERIFY(button && button->isVisible());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              button->mapToScene(button->boundingRect().center()).toPoint());
        };
        QTRY_VERIFY(item("login"));
        window->resize(1348,848);
        capture("login");
        click(item("login"));
        QVERIFY(!client.error().isEmpty());
        client.dismiss();
        if (sfb_kerberos_supported()) {
            // The ticket of the system: neither a password nor a user name is asked for.
            QVERIFY(item("password")->isVisible() && item("loginName")->isVisible());
            client.setting("auth",SFB_AUTH_KERBEROS);
            QTRY_VERIFY(!item("password")->isVisible() && !item("loginName")->isVisible());
            QCOMPARE(item("authentication")->property("displayText").toString(),QString("Kerberos"));
            capture("login-kerberos");
            click(item("login"));
            QCOMPARE(client.error(),QString("Укажите SIP-адрес."));
            client.dismiss();
            client.setting("auth",SFB_AUTH_NTLM);
            QTRY_VERIFY(item("password")->isVisible());
        }
        // The page of the organization: no password here either, and whose application it is.
        QVERIFY(!item("application")->isVisible());
        client.setting("auth",SFB_AUTH_BROWSER);
        QTRY_VERIFY(!item("password")->isVisible() && !item("loginName")->isVisible() && item("application")->isVisible());
        QCOMPARE(item("authentication")->property("displayText").toString(),QString("Браузер"));
        QCOMPARE(item("clientName")->property("displayText").toString(),QString("BizLink"));
        client.setting("clientName","official");
        QTRY_COMPARE(item("clientName")->property("displayText").toString(),QString("Официальный клиент"));
        capture("login-browser");
        client.setting("clientName","bizlink");
        client.setting("auth",SFB_AUTH_NTLM);
        QTRY_VERIFY(item("password")->isVisible());
        window->resize(760,560);
        click(item("advanced"));
        QVERIFY(!item("advanced")->property("checked").toBool());
        QTest::keyClick(window,Qt::Key_D,Qt::ControlModifier);
        QTRY_VERIFY(item("compose"));
        QCOMPARE(client.people().size(), 6);
        QCOMPARE(client.messages().size(), 6);
        window->resize(1348,848);
        QTRY_VERIFY(item("preview4") && item("preview4")->isVisible());
        // People who use BizLink have its badge by the name.
        QVERIFY(item("bizlinkBadge0") && item("bizlinkBadge0")->isVisible());
        // The open chat has it in the header too, right after the name.
        const auto *title=item("chatTitle"), *mark=item("chatClientBadge");
        QVERIFY(title && mark && mark->isVisible());
        QCOMPARE(mark->property("name").toString(),QString("logo"));
        QVERIFY(mark->x()-title->x()-title->width()<8);
        // SkyWork Business and Skype have their own, the rest are unknown (Anna, Irina, Maxim, Elena, Oleg, Vera).
        const char *marks[]={"logo","chat","skype","logo","unknown","unknown"};
        for (int i=0;i<6;++i) {
            const auto *mark=item("bizlinkBadge"+QString::number(i));
            QVERIFY(mark);
            QCOMPARE(mark->isVisible(),*marks[i]!=0);
            if (*marks[i]) QCOMPARE(mark->property("name").toString(),QString(marks[i]));
        }
        // Oleg is on the phone, until he is offline or at the computer.
        for (int i=0;i<6;++i) QCOMPARE(item("mobileBadge"+QString::number(i))->isVisible(),i==4);
        QVERIFY(!item("chatMobileBadge")->isVisible());
        {
            auto &oleg=client.peers["oleg@example.org"];
            const auto was=std::exchange(oleg.status,11);
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(!item("mobileBadge4")->isVisible());
            oleg.status=was;
            sfb_event device{};
            device.kind=SFB_EV_BUDDY_INFO; device.a="sip:oleg@example.org"; device.b="on_mobile"; device.c="";
            client.handle(device);
            Q_EMIT client.peopleChanged();
            QTRY_COMPARE(client.personFor("oleg@example.org")["fields"].toMap()["on_mobile"].toString(),QString());
            QVERIFY(!item("mobileBadge4")->isVisible());
            device.c="1";
            client.handle(device);
            QTRY_VERIFY(item("mobileBadge4")->isVisible());
        }
        capture("chats");
        {
            // Room for the window buttons only where they lie over the rail.
            const auto top=[&] { return item("ownButton")->mapToScene({0,0}).y(); };
            const auto usual=top();
            window->setProperty("titleHidden",true);
            QTRY_COMPARE(top(),usual+25);
            window->setProperty("titleHidden",false);
            QTRY_COMPARE(top(),usual);
        }
        {
            // The size of the window and the width of the list are kept for the next run.
            const auto drag=[&](int by) {
                const auto *divider=item("paneDivider");
                QVERIFY(divider);
                const auto from=divider->mapToScene(divider->boundingRect().center()).toPoint();
                QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,from);
                for (int i=1;i<=5;++i) QTest::mouseMove(window,from+QPoint(by*i/5,0));
                QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,from+QPoint(by,0));
            };
            const auto *list=item("sidebar");
            QVERIFY(list);
            const int usual=qRound(list->width());
            drag(-60);
            const int width=qRound(list->width());
            QVERIFY(width<usual-30);
            QCOMPARE(QSettings().value("chatListWidth").toInt(),width);
            window->resize(1200,800);
            QTRY_COMPARE(QSettings().value("windowWidth").toInt(),1200);
            QCOMPARE(QSettings().value("windowHeight").toInt(),800);
            QCOMPARE(qRound(list->width()),width);
            // Folded, the divider does not touch the width it unfolds to.
            client.setting("chatList","folded");
            QTRY_VERIFY(list->width()<200);
            drag(40);
            client.setting("chatList","open");
            QTRY_COMPARE(qRound(list->width()),width);
            // Maximized is kept too, and the size to go back to with it.
            window->showMaximized();
            QTRY_VERIFY(QSettings().value("windowMaximized").toBool());
            QCOMPARE(QSettings().value("windowWidth").toInt(),1200);
            QCOMPARE(QSettings().value("windowHeight").toInt(),800);
            const auto nextRun=[&](QWindow::Visibility visibility) {
                QQmlApplicationEngine next;
                next.addImageProvider("glyphs", new GlyphImageProvider);
                next.rootContext()->setContextProperty("biz", &client);
                next.rootContext()->setContextProperty("updates", &updates);
                next.rootContext()->setContextProperty("dictation", &dictation);
                next.rootContext()->setContextProperty("languages", &languages);
                next.load(QUrl("qrc:/Main.qml"));
                QVERIFY(!next.rootObjects().isEmpty());
                auto *again=qobject_cast<QQuickWindow*>(next.rootObjects().first());
                QVERIFY(again);
                QCOMPARE(again->visibility(),visibility);
                const auto room=again->screen()->availableVirtualSize();
                if (visibility==QWindow::Windowed)
                    QCOMPARE(again->size(),QSize(qMin(1200,room.width()),qMax(560,qMin(800,room.height()))));
                QTRY_VERIFY(findItem(again->contentItem(),"sidebar"));
                // A window too narrow for it leaves the chat its room.
                QTRY_COMPARE(qRound(findItem(again->contentItem(),"sidebar")->width()),qMin(width,again->width()-390));
            };
            nextRun(QWindow::Maximized);
            window->showNormal();
            window->resize(1200,800);
            QTRY_VERIFY(!QSettings().value("windowMaximized").toBool());
            QTRY_COMPARE(QSettings().value("windowWidth").toInt(),1200);
            nextRun(QWindow::Windowed);
            // The other window took the focus along.
            window->requestActivate();
            QTRY_VERIFY(window->isActive());
            QSettings().remove("chatListWidth");
            Q_EMIT client.settingsChanged();
            window->resize(1348,848);
            QTRY_COMPARE(qRound(list->width()),usual);
        }
        {
            // A meeting that is over has a button to join it again; people are added once it is live.
            const auto before=client.selected();
            auto &past=client.peers["past:ui"];
            past.multi=past.meeting=true; past.name="Собрание";
            past.conferenceKey="owner@example.org/ui1";
            past.members={"anna@example.org"};
            past.items={QVariantMap{{"text","Call ended"},{"notice",true},{"date",1}}};
            client.offlineDemo=false;
            client.select("past:ui");
            QTRY_VERIFY(item("returnToMeeting")->isVisible());
            QVERIFY(!item("addPerson")->isVisible());
            QCOMPARE(item("returnToMeeting")->property("text").toString(),QString("Вернуться в собрание"));
            capture("meeting-return");
            {
                // In a narrow header only the icon is left, everything stays inside.
                const auto full=window->size();
                const auto wide=item("returnToMeeting")->width();
                window->resize(window->minimumSize());
                QTRY_VERIFY(item("returnToMeeting")->width()<wide/2);
                capture("meeting-return-small");
                const auto spot=item("returnToMeeting");
                QVERIFY(spot->mapToScene({spot->width(),0}).x()<=window->width());
                window->resize(full);
                QTRY_COMPARE(spot->width(),wide);
                QTest::qWait(150);
            }
            click(item("returnToMeeting"));
            QTRY_VERIFY(!item("returnToMeeting")->isEnabled());
            capture("meeting-returning");
            client.handleExtra({SFB_EV_CHAT_OPEN,"Chat #1",nullptr,"conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:UI1",
                                nullptr,2,0,reinterpret_cast<void *>(0x77)});
            QTRY_VERIFY(!item("returnToMeeting")->isVisible() && item("addPerson")->isVisible());
            QCOMPARE(client.selected(),QString("chat:77"));
            client.offlineDemo=true;
            client.select(before);
            client.peers.remove("chat:77");
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(!item("returnToMeeting")->isVisible());
        }
        {
            // Important: for one message, then the button is off again. The echo is ordinary.
            const auto id=client.selected();
            const int before=client.messagesFor(id).size();
            QVERIFY(!item("important0")->isVisible());
            click(item("importance"));
            // The list of emoji puts the chosen one into the text.
            item("compose")->setProperty("text","");
            for (const auto &face:{"🙄","🤷","🙈","🙉","🙊","💩"}) {
                click(item("emojiButton"));
                QTRY_VERIFY(item((QByteArray("emoji")+face).constData()));
                QTest::qWait(150);
                if (QByteArray(face)=="🙄") capture("emoji");
                click(item((QByteArray("emoji")+face).constData()));
                QTest::qWait(150);
            }
            QCOMPARE(item("compose")->property("text").toString(),QString("🙄🤷🙈🙉🙊💩"));
            item("compose")->setProperty("text","Срочно посмотри");
            capture("important-compose");
            click(item("send"));
            QTRY_COMPARE(client.messagesFor(id).size(),before+2);
            QVERIFY(client.messagesFor(id).at(before).toMap()["important"].toBool());
            QVERIFY(!client.messagesFor(id).at(before+1).toMap()["important"].toBool());
            item("compose")->setProperty("text","Обычное");
            click(item("send"));
            QTRY_COMPARE(client.messagesFor(id).size(),before+4);
            QVERIFY(!client.messagesFor(id).at(before+2).toMap()["important"].toBool());
            // From the other side, with a mark in the notification of a chat that is not open.
            sfb_event im{}; im.kind=SFB_EV_IM; im.a="sip:anna@example.org"; im.b="Горит!"; im.c="Горит!"; im.n1=1;
            client.handle(im);
            QTRY_VERIFY(item("important"+QString::number(before+4)) && item("important"+QString::number(before+4))->isVisible());
            capture("important");
            const bool focused=client.focused;   // the window may be behind another one
            client.offlineDemo=false; client.focused=false;
            QSignalSpy alerts(&client,&Client::notification);
            client.handle(im);
            client.offlineDemo=true; client.focused=focused;
            QCOMPARE(alerts.size(),1);
            QCOMPARE(alerts.first().at(1).toString(),QString("❗ Горит!"));
            auto &items=client.peers[id].items;
            while (items.size()>before) items.removeLast();
            client.peers[id].unread=0;
            Q_EMIT client.messagesChanged();
        }
        {
            // Not delivered: a red mark, and "send again" next to "quote" on hover.
            client.append(client.selected(),"Не дошло",true,{},"failed");
            const auto index=QString::number(client.messagesFor(client.selected()).size()-1);
            QTRY_VERIFY(item("undelivered"+index) && item("undelivered"+index)->isVisible());
            auto mark=item("undelivered"+index);
            QTest::mouseMove(window,mark->mapToScene(QPointF(-40,mark->height()/2)).toPoint());
            QTRY_VERIFY(item("resend"+index) && item("resend"+index)->isVisible());
            QVERIFY(item("reply"+index)->isVisible());
            QVERIFY(item("resend"+index)->x()+item("resend"+index)->width()<=item("reply"+index)->x());
            capture("undelivered");
            QVERIFY(!item("react"+index)->isVisible());
            const int before=client.messagesFor(client.selected()).size();
            auto resend=item("resend"+index);
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,resend->mapToScene(resend->boundingRect().center()).toPoint());
            QTRY_COMPARE(client.messagesFor(client.selected()).size(),before+1);
            QCOMPARE(client.messagesFor(client.selected()).at(before-1).toMap()["text"].toString(),QString("Не дошло"));
            QCOMPARE(client.messagesFor(client.selected()).at(before-1).toMap()["receipt"].toString(),QString("ok"));
            // The rest of the test counts the demo messages: the resent one and its echo go.
            auto &items=client.peers[client.selected()].items;
            items.removeLast(); items.removeLast();
            Q_EMIT client.messagesChanged();
        }
        if (QGuiApplication::platformName()=="offscreen") {
            auto drag=[window](QPoint start){
                QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
                QTest::mouseMove(window,start+QPoint(35,12),30);
                QTest::mouseMove(window,start+QPoint(42,18),30);
                QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(42,18));
            };
            const auto origin=window->position();
            // Without a native menu bar the menu takes the top of the window.
            auto bar=window->property("menuBar").value<QQuickItem*>();
            const int top=bar && bar->isVisible()?qRound(bar->height()):0;
            drag(QPoint(750,top+18));
            QVERIFY(window->position()!=origin);
            window->setPosition(origin);
            drag(QPoint(750,top+50));
            QVERIFY(window->position()!=origin);
            window->setPosition(origin);
            auto foldButton=item("foldList");
            drag(foldButton->mapToScene(foldButton->boundingRect().center()).toPoint());
            QCOMPARE(window->position(),origin);
            drag(QPoint(30,360));
            QCOMPARE(window->position(),origin);
        }
        // The photo in the left pane opens the card with my status and note.
        const auto cardOpen=[&]{ auto name=item("ownName"); return name && name->isVisible(); };
        click(item("ownButton"));
        QTRY_VERIFY(cardOpen());
        capture("own-card");
        click(item("ownButton"));
        QTRY_VERIFY(!cardOpen());
        click(item("ownButton"));
        QTRY_VERIFY(cardOpen());
        QTest::qWait(150);
        click(item("statusButton"));
        QTRY_VERIFY(item("onlineStatus") && item("onlineStatus")->isVisible());
        auto online=item("onlineStatus");
        QTest::mouseMove(window,online->mapToScene(online->boundingRect().center()).toPoint());
        QTRY_VERIFY(online->property("highlighted").toBool());
        capture("status-menu");
        click(item("busyStatus"));
        QCOMPARE(client.presence(),4);
        QTRY_VERIFY(!item("busyStatus") || !item("busyStatus")->isVisible());
        QVERIFY(cardOpen());
        click(item("statusButton"));
        QTRY_VERIFY(item("onlineStatus") && item("onlineStatus")->isVisible());
        click(item("onlineStatus"));
        QCOMPARE(client.presence(),1);
        QTRY_VERIFY(!item("onlineStatus") || !item("onlineStatus")->isVisible());
        click(item("ownNote"));
        QTRY_VERIFY(item("ownNote")->hasActiveFocus());
        const auto noteBefore=client.data()["note"].toString();
        item("ownNote")->setProperty("text","На встрече");
        QTest::keyClick(window,Qt::Key_Return);
        QTRY_VERIFY(!cardOpen());
        QCOMPARE(client.data()["note"].toString(),QString("На встрече"));
        client.status(1,noteBefore);
        click(item("preview4"));
        auto viewer=window->findChild<QObject*>("viewer");
        QVERIFY(viewer);
        QTRY_VERIFY(viewer->property("visible").toBool());
        QTest::keyClick(window,Qt::Key_Escape);
        QTRY_VERIFY(!viewer->property("visible").toBool());
        auto input = item("compose");
        QVERIFY(input && item("messageText5"));
        QCOMPARE(input->property("font").value<QFont>().letterSpacing(),-0.25);
        QCOMPARE(item("messageText5")->property("font").value<QFont>().letterSpacing(),-0.25);
#ifdef Q_OS_MACOS
        input->setProperty("text", "первая\nвторая строка");
        input->forceActiveFocus();
        input->setProperty("cursorPosition", 17);
        QTest::keyClick(window, Qt::Key_Backspace, Qt::ControlModifier);
        QCOMPARE(input->property("text").toString(), QString("первая\nока"));
        input->setProperty("cursorPosition", 7);
        QTest::keyClick(window, Qt::Key_Backspace, Qt::ControlModifier);
        QCOMPARE(input->property("text").toString(), QString("перваяока"));
        input->setProperty("cursorPosition", 3);
        QTest::keyClick(window, Qt::Key_Delete, Qt::ControlModifier);
        QCOMPARE(input->property("text").toString(), QString("пер"));
#endif
        input->setProperty("text", "Черновик");
        client.select("ira@example.org");
        QCOMPARE(input->property("text").toString(), QString());
        QCOMPARE(client.current()["unread"].toInt(), 0);
        client.select("anna@example.org");
        QCOMPARE(input->property("text").toString(), QString("Черновик"));
        click(item("send"));
        QTRY_COMPARE(client.messages().size(), 8);
        QCOMPARE(client.messages().last().toMap()["text"].toString(), QString("Эхо · Черновик"));
        QVERIFY(input->property("text").toString().isEmpty());
        item("filter")->setProperty("text", "Ирина");
        QTRY_COMPARE(item("people")->property("count").toInt(), 1);
        window->resize(760,560);
        capture("compact");
        item("filter")->setProperty("text", "");
        window->resize(1080,714);
        click(item("themeButton"));
        QTRY_VERIFY(window->property("dark").toBool());
        capture("dark");
        window->resize(1348,848);
        QTest::qWait(100);
        click(item("themeButton"));
        QTRY_VERIFY(!window->property("dark").toBool());
        click(item("tab1"));
        QVERIFY(item("thread")->isVisible());
        QTRY_COMPARE(item("people")->property("count").toInt(), 2);
        {
            // Each kind of entry has its own name and colour.
            const auto kind=[&](int row) { return item(("meetingKind"+QString::number(row)).toUtf8().constData())->property("label").toString(); };
            const auto bar=[&](int row) { return item(("meetingBar"+QString::number(row)).toUtf8().constData())->property("color").value<QColor>(); };
            QTRY_VERIFY(item("meetingKind1") && item("meetingKind1")->isVisible());
            QCOMPARE(kind(0),QString("Собрание Skype"));
            QCOMPARE(kind(1),QString("Собрание"));
            const auto was=client.meetings;
            auto own=was.last().toMap();
            own["id"]="own"; own["title"]="Проверить бэкапы"; own["isMeeting"]=false;
            client.meetings.append(own);
            // The answers to the invitations, and a meeting of a series.
            for (const auto answer:{"accept","noResponseReceived","tentative","decline"}) {
                auto row=was.last().toMap();
                row["id"]=answer; row["response"]=answer; row["recurring"]=QString(answer)=="tentative";
                client.meetings.append(row);
            }
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(item("meetingKind2") && item("meetingKind2")->isVisible());
            QCOMPARE(kind(2),QString("Личное"));
            QVERIFY(bar(0)!=bar(1) && bar(1)!=bar(2) && bar(0)!=bar(2));
            QTRY_VERIFY(item("meetingKind6") && item("meetingKind6")->isVisible());
            QCOMPARE(kind(3),QString("Собрание"));
            QCOMPARE(kind(4),QString("Собрание · ждут ответа"));
            QCOMPARE(kind(5),QString("Собрание · под вопросом"));
            QCOMPARE(kind(6),QString("Собрание · отклонено"));
            QVERIFY(!item("meetingBar3")->property("hollow").toBool() && item("meetingBar4")->property("hollow").toBool());
            QVERIFY(!item("meetingRepeats4")->isVisible() && item("meetingRepeats5")->isVisible());
            capture("meeting-kinds");
            client.meetings=was;
            Q_EMIT client.peopleChanged();
            QTRY_COMPARE(item("people")->property("count").toInt(), 2);
        }
        capture("meetings");
        {
            // A new meeting: asked how to enter it, and then it is open.
            const auto before=client.selected();
            const auto ask=[&]{
                click(item("startMeeting"));
                QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
                QTest::qWait(150);
            };
            ask();
            QCOMPARE(item("promptOk")->property("text").toString(),QString("Начать"));
            QVERIFY(item("joinSilently")->isVisible() && !item("promptEntry")->isVisible());
            capture("start-meeting");
            click(item("promptCancel"));
            QTRY_VERIFY(!item("promptOk") || !item("promptOk")->isVisible());
            QCOMPARE(client.selected(),before);
            QTest::qWait(150);
            for (const auto &button:{"promptOk","joinSilently"}) {
                ask();
                click(item(button));
                QTRY_COMPARE(client.selected(),QString("chat:meeting"));
                QCOMPARE(client.current()["title"].toString(),QString("Нет других участников"));   // named after those who come
                QTRY_VERIFY(item("addPerson")->isVisible());
                capture("meeting-started");
                client.select(before);
                client.peers.remove("chat:meeting");
                Q_EMIT client.peopleChanged();
                click(item("tab1"));
                QTest::qWait(200);
            }
        }
        {
            // A meeting for later: with a day, a person and a link.
            click(item("planMeeting"));
            QTRY_VERIFY(item("planTitle") && item("planTitle")->isVisible());
            QTest::qWait(150);
            QVERIFY(!item("planSend")->isEnabled());   // no subject
            item("planTitle")->setProperty("text","Обсуждение бюджета");
            QTRY_VERIFY(item("planSend")->isEnabled());
            const auto day=QDate::currentDate().addDays(1);
            click(item("planDay"));
            QTest::qWait(200);
            capture("plan-day");
            const auto cell=[&]{ return item(("day"+day.toString("yyyyMMdd")).toUtf8().constData()); };
            if (!cell()) click(item("monthAfter"));
            QTRY_VERIFY(cell());
            click(cell());
            QTest::qWait(200);
            QVERIFY(item("planDay")->property("text").toString().startsWith(QLocale(QLocale::Russian).toString(day,"dddd, d MMMM")));
            const auto choose=[&](const char *box,int row) {
                QVERIFY(QMetaObject::invokeMethod(item(box),"activated",Q_ARG(int,row)));
            };
            const auto shown=[&](const char *box){ return item(box)->property("displayText").toString(); };
            // The end follows the start half an hour later, and can be changed.
            click(item("planStart"));
            QTest::qWait(200);
            // The list opens at the time chosen now, so 10:00 can be out of sight.
            const auto list=item("planStartList");
            QVERIFY(list);
            capture("plan-time");
            QVERIFY(QMetaObject::invokeMethod(list,"positionViewAtIndex",Q_ARG(int,20),Q_ARG(int,1)));
            QTRY_VERIFY(item("planStart20"));
            QTest::qWait(50);
            click(item("planStart20"));
            QTest::qWait(200);
            QCOMPARE(shown("planStart"),QString("10:00"));
            QCOMPARE(shown("planEnd"),QString("10:30"));
            click(item("planEnd"));
            QTest::qWait(200);
            QTRY_VERIFY(item("planEnd2"));
            capture("plan-end");
            click(item("planEnd2"));   // the first one is half an hour after the start
            QTest::qWait(200);
            QCOMPARE(shown("planEnd"),QString("11:30"));
            choose("planStart",47);
            QCOMPARE(shown("planStart"),QString("23:30"));
            QCOMPARE(shown("planEnd"),QString("24:00"));
            QCOMPARE(item("planEnd")->property("count").toInt(),1);
            choose("planStart",20);
            QCOMPARE(shown("planEnd"),QString("10:30"));
            choose("planEnd",2);
            choose("planStart",20);   // the same start changes nothing
            QCOMPARE(shown("planEnd"),QString("11:30"));
            QVERIFY(item("planSend")->isEnabled());
            QVERIFY(!item("planWanted")->isVisible());   // nobody to ask yet
            click(item("planAdd"));
            QTRY_VERIFY(item("personQuery") && item("personQuery")->isVisible());
            QTest::qWait(150);
            item("personQuery")->setProperty("text","Ирина");
            QTest::qWait(100);
            item("personQuery")->forceActiveFocus();
            QTest::keyClick(window,Qt::Key_Return);
            QTRY_VERIFY(item("planPerson0"));
            QTest::qWait(200);
            // The time of the person is looked up: free then, busy at one o'clock.
            const auto times=[&]{ return item("planTimes")->property("text").toString(); };
            QTRY_COMPARE(times(),QString("В это время все свободны"));
            capture("plan-meeting");
            choose("planEnd",6);
            QTRY_VERIFY(times().startsWith("Заняты в это время: Ирина"));
            capture("plan-busy");
            choose("planEnd",2);
            // The day of the person: a click on another hour moves the meeting there.
            click(item("planPerson0"));
            QTRY_VERIFY(item("scheduleMeeting") && item("scheduleMeeting")->isVisible());
            QTest::qWait(200);
            const auto hour=[&](int minutes) {
                QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,item("scheduleHours")->mapToScene(QPointF(120,(minutes+10)*44/60.)).toPoint());
            };
            hour(12*60+30);
            QCOMPARE(shown("planStart"),QString("12:30"));
            QCOMPARE(shown("planEnd"),QString("14:00"));
            QTRY_VERIFY(times().startsWith("Заняты в это время: Ирина"));
            capture("plan-schedule");
            const auto dayText=item("planDay")->property("text").toString();
            click(item("scheduleAfter"));
            QVERIFY(item("planDay")->property("text").toString()!=dayText);
            QTRY_VERIFY(times().startsWith("Заняты в это время: Ирина"));   // asked anew
            click(item("scheduleBefore"));
            QCOMPARE(item("planDay")->property("text").toString(),dayText);
            hour(10*60);
            QCOMPARE(shown("planEnd"),QString("11:30"));
            QTRY_COMPARE(times(),QString("В это время все свободны"));
            click(item("scheduleClose"));
            QTest::qWait(250);
            QVERIFY(!item("planPrivate")->property("checked").toBool());
            click(item("planPrivate"));
            QVERIFY(item("planPrivate")->property("checked").toBool());
            choose("planRepeat",3); choose("planReminder",5); choose("planShown",1);
            QTRY_VERIFY(item("planUntil")->isVisible());
            QCOMPARE(item("planReminder")->property("displayText").toString(),QString("30 мин"));
            QCOMPARE(item("planShown")->property("displayText").toString(),QString("Под вопросом"));
            // Formatted as it is typed.
            item("planText")->forceActiveFocus();
            click(item("richBold"));
            QVERIFY(item("planText")->hasActiveFocus());
            for (const char c:{'H','i'}) QTest::keyClick(window,c);
            click(item("richBold"));
            QTest::keyClick(window,'!');
            QTest::keyClick(window,Qt::Key_Return);
            click(item("richBullets"));
            for (const char c:{'o','n','e'}) QTest::keyClick(window,c);
            QTest::keyClick(window,Qt::Key_Return);
            for (const char c:{'t','w','o'}) QTest::keyClick(window,c);
            QTest::keyClick(window,Qt::Key_Return);
            QTest::keyClick(window,Qt::Key_Return);   // out of the list
            QTest::keyClick(window,'z');
            {
                const auto document=item("planText")->property("textDocument").value<QQuickTextDocument*>();
                QCOMPARE(RichText::clean(*document->textDocument(),true).toLower(),QString("<div><b>hi</b>!</div><ul><li>one</li><li>two</li></ul><div>z</div>"));
            }
            capture("plan-rich");
            client.setting("look","dark");
            capture("plan-dark");
            client.setting("look","light");
            click(item("richEmoji")); capture("plan-emoji"); click(item("richEmoji"));
            click(item("richSize")); capture("plan-sizes"); click(item("richSize"));
            click(item("richColor")); capture("plan-colors"); click(item("richColor"));
            click(item("planRepeat")); capture("plan-repeat"); click(item("planRepeat"));
            window->resize(760,560); capture("plan-small"); window->resize(1348,848);
            QTest::qWait(200);
            QVERIFY(item("planWanted")->isVisible() && item("planWanted")->property("checked").toBool());
            click(item("planWanted"));
            QVERIFY(!item("planWanted")->property("checked").toBool());
            // A place means an ordinary meeting, until the user says otherwise.
            const auto skype=[&]{ return item("planSkype")->property("checked").toBool(); };
            QVERIFY(skype());
            item("planPlace")->setProperty("text","Переговорная");
            QVERIFY(!skype());
            QTest::qWait(100);
            capture("plan-place");
            item("planPlace")->setProperty("text","");
            QVERIFY(skype());
            click(item("planSkype")); click(item("planSkype"));
            item("planPlace")->setProperty("text","Переговорная");
            QVERIFY(skype());
            click(item("planSkype"));
            QVERIFY(!skype());
            click(item("planSend"));
            QTRY_VERIFY(item("planClose")->isVisible());
            QTest::qWait(100);
            capture("plan-done");
            const auto row=client.meetings.last().toMap();
            QCOMPARE(row["title"].toString(),QString("Обсуждение бюджета"));
            QCOMPARE(row["location"].toString(),QString("Переговорная"));
            QVERIFY(row["link"].toString().isEmpty() && !item("planCopy")->isVisible());
            QCOMPARE(QDateTime::fromSecsSinceEpoch(row["start"].toLongLong()),QDateTime(day,QTime(10,0)));
            QCOMPARE(row["end"].toLongLong()-row["start"].toLongLong(),90*60);
            QCOMPARE(row["reminder"].toInt(),30);
            QVERIFY(row["recurring"].toBool());
            click(item("planClose"));
            QTest::qWait(200);
            QVERIFY(client.plan.isEmpty());
            client.meetings.removeLast();
            Q_EMIT client.peopleChanged();
            QTRY_COMPARE(item("people")->property("count").toInt(), 2);
        }
        auto bubble=item("bubble2");
        QVERIFY(bubble);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,
                          bubble->mapToScene(bubble->boundingRect().center()).toPoint());
        capture("context");
        QTest::keyClick(window,Qt::Key_Escape);
        QTest::qWait(100);
        click(item("personRow1"));
        QTRY_VERIFY(item("meetingCard")->isVisible());
        QVERIFY(!item("thread")->isVisible());
        QCOMPARE(client.data()["invitation"].toMap()["required"].toStringList().size(),1);
        capture("meeting-card");
        {
            // The status goes by the clock; the header stays while a long title folds into one line.
            const auto was=client.meetings;
            const auto id=item("meetingCard")->property("event").toMap()["id"].toString();
            const auto now=QDateTime::currentSecsSinceEpoch();
            const auto change=[&](const QVariantMap &fields) {
                for (auto &one:client.meetings) {
                    auto row=one.toMap();
                    if (row["id"].toString()!=id) continue;
                    for (auto it=fields.begin();it!=fields.end();++it) row[it.key()]=it.value();
                    one=row;
                }
                Q_EMIT client.peopleChanged();
            };
            const auto at=[&](qint64 from,qint64 to) { change({{"start",now+from},{"end",now+to},{"allDay",false}}); };
            const auto status=[&]{ return item("meetingStatus")->property("text").toString(); };
            at(600,2400);
            QTRY_COMPARE(status(),QString("Начнётся через 10 минут"));
            at(2*3600+60,3*3600);
            QTRY_COMPARE(status(),QString("Начнётся через 2 часа"));
            at(3*86400,3*86400+3600);
            QTRY_COMPARE(status(),QString("Начнётся через 3 дня"));
            at(-3600,-60);
            QTRY_COMPARE(status(),QString("Встреча завершена"));
            change({{"cancelled",true}});
            QTRY_COMPARE(status(),QString("Встреча отменена"));
            QTest::qWait(150);
            capture("meeting-cancelled");
            change({{"cancelled",false},{"link","https://meet.example.org/demo"},{"location","Собрание Skype"},
                    {"title",QString("Обсуждение бюджета на следующий год и планов всех отделов ").repeated(3).trimmed()}});
            at(-60,1800);
            QTRY_COMPARE(status(),QString("Встреча идёт"));
            QTRY_VERIFY(item("joinEvent")->isVisible());
            // The answer to the invitation: given, changed, and declined only after a question.
            QVERIFY(!item("meetingAnswer")->isVisible());   // nobody asks me
            change({{"response","noResponseReceived"},{"recurring",true}});
            QTRY_VERIFY(item("answerAccept")->isVisible());
            QTest::qWait(150);
            capture("meeting-answer");
            click(item("answerAccept"));
            const auto response=[&]{ return item("meetingCard")->property("event").toMap()["response"].toString(); };
            QTRY_COMPARE(response(),QString("accept"));
            QTRY_VERIFY(item("answerGiven")->isVisible() && !item("answerAccept")->isVisible());
            QCOMPARE(item("answerGiven")->property("text").toString(),QString("Вы приняли приглашение"));
            QTest::qWait(150);
            capture("meeting-answered");
            click(item("answerChange"));
            QTRY_VERIFY(item("answerDecline")->isVisible());
            QTest::qWait(100);
            click(item("answerDecline"));
            QTRY_VERIFY(item("promptEntry") && item("promptEntry")->isVisible());
            QTest::qWait(200);
            capture("meeting-decline");
            click(item("promptCancel"));
            QTest::qWait(200);
            QCOMPARE(response(),QString("accept"));
            click(item("answerChange"));
            QTRY_VERIFY(item("answerDecline")->isVisible());
            QTest::qWait(100);
            click(item("answerDecline"));
            QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
            QTest::qWait(200);
            click(item("promptOk"));
            QTRY_COMPARE(response(),QString("decline"));
            QTest::qWait(200);
            client.reply={{"id",id},{"state","failed"},{"error","Exchange · нет связи"}};
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(item("answerError")->isVisible());
            client.reply.clear();
            change({{"response",{}}});
            QTRY_VERIFY(!item("meetingAnswer")->isVisible());
            const auto card=item("meetingCard"), header=item("meetingHeader"), line=item("meetingTitleLine");
            const auto size=window->size();
            window->resize(1000,560);
            QTest::qWait(150);
            capture("meeting-header");
            // In the list the long title ends within its row.
            const auto name=item("personTitle1"), row=item("personRow1");
            QVERIFY(name->property("truncated").toBool());
            QVERIFY(name->mapToItem(row,QPointF(name->width(),0)).x()<=row->width());
            QVERIFY(!item("personTitle0")->property("truncated").toBool());
            const auto whole=header->height();
            QVERIFY(!line->isVisible());
            const auto invitation=client.invitation;
            client.invitation["description"]=QString("Строка приглашения\n").repeated(40);
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(card->property("contentHeight").toReal()>card->height()+300);
            card->setProperty("contentY",300);
            QTRY_VERIFY(line->isVisible());
            QCOMPARE(line->property("lineCount").toInt(),1);
            QCOMPARE(line->opacity(),1.0);
            QVERIFY(header->height()<whole-20);
            QCOMPARE(header->mapToItem(card,QPointF()).y(),0.0);
            QTest::qWait(150);
            capture("meeting-header-folded");
            card->setProperty("contentY",0);
            QTRY_COMPARE(header->height(),whole);
            window->resize(size);
            client.invitation=invitation;
            client.meetings=was;
            Q_EMIT client.peopleChanged();
            QTest::qWait(100);
        }
        {
            QImage wide(1440,400,QImage::Format_RGB32);
            wide.fill(QColor("#4080c0"));
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            QVERIFY(wide.save(&buffer,"PNG"));
            client.pictures={Client::pictureSource(png)};
            Q_EMIT client.invitationPicturesChanged();
            QTRY_VERIFY(item("invitationPicture0"));
            auto picture=item("invitationPicture0");
            QTRY_VERIFY(picture->height()>0);
            QVERIFY(picture->width()<=picture->parentItem()->width());
            QVERIFY(qAbs(picture->width()/picture->height()-3.6)<0.05);
            QTest::qWait(100);
            capture("meeting-picture");
            client.pictures.clear();
            Q_EMIT client.invitationPicturesChanged();
        }
        click(item("tab2"));
        QTRY_COMPARE(item("people")->property("count").toInt(), 2);
        client.clearCalls("anna@example.org");
        QTRY_COMPARE(item("people")->property("count").toInt(), 1);
        click(item("tab3"));
        QTRY_COMPARE(item("people")->property("count").toInt(), 7);
        QVERIFY(item("contactCard")->isVisible());
        {
            // A long note is shown whole, above the buttons.
            const auto id=client.selected();
            const auto was=client.peers[id].fields.value("note");
            QStringList lines{"Коллеги, здравствуйте!","","Оповещаю вас о том, что с понедельника я в отпуске."};
            for (int i=0;i<8;++i) lines+=QString("Строка %1 длинной заметки, которую видно целиком").arg(i);
            const auto before=item("contactCard")->property("contentHeight").toReal();
            client.peers[id].fields["note"]=lines.join("\n");
            Q_EMIT client.peopleChanged();
            QTRY_COMPARE(item("contactNote")->property("text").toString(),lines.join("\n"));
            QVERIFY(!item("contactNote")->property("truncated").toBool());
            QVERIFY(item("contactNote")->property("lineCount").toInt()>=lines.size());
            QTRY_VERIFY(item("contactCard")->property("contentHeight").toReal()>before+100);
            QTest::qWait(150);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/contact-note.png"));
            {
                // The header stays while the card scrolls, and the note folds into one line.
                const auto card=item("contactCard"), header=item("contactHeader"), line=item("contactNoteLine");
                const auto top=[&]{ return header->mapToItem(card,QPointF()).y(); };
                const auto whole=header->height();
                QVERIFY(!line->isVisible());
                QCOMPARE(top(),0.0);
                const auto end=card->property("contentHeight").toReal()-card->height();
                const auto opened=window->size();
                if (end<=0) window->resize(opened.width(),int(whole)+200);
                QTRY_VERIFY(card->property("contentHeight").toReal()>card->height());
                const auto height=card->property("contentHeight").toReal();
                card->setProperty("contentY",20);
                QTRY_COMPARE(header->height(),whole-20);
                QCOMPARE(top(),0.0);
                card->setProperty("contentY",height-card->height());
                QTRY_VERIFY(line->isVisible());
                QCOMPARE(line->opacity(),1.0);
                QCOMPARE(line->property("lineCount").toInt(),1);
                QCOMPARE(line->parentItem()->height(),line->height());
                QVERIFY(header->height()<whole-100);
                QCOMPARE(top(),0.0);
                QCOMPARE(card->property("contentHeight").toReal(),height);
                QTest::qWait(150);
                capture("contact-note-folded");
                card->setProperty("contentY",0);
                QTRY_COMPARE(header->height(),whole);
                QVERIFY(!line->isVisible());
                window->resize(opened);
            }
            {
                // Out of office: an arrow on the status of who is away, a dot at the note.
                auto &peer=client.peers[id];
                const auto status=peer.status;
                const auto badge=[&]{ return item("contactPresence"); };
                QVERIFY(!item("contactOutDot")->isVisible());
                QVERIFY(!badge()->property("ring").toBool());
                peer.fields["note"]=lines.first();
                peer.fields["note_oof"]="1";
                peer.status=10;
                Q_EMIT client.peopleChanged();
                QTRY_VERIFY(badge()->property("ring").toBool());
                QCOMPARE(badge()->property("mark").toString(),QString("back"));
                QVERIFY(item("contactOutDot")->isVisible());
                int dots=0;
                for (int row=0;row<item("people")->property("count").toInt();++row)
                    if (auto dot=item("outDot"+QString::number(row)); dot && dot->isVisible()) ++dots;
                QVERIFY(dots>0);
                QTest::qWait(150);
                capture("contact-out-of-office");
                // Who is here is still shown so.
                peer.status=1;
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(badge()->property("mark").toString(),QString("tick"));
                QVERIFY(badge()->property("out").toBool());
                peer.status=status;
                peer.fields.remove("note_oof");
            }
            client.peers[id].fields["note"]=was;
            Q_EMIT client.peopleChanged();
        }
        {
            // The manager is on the card, the title opens the employees.
            client.select("anna@example.org");
            QTRY_VERIFY(item("organization")->isVisible());
            QTRY_VERIFY(item("manager"));
            QCOMPARE(client.organizationInfo()["manager"].toMap()["uri"].toString(),QString("oleg@example.org"));
            QTest::qWait(150);
            capture("organization");
            const auto card=item("contactCard");
            const auto down=[&]{ card->setProperty("contentY",qMax(0.0,card->property("contentHeight").toReal()-card->height())); QTest::qWait(100); };
            down();
            click(item("organizationToggle"));
            QTRY_COMPARE(client.organizationInfo()["peers"].toList().size(),4);
            QCOMPARE(client.organizationInfo()["chain"].toList().size(),2);
            // Of the colleagues only the person is shown until their title is clicked.
            QTRY_COMPARE(item("peers")->property("count").toInt(),1);
            QTest::qWait(150);
            down();
            capture("organization-closed-peers");
            click(item("peersToggle"));
            QTRY_COMPARE(item("peers")->property("count").toInt(),4);
            click(item("peersToggle"));
            QTRY_COMPARE(item("peers")->property("count").toInt(),1);
            click(item("peersToggle"));
            QTRY_COMPARE(item("peers")->property("count").toInt(),4);
            QCOMPARE(item("employees")->property("count").toInt(),0);
            QTest::qWait(150);
            down();
            capture("organization-open");
            click(item("organizationToggle"));
            QTRY_VERIFY(item("manager"));
            down();
            click(item("manager"));
            QTRY_COMPARE(client.selected(),QString("oleg@example.org"));
            QVERIFY(item("contactCard")->isVisible());
            QTRY_COMPARE(client.organizationInfo()["manager"].toMap()["uri"].toString(),QString("vera@example.org"));
            // The employees of whoever leads somebody.
            down();
            click(item("organizationToggle"));
            QTRY_COMPARE(item("employees")->property("count").toInt(),4);
            QCOMPARE(item("peers")->property("count").toInt(),0);
            QTest::qWait(150);
            down();
            capture("organization-lead");
            client.select("anna@example.org");
        }
        capture("contacts");
        {
            // Since when, for everyone who is not at the computer.
            const auto status=[window](int status,qint64 ago) {
                QVariant text;
                QMetaObject::invokeMethod(window,"statusText",Q_RETURN_ARG(QVariant,text),
                    Q_ARG(QVariant,(QVariantMap{{"status",status},{"lastActive",ago?QDateTime::currentSecsSinceEpoch()-ago:0}})));
                return text.toString();
            };
            QCOMPARE(status(11,2*86400+60),QString("Не в сети 2 дня"));
            QCOMPARE(status(10,86400+60),QString("Не в сети 1 день"));
            QCOMPARE(status(3,2*3600+60),QString("Неактивен 2 часа"));
            QCOMPARE(status(8,5*60+5),QString("Нет на месте 5 минут"));
            QCOMPARE(status(5,5*60+5),QString("Занят, неактивен 5 минут"));
            QCOMPARE(status(5,0),QString("Занят"));
            QCOMPARE(status(11,0),QString("Не в сети"));
            QCOMPARE(status(1,3600),QString("В сети"));
        }
        if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) {
            const auto frame=window->grabWindow();
            const auto scale=qreal(frame.width())/window->width();
            QVERIFY(frame.copy(QRectF(84*scale,24*scale,224*scale,500*scale).toRect())
                .save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/presence.png"));
        }
        auto annaCategories=[&] {
            QStringList categories;
            auto model=engine.toScriptValue(item("people")->property("model"));
            for (int i=0;i<model.property("length").toInt();++i) {
                auto row=model.property(i);
                if (row.property("uri").toString()=="anna@example.org")
                    categories.append(row.property("category").toString());
            }
            return categories;
        };
        const QStringList pinned={":favorites","Команда"};
        const QStringList unpinned={"Команда",":other"};
        auto &groups=client.peers["anna@example.org"].groups;
        groups={"Команда","~","Other Contacts","Pinned Contacts","Избранное"};
        Q_EMIT client.peopleChanged();
        QTRY_COMPARE(annaCategories(),pinned);
        groups={"Команда","Other Contacts"};
        Q_EMIT client.peopleChanged();
        QTRY_COMPARE(annaCategories(),unpinned);
        groups.insert("Favorites");
        Q_EMIT client.peopleChanged();
        QTRY_COMPARE(annaCategories(),pinned);
        client.contact("add","test@example.org","Работа");
        QTRY_COMPARE(item("people")->property("count").toInt(), 8);
        {
            // Contacts are managed from the row's context menu.
            auto menuAction=[&](const QString &uri,const QString &action) {
                int row=-1;
                auto model=engine.toScriptValue(item("people")->property("model"));
                for (int i=0;i<model.property("length").toInt() && row<0;++i)
                    if (model.property(i).property("uri").toString()==uri) row=i;
                QVERIFY(row>=0);
                auto person=item("personRow"+QString::number(row));
                QVERIFY(person);
                QTest::qWait(50);
                QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,
                                  person->mapToScene(QPointF(person->width()/2,person->height()/2)).toPoint());
                const auto name=action+QString::number(row);
                QTRY_VERIFY(item(name) && item(name)->isVisible());
                QTest::qWait(150);
                click(item(name));
                QTest::qWait(150);
            };
            // into the favourites group the account already uses
            menuAction("test@example.org","addFavorite");
            QTRY_VERIFY(client.peers["test@example.org"].groups.contains("Favorites"));
            QTRY_COMPARE(item("people")->property("count").toInt(), 9);
            menuAction("test@example.org","removeFavorite");
            QTRY_COMPARE(client.peers["test@example.org"].groups,QSet<QString>{"Работа"});
            // A directory result is added to the other contacts, not straight to the favourites.
            item("filter")->setProperty("text","Дмитрий");
            QTRY_VERIFY(client.directory.size()==1);
            menuAction("dmitry@example.org","addContact");
            QTRY_COMPARE(client.peers["dmitry@example.org"].groups,QSet<QString>{"Other Contacts"});
            item("filter")->setProperty("text","");
            menuAction("dmitry@example.org","addFavorite");
            QTRY_VERIFY(client.peers["dmitry@example.org"].groups.contains("Favorites"));
            // Leaving the favourites never deletes the contact.
            client.peers["dmitry@example.org"].groups={"Favorites"};
            Q_EMIT client.peopleChanged();
            menuAction("dmitry@example.org","removeFavorite");
            QTRY_COMPARE(client.peers["dmitry@example.org"].groups,QSet<QString>{"Other Contacts"});
            menuAction("dmitry@example.org","removeContact");
            QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
            QTest::qWait(150);
            click(item("promptOk"));
            QTRY_VERIFY(client.peers["dmitry@example.org"].groups.isEmpty());
            {
                // Privacy levels: the menu of a contact and the list by level.
                auto model=[&](int row,const char *key) {
                    return engine.toScriptValue(item("people")->property("model")).property(row).property(key).toString();
                };
                auto rowOf=[&](const QString &uri) {
                    for (int i=0;i<item("people")->property("count").toInt();++i) if (model(i,"uri")==uri) return i;
                    return -1;
                };
                auto choose=[&](const QString &uri,const QString &level,const char *picture=nullptr) {
                    // The list may be made anew while waiting: the row is looked up after that.
                    QTRY_VERIFY(!client.refresh.isActive());
                    QTest::qWait(50);
                    const auto row=QString::number(rowOf(uri));
                    auto person=item("personRow"+row);
                    QVERIFY(person);
                    QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,
                                      person->mapToScene(QPointF(person->width()/2,person->height()/2)).toPoint());
                    QTRY_VERIFY(item("removeContact"+row) && item("removeContact"+row)->isVisible());
                    QPointer<QObject> menu=item("removeContact"+row)->property("menu").value<QObject*>();
                    QTRY_VERIFY(menu && menu->property("opened").toBool());
                    QObject *levels=nullptr;
                    QQuickItem *entry=nullptr;
                    for (int i=0;i<menu->property("count").toInt() && !entry;++i) {
                        QQuickItem *at=nullptr;
                        QMetaObject::invokeMethod(menu,"itemAt",Q_RETURN_ARG(QQuickItem*,at),Q_ARG(int,i));
                        if (!at) continue;
                        levels=at->property("subMenu").value<QObject*>();
                        if (levels && levels->objectName()=="privacyMenu"+row) entry=at;
                    }
                    QVERIFY(entry);
                    // As by hand: over the entry, and the levels open beside it.
                    QTest::qWait(150);
                    QTest::mouseMove(window,entry->mapToScene(entry->boundingRect().center()).toPoint());
                    QTRY_VERIFY(levels->property("opened").toBool());
                    QTest::qWait(150);
                    if (picture) capture(picture);
                    if (level.isEmpty()) return;
                    click(item("privacyMenu"+row+"_"+level));
                    QTRY_VERIFY(!menu || !menu->property("visible").toBool());
                };
                const QString anna="anna@example.org";
                QCOMPARE(client.peers[anna].access,int(SFB_ACCESS_COLLEAGUES));
                QVERIFY(client.peers[anna].accessAuto);
                choose(anna,"300","privacy-menu");
                QCOMPARE(client.peers[anna].access,int(SFB_ACCESS_WORKGROUP));
                QVERIFY(!client.peers[anna].accessAuto);
                // Somebody's status comes while the levels are open: the list is made anew under them.
                choose(anna,"");
                Q_EMIT client.peopleChanged();
                QTest::qWait(300);
                QTest::keyClick(window,Qt::Key_Escape);
                QTest::keyClick(window,Qt::Key_Escape);
                QTest::qWait(150);
                click(item("view_levels"));
                QTRY_COMPARE(model(rowOf(anna),"category"),QString(":level300"));
                QCOMPARE(model(0,"category"),QString(":level400"));   // an empty level is shown as such
                QCOMPARE(model(0,"empty"),QString("true"));
                capture("privacy-levels");
                // Blocking asks first.
                choose(anna,"32000");
                QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
                QTest::qWait(150);
                QCOMPARE(client.peers[anna].access,int(SFB_ACCESS_WORKGROUP));
                click(item("promptOk"));
                QTRY_COMPARE(client.peers[anna].access,int(SFB_ACCESS_BLOCKED));
                QTRY_COMPARE(model(rowOf(anna),"category"),QString(":level32000"));
                QTest::qWait(150);
                choose(anna,"automatic");
                QCOMPARE(client.peers[anna].access,int(SFB_ACCESS_COLLEAGUES));
                QVERIFY(client.peers[anna].accessAuto);
                // A blocked stranger is listed, or could not be unblocked; other strangers are not.
                client.handleExtra({SFB_EV_ACCESS,"sip:rude@other.org",nullptr,nullptr,nullptr,SFB_ACCESS_BLOCKED,0,nullptr});
                QTRY_COMPARE(model(rowOf("rude@other.org"),"category"),QString(":level32000"));
                client.handleExtra({SFB_EV_ACCESS,"sip:rude@other.org",nullptr,nullptr,nullptr,SFB_ACCESS_EXTERNAL,1,nullptr});
                QTRY_COMPARE(rowOf("rude@other.org"),-1);
                client.peers.remove("rude@other.org");
                // The server took its levels back: the groups again, and nothing to choose.
                const auto kept=client.peers;
                client.handleExtra({SFB_EV_ACCESS,nullptr,nullptr,nullptr,nullptr,0,0,nullptr});
                QTRY_VERIFY(!item("view_levels")->isVisible());
                QVERIFY(item("view_status")->isVisible());
                QTRY_COMPARE(model(rowOf(anna),"category").startsWith(":level"),false);
                client.privacy(anna,SFB_ACCESS_BLOCKED);
                QCOMPARE(client.peers[anna].access,0);
                client.peers=kept;
                Q_EMIT client.peopleChanged();
                QTRY_VERIFY(item("view_levels")->isVisible());
                QTest::qWait(150);
                // By status: the available first, everyone once; a new status moves the person.
                click(item("view_status"));
                QTRY_COMPARE(model(rowOf(anna),"category"),QString(":status1"));
                QStringList order, once;
                for (int i=0;i<item("people")->property("count").toInt();++i) { order << model(i,"category"); once << model(i,"uri"); }
                QCOMPARE(QSet<QString>(once.cbegin(),once.cend()).size(),once.size());
                int contacts=0;
                for (const auto &p:client.peers) contacts+=!p.groups.isEmpty();
                QCOMPARE(once.size(),contacts);
                const QStringList sections{":status1",":status4",":status6",":status8",":status10",":status0"};
                QVERIFY(std::is_sorted(order.cbegin(),order.cend(),[&](const QString &a,const QString &b){ return sections.indexOf(a)<sections.indexOf(b); }));
                QCOMPARE(model(rowOf("max@example.org"),"category"),QString(":status4"));
                QCOMPARE(model(rowOf("oleg@example.org"),"category"),QString(":status8"));
                QCOMPARE(model(rowOf("vera@example.org"),"category"),QString(":status10"));
                capture("contacts-status");
                client.peers[anna].status=6;
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(model(rowOf(anna),"category"),QString(":status6"));
                QCOMPARE(rowOf(anna),rowOf("max@example.org")+1);   // after the busy one
                client.peers[anna].status=1;
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(model(rowOf(anna),"category"),QString(":status1"));
                click(item("view_groups"));
                QTRY_COMPARE(model(rowOf(anna),"category").startsWith(":"),true);
                QTRY_COMPARE(model(rowOf(anna),"category").startsWith(":status"),false);
            }
            // The call log: one entry, then every call with the person.
            client.recentCalls={QVariantMap{{"uri","anna@example.org"},{"start",300},{"kind","Исходящий"},{"duration",205}},
                                QVariantMap{{"uri","anna@example.org"},{"start",200},{"kind","Входящий"}},
                                QVariantMap{{"uri","anna@example.org"},{"start",100},{"kind","Пропущенный"}},
                                QVariantMap{{"uri","ira@example.org"},{"start",50},{"kind","Исходящий"}}};
            Q_EMIT client.peopleChanged();
            click(item("tab2"));
            QTRY_COMPARE(item("people")->property("count").toInt(), 4);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) {
                // A conference call is shown with the group picture.
                client.recentCalls.append(QVariantMap{{"uri","owner@example.org;gruu;opaque=app:conf:audio-video:id:abc"},{"start",40},{"kind","Исходящий"}});
                Q_EMIT client.peopleChanged();
                capture("calls");
                {
                    auto *clear=item("clearCalls");
                    QTest::mouseMove(window,clear->mapToScene(QPointF(clear->width()/2,clear->height()/2)).toPoint());
                    QTRY_VERIFY(clear->property("hovered").toBool());
                    client.setting("look","dark");
                    QTest::qWait(200);
                    capture("calls-dark");
                    client.setting("look","light");
                }
                client.recentCalls.removeLast();
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(item("people")->property("count").toInt(), 4);
            }
            // Only the missed ones, the old Russian kind included.
            click(item("calls_missed"));
            QTRY_COMPARE(item("people")->property("count").toInt(), 1);
            capture("calls-missed");
            click(item("calls_incoming"));
            QTRY_COMPARE(item("people")->property("count").toInt(), 1);
            QCOMPARE(engine.toScriptValue(item("people")->property("model")).property(0).property("start").toInt(),200);
            click(item("calls_outgoing"));
            QTRY_COMPARE(item("people")->property("count").toInt(), 2);
            {
                // Every filter is in sight in the narrowest list too.
                const auto size=window->size();
                window->resize(800,size.height());
                auto *filters=item("callFilters");
                QTRY_VERIFY(filters->width()<=250);
                QTest::qWait(100);
                capture("calls-narrow");
                for (const char *name:{"calls_all","calls_incoming","calls_outgoing","calls_missed"}) {
                    auto *button=item(name);
                    QVERIFY2(button->x()+button->width()<=filters->width() && button->y()+button->height()<=filters->height(),name);
                }
                window->resize(size);
                QTRY_VERIFY(filters->width()>300);
            }
            click(item("calls_all"));
            QTRY_COMPARE(item("people")->property("count").toInt(), 4);
            {
                // The buttons of the chosen call are in the middle of the card, under the name.
                auto *page=item("cardActions");
                while (page && !page->property("recent").isValid()) page=page->parentItem();
                QVERIFY(page);
                page->setProperty("recent",QVariantMap{{"uri","anna@example.org"},{"title","Анна"},{"start",300},{"kind","Исходящий"},{"duration",205}});
                auto *actions=item("cardActions");
                QTRY_VERIFY(actions->isVisible() && actions->width()>0);
                capture("call-card");
                if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) {
                    client.setting("look","dark");
                    QTest::qWait(200);
                    capture("call-card-dark");
                    client.setting("look","light");
                }
                QVERIFY(qAbs(actions->x()+actions->width()/2-actions->parentItem()->width()/2)<=1);
                // One row: the width was enough for every button.
                QCOMPARE(actions->height(),46.);
                page->setProperty("recent",QVariantMap{});
            }
            menuAction("anna@example.org","deleteCall");
            QTRY_COMPARE(client.recentCalls.size(),3);
            QCOMPARE(client.recentCalls.at(0).toMap().value("start").toLongLong(),200);
            menuAction("anna@example.org","deleteCallsWith");
            QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
            QTest::qWait(150);
            click(item("promptOk"));
            QTRY_COMPARE(client.recentCalls.size(),1);
            QCOMPARE(client.recentCalls.at(0).toMap().value("uri").toString(),QString("ira@example.org"));
            // A conversation is deleted from the chats list.
            client.append("ira@example.org","Удалить меня",false);
            click(item("tab0"));
            QTRY_VERIFY(!client.peers["ira@example.org"].items.isEmpty());
            menuAction("ira@example.org","deleteChat");
            QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
            QTest::qWait(150);
            click(item("promptOk"));
            QTRY_VERIFY(client.peers["ira@example.org"].items.isEmpty());
            click(item("tab3"));
        }
        // Not at the computer: inactive first, away later, each after its own time.
        client.updateIdle(119);
        QVERIFY(client.present);
        client.updateIdle(899);
        QVERIFY(!client.present);   // new conversations may go to the phone
        QCOMPARE(client.presence(),1);
        client.updateIdle(901);
        QCOMPARE(client.presence(),3);
        client.updateIdle(0);
        QCOMPARE(client.presence(),1);
        client.updateIdle(901);
        client.updateIdle(1801);
        QCOMPARE(client.presence(),8);
        client.updateIdle(0);
        QCOMPARE(client.presence(),1);
        client.setting("inactiveMinutes",60);
        client.setting("awayMinutes",60);
        client.updateIdle(3599);
        QCOMPARE(client.presence(),1);
        client.updateIdle(3601);
        QCOMPARE(client.presence(),3);
        client.ownStatus=14;   // a meeting has begun meanwhile
        client.updateIdle(0);
        QCOMPARE(client.presence(),14);
        client.status(1,"");
        client.updateIdle(7201);
        QCOMPARE(client.presence(),8);
        client.updateIdle(0);
        client.setting("inactiveMinutes",15);
        client.setting("awayMinutes",15);
        // A duplicated screen: do not disturb for that time, then what was before.
        client.status(4,"");
        client.updateMirrored(true);
        QCOMPARE(client.presence(),6);
        client.updateMirrored(false);
        QCOMPARE(client.presence(),4);
        client.updateMirrored(true);
        client.status(1,"");   // the user's own choice stays
        client.updateMirrored(true);
        QCOMPARE(client.presence(),1);
        client.updateMirrored(false);
        QCOMPARE(client.presence(),1);
        client.status(7,"");
        client.updateMirrored(true);
        QCOMPARE(client.presence(),7);
        client.updateMirrored(false);
        client.status(1,"");
        client.status(6,"Совещание");
        client.updateIdle(1801);
        client.updateIdle(0);
        QCOMPARE(client.presence(),6);
        QCOMPARE(client.data()["note"].toString(),QString("Совещание"));
        client.group("new","anna@example.org",{});
        QVERIFY(client.current()["multi"].toBool());
        capture("group-chat");
        {
            // A participant is found by name: a contact, or a stranger from the address book.
            const auto room=client.selected();
            const auto rows=[&]{ return item("personList")->property("count").toInt(); };
            click(item("addPerson"));
            QTRY_VERIFY(item("personQuery") && item("personQuery")->isVisible());
            QTRY_VERIFY(rows()>1);
            capture("invite-picker");
            item("personQuery")->setProperty("text","Анна"); // in the chat already
            QTRY_COMPARE(rows(),0);
            item("personQuery")->setProperty("text","левин"); // not a contact
            QTRY_COMPARE(rows(),1);
            capture("invite-directory");
            QVERIFY(QMetaObject::invokeMethod(item("personQuery"),"accepted"));
            QTRY_VERIFY(client.peers[room].members.contains("dmitry@example.org"));
            QTRY_VERIFY(!item("personQuery") || !item("personQuery")->isVisible());
            QVERIFY(client.directory.isEmpty()); // the contact list searched for nothing
            QCOMPARE(client.selected(),room);
        }
        QCOMPARE(client.current()["members"].toStringList().size(),3);
        client.media("audio","anna@example.org");
        QVERIFY(!client.data()["calls"].toList().isEmpty());
        // Never a window of its own: a call is in the chat it belongs to.
        const auto windows=[] {
            int count=0;
            for (auto *candidate:QGuiApplication::allWindows()) count+=candidate->isVisible() && qobject_cast<QQuickWindow*>(candidate);
            return count;
        };
        auto callItem=[&](QString name) {
            auto view=item("callView");
            auto found=view?findItem(view,name):nullptr;
            return found?found:item(name);
        };
        auto clickCall=[&](QString name) {
            auto button=callItem(name);
            QVERIFY(button && button->isVisible());
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,
                              button->mapToScene(button->boundingRect().center()).toPoint());
        };
        const auto barTitle=[&]{ auto bar=callItem("callBar"); return bar?bar->property("title").toString():QString(); };
        const auto inSight=[&](const char *name) { auto found=item(name); return found && found->isVisible(); };
        const auto on=[&](const QString &name) { return callItem(name)->mapRectToScene(callItem(name)->boundingRect()); };
        const auto held=[&](bool on) {
            if (on) client.calls["held"]={{"key","held"},{"uri","anna@example.org"},{"screen",true},{"incoming",true},{"state",4}};
            else client.calls.remove("held");
            Q_EMIT client.peopleChanged();
        };
        {
            client.contact("open","anna@example.org",{});
            QTRY_VERIFY(inSight("callView"));
            QTest::qWait(200);
            QCOMPARE(windows(),1);
            QVERIFY(!item("conversation")->isVisible());
            QVERIFY(!callItem("picture")->isVisible());
            client.calls["demo"]["state"]=4;
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(callItem("muteCall")->isEnabled());
            // The list makes room for the call; the user may have it back.
            QTRY_VERIFY(inSight("unfoldList") && item("listPanel")->width()<70);
            QTest::qWait(100);
            capture("chat-call");
            click(item("unfoldList"));
            QTRY_VERIFY(inSight("foldList") && item("listPanel")->width()>200);
            QTest::qWait(100);
            click(item("foldList"));
            QTRY_VERIFY(inSight("unfoldList"));
            QTest::qWait(100);
            QVERIFY(client.settings().value("chatList").toString()!="folded");
            // With the chat closed a message is not read; it is once the chat is open.
            QVERIFY(!callItem("callChat")->isVisible());
            client.append("anna@example.org","Вижу вас",false);
            QCOMPARE(client.peers["anna@example.org"].unread,1);
            clickCall("toggleCallChat");
            QTRY_VERIFY(callItem("callChat")->isVisible());
            QCOMPARE(callItem("callChat")->property("peerId").toString(),QString("anna@example.org"));
            QTRY_COMPARE(client.peers["anna@example.org"].unread,0);
            QTest::qWait(150);
            QVERIFY(on("callStage").right()<=on("callChat").left());
            capture("chat-call-chat");
            clickCall("toggleCallChat");
            QTRY_VERIFY(!callItem("callChat")->isVisible());
            // Their camera takes the whole place, and goes when they turn it off.
            const auto camera=[&](int on) {
                client.calls["demo"]["cameraOff"]=!on;
                Q_EMIT client.peopleChanged();
            };
            client.calls["demo"]["video"]=true;
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(callItem("picture")->isVisible());
            camera(0);
            QTRY_VERIFY(!callItem("picture")->isVisible());
            camera(1);
            QTRY_VERIFY(callItem("picture")->isVisible());
            // Our own camera: in the corner, with or without their picture.
            client.calls["demo"]["camera"]=true;
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(callItem("ownCamera")->isVisible());
            QTest::qWait(150);
            QVERIFY(on("picture").contains(on("ownCamera")));
            QVERIFY(on("ownCamera").width()<on("picture").width()/2);
            capture("chat-call-both");
            camera(0);
            QTRY_VERIFY(!callItem("picture")->isVisible());
            QVERIFY(callItem("ownCamera")->isVisible());
            QVERIFY(on("callStage").contains(on("ownCamera")));
            capture("chat-call-own");
            client.calls["demo"]["camera"]=false;
            client.calls["demo"].remove("video");
            client.calls["demo"].remove("cameraOff");
            // The screen they show is in the same place.
            held(true);
            QTRY_VERIFY(callItem("picture")->isVisible() && !callItem("ownCamera")->isVisible());
            QCOMPARE(callItem("picture")->property("callKey").toString(),QString("held"));
            QCOMPARE(windows(),1);
            capture("chat-call-screen");
            held(false);
            QTRY_VERIFY(!callItem("picture")->isVisible());
            // From another chat there is a way back.
            client.contact("open","oleg@example.org",{});
            QTRY_VERIFY(inSight("showCall"));
            QVERIFY(!inSight("callView") && item("conversation")->isVisible());
            QTest::qWait(150);
            // In the rail, between the tabs and the theme, also in the smallest window.
            const auto inRail=[&] {
                const auto tile=on("showCall");
                return tile.top()>=on("tab3").bottom() && tile.bottom()<=on("themeButton").top()
                    && tile.right()<=on("listPanel").left() && item("railCalls")->height()>=tile.height();
            };
            QVERIFY(inRail());
            QCOMPARE(item("showCallText")->property("text").toString(),client.personFor("anna@example.org").value("title").toString());
            const auto started=client.calls["demo"].value("started");
            client.calls["demo"]["started"]=QDateTime::currentSecsSinceEpoch()-754;
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(item("showCallText")->property("text").toString().startsWith("12:3"));
            capture("call-in-rail");
            {   // The list of chats says where the call is, in its line and on the folded photo.
                const auto rowOf=[&](const QString &uri) {
                    const auto rows=item("people")->property("model").toList();
                    for (int i=0;i<rows.size();++i) if (rows[i].toMap()["uri"].toString()==uri) return QString::number(i);
                    return QString("-");
                };
                const auto anna=rowOf("anna@example.org"), oleg=rowOf("oleg@example.org");
                const auto line=[&](const QString &row) { return item("chatLine"+row)->property("text").toString(); };
                const auto seen=[&](const QString &name) { auto it=item(name); return it && it->isVisible(); };
                const bool wasFolded=inSight("unfoldList");
                if (!wasFolded) click(item("foldList"));
                QTRY_VERIFY(seen("foldedCall"+anna));
                QVERIFY(!seen("foldedCall"+oleg));
                capture("call-in-list-folded");
                click(item("unfoldList"));
                QTRY_VERIFY(seen("chatCallMark"+anna));
                QVERIFY(!seen("chatCallMark"+oleg));
                QVERIFY(line(anna).startsWith("Идёт звонок · 12:"));
                QVERIFY(!line(oleg).startsWith("Идёт звонок"));
                capture("call-in-list");
                client.calls["demo"]["state"]=2;
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(line(anna),QString("Вызов…"));
                client.calls["demo"]["state"]=4;
                Q_EMIT client.peopleChanged();
                if (wasFolded) click(item("foldList"));
            }
            client.calls["demo"]["started"]=started;
            Q_EMIT client.peopleChanged();
            const auto full=window->size();
            window->resize(window->minimumSize());
            QTest::qWait(150);
            QVERIFY(inRail());
            capture("call-in-rail-small");
            window->resize(full);
            QTest::qWait(150);
            click(item("showCall"));
            QTRY_COMPARE(client.selected(),QString("anna@example.org"));
            QTRY_VERIFY(inSight("callView"));
            // In the smallest window the chat takes the place of the picture.
            const auto size=window->size();
            window->resize(window->minimumSize());
            QTest::qWait(150);
            clickCall("toggleCallChat");
            QTRY_VERIFY(callItem("callChat")->isVisible() && !callItem("callStage")->isVisible());
            QTest::qWait(100);
            QVERIFY(on("callChat").right()<=window->width() && on("endCall").right()<=window->width());
            capture("chat-call-small");
            clickCall("toggleCallChat");
            QTRY_VERIFY(callItem("callStage")->isVisible());
            window->resize(size);
            QTest::qWait(150);
        }
        held(true);
        QTRY_VERIFY(callItem("picture")->isVisible());
        callItem("callView")->setProperty("preferCamera",true);
        clickCall("toggleCallChat");
        QTRY_VERIFY(callItem("callChat")->isVisible());
        callItem("compose")->setProperty("text","Черновик звонка");
        clickCall("toggleCallChat");
        QTRY_VERIFY(!callItem("callChat")->isVisible());
        clickCall("toggleCallChat");
        QTRY_VERIFY(callItem("callChat")->isVisible());
        QCOMPARE(callItem("compose")->property("text").toString(),QString("Черновик звонка"));
        callItem("compose")->setProperty("text",QString{});
        client.calls["demo"]["state"]=2;
        Q_EMIT client.peopleChanged();
        QTRY_COMPARE(callItem("callStatus")->property("text").toString(),QString("Вызов…"));
        // Dialled through a new conversation: the window names the person, not the conference.
        const auto dialled=client.calls["demo"]["uri"];
        client.calls["demo"]["uri"]="owner@example.org;gruu;opaque=app:conf:audio-video:id:NEW1";
        const auto conference=client.calls["demo"]["uri"].toString();
        client.calls["held"]["uri"]=conference;
        client.peers[conference].order=1;
        Q_EMIT client.peopleChanged();
        QTRY_VERIFY(barTitle().startsWith("Собрание"));
        client.calls["demo"]["person"]="anna@example.org";
        Q_EMIT client.peopleChanged();
        QTRY_VERIFY(barTitle().startsWith(client.peers["anna@example.org"].name));
        QCOMPARE(callItem("callBar")->property("title").toString(),client.peers["anna@example.org"].name);
        {
            // A conference lists the people in it; a call to one person does not.
            const auto shown=[&] { auto all=callItem("attendees"); return all?all->property("count").toInt():-1; };
            const auto state=client.calls["demo"]["state"];
            auto &room=client.peers["chat:roster"];
            room.multi=true;
            room.attendees={{"anna@example.org",{"Анна",true,true,1,2}},{client.user,{"Я",true,false,3,0}}};
            client.calls["demo"]["chat"]="chat:roster";
            client.calls["demo"]["state"]=4;
            Q_EMIT client.peopleChanged();
            QTest::qWait(100);
            QCOMPARE(shown(),0);
            room.attendees.insert("guest@example.org",{"Гость",true,false,4,0});
            Q_EMIT client.peopleChanged();
            QTRY_COMPARE(shown(),3);
            callItem("callView")->setProperty("preferCamera",true);   // it is a new view in another chat
            QTRY_VERIFY(callItem("attendees")->isVisible());
            QVERIFY(callItem("callStatus")->property("text").toString().contains("3 участника"));
            const auto shot=[&](const char *name) {
                if (!qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) return;
                QTest::qWait(200);
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/"+name));
            };
            {
                // Alone in a conference: our own tile and a line that nobody has come. A call to a person has neither.
                const auto everybody=room.attendees;
                room.attendees={{client.user,everybody[client.user]}};
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(shown(),0);
                client.calls["demo"].remove("person");
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(shown(),1);
                QTRY_VERIFY(callItem("aloneInCall")->isVisible());
                QTest::qWait(100);
                QVERIFY(on("aloneInCall").top()>on("tile:"+client.user).bottom());
                QVERIFY(on("aloneInCall").bottom()<on("callStage").bottom());
                shot("call-alone.png");
                const auto full=window->size();
                window->resize(window->minimumSize());
                QTest::qWait(150);
                clickCall("toggleCallChat");   // it takes the place of the tiles here
                QTRY_VERIFY(callItem("aloneInCall")->isVisible());
                QTest::qWait(100);
                QVERIFY(on("callStage").contains(on("tile:"+client.user)) && on("aloneInCall").bottom()<on("callStage").bottom());
                shot("call-alone-small.png");
                clickCall("toggleCallChat");
                window->resize(full);
                client.calls["demo"]["person"]="anna@example.org";
                room.attendees=everybody;
                Q_EMIT client.peopleChanged();
                QTRY_COMPARE(shown(),3);
                QVERIFY(!callItem("aloneInCall")->isVisible());
                QTest::qWait(150);
            }
            const auto speaks=[&](quint32 source) { client.calls["demo"]["speaker"]=source; Q_EMIT client.peopleChanged(); };
            // Equal tiles; the frame is around whoever speaks, the user too.
            const QString anna="anna@example.org", guest="guest@example.org";
            const auto framed=[&](const QString &who) { return callItem("speaking:"+who)->isVisible(); };
            QCOMPARE(callItem("tile:"+anna)->size(),callItem("tile:"+guest)->size());
            QVERIFY(!framed(anna) && !framed(guest) && !framed(client.user));
            // A microphone that is off is seen; ours by our own button.
            const auto off=[&](const QString &who) { return callItem("muted:"+who)->isVisible(); };
            QVERIFY(!off(anna) && !off(guest) && !off(client.user));
            room.attendees["anna@example.org"].muted=true;
            client.calls["demo"]["muted"]=true;
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(off(anna) && !off(guest) && off(client.user));
            shot("call-attendees-muted.png");
            room.attendees["anna@example.org"].muted=false;
            client.calls["demo"].remove("muted");
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(!off(anna) && !off(client.user));
            {
                // A presenter manages the others; everybody else only sees who is there.
                const auto shown=[&](const QString &name) { auto it=callItem(name); return it && it->isVisible(); };
                const auto state=[&](const QString &who) { return callItem("attendeeState:"+who)->property("text").toString(); };
                room.focus="sip:guest@example.org;gruu;opaque=app:conf:focus:id:MANAGE";
                Q_EMIT client.peopleChanged();
                click(callItem("callParticipants"));
                QTRY_VERIFY(shown("attendeeList") && shown("attendeeState:"+anna));
                QVERIFY(!shown("muteAll") && !shown("attendAll") && !shown("lockMeeting") && !shown("manage:"+anna));
                QVERIFY(shown("inviteByMail"));
                room.presenters={client.user,anna,guest};
                Q_EMIT client.peopleChanged();
                QTRY_VERIFY(shown("muteAll") && shown("lockMeeting") && shown("manage:"+anna) && !shown("manage:"+client.user));
                QCOMPARE(state(anna),QString("Выступающий"));
                QCOMPARE(state(guest),QString("Организатор"));
                QTest::qWait(200);
                shot("meeting-panel.png");
                click(callItem("muteAll"));
                QTRY_VERIFY(room.attendees[anna].muted && room.attendees[guest].muted && !room.attendees[client.user].muted);
                QTRY_COMPARE(state(anna),QString("Выступающий · микрофон выключен"));
                QVERIFY(!callItem("muteAll")->isEnabled());
                click(callItem("attendAll"));
                QCOMPARE(room.presenters,QSet<QString>({client.user,guest}));   // not the organizer
                click(callItem("lockMeeting"));
                QTRY_VERIFY(room.locked && shown("meetingLocked"));
                if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) {
                    client.setting("look","dark");
                    shot("meeting-panel-dark.png");
                    client.setting("look","light");
                    QTest::qWait(100);
                }
                click(callItem("lockMeeting"));
                QTRY_VERIFY(!room.locked && !shown("meetingLocked"));
                const auto command=[&](const char *name) {
                    click(callItem("manage:"+anna));
                    QTRY_VERIFY(shown(name));
                    QTest::qWait(150);
                    shot("meeting-person-menu.png");
                    click(callItem(name));
                };
                command("attendeeRole");
                QTRY_VERIFY(room.presenters.contains(anna));
                QTest::qWait(200);
                command("attendeeRemove");
                QTRY_VERIFY(shown("promptOk"));
                QVERIFY(room.attendees.contains(anna));   // asked first
                QTest::qWait(150);
                click(callItem("promptOk"));
                QTRY_VERIFY(!room.attendees.contains(anna) && room.attendees.size()==2);
                QTest::qWait(200);
                click(callItem("meetingPanelClose"));
                QTRY_VERIFY(!shown("attendeeList"));
                room.attendees.insert(anna,{"Анна",true,true,1,2});
                room.attendees[guest].muted=false;
                room.presenters.clear(); room.focus.clear();
                Q_EMIT client.peopleChanged();
                QTRY_VERIFY(callItem("tile:"+anna));
                QTest::qWait(150);
            }
            speaks(4);
            QTRY_VERIFY(framed(guest) && !framed(anna));
            shot("call-attendees.png");
            {   // Our screen is shown in the conference: the people stay in sight, the button ends the screen alone.
                client.calls["ours"]={{"key","ours"},{"uri",client.calls["demo"]["uri"]},{"screen",true},{"state",4}};
                Q_EMIT client.peopleChanged();
                QTRY_VERIFY(callItem("shareCall")->property("highlighted").toBool());
                QVERIFY(callItem("shareCall")->isVisible() && callItem("attendees")->isVisible());
                QCOMPARE(shown(),3);
                shot("call-attendees-presenting.png");
                client.calls.remove("ours");
                Q_EMIT client.peopleChanged();
                QTRY_VERIFY(!callItem("shareCall")->property("highlighted").toBool());
                QVERIFY(client.calls.contains("demo") && callItem("attendees")->isVisible());
            }
            speaks(3);
            QTRY_VERIFY(framed(client.user) && !framed(guest));
            // The picture of a camera is in the tile of its owner, whoever speaks.
            client.calls["demo"]["video"]=true;
            client.calls["demo"]["videoSource"]=2u;
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(callItem("picture")->isVisible());
            const auto place=callItem("picture")->mapRectToScene(callItem("picture")->boundingRect());
            const auto tile=callItem("tile:"+anna)->mapRectToScene(callItem("tile:"+anna)->boundingRect());
            QVERIFY(tile.contains(place));
            // Ours is in our own tile.
            client.calls["demo"]["camera"]=true;
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(callItem("ownCamera")->isVisible());
            QVERIFY(callItem("tile:"+client.user)->mapRectToScene(callItem("tile:"+client.user)->boundingRect())
                    .contains(callItem("ownCamera")->mapRectToScene(callItem("ownCamera")->boundingRect())));
            shot("call-attendees-camera.png");
            client.calls["demo"]["camera"]=false;
            client.calls["demo"]["videoSource"]=99u;   // somebody not in the list
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(!callItem("picture")->isVisible());
            for (const auto field:{"speaker","video","videoSource"}) client.calls["demo"].remove(field);
            client.peers.remove("chat:roster");
            client.calls["demo"].remove("chat");
            client.calls["demo"]["state"]=state;
            Q_EMIT client.peopleChanged();
            QTRY_COMPARE(shown(),0);
        }
        client.calls["demo"].remove("person");
        client.calls["demo"]["uri"]=dialled;
        client.calls["held"]["uri"]=dialled;
        Q_EMIT client.peopleChanged();
        QTRY_VERIFY(barTitle().startsWith(client.peers["anna@example.org"].name));
        QTRY_COMPARE(client.selected(),QString("anna@example.org"));
        client.peers.remove(conference);
        QTRY_VERIFY(inSight("callView"));
        callItem("callView")->setProperty("preferCamera",true);
        QVERIFY(!callItem("muteCall")->isEnabled());
        QVERIFY(!callItem("shareCall")->isEnabled());
        if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
            QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/call-window.png"));
        {
            // The chat's background is behind the call, but not behind a picture.
            const auto look=client.settings().value("look").toString();
            client.setting("chatTheme","forest");
            QTRY_VERIFY(callItem("callBarCard")->isVisible());
            QCOMPARE(callItem("callStage")->property("color").value<QColor>().alpha(),0);
            for (bool dark:{false,true}) {
                client.setting("look",dark?"dark":"light");
                QTRY_COMPARE(window->property("dark").toBool(),dark);
                QTest::qWait(150);
                if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                    QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+(dark?"/call-glass-dark.png":"/call-glass.png")));
            }
            client.setting("look",look);
            client.setting("chatTheme","");
        }
        client.calls["demo"]["state"]=4;
        client.calls["demo"]["started"]=QDateTime::currentSecsSinceEpoch()-65;
        Q_EMIT client.peopleChanged();
        QTRY_VERIFY(callItem("muteCall")->isEnabled());
        clickCall("muteCall");
        QTRY_VERIFY(client.calls["demo"]["muted"].toBool());
        {
            // The first recording asks, the next ones do not.
            const auto shown=[&](const char *name) { auto *popup=window->findChild<QObject*>(name); return popup && popup->property("visible").toBool(); };
            const auto inPopup=[&](const QString &name) {
                std::function<QQuickItem*(QQuickItem*)> find=[&](QQuickItem *node)->QQuickItem* {
                    if (node->objectName()==name && node->isVisible()) return node;
                    for (auto child:node->childItems()) if (auto match=find(child)) return match;
                    return nullptr;
                };
                return find(window->contentItem()->parentItem()?window->contentItem()->parentItem():window->contentItem());
            };
            client.setting("recordingToldInChat",false);
            click(callItem("recordCall"));
            QTRY_VERIFY(shown("recordConsent"));
            QVERIFY(!client.calls["demo"]["recording"].toBool());
            capture("record-consent");
            QTRY_VERIFY(inPopup("recordAgree"));
            click(inPopup("recordAgree"));
            QTRY_VERIFY(client.calls["demo"]["recording"].toBool());
            QTRY_VERIFY(!shown("recordConsent") && callItem("recordingMark")->isVisible());
            QVERIFY(callItem("callStatus")->property("text").toString().contains("идёт запись"));
            QTest::qWait(300);
            capture("record-call");
            click(callItem("recordCall"));
            QTRY_VERIFY(!client.calls["demo"]["recording"].toBool());
            click(callItem("recordCall"));
            QTRY_VERIFY(client.calls["demo"]["recording"].toBool());
            click(callItem("recordCall"));

            // The panel: the list, and a deletion that asks.
            QTemporaryDir place;
            client.recorded.setFolder(place.path());
            QVERIFY(QMetaObject::invokeMethod(window,"openRecordings"));
            QTRY_VERIFY(inPopup("recordingsEmpty"));
            for (const auto &who:{QStringLiteral("Анна Волкова"),QStringLiteral("Совещание по проекту")}) {
                QFile wav(client.recorded.prepare("anna@example.org",who));
                QVERIFY(wav.open(QIODevice::WriteOnly) && wav.write(QByteArray(44+75*64000,'\0'))>0);
            }
            client.recorded.refresh();
            QTRY_VERIFY(inPopup("recordingDelete1"));
            QVERIFY(inPopup("recordingInfo0")->property("text").toString().contains("1:15"));
            QTest::qWait(200);
            click(inPopup("recordingDelete1"));
            QTRY_VERIFY(inPopup("recordingConfirm1"));
            QCOMPARE(client.recorded.items().size(),2);
            capture("recordings");
            click(inPopup("recordingConfirm1"));
            QTRY_COMPARE(client.recorded.items().size(),1);
            if (Dictation::available()) {
                // Without a speech model it offers to download one.
                QTRY_VERIFY(inPopup("recordingTranscribe0"));
                click(inPopup("recordingTranscribe0"));
                QTRY_VERIFY(inPopup("modelNeeded") && inPopup("modelDownload"));
                QVERIFY(client.recorded.working().isEmpty());
                capture("recording-model");
            }
            {
                // The text: who, when, what.
                const auto file=client.recorded.items().first().toMap()["file"].toString();
                auto note=Recordings::note(file);
                note["group"]=true;
                note["lines"]=QJsonArray{
                    QJsonObject{{"at",1000},{"mine",true},{"text","Добрый день, коллеги. Начнём с плана поставок на январь."}},
                    QJsonObject{{"at",7400},{"mine",false},{"who","Анна Волкова"},{"text","Здравствуйте. Склад готов принять двенадцать тысяч коробок до десятого числа, если перевозчик подтвердит машины. Договор пришлю завтра утром."}},
                    QJsonObject{{"at",3725000},{"mine",false},{"text","Тогда я проверю цены."}}};
                QVERIFY(Recordings::write(file,note));
                client.recorded.refresh();
                QTRY_VERIFY(inPopup("recordingText0"));
                click(inPopup("recordingText0"));
                QTRY_VERIFY(inPopup("transcriptCopy") && inPopup("lineText2"));
                QCOMPARE(inPopup("lineWho1")->property("text").toString(),QString("Анна Волкова"));
                capture("recording-text");
                click(inPopup("transcriptCopy"));
                QCOMPARE(QGuiApplication::clipboard()->text(),client.recorded.plainText(file));
                QVERIFY(client.recorded.plainText(file).contains("[1:02:05] Участник: Тогда я проверю цены."));
                // Into a document: both kinds, with what XML does not like.
                QVERIFY(inPopup("transcriptSave"));
                note["title"]="Планы <A&B>\x01";
                QVERIFY(Recordings::write(file,note));
                const auto saved=[&](const QString &name) {
                    QFile made(place.path()+"/"+name);
                    return client.recorded.exportText(file,made.fileName()) && made.open(QIODevice::ReadOnly)?made.readAll():QByteArray();
                };
                const auto docx=saved("text.docx"), txt=saved("text.txt");
                QVERIFY(docx.startsWith("PK\x03\x04") && docx.contains("Планы &lt;A&amp;B&gt;</w:t>") && docx.contains("Тогда я проверю цены."));
                QVERIFY(txt.contains("[1:02:05] Участник: Тогда я проверю цены."));
                QVERIFY(!client.recorded.exportText(file,place.path()+"/none/text.docx"));
                if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) QFile::copy(place.path()+"/text.docx",qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/text.docx");
                click(inPopup("transcriptBack"));
                QTRY_VERIFY(inPopup("recordingText0"));
            }
            QTRY_VERIFY(inPopup("recordingsClose"));
            click(inPopup("recordingsClose"));
            QTRY_VERIFY(!shown("recordings"));
            client.recorded.setFolder({});
        }
        QTRY_VERIFY(callItem("callStatus")->property("text").toString().contains("микрофон выключен"));
        {
            // Our screen over RDP: the bar says that somebody asks and controls, and takes it back.
            const auto status=[&]{ return callItem("callStatus")->property("text").toString(); };
            const auto back=[&]{ return callItem("takeControlBack"); };
            client.calls["ours"]={{"key","ours"},{"uri","anna@example.org"},{"screen",true},{"incoming",false},{"state",4}};
            const auto control=[&](int state) { client.calls["ours"]["control"]=state; Q_EMIT client.peopleChanged(); };
            control(SFB_CONTROL_AVAILABLE);
            QVERIFY(!back()->isVisible());
            control(SFB_CONTROL_REQUESTED);
            QTRY_VERIFY(status().contains("просит управление вашим экраном"));
            QVERIFY(!back()->isVisible() && !callItem("controlScreen")->isVisible());
            control(SFB_CONTROL_GRANTED);
            QTRY_VERIFY(back()->isVisible());
            QVERIFY(status().contains("вашим экраном управляют"));
            QTest::qWait(150);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/call-controlled.png"));
            client.calls.remove("ours");
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(!back()->isVisible());
        }
        {
            // A screen we are shown over RDP: the button asks for control, the bar tells how it goes.
            // (Not a number for a key: there is no native view to put a picture in.)
            auto button=[&]{ return callItem("controlScreen"); };
            const auto status=[&]{ return callItem("callStatus")->property("text").toString(); };
            QVERIFY(!button()->isVisible());
            callItem("callView")->setProperty("preferCamera",false);
            client.calls.remove("held");
            client.calls["view"]={{"key","view"},{"uri","anna@example.org"},{"screen",true},{"incoming",true},{"state",4},
                                {"picture",QSize(1000,600)},{"control",int(SFB_CONTROL_AVAILABLE)}};
            const auto control=[&](int state) { client.calls["view"]["control"]=state; Q_EMIT client.peopleChanged(); };
            control(SFB_CONTROL_AVAILABLE);
            QTRY_VERIFY(button()->isVisible());
            QCOMPARE(button()->property("tip").toString(),QString("Запросить управление экраном"));
            auto surface=callItem("picture");
            QVERIFY(surface && surface->isVisible());
            QCOMPARE(surface->property("picture").toSize(),QSize(1000,600));
            QVERIFY(!surface->property("controlling").toBool());
            client.calls["view"]["controlRefused"]=true;
            control(SFB_CONTROL_AVAILABLE);
            QTRY_VERIFY(status().contains("в управлении отказано"));
            control(SFB_CONTROL_REQUESTED);
            QTRY_VERIFY(status().contains("ждём разрешения на управление"));
            QVERIFY(!surface->property("controlling").toBool());
            control(SFB_CONTROL_GRANTED);
            QTRY_VERIFY(surface->property("controlling").toBool());
            QVERIFY(status().contains("вы управляете экраном"));
            QCOMPARE(button()->property("tip").toString(),QString("Прекратить управление экраном"));
            QTest::qWait(150);
            if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/call-control.png"));
            client.calls.remove("view");
            callItem("callView")->setProperty("preferCamera",true);
            held(true);
            QTRY_VERIFY(!button()->isVisible());
        }
        // Sharing starts with a choice of display, each shown with a preview.
        clickCall("shareCall");
        QTRY_VERIFY(callItem("screenOption1") && callItem("screenOption1")->isVisible());
        QVERIFY(callItem("screenOption0")->property("current").toBool());
        QTest::qWait(150);
        clickCall("screenOption1");
        QTRY_VERIFY(callItem("screenOption1")->property("current").toBool());
        if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
            QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/screen-picker.png"));
        clickCall("screenPickerShare");
        QTRY_VERIFY(client.calls.contains("demo-share"));
        QCOMPARE(client.calls["demo-share"]["display"].toInt(),2);
        QVERIFY(!client.calls["demo-share"]["rdp"].toBool());
#ifdef SFB_RDP
        // With the control: asked for each time.
        clickCall("shareCall");
        QTRY_VERIFY(!client.calls.contains("demo-share"));
        clickCall("shareCall");
        QTRY_VERIFY(callItem("screenPickerControl")->isVisible());
        QVERIFY(!callItem("screenPickerControl")->property("checked").toBool());
        QTest::qWait(150);
        clickCall("screenPickerControl");
        QTRY_VERIFY(callItem("screenPickerControl")->property("checked").toBool());
        if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS"))
            QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/screen-picker-control.png"));
        clickCall("screenPickerShare");
        QTRY_VERIFY(client.calls.contains("demo-share"));
        QVERIFY(client.calls["demo-share"]["rdp"].toBool());
#endif
        clickCall("shareCall");
        QTRY_VERIFY(!client.calls.contains("demo-share"));
        client.activateNotification("oleg@example.org");
        QTRY_VERIFY(inSight("showCall") && !inSight("callView"));
        QTest::qWait(150);
        click(item("showCall"));
        QTRY_VERIFY(inSight("callView") && callItem("callChat")->isVisible());   // open, as it was left
        const auto count=client.messagesFor("anna@example.org").size();
        callItem("compose")->setProperty("text","Из окна звонка");
        clickCall("send");
        QTRY_COMPARE(client.messagesFor("anna@example.org").size(),count+2);
        // A third person joins: found by a part of the name, the call becomes a group one.
        clickCall("addToCall");
        QTRY_VERIFY(callItem("personQuery") && callItem("personQuery")->isVisible());
        QTRY_VERIFY(callItem("personList")->property("count").toInt()>1);
        if (qEnvironmentVariableIsSet("BIZLINK_SCREENSHOTS")) {
            QTest::qWait(150);
            QVERIFY(window->grabWindow().save(qEnvironmentVariable("BIZLINK_SCREENSHOTS")+"/person-picker.png"));
        }
        callItem("personQuery")->setProperty("text","anna@example.org"); // in the call already
        QTRY_COMPARE(callItem("personList")->property("count").toInt(),0);
        callItem("personQuery")->setProperty("text","oleg@");
        QTRY_COMPARE(callItem("personList")->property("count").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(callItem("personQuery"),"accepted"));
        QTRY_VERIFY(barTitle().startsWith("Групповой звонок"));
        held(false);
        // The conference is in its own chat.
        QTRY_COMPARE(client.selected(),QString("chat:call"));
        QCOMPARE(callItem("callChat")->property("peerId").toString(),QString("chat:call"));
        QCOMPARE(windows(),1);
        QCOMPARE(client.peers["chat:call"].members.size(),3);
        QVERIFY(client.calls.contains("demo"));
        QTRY_VERIFY(!inSight("personPicker") && !inSight("personQuery"));
        QTest::qWait(150);
        clickCall("endCall");
        QVERIFY(client.data()["calls"].toList().isEmpty());
        QTRY_VERIFY(!item("callView") && item("conversation")->isVisible());
        {
            // Without the call the list is back. It folds into the photos by hand, and stays so.
            QTRY_VERIFY(inSight("foldList") && item("listPanel")->width()>200);
            QTest::qWait(100);
            const auto width=item("listPanel")->width();
            client.peers["oleg@example.org"].unread=3;
            Q_EMIT client.peopleChanged();
            click(item("foldList"));
            QTRY_VERIFY(inSight("ownAvatar") && inSight("foldedPerson0"));
            QTRY_VERIFY(item("listPanel")->width()<70);
            QVERIFY(!inSight("filter") && !inSight("ownName"));
            for (const auto name:{"unfoldList","foldedPerson0"})
                QVERIFY(qAbs(on(name).center().x()-on("listPanel").center().x())<=1);
            QCOMPARE(client.settings().value("chatList").toString(),QString("folded"));
            QTest::qWait(200);
            capture("list-folded");
            // Folded by hand before a call, it is not opened after it.
            client.calls["demo"]={{"key","demo"},{"uri","anna@example.org"},{"state",4}};
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(inSight("callView"));
            client.calls.remove("demo");
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(!item("callView"));
            QTest::qWait(100);
            QVERIFY(inSight("unfoldList"));
            for (int i=0;i<2;++i) {
                click(item("personRow"+QString::number(i)));
                QTest::qWait(50);
                QVERIFY(client.selected()!="chat:call" || i==0);
            }
            click(item("tab3"));
            QTRY_VERIFY(inSight("foldedPerson0"));
            capture("list-folded-contacts");
            click(item("tab1"));   // meetings have no photos
            QTRY_VERIFY(item("listPanel")->width()>200 && !inSight("foldList"));
            click(item("tab0"));
            QTRY_VERIFY(inSight("unfoldList"));
            QTest::qWait(100);
            click(item("unfoldList"));
            QTRY_COMPARE(item("listPanel")->width(),width);
            QVERIFY(inSight("filter"));
            client.peers["oleg@example.org"].unread=0;
        }
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        client.activateNotification("meeting:1");
        QTRY_VERIFY(item("meetingCard")->isVisible());
        client.activateNotification("anna@example.org");
        QTRY_VERIFY(item("compose")->isVisible());
        if (QGuiApplication::platformName()=="offscreen") {
            auto mime=new QMimeData;
            QImage photo(":/icon_128x128.png");
            mime->setImageData(photo);
            mime->setText("image fallback");
            QApplication::clipboard()->setMimeData(mime);
            input->forceActiveFocus();
            auto count=client.messages().size();
            QTimer::singleShot(100,&client,[]{
                if (auto box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                    box->done(QMessageBox::Yes);
            });
            QTest::keyClick(window,Qt::Key_V,Qt::ControlModifier);
            QTRY_COMPARE(client.messages().size(),count+1);
            QVERIFY(input->property("text").toString().isEmpty());
            QTRY_VERIFY(item("preview"+QString::number(count)) && item("preview"+QString::number(count))->isVisible());
            QApplication::clipboard()->clear();
            const auto picture=preferences.filePath("BizLink.png");
            QVERIFY(QFile::copy(":/icon_128x128.png",picture));
            client.attachment(client.selected(),true,"BizLink.png",picture,QFileInfo(picture).size());
            const auto received=QString::number(count+1);
            QTRY_VERIFY(item("preview"+received) && item("preview"+received)->isVisible());
            capture("attachments");
            UrlReceiver receiver;
            QDesktopServices::setUrlHandler("file",&receiver,"record");
            click(item("attachment"+received));
            QDesktopServices::unsetUrlHandler("file");
            QCOMPARE(receiver.last.toLocalFile(),picture);
        }
        {
            // Editing my message in the composer, then deleting it; the draft waits meanwhile.
            const auto id=client.selected();
            client.append(id,"> Анна:\n> Когда?\n\nВо вторник",true,{},"ok");
            client.setDraft(id,"черновик");
            const auto last=client.messages().size()-1;
            const auto row=QString::number(last);
            const auto message=[&]{ return client.messages().at(last).toMap(); };
            const auto choose=[&](const QString &command){
                QTRY_VERIFY(item("messageText"+row) && item("messageText"+row)->isVisible());
                QTest::qWait(200);
                auto text=item("messageText"+row);
                QTest::mouseClick(window,Qt::RightButton,{},text->mapToScene(text->boundingRect().center()).toPoint());
                QTRY_VERIFY(item(command+row) && item(command+row)->isVisible());
                QTest::qWait(150);
                capture(qPrintable(command));
                click(item(command+row));
            };
            choose("editAction");
            QTRY_VERIFY(item("editBar")->isVisible());
            QCOMPARE(input->property("text").toString(),QString("Во вторник"));
            QTest::keyClick(window,Qt::Key_Escape);
            QTRY_VERIFY(!item("editBar")->isVisible());
            QCOMPARE(input->property("text").toString(),QString("черновик"));
            choose("editAction");
            QTRY_VERIFY(item("editBar")->isVisible());
            input->setProperty("text","В среду");
            QCOMPARE(client.draft(id),QString("черновик"));
            capture("editing");
            click(item("send"));
            QTRY_COMPARE(message()["text"].toString(),QString("> Анна:\n> Когда?\n\nВ среду"));
            QVERIFY(message()["edited"].toBool());
            QCOMPARE(input->property("text").toString(),QString("черновик"));
            QCOMPARE(client.messages().size(),last+1);
            QTest::qWait(200);
            capture("edited");
            choose("deleteMessage");
            QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
            QTest::qWait(200);
            capture("delete-message");
            click(item("promptOk"));
            QTRY_VERIFY(message()["deleted"].toBool());
            QTest::qWait(300);
            capture("deleted");
            // Without BizLink there: a correction goes as a message, and nothing can be deleted.
            client.peers[id].items.removeLast();
            client.bizlinkUsers.remove(id);
            client.append(id,"Встреча во вторник",true,{},"ok");
            Q_EMIT client.peopleChanged();
            choose("editAction");
            QTRY_VERIFY(item("editBar")->isVisible());
            QVERIFY(!item("deleteMessage"+row) || !item("deleteMessage"+row)->isVisible());
            input->setProperty("text","Встреча в среду");
            capture("correcting");
            click(item("send"));
            QTRY_COMPARE(message()["text"].toString(),QString("Встреча в среду"));
            QCOMPARE(client.messages().size(),last+1);
            QCOMPARE(client.peers[id].items.last().toMap()["text"].toString(),QString("Исправление: Встреча в среду"));
            QTest::qWait(200);
            capture("corrected");
            client.bizlinkUsers.insert(id);
            client.setDraft(id,{});
            client.peers[id].items.removeLast(); client.peers[id].items.removeLast();
            Q_EMIT client.peopleChanged();
            Q_EMIT client.messagesChanged();
        }
        {
            // A reaction: the heart next to "quote", a choice, the mark on the bubble.
            client.append(client.selected(),"Отчёт готов, посмотрите\nпожалуйста",false);
            const auto last=client.messages().size()-1;
            const auto row=QString::number(last);
            const auto reaction=[&]{ return client.messages().at(last).toMap()["reaction"].toString(); };
            const auto pick=[&](const QString &choice){
                QTRY_VERIFY(item("messageText"+row) && item("messageText"+row)->isVisible());
                QTest::qWait(150);
                auto text=item("messageText"+row);
                QTest::mouseMove(window,text->mapToScene(text->boundingRect().center()).toPoint());
                QTRY_VERIFY(item("react"+row)->isVisible());
                const auto *heart=item("react"+row), *quote=item("reply"+row);
                QVERIFY(heart->x()>=quote->x()+quote->width() || heart->x()+heart->width()<=quote->x());
                click(item("react"+row));
                QTRY_VERIFY(item(choice) && item(choice)->isVisible());
                QTest::qWait(150);
            };
            QVERIFY(!client.messages().at(last).toMap()["mine"].toBool());
            pick("reactionChoice1");
            QVERIFY(!item("reactionHint")->isVisible());
            capture("reaction-picker");
            click(item("reactionChoice1"));
            QTRY_COMPARE(reaction(),QString("❤️"));
            QTRY_VERIFY(item("reaction"+row+"_0") && item("reaction"+row+"_0")->isVisible());
            capture("reaction");
            click(item("reaction"+row+"_0"));
            QTRY_COMPARE(reaction(),QString());
            // Someone with another client gets a message: not shown here, the draft stays.
            client.bizlinkUsers.remove(client.selected());
            Q_EMIT client.peopleChanged();
            client.setDraft(client.selected(),"черновик");
            const auto text=client.messages().at(last).toMap()["text"].toString();
            pick("reactionChoice0");
            QVERIFY(item("reactionHint")->isVisible());
            capture("reaction-message");
            click(item("reactionChoice0"));
            QTRY_COMPARE(reaction(),QString("👍"));
            QCOMPARE(client.messages().size(),last+1);
            const auto sent=client.peers[client.selected()].items.last().toMap()["text"].toString();
            QVERIFY(sent.startsWith("> ") && sent.contains(text.section('\n',0,0)) && sent.endsWith("\n\n👍"));
            QTRY_VERIFY(item("reaction"+row+"_0") && item("reaction"+row+"_0")->isVisible());
            QCOMPARE(client.draft(client.selected()),QString("черновик"));
            QCOMPARE(input->property("text").toString(),QString("черновик"));
            capture("reaction-sent");
            client.setDraft(client.selected(),{});
            client.bizlinkUsers.insert(client.selected());
            auto &items=client.peers[client.selected()].items;
            items.removeLast(); items.removeLast();
            Q_EMIT client.peopleChanged();
            Q_EMIT client.messagesChanged();
        }
        {
            // The thread stays at its end whatever arrives, down to the last message's time.
            auto thread=item("thread");
            const auto kept=client.peers[client.selected()].items;
            const auto gap=[&]{
                return thread->property("originY").toReal()+thread->property("contentHeight").toReal()
                    +thread->property("bottomMargin").toReal()-thread->height()-thread->property("contentY").toReal();
            };
            const QString who=client.selected();
            const auto atEnd=[&]{ QTest::qWait(120); return qAbs(gap())<1; };
            const auto picture=[&]{
                client.append(who,"File sent · BizLink.png",true,{},"ok");
                auto m=client.peers[who].items.last().toMap();
                m["fileName"]="BizLink.png"; m["image"]="qrc:/icon_128x128.png"; m["size"]="17 кБ";
                client.peers[who].items.last()=m;
                Q_EMIT client.messagesChanged();
            };
            // A full history: each new message pushes the oldest one out, the count stays.
            for (int i=0;i<220;++i) client.append(who,QString("Строка %1").arg(i),i%2);
            QCOMPARE(client.messages().size(),200);
            QTRY_VERIFY(atEnd());
            client.append(who,"у них как цитата будет",false);
            QTRY_VERIFY2(atEnd(),qPrintable(QString::number(gap())));
            client.append(who,QString("Длинное сообщение. ").repeated(20),false);
            QTRY_VERIFY2(atEnd(),qPrintable(QString::number(gap())));
            picture();
            QTRY_VERIFY2(atEnd(),qPrintable(QString::number(gap())));
            // A row that grows afterwards does not leave the end; someone reading above stays there.
            {
                auto m=client.peers[who].items.last().toMap();
                m.remove("image"); m.remove("fileName"); m["text"]=QString("Стало длиннее. ").repeated(60);
                client.peers[who].items.last()=m;
                Q_EMIT client.messagesChanged();
            }
            QTRY_VERIFY2(atEnd(),qPrintable(QString::number(gap())));
            QVERIFY(QMetaObject::invokeMethod(thread,"flick",Q_ARG(qreal,0),Q_ARG(qreal,2500)));
            QTRY_VERIFY(gap()>100 && !thread->property("moving").toBool());
            QVERIFY(!thread->property("follow").toBool());
            const auto above=gap();
            {
                auto m=client.peers[who].items.last().toMap();
                m["receipt"]="failed";
                client.peers[who].items.last()=m;
                Q_EMIT client.messagesChanged();
            }
            QTest::qWait(150);
            QVERIFY2(gap()>100,qPrintable(QString("%1 %2").arg(above).arg(gap())));
            client.append(who,"новое",false);
            QTRY_VERIFY2(atEnd(),qPrintable(QString::number(gap())));
            client.peers[who].items=kept;
            Q_EMIT client.messagesChanged();
            QTest::qWait(200);
        }
        const auto index=QString::number(client.messages().size());
        const QString message="Встреча в пятницу\nв 15:00, верно?";
        client.append(client.selected(),message,false);
        QTRY_VERIFY(item("messageText"+index));
        QTest::qWait(100);
        auto body=item("messageText"+index);
        auto center=body->mapToScene(body->boundingRect().center()).toPoint();
        auto selectPart=[&]{
            body->forceActiveFocus();
            const QString fragment="в пятницу\nв 15:00";
            const int start=message.indexOf(fragment);
            const int end=start+fragment.size();
            QVERIFY(QMetaObject::invokeMethod(body,"select",Q_ARG(int,start),Q_ARG(int,end)));
            QCOMPARE(body->property("selectedText").toString(),fragment);
        };
        auto arrow=[&]{
            QTest::mouseMove(window,center);
            QTRY_VERIFY(item("reply"+index)->isVisible());
            click(item("reply"+index));
        };
        arrow();
        QTRY_COMPARE(item("quoteExcerpt")->property("text").toString(),QString("Встреча в пятницу в 15:00, верно?"));
        click(item("cancelQuote"));
        selectPart();
        arrow();
        QTRY_COMPARE(item("quoteExcerpt")->property("text").toString(),QString("в пятницу в 15:00"));
        click(item("cancelQuote"));
        selectPart();
        // Closing the quote bar relayouts and scrolls the thread over the next frames.
        // Aim at the message only once it stops moving.
        QTRY_VERIFY(!item("quoteBar")->isVisible());
        for (QPoint last;;) {
            center=body->mapToScene(body->boundingRect().center()).toPoint();
            if (center==last)
                break;
            last=center;
            QTest::qWait(50);
        }
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,center);
        QTest::qWait(100);
        QTRY_VERIFY(item("quoteAction"+index) && item("quoteAction"+index)->isVisible());
        click(item("quoteAction"+index));
        QTRY_VERIFY(item("quoteExcerpt")->isVisible());
        QCOMPARE(item("quoteAuthor")->property("text").toString(),QString("Цитата: Анна Волкова"));
        QCOMPARE(item("quoteExcerpt")->property("text").toString(),QString("в пятницу в 15:00"));
        QTRY_COMPARE(item("quoteBar")->height(),32.0);
        capture("quote");
        input->setProperty("text","Да");
        click(item("send"));
        QCOMPARE(client.messages().at(index.toInt()+1).toMap()["text"].toString(),
                 QString("> Анна Волкова:\n> в пятницу\n> в 15:00\n\nДа"));
        QVERIFY(!item("quoteExcerpt")->isVisible());
        {
            const QString key="ui";
            const auto threadHeight=item("thread")->height();
            client.transfers[key]={{"key",key},{"serial",1},{"live",true},{"uri",client.selected()},
                {"name","Отчёт.pdf"},{"incoming",false},{"size",qint64(4000)},{"done",qint64(1000)},{"state",int(SFB_FT_PROGRESS)}};
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(item("transfer"+key) && item("transfer"+key)->isVisible());
            auto row=item("transfer"+key);
            auto fill=findItem(row,"transferFill"), track=findItem(row,"transferProgress");
            QVERIFY(fill && track && fill->isVisible());
            QTRY_COMPARE(qRound(fill->width()),qRound(track->width()/4));
            QVERIFY(findItem(row,"transferSize")->property("text").toString().contains(" из "));
            QVERIFY(findItem(row,"transferCancel")->isVisible());
            // The transfer floats over the thread: the chat and its wallpaper keep their size.
            QCOMPARE(item("thread")->height(),threadHeight);
            // ...and scrolls up so the last message stays above the progress bar.
            QTRY_VERIFY(item("thread")->property("atYEnd").toBool());
            capture("transfer");
            // progress updates the same row in place, the bar moves on from where it was
            client.transfers[key]["done"]=qint64(2000);
            Q_EMIT client.peopleChanged();
            QTRY_COMPARE(qRound(fill->width()),qRound(track->width()/2));
            QCOMPARE(item("transfer"+key),row);
            client.transfers[key]["done"]=qint64(4000);
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(!findItem(item("transfer"+key),"transferFill")->isVisible());
            QCOMPARE(findItem(item("transfer"+key),"transferStatus")->property("text").toString(),QString("Собеседник получает файл…"));
            client.transfers[key]["state"]=int(SFB_FT_DONE);
            Q_EMIT client.peopleChanged();
            QTRY_VERIFY(findItem(item("transfer"+key),"transferDismiss")->isVisible());
            QVERIFY(!findItem(item("transfer"+key),"transferCancel")->isVisible());
            QCOMPARE(findItem(item("transfer"+key),"transferStatus")->property("text").toString(),QString("Отправлен"));
            click(findItem(item("transfer"+key),"transferDismiss"));
            QTRY_VERIFY(!item("transfer"+key));
        }
        // The backend stores JPEG bytes under a .img extension.
        const auto avatarPath=preferences.filePath("avatar.img");
        QImage avatar(96,96,QImage::Format_RGB32);
        avatar.fill(QColor("#c52358"));
        QVERIFY(avatar.save(avatarPath,"JPEG"));
        auto pathBytes=avatarPath.toUtf8();
        sfb_event photo{};
        photo.kind=SFB_EV_PHOTO;
        photo.a="sip:Alex@Example.org";
        photo.b=pathBytes.constData();
        client.handle(photo);
        auto own=item("ownAvatar");
        QVERIFY(own);
        auto rendered=[&]{
            const auto frame=window->grabWindow();
            auto pt=own->mapToScene(own->boundingRect().center())*(qreal(frame.width())/window->width());
            return frame.pixelColor(pt.toPoint()).name();
        };
        QTRY_COMPARE_WITH_TIMEOUT(rendered(),QImage(avatarPath).pixelColor(48,48).name(),2500);
        avatar.fill(QColor("#2264ac"));
        QVERIFY(avatar.save(avatarPath,"JPEG"));
        client.handle(photo);
        QTRY_COMPARE_WITH_TIMEOUT(rendered(),QImage(avatarPath).pixelColor(48,48).name(),2500);
        auto badge=own->findChild<QObject*>("presenceBadge");
        QVERIFY(badge);
        for (int status=1; status<18; ++status) {
            // as the server reports it (status() maps to what can be published)
            client.ownStatus=status; client.ownNote="";
            Q_EMIT client.peopleChanged();
            const QString expected=(status==1 || status==2)?"tick":
                (status==3 || status==7 || status==8 || status==9)?"clock":
                (status==6 || status==16 || status==17)?"minus":status==15?"back":"";
            QCOMPARE(badge->property("mark").toString(),expected);
#ifdef SFB_QT_MAC
            QTRY_VERIFY_WITH_TIMEOUT(badge->property("nativeReady").toBool(),1000);
#endif
        }
        {
            // Sending keeps the existing bubbles: the thread updates in place.
            click(item("tab0"));
            QTRY_VERIFY(item("thread") && item("thread")->isVisible());
            const auto first=client.messages().size();
            client.append(client.selected(),"Ссылка: https://example.org/docs?a=1&b=2 (подробнее).",false);
            const auto linked=QString::number(first);
            QTRY_VERIFY(item("messageText"+linked));
            auto body=item("messageText"+linked);
            QCOMPARE(body->property("textFormat").toInt(),int(Qt::RichText));
            QCOMPARE(body->property("plain").toString(),QString("Ссылка: https://example.org/docs?a=1&b=2 (подробнее)."));
            client.append(client.selected(),"Ещё одно",true);
            QTRY_VERIFY(item("messageText"+QString::number(first+1)));
            QCOMPARE(item("messageText"+linked),body);
            QTest::qWait(150);
            const int offset=body->property("plain").toString().indexOf("example");
            QRectF place;
            QVERIFY(QMetaObject::invokeMethod(body,"positionToRectangle",Q_RETURN_ARG(QRectF,place),Q_ARG(int,offset)));
            UrlReceiver receiver;
            QDesktopServices::setUrlHandler("https",&receiver,"record");
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,body->mapToScene(place.center()+QPointF(2,0)).toPoint());
            QDesktopServices::unsetUrlHandler("https");
            QCOMPARE(receiver.last,QUrl("https://example.org/docs?a=1&b=2"));
            {
                // The link of a meeting asks how to join; the browser only when chosen.
                const QString link="https://meet.example.org/owner/ABC123";
                const auto at=QString::number(client.messages().size());
                client.append(client.selected(),link,false);
                QTRY_VERIFY(item("messageText"+at));
                QTest::qWait(150);
                auto message=item("messageText"+at);
                UrlReceiver browser;
                QDesktopServices::setUrlHandler("https",&browser,"record");
                const auto follow=[&]{
                    QRectF spot;
                    QVERIFY(QMetaObject::invokeMethod(message,"positionToRectangle",Q_RETURN_ARG(QRectF,spot),Q_ARG(int,12)));
                    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,message->mapToScene(spot.center()+QPointF(2,0)).toPoint());
                    QTRY_VERIFY(item("joinInBrowser") && item("joinInBrowser")->isVisible());
                    QTest::qWait(150);
                };
                follow();
                QVERIFY(browser.last.isEmpty());
                QCOMPARE(item("promptEntry")->property("text").toString(),link);
                QCOMPARE(item("promptOk")->property("text").toString(),QString("Присоединиться"));
                QVERIFY(item("joinSilently")->isVisible());
                capture("join-link");
                click(item("promptCancel"));
                QTRY_VERIFY(!item("joinInBrowser") || !item("joinInBrowser")->isVisible());
                QVERIFY(browser.last.isEmpty());
                QTest::qWait(150);
                follow();
                click(item("joinInBrowser"));
                QTRY_COMPARE(browser.last,QUrl(link));
                QDesktopServices::unsetUrlHandler("https");
                QTest::qWait(250);
                // From another program: the same question, without the browser it came from;
                // it waits for the question that is already there.
                Q_EMIT client.question("held","Другой вопрос",{},{});
                QTRY_VERIFY(item("promptOk") && item("promptOk")->isVisible());
                QTest::qWait(150);
                const QString outside="conf:sip:owner@example.org;gruu;opaque=app:conf:focus:id:WEB2";
                client.openLink(QUrl(outside));
                QTest::qWait(100);
                QVERIFY(!item("promptEntry") || !item("promptEntry")->isVisible());
                click(item("promptCancel"));
                QTRY_VERIFY(item("promptEntry") && item("promptEntry")->isVisible());
                QTest::qWait(150);
                QCOMPARE(item("promptEntry")->property("text").toString(),outside);
                QVERIFY(!item("joinInBrowser")->isVisible());
                click(item("promptCancel"));
                QTest::qWait(250);
                // The header of a meeting has its link to copy, a person has none.
                QVERIFY(!item("copyMeetingLink")->isVisible());
                const auto person=client.selected();
                auto &room=client.peers["chat:link"];
                room.multi=true; room.name="Планёрка"; room.link=link;
                client.select("chat:link");
                Q_EMIT client.peopleChanged();
                QTRY_VERIFY(item("copyMeetingLink")->isVisible());
                QTest::qWait(150);
                QGuiApplication::clipboard()->clear();
                click(item("copyMeetingLink"));
                QCOMPARE(QGuiApplication::clipboard()->text(),link);
                QCOMPARE(item("copyMeetingLink")->property("glyph").toString(),QString("tick"));
                capture("copy-link");
                client.select(person);
                client.peers.remove("chat:link");
                Q_EMIT client.peopleChanged();
                QTest::qWait(150);
                // The bubbles were made anew.
                QTRY_VERIFY(item("messageText"+linked));
                body=item("messageText"+linked);
            }
            // My name no longer opens a menu; the look is chosen in View.
            click(item("ownButton"));
            QTRY_VERIFY(item("ownName") && item("ownName")->isVisible());
            QTest::qWait(150);
            click(item("ownName"));
            QTest::qWait(100);
            QVERIFY(!item("statusMenu") || !item("statusMenu")->isVisible());
            QTest::keyClick(window,Qt::Key_Escape);
            QTRY_VERIFY(!item("ownName") || !item("ownName")->isVisible());
            auto wallpaper=item("wallpaper");
            QVERIFY(wallpaper && !wallpaper->isVisible());
            // Settings: colour theme cards, font size, own picture and look.
            click(item("settingsButton"));
            QTRY_VERIFY(item("settingsDialog") || item("themeCard_forest"));
            QTRY_VERIFY(item("themeCard_forest") && item("themeCard_forest")->isVisible());
            capture("settings");
            click(item("themeCard_forest"));
            QTRY_COMPARE(client.settings().value("chatTheme").toString(),QString("forest"));
            QTRY_VERIFY(wallpaper->isVisible());
            QCOMPARE(window->property("mine").value<QColor>(),QColor("#2f8a55"));
            QCOMPARE(window->property("theirs").value<QColor>(),QColor("#ffffff"));
            auto slider=item("fontSize");
            QVERIFY(slider);
            QCOMPARE(qRound(slider->property("value").toDouble()),13);
            client.setting("messageFont",16);
            QTRY_COMPARE(qRound(slider->property("value").toDouble()),16);
            QTRY_COMPARE(body->property("font").value<QFont>().pixelSize(),16);
            click(item("look_dark"));
            QTRY_VERIFY(window->property("dark").toBool());
            QVERIFY(item("look_dark")->property("checked").toBool());
            QCOMPARE(window->property("mine").value<QColor>(),QColor("#2a774a"));
            client.setting("look","light");
            QTRY_VERIFY(item("look_light")->property("checked").toBool());
            QVERIFY(!item("look_dark")->property("checked").toBool());
            QImage source(64,48,QImage::Format_RGB32);
            source.fill(QColor("#2a7a4b"));
            const auto picture=preferences.filePath("wall.png");
            QVERIFY(source.save(picture));
            QVERIFY(client.useWallpaper(picture));
            QCOMPARE(client.settings().value("wallpaper").toString(),QString("custom"));
            QTRY_COMPARE(item("wallpaperName")->property("text").toString(),QString("wall.png"));
            QVERIFY(QFileInfo::exists(client.settings().value("wallpaperFile").toString()));
            QTRY_VERIFY(item("removeWallpaper")->isVisible());
            click(item("removeWallpaper"));
            QTRY_COMPARE(client.settings().value("wallpaper").toString(),QString());
            click(item("themeCard_none"));
            QTRY_VERIFY(!wallpaper->isVisible());
            QCOMPARE(window->property("mine").value<QColor>(),QColor("#398aff"));
            // Updates: the version, a check button and, for a newer release, the download.
            QTRY_VERIFY(item("updateAction"));
            QVERIFY(item("appVersion")->property("text").toString().endsWith(updates.current()));
            QCOMPARE(item("updateAction")->property("text").toString(),QString("Проверить"));
            QVERIFY(!item("updateBanner")->isVisible());
            updates.apply(QJsonObject{{"tag_name","v99.0.0"},{"html_url","https://example.org/r"}});
            QTRY_COMPARE(item("updateAction")->property("text").toString(),QString("Скачать"));
            QVERIFY(item("updateNotes")->isVisible());
            capture("settings-update");
            // Sounds, the folder for files, the close button.
            QVERIFY(item("downloadFolder")->property("text").toString().endsWith("/BizLink"));
            QCOMPARE(item("notifySoundChoice")->property("text").toString(),QString("Системный звук  ▾"));
            QCOMPARE(item("ringtoneChoice")->property("text").toString(),QString("Классический  ▾"));
            QVERIFY(item("closeAction_minimize")->property("checked").toBool());
            window->setProperty("trayThere",true);
            QTRY_VERIFY(item("closeAction_minimize")->property("text").toString().contains("трей"));
            window->setProperty("trayThere",false);
            client.setting("closeAction","quit");
            QTRY_VERIFY(item("closeAction_quit")->property("checked").toBool());
            client.setting("closeAction","");
            QTRY_VERIFY(item("closeAction_minimize")->property("checked").toBool());
            // The times of the status, and when it is "do not disturb" by itself.
            QCOMPARE(item("inactiveMinutes")->property("value").toInt(),15);
            QVERIFY(item("presentingDnd")->property("checked").toBool() && item("mirroredDnd")->property("checked").toBool());
            {
                auto row=item("mirroredDnd");
                for (auto p=row->parentItem();p;p=p->parentItem())
                    if (p->inherits("QQuickFlickable")) {
                        p->setProperty("contentY",row->mapToItem(p->property("contentItem").value<QQuickItem*>(),QPointF()).y()-p->height()/2);
                        break;
                    }
                QTest::qWait(50);
                click(row);
                QTRY_COMPARE(client.settings().value("mirroredDnd").toBool(),false);
                capture("settings-status");
                auto minutes=item("inactiveMinutes");
                QTest::mouseClick(window,Qt::LeftButton,{},minutes->mapToScene(QPointF(minutes->width()-14,minutes->height()/2)).toPoint());
                QTRY_COMPARE(client.settings().value("inactiveMinutes").toInt(),16);
                QCOMPARE(minutes->property("value").toInt(),16);
                QTest::mouseClick(window,Qt::LeftButton,{},minutes->mapToScene(QPointF(minutes->width()/2,minutes->height()/2)).toPoint());
                QTest::keyClick(window,Qt::Key_A,QKeySequence(QKeySequence::SelectAll)[0].keyboardModifiers());
                QTest::keyClick(window,Qt::Key_6); QTest::keyClick(window,Qt::Key_0);
                QTest::keyClick(window,Qt::Key_Return);
                QTRY_COMPARE(client.settings().value("inactiveMinutes").toInt(),60);
                client.setting("inactiveMinutes",15);
                QTRY_COMPARE(minutes->property("value").toInt(),15);
                client.setting("mirroredDnd",true);
            }
            // Which client the server sees.
            QVERIFY(item("clientName_bizlink")->property("checked").toBool());
            auto official=item("clientName_official");
            for (auto p=official->parentItem();p;p=p->parentItem())
                if (p->inherits("QQuickFlickable")) {
                    const auto y=official->mapToItem(p->property("contentItem").value<QQuickItem*>(),QPointF()).y();
                    p->setProperty("contentY",y-p->height()/2);
                    break;
                }
            QTest::qWait(50);
            click(official);
            QTRY_COMPARE(client.settings().value("clientName").toString(),QString("official"));
            QVERIFY(official->property("checked").toBool() && !item("clientName_bizlink")->property("checked").toBool());
            capture("settings-client");
            client.setting("clientName","bizlink");
            QTRY_VERIFY(item("clientName_bizlink")->property("checked").toBool());
            // The protocol log is switched here, not on the sign-in screen.
            auto protocolLog=item("protocolLog");
            QVERIFY(protocolLog);
            const bool logging=client.settings().value("protocolLog").toBool();
#if defined(SFB_QT_MAC) || defined(Q_OS_WIN)
            QVERIFY(logging);   // on by default
#endif
            QCOMPARE(protocolLog->property("checked").toBool(),logging);
#ifdef SFB_QT_MAC
            QVERIFY(!client.settings().contains("openLinks"));   // the test is not a bundle macOS could open links with
#endif
            auto page=protocolLog->parentItem();
            while (page && !page->inherits("QQuickFlickable")) page=page->parentItem();
            QVERIFY(page);
            page->setProperty("contentY",page->property("contentHeight").toDouble()-page->height());
            QTest::qWait(50);
            capture("settings-log");
#if defined(SFB_QT_MAC) || defined(Q_OS_WIN)
            {
                // The folder with the log; without a file, the reason in words.
                const auto file=QDir(logs.path()).filePath("sipe.log");
                QFile::remove(file); QFile::remove(QDir(logs.path()).filePath("sipe.prev.log"));
                click(item("showLog"));
                QTRY_VERIFY(item("logProblem")->isVisible());
                QCOMPARE(item("logProblem")->property("text").toString(),QString("Журнала пока нет: он появится при входе в учётную запись."));
                QTest::qWait(50);
                page->setProperty("contentY",page->property("contentHeight").toDouble()-page->height());
                QTest::qWait(50);
                capture("settings-log-missing");
                QFile log(file);
                QVERIFY(log.open(QIODevice::WriteOnly)); log.close();
                UrlReceiver receiver;
                QDesktopServices::setUrlHandler("file",&receiver,"record");
                click(item("showLog"));
                QDesktopServices::unsetUrlHandler("file");
                QCOMPARE(QDir(receiver.last.toLocalFile()),QDir(logs.path()));
                QTRY_VERIFY(!item("logProblem")->isVisible());
                QTest::qWait(50);
            }
#endif
            click(protocolLog);
            QTRY_COMPARE(client.settings().value("protocolLog").toBool(),!logging);
            click(protocolLog);
            QTRY_COMPARE(client.settings().value("protocolLog").toBool(),logging);
            page->setProperty("contentY",0);
            QTest::qWait(50);
            click(item("closeSettings"));
            QTRY_VERIFY(item("updateBanner")->isVisible());
            capture("update-banner");
            updates.dismiss();
            QTRY_VERIFY(!item("updateBanner")->isVisible());
            client.setting("messageFont",13);
            capture("themed-chat-reset");
            // The panels float over the window as half see-through cards, with a colour theme or without.
            QVERIFY(item("listPanel")->property("radius").toInt()>0);
            QVERIFY(item("listPanel")->property("color").value<QColor>().alphaF()<1);
            QVERIFY(item("headerCard")->isVisible() && item("composerCard")->isVisible());
            QCOMPARE(item("headerCard")->mapToScene(QPointF()).y(),item("listPanel")->mapToScene(QPointF()).y());
            capture("plain-glass");
            client.setting("look","dark");
            QTRY_VERIFY(window->property("dark").toBool());
            capture("plain-glass-dark");
            client.setting("look","light");
            QTRY_VERIFY(!window->property("dark").toBool());
            client.setting("chatTheme","forest");
            QTRY_VERIFY(wallpaper->isVisible());
            QTRY_VERIFY(item("listPanel")->property("radius").toInt()>0);
            QVERIFY(item("headerCard")->isVisible() && item("composerCard")->isVisible());
            capture("glass");
            item("tab3")->setProperty("checked",true);
            QMetaObject::invokeMethod(item("tab3"),"clicked");
            QTRY_VERIFY(item("detailsCard") && item("detailsCard")->isVisible());
            {
                // The gap right of the list is the one left of it, and the list is resized by it.
                const auto list=item("listPanel"), card=item("detailsCard");
                const auto edge=[list]{ return list->mapToScene(QPointF(list->width(),0)).x(); };
                QTRY_COMPARE(card->mapToScene(QPointF()).x()-edge(),list->mapToScene(QPointF()).x()-84);
                const auto width=list->width();
                const QPoint grip(qRound(edge())+5,300);
                for (const int by:{-40,40}) {
                    const auto from=by<0?grip:grip-QPoint(40,0);
                    QTest::mousePress(window,Qt::LeftButton,{},from);
                    for (int step=1;step<=4;++step) QTest::mouseMove(window,from+QPoint(by*step/4,0),20);
                    QTest::mouseRelease(window,Qt::LeftButton,{},from+QPoint(by,0));
                    QTRY_COMPARE(list->width(),by<0?width-40:width);
                }
            }
            capture("glass-contacts");
            QMetaObject::invokeMethod(item("tab0"),"clicked");
            QTRY_VERIFY(!item("detailsCard")->isVisible());
            client.setting("look","dark");
            QTRY_VERIFY(window->property("dark").toBool());
            capture("glass-dark");
            client.setting("look","light");
            client.setting("chatTheme","");
            QTRY_VERIFY(!wallpaper->isVisible());
            QVERIFY(item("headerCard")->isVisible());
            // The close button keeps BizLink running.
            QVERIFY(!window->close());
            QVERIFY(window->isVisible());
            // With a tray (Windows, Linux) it hides the window.
            window->setProperty("trayThere",true);
            QVERIFY(!window->close());
            QVERIFY(!window->isVisible());
            QMetaObject::invokeMethod(window,"comeForward");
            QTRY_VERIFY(window->isVisible());
            window->setProperty("trayThere",false);
            client.setting("closeAction","quit");
            // A problem Windows can put right has a button to its settings.
            client.handleExtra({SFB_EV_NOTIFY_ERROR,"No access to the microphone","The connection was lost",nullptr,nullptr,0,0,nullptr});
            QTRY_VERIFY(client.error().startsWith("Нет доступа"));
            QVERIFY(!item("noticeSettings")->isVisible());
            client.handleExtra({SFB_EV_NOTIFY_ERROR,"Windows does not let BizLink use the microphone",
                "The other person does not hear you. Allow desktop apps to use the microphone, then call again.",nullptr,nullptr,SFB_HELP_MICROPHONE,0,nullptr});
            QTRY_VERIFY(item("noticeSettings")->isVisible());
            QVERIFY(client.error().startsWith("Windows запрещает"));
            capture("microphone-denied");
            {
                UrlReceiver receiver;
                QDesktopServices::setUrlHandler("ms-settings",&receiver,"record");
                click(item("noticeSettings"));
                QDesktopServices::unsetUrlHandler("ms-settings");
                QCOMPARE(receiver.last,QUrl("ms-settings:privacy-microphone"));
            }
            client.dismiss();
            QTRY_VERIFY(!item("noticeSettings")->isVisible());
            // Styles: a menu over the selection, marks around it, drawn without them.
            auto editor=item("compose");
            editor->setProperty("text","жирный текст");
            editor->forceActiveFocus();
            QVERIFY(!item("formatBar") || !item("formatBar")->isVisible());
            QMetaObject::invokeMethod(editor,"select",Q_ARG(int,0),Q_ARG(int,6));
            QTRY_VERIFY(item("boldStyle") && item("boldStyle")->isVisible());
            QTest::keyClick(window,Qt::Key_B,Qt::ControlModifier);
            QCOMPARE(editor->property("text").toString(),QString("*жирный* текст"));
            QTRY_VERIFY(item("boldStyle")->property("active").toBool());
            click(item("underlineStyle"));
            QCOMPARE(editor->property("text").toString(),QString("*__жирный__* текст"));
            capture("format-bar");
            QVERIFY(editor->hasActiveFocus());
            click(item("strikeStyle"));
            QCOMPARE(editor->property("text").toString(),QString("*~__жирный__~* текст"));
            click(item("boldStyle"));
            QCOMPARE(editor->property("text").toString(),QString("~__жирный__~ текст"));
            click(item("clearStyle"));
            QCOMPARE(editor->property("text").toString(),QString("жирный текст"));
            editor->setProperty("text","*а* и _б_ в");
            QMetaObject::invokeMethod(editor,"select",Q_ARG(int,0),Q_ARG(int,9));
            QTRY_VERIFY(item("clearStyle")->isVisible());
            click(item("clearStyle"));
            QCOMPARE(editor->property("text").toString(),QString("а и б в"));
            QMetaObject::invokeMethod(editor,"select",Q_ARG(int,4),Q_ARG(int,5));
            QTest::keyClick(window,Qt::Key_I,Qt::ControlModifier);
            QCOMPARE(editor->property("text").toString(),QString("а и _б_ в"));
            QMetaObject::invokeMethod(editor,"deselect");
            QTRY_VERIFY(!item("formatBar") || !item("formatBar")->isVisible());
            editor->setProperty("text","");
            client.append(client.selected(),"*важно* и _тихо_, __под__ ~было~, а file_name_x и 2*3*4 как есть",false);
            QTRY_VERIFY(item("messageText"+QString::number(client.messages().size()-1)));
            {
                auto shown=item("messageText"+QString::number(client.messages().size()-1));
                const auto rich=shown->property("text").toString();
                QVERIFY2(rich.contains("font-weight:700;\">важно</span>") && rich.contains("font-style:italic;\">тихо</span>"),qPrintable(rich));
                QVERIFY(rich.contains("file_name_x") && rich.contains("2*3*4"));
                QVERIFY2(rich.contains("text-decoration: underline;\">под</span>") && rich.contains("text-decoration: line-through;\">было</span>"),qPrintable(rich));
            }
            // My delivered message: one tick; after an answer, two.
            client.append(client.selected(),"Проверка",true,{},"ok");
            QTRY_VERIFY(item("time"+QString::number(client.messages().size()-1)));
            {
                const auto last=QString::number(client.messages().size()-1);
                QTRY_VERIFY(item("ticks"+last) && item("ticks"+last)->isVisible());
                QCOMPARE(item("ticks"+last)->property("name").toString(),QString("tick1"));
                client.markRead(client.selected());
                QTRY_COMPARE(item("ticks"+last)->property("name").toString(),QString("ticks"));
                capture("read-ticks");
            }
        }
        QVERIFY(!item("logoutButton"));
        // Help menu: About shows the version, the protocol log has moved here from the sidebar.
        auto about=window->findChild<QObject*>("aboutAction");
        QVERIFY(about);
        QMetaObject::invokeMethod(about,"trigger");
        QTRY_VERIFY(item("aboutVersion") && item("aboutVersion")->isVisible());
        QCOMPARE(item("aboutVersion")->property("text").toString(),"Версия "+updates.current());
        capture("about");
        click(item("aboutClose"));
        QTRY_VERIFY(!item("aboutVersion"));
        auto journalAction=window->findChild<QObject*>("journalAction");
        QVERIFY(journalAction);
        QMetaObject::invokeMethod(journalAction,"trigger");
        auto journal=window->findChild<QObject*>("journal");
        QVERIFY(journal);
        QTRY_VERIFY(journal->property("visible").toBool());
        QMetaObject::invokeMethod(journal,"close");
        QTRY_VERIFY(!journal->property("visible").toBool());
        auto logout=window->findChild<QObject*>("logoutAction");
        QVERIFY(logout);
        QVERIFY(logout->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(logout,"trigger"));
        QTRY_VERIFY(item("login"));
        QVERIFY(!logout->property("enabled").toBool());
        QVERIFY(client.people().isEmpty());
        QVERIFY(client.messages().isEmpty());
    }
};
QTEST_MAIN(UiTest)
#include "UiTest.moc"
