// GPLv2+
#pragma once
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QStandardPaths>
#include <QThread>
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

    // Held by the copy that runs, from before it can answer in the socket until its end. Two
    // copies started at once would otherwise both sign in, as one device: the server would
    // drop one for the other every few seconds, and no message would arrive.
    class Place final {
        QLockFile lock;
        static QString fileFor(const QString &name)
        {
#ifdef Q_OS_WIN
            // Not the temporary folder: each session of a terminal server has its own.
            const auto dir=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/BizLink";
            QDir().mkpath(dir);
            return dir+"/"+name+".lock";
#else
            return name+".lock";
#endif
        }
    public:
        enum Result { Mine, Passed, Silent };
        explicit Place(const QString &name) : lock(fileFor(name)) { lock.setStaleLockTime(0); }   // stale only when its process is gone

        // Passed: the running copy has the link, or shows its window. Silent: it runs but does not answer.
        Result take(const QString &name, const QByteArray &link, const QByteArray &token, int patience=10000)
        {
            QElapsedTimer waited;
            waited.start();
            for (;;) {
                if (send(name,link,token)) return Passed;   // also a version that knows no lock
                if (lock.tryLock(0)) return Mine;
                if (lock.error()!=QLockFile::LockFailedError) return Mine;   // no place for the file: as without it
                if (waited.elapsed()>=patience) return Silent;
                QThread::msleep(100);   // starting, or on its way out
            }
        }
    };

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
