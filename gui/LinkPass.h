// GPLv2+
#pragma once
#include <QCryptographicHash>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>
#include <functional>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

// On Windows and Linux every opened link starts BizLink once more. That copy gives the
// link to the one already running and leaves: two would sign in, and one would lose its
// connection. macOS does this by itself (gui/LinkWatch.h).
class LinkPass final : public QObject {
    QLocalServer server;
    std::function<void(QByteArray link, QByteArray token)> opened;
    enum { Longest = 8192 };
public:
    // One name for a user of the computer; the demo mode has its own.
    static QString nameFor(bool demo)
    {
        const auto name=QStringLiteral("bizlink-links-")
            +QString::fromLatin1(QCryptographicHash::hash(QDir::homePath().toUtf8(),QCryptographicHash::Sha256).toHex().left(16))
            +(demo?QStringLiteral("-demo"):QString());
#ifdef Q_OS_WIN
        return name;
#else
        auto dir=QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        return (dir.isEmpty()?QDir::tempPath():dir)+"/"+name;
#endif
    }

    // The link in the arguments, empty without one. Whatever follows it is dropped before Qt
    // reads its own options: a page could have slipped them in with the link.
    static QByteArray takeFrom(int &argc, char **argv)
    {
        for (int i=1;i<argc;++i) {
            if (qstrnicmp(argv[i],"conf:",5)) continue;
            const QByteArray link(argv[i]);
            argc=i;
            argv[i]=nullptr;
            return link;
        }
        return {};
    }

    // False when no other copy listens. The token lets the running copy come to the front on Wayland.
    static bool send(const QString &name, const QByteArray &link, const QByteArray &token={})
    {
        if (link.size()+token.size()+2>Longest || link.contains('\n') || token.contains('\n')) return false;
        QLocalSocket socket;
        socket.connectToServer(name);
        if (!socket.waitForConnected(1000)) return false;
#ifdef Q_OS_WIN
        AllowSetForegroundWindow(ASFW_ANY);   // else its window only blinks in the taskbar
#endif
        socket.write(link+'\n'+token+'\n');
        socket.waitForBytesWritten(1000);
        // It is there, though maybe still starting: the link waits for it in the socket.
        if (socket.state()==QLocalSocket::ConnectedState) socket.waitForDisconnected(5000);
        return true;
    }

    explicit LinkPass(std::function<void(QByteArray, QByteArray)> f) : opened(std::move(f)) {}

    bool listen(const QString &name)
    {
        server.setSocketOptions(QLocalServer::UserAccessOption);
        connect(&server,&QLocalServer::newConnection,this,[this]{
            while (auto socket=server.nextPendingConnection()) {
                connect(socket,&QLocalSocket::disconnected,socket,&QObject::deleteLater);
                connect(socket,&QLocalSocket::readyRead,this,[this,socket]{ read(socket); });
                read(socket);
            }
        });
        // Asked first: with the access option Qt takes the name from a copy that runs.
        QLocalSocket probe;
        probe.connectToServer(name);
        if (probe.waitForConnected(300)) return false;
        QLocalServer::removeServer(name);   // left by a copy that crashed
        return server.listen(name);
    }
private:
    void read(QLocalSocket *socket)
    {
        const auto text=socket->peek(Longest);
        const auto lines=text.split('\n');
        if (lines.size()<3) {
            if (text.size()>=Longest) socket->abort();
            return;
        }
        socket->readAll();
        socket->disconnectFromServer();
        opened(lines[0],lines[1]);
    }
};
