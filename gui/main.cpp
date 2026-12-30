#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#endif
#include <QSystemTrayIcon>
#ifdef Q_OS_LINUX
#include "DesktopAlerts.h"
#include "LauncherCount.h"
#endif
#include <QQuickWindow>
#include "Client.h"
#include "LinkWatch.h"
#ifndef Q_OS_MACOS
#include "LinkPass.h"
#include "LinkScheme.h"
#endif
#ifdef Q_OS_LINUX
#include "ShareOverlay.h"
#include "AppImage.h"
#endif
#include "Updates.h"
#include "Dictation.h"
#include "I18n.h"
#include <QJsonDocument>
#include <QJsonObject>
#include "CallSounds.h"
#include "VideoSurface.h"
#include "RichText.h"
#include "ThreadModel.h"
#include "GlyphImageProvider.h"
#include "EmojiFont.h"
#include "PresenceMark.h"
#ifdef Q_OS_WIN
#include "windows/TaskbarMark.h"
#endif
#include <QApplication>
#include <QBuffer>
#include <QFileInfo>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QMenu>
#include <QMessageBox>
#include <QTimer>

// Notes on the window that the application is quitting, before its windows are closed.
class QuitWatch final : public QObject {
    QObject *window;
public:
    explicit QuitWatch(QObject *w) : window(w) {}
    bool eventFilter(QObject *target, QEvent *event) override {
        if (target==qApp && event->type()==QEvent::Quit) window->setProperty("quitting",true);
        return false;
    }
};

#ifndef Q_OS_MACOS
// Tells the window whether there is a tray to hide in: a Linux desktop may have none, and its
// panel may start after BizLink or go away. Asked when the window is used and closed.
class TrayWatch final : public QObject {
    QObject *window;
    QSystemTrayIcon &tray;
public:
    TrayWatch(QObject *w, QSystemTrayIcon &t) : window(w), tray(t) { check(); window->installEventFilter(this); }
    void check() {
        const bool there=QSystemTrayIcon::isSystemTrayAvailable();
        if (there && !tray.isVisible()) tray.show();
        window->setProperty("trayThere",there);
    }
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type()==QEvent::Close || event->type()==QEvent::FocusIn) check();
        return false;
    }
};
#endif

int main(int argc, char **argv)
{
#ifdef Q_OS_LINUX
    BundledEnvironment bundled(!ShareOverlay::isHelper(argc, argv));
    const auto modules = bundledModules();
    // An AppImage starts as "AppRun"; the desktop finds the icon of a window by this name.
    static char name[] = "bizlink";
    if (!modules.isEmpty()) argv[0] = name;
#endif
#ifndef Q_OS_MACOS
    const auto openedLink = LinkPass::takeFrom(argc, argv);
    // Of this start only: not for the programs opened from here.
    const auto activation = qgetenv("XDG_ACTIVATION_TOKEN");
#endif
    QApplication app(argc, argv);
#ifdef Q_OS_LINUX
    bundled.restoreEnvironment();
#endif
#ifdef Q_OS_WIN
    // Portable builds ship these modules beside the executable, outside MSYS2.
    const auto base = app.applicationDirPath();
    if (QFileInfo::exists(base + "/lib/ossl-modules/legacy.dll"))
        qputenv("OPENSSL_MODULES", (base + "/lib/ossl-modules").toLocal8Bit());
    if (QFileInfo::exists(base + "/lib/gio/modules/libgioopenssl.dll"))
        qputenv("GIO_EXTRA_MODULES", (base + "/lib/gio/modules").toUtf8());
    if (QFileInfo::exists(base + "/lib/gstreamer-1.0/libgstcoreelements.dll")) {
        qputenv("GST_PLUGIN_SYSTEM_PATH_1_0", (base + "/lib/gstreamer-1.0").toUtf8());
        qputenv("GST_PLUGIN_SCANNER_1_0", (base + "/libexec/gstreamer-1.0/gst-plugin-scanner.exe").toUtf8());
    }
#endif
#ifdef Q_OS_MACOS
    const auto modules = app.applicationDirPath() + "/../Resources/gio";
    if (QFileInfo::exists(modules + "/libgioopenssl.so")) {
        qputenv("GIO_EXTRA_MODULES", modules.toUtf8());
        qputenv("GIO_USE_TLS", "openssl");
        if (!qEnvironmentVariableIsSet("SSL_CERT_FILE"))
            qputenv("SSL_CERT_FILE", "/etc/ssl/cert.pem");
    }
#endif
#ifdef SFB_QT_MAC
    if (!app.arguments().contains("--demo") && apple_other_copy()) {
        LinkWatch links([&app](const QUrl &url){ apple_pass_link(url.toEncoded().constData()); app.quit(); });
        app.installEventFilter(&links);
        QTimer::singleShot(700,&app,&QCoreApplication::quit);   // a link comes right after the start, if at all
        return app.exec();
    }
#endif
#ifndef Q_OS_MACOS
    const auto linkName = LinkPass::nameFor(app.arguments().contains("--demo"));
    bool helper=false;
#ifdef Q_OS_LINUX
    helper=ShareOverlay::isHelper(argc,argv);
#endif
    // Started again, by a link or from the menu while its window is in the tray: the running copy
    // takes the link or shows the window, and this one leaves.
    LinkPass::Place place(linkName);
    const auto taken = helper ? LinkPass::Place::Mine : place.take(linkName, openedLink, activation);
    if (taken == LinkPass::Place::Passed) return 0;
#endif
    app.setOrganizationName("BizLink");
#if defined(Q_OS_WIN)
    app.setWindowIcon(QIcon(QStringLiteral(":/BizLink.ico")));
#elif !defined(Q_OS_MACOS)
    QIcon icon;
    for (int size : {16,32,64,128,256,512})
        icon.addFile(QStringLiteral(":/icon_%1x%1.png").arg(size),QSize(size,size));
    app.setWindowIcon(icon);
#endif
    app.setApplicationName("BizLink");
    app.setApplicationDisplayName("BizLink");
    app.setApplicationVersion(QStringLiteral(BIZLINK_VERSION));
    Languages languages; // before anything that makes text, outlives the QML engine
    QQuickStyle::setStyle("Basic");
#ifdef Q_OS_LINUX
    preferColorEmoji(modules.isEmpty() ? QString() : modules + "/fonts/NotoColorEmoji.ttf");
    if (ShareOverlay::isHelper(argc,argv)) return ShareOverlay::runHelper();
#endif
#ifndef Q_OS_MACOS
    if (taken == LinkPass::Place::Silent) {
        QMessageBox::warning(nullptr, "BizLink", QCoreApplication::translate("Client",
            "BizLink is already running but does not answer. Close it and start it again."));
        return 1;
    }
#endif
    CallSounds callSounds;
    Client client;
    const auto syncCallSounds=[&]{ callSounds.setTone(client.callTone()); };
    QObject::connect(&client,&Client::peopleChanged,&app,syncCallSounds);
    QObject::connect(&client,&Client::stateChanged,&app,syncCallSounds);
    QObject::connect(&client,&Client::settingsChanged,&app,[&]{ callSounds.settingsChanged(); });
    QObject::connect(&client,&Client::soundRequested,&app,[&](QString kind,QString id){ callSounds.preview(kind,id); });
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
    // Texts made in C++ (previews, the call log) are shown again in the new language.
    QObject::connect(&languages,&Languages::changed,&client,[&]{ Q_EMIT client.peopleChanged(); });
#ifdef SFB_QT_MAC
    const auto nativeStrings=[]{
        static const char *const texts[]={
            QT_TRANSLATE_NOOP("Overlay","Stop drawing (Esc)"), QT_TRANSLATE_NOOP("Overlay","Draw over the screen"),
            QT_TRANSLATE_NOOP("Overlay","Undo the last stroke (⌘Z)"), QT_TRANSLATE_NOOP("Overlay","Erase everything"),
            QT_TRANSLATE_NOOP("Overlay","Stop presenting"), QT_TRANSLATE_NOOP("Overlay","Stop sharing the screen"),
            QT_TRANSLATE_NOOP("Overlay","%@ asks for control of the screen"), QT_TRANSLATE_NOOP("Overlay","%@ controls the screen"),
            QT_TRANSLATE_NOOP("Overlay","Allow"), QT_TRANSLATE_NOOP("Overlay","Decline"),
            QT_TRANSLATE_NOOP("Overlay","Take the control back"),
        };
        QJsonObject table;
        for (const char *text:texts) table[QString::fromUtf8(text)]=QCoreApplication::translate("Overlay",text);
        apple_strings(QJsonDocument(table).toJson(QJsonDocument::Compact).constData());
    };
    nativeStrings();
    QObject::connect(&languages,&Languages::changed,&app,nativeStrings);
#endif
    LinkWatch links([&client](const QUrl &url){ client.openLink(url); });
    app.installEventFilter(&links);
#ifndef Q_OS_MACOS
    LinkPass passed([&client](const QByteArray &link,const QByteArray &token){
        if (!token.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN",token);   // Qt raises the window with it
        if (link.isEmpty()) Q_EMIT client.raiseWindow();
        else client.openLink(QUrl(QString::fromUtf8(link)));
    });
    passed.listen(linkName);
    LinkScheme::refresh();
#endif
    if (app.arguments().contains("--demo")) client.startDemo();
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    auto window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    // Quitting (the Quit menu command, logging out of the system) closes the window
    // too: it must not stop at "the close button minimizes".
    QuitWatch quitWatch(window);
    app.installEventFilter(&quitWatch);
#ifdef SFB_QT_MAC
    apple_window(reinterpret_cast<void*>(window->winId()));
    window->setProperty("titleHidden",true);
    if (!client.demo() && apple_links_first()) client.setting("openLinks",true);
#endif
    QObject::connect(&client,&Client::raiseWindow,window,[window]{
        if (window->visibility()==QWindow::Minimized) window->showNormal();
        window->setVisible(true);   // show() would lose the maximized state
        window->raise(); window->requestActivate();
    });
#ifdef SFB_QT_MAC
    QObject::connect(&client,&Client::peopleChanged,window,[&]{ apple_badge(client.badgeCount()); });
    QObject::connect(&client,&Client::stateChanged,window,[&]{
        apple_badge(client.badgeCount());
        if (!client.demo() && client.state()=="online") apple_alerts();
    });
    QObject::connect(&client,&Client::stateChanged,window,[&]{ apple_dock_offline(client.state()=="retry"); });
    const auto showStatus=[](int status,int){   // the number is a badge of its own
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        PresenceMark::image(status,256).save(&buffer,"PNG");
        apple_dock_status(png.constData(),int(png.size()));
    };
    QObject::connect(&client,&Client::notification,window,[&](QString title,QString body,QString target){
        apple_notify(title.toUtf8(),body.left(512).toUtf8(),target.toUtf8(),!callSounds.alert());
    });
#else
#ifdef Q_OS_LINUX
    DesktopAlerts desktop(client);
#endif
    QSystemTrayIcon tray(app.windowIcon());
    QString last;
    QMenu trayMenu;
    QObject::connect(trayMenu.addAction(QCoreApplication::translate("Client","Open BizLink")),&QAction::triggered,
                     window,[&]{ Q_EMIT client.raiseWindow(); });
    QObject::connect(trayMenu.addAction(QCoreApplication::translate("Client","Quit BizLink")),&QAction::triggered,
                     window,[window]{ window->setProperty("quitting",true); window->close(); });
    tray.setContextMenu(&trayMenu);
    tray.setToolTip("BizLink");
    if (QSystemTrayIcon::isSystemTrayAvailable()) tray.show();
    QObject::connect(&tray,&QSystemTrayIcon::activated,window,[&](QSystemTrayIcon::ActivationReason reason){
        if (reason==QSystemTrayIcon::Trigger || reason==QSystemTrayIcon::DoubleClick) Q_EMIT client.raiseWindow();
    });
#ifndef Q_OS_MACOS
    TrayWatch trayWatch(window,tray);
#endif
#ifdef Q_OS_WIN
    TaskbarMark taskbar(window);
#endif
    const auto showStatus=[&](int status,int unread){
        // Without a connection the tray icon turns grey.
        tray.setIcon(PresenceMark::over(client.state()=="retry"?QIcon(app.windowIcon().pixmap(64,QIcon::Disabled))
                                                               :app.windowIcon(),status,unread));
#ifdef Q_OS_WIN
        taskbar.set(unread>0?PresenceMark::unread(unread,TaskbarMark::side()):PresenceMark::image(status,TaskbarMark::side()));
#elif defined(Q_OS_LINUX)
        LauncherCount::show(unread,unread>0 && !window->isActive());
#endif
    };
#ifdef Q_OS_LINUX
    // Opened: the dock need not ask for attention, whatever is left unread.
    QObject::connect(window,&QWindow::activeChanged,&tray,[&]{
        if (window->isActive()) LauncherCount::show(client.badgeCount(),false);
    });
#endif
    const auto syncTip=[&]{
        const int unread=client.badgeCount();
        const auto tip=client.state()=="retry"?QCoreApplication::translate("Client","BizLink · no connection, reconnecting…")
            :unread>0?QCoreApplication::translate("Client","BizLink · unread: %1").arg(unread):QStringLiteral("BizLink");
        if (tray.toolTip()!=tip) tray.setToolTip(tip);
    };
    QObject::connect(&client,&Client::peopleChanged,&tray,syncTip);
    QObject::connect(&client,&Client::stateChanged,&tray,[&]{
        last.clear();
        syncTip();
    });
    QObject::connect(&client,&Client::notification,&tray,[&](QString title,QString body,QString target){
        callSounds.alert();
#ifdef Q_OS_WIN
        taskbar.flash();
#endif
#ifdef Q_OS_LINUX
        // GNOME would answer with one more notification, "BizLink is ready".
        if (window->isVisible() && !qgetenv("XDG_CURRENT_DESKTOP").contains("GNOME")) window->alert(0);
        if (desktop.available()) { desktop.send(title,body.left(512),target,CallSounds::systemAlertSound()); return; }
#endif
        last=target;
        tray.showMessage(title,body.left(512),QSystemTrayIcon::Information);
    });
    QObject::connect(&tray,&QSystemTrayIcon::messageClicked,window,[&]{
        if (!last.isEmpty()) client.activateNotification(last);
    });
#endif
    // The own status and the unread messages on the application icon. People change often, the icon seldom.
    QString shown;
    const auto syncStatus=[&]{
        const int status=client.state()=="online"?client.presence():0;
#ifdef SFB_QT_MAC
        const int unread=0;
#else
        const int unread=client.badgeCount();
#endif
        const auto now=client.state()+QString::number(status)+' '+QString::number(unread);
        if (shown==now) return;
        shown=now;
        showStatus(status,unread);
    };
    QObject::connect(&client,&Client::peopleChanged,window,syncStatus);
    QObject::connect(&client,&Client::stateChanged,window,syncStatus);
    syncStatus();
#ifndef Q_OS_MACOS
    if (!openedLink.isEmpty()) client.openLink(QUrl(QString::fromUtf8(openedLink)));
#endif
    if (!client.demo()) client.restoreLogin();
    return app.exec();
}
