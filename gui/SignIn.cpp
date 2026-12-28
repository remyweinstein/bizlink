// GPLv2+
#include "SignIn.h"
#include <openssl/crypto.h>
#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#endif

static qint64 now() { return QDateTime::currentSecsSinceEpoch(); }

static QByteArray secret()
{
    quint32 words[8];
    QRandomGenerator::system()->fillRange(words);
    return QByteArray(reinterpret_cast<const char *>(words), sizeof words)
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

SignIn::SignIn(QObject *parent) : QObject(parent), net(new QNetworkAccessManager(this)) {}
SignIn::~SignIn() { clear(); }

void SignIn::wipe(QByteArray &secret)
{
    if (!secret.isEmpty()) OPENSSL_cleanse(secret.data(), size_t(secret.size()));
    secret.clear();
}

// What a server says goes into a notice: one line of plain text.
QString SignIn::plain(const QString &text)
{
    return text.section('\n', 0, 0).simplified().toHtmlEscaped().left(300);
}

void SignIn::cancel()
{
    ++serial;
    wanted.clear();
    state.clear();
    wipe(verifier);
    if (server) { server->close(); server->deleteLater(); server = nullptr; }
#ifdef SFB_QT_MAC
    if (ownPage) apple_sign_in_close();
#endif
}

void SignIn::clear()
{
    cancel();
    wipe(refresh);
    for (auto &g : given) wipe(g.token.value);
    given.clear();
}

QMap<QString, SignIn::Token> SignIn::tokens() const
{
    QMap<QString, Token> good;
    for (auto it = given.cbegin(); it != given.cend(); ++it)
        if (it->token.expires > now()) good[it.key()] = it->token;
    return good;
}

bool SignIn::fresh(const QString &resource) const
{
    const auto it = given.constFind(resource);
    return it != given.cend() && now() - it->at < 30;
}

void SignIn::start(const QUrl &address, const QString &resource, const QString &user, const QString &application)
{
    cancel();
    page = address;
    wanted = resource;
    account = user;
    client = application.trimmed().isEmpty() ? QString(office) : application.trimmed();
    if (refresh.isEmpty()) { ask(); return; }
    exchange({{"grant_type", "refresh_token"}, {"refresh_token", QString::fromLatin1(refresh)}}, true);
}

void SignIn::ask()
{
    if (page.scheme() != "https" || !page.path().endsWith("/authorize") || !page.userInfo().isEmpty()) {
        fail(tr("The server gave a wrong address of the sign-in page."));
        return;
    }
    const bool window = client == office;
    if (window && !ownPage) {
        fail(tr("Enter the application ID for BizLink: the administrator of the organization has it."));
        return;
    }
    if (!window && !listen()) {
        fail(tr("Could not wait for the answer of the browser: port %1 is taken.").arg(answerPort));
        return;
    }
    state = secret();
    verifier = secret();
    if (window) answer = officeAnswer;
    QUrlQuery query(page);
    query.addQueryItem("response_type", "code");
    query.addQueryItem("client_id", client);
    query.addQueryItem("redirect_uri", answer);
    query.addQueryItem("resource", wanted);
    query.addQueryItem("login_hint", account);
    query.addQueryItem("state", state);
    query.addQueryItem("code_challenge_method", "S256");
    query.addQueryItem("code_challenge", QCryptographicHash::hash(verifier, QCryptographicHash::Sha256)
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    // "+" in an address is a space for the server
    query.setQuery(query.query(QUrl::FullyEncoded).replace('+', "%2B"));
    auto shown = page;
    shown.setQuery(query);
#ifdef SFB_QT_MAC
    if (window) {
        static QPointer<SignIn> asking;
        asking = this;
        apple_sign_in(shown.toEncoded(), answer.toUtf8(), serial, [](int number, const char *address, const char *problem) {
            if (!asking || number != asking->serial || !asking->busy()) return;
            if (address) asking->answered(QUrl(QString::fromUtf8(address)));
            else if (problem) asking->fail(plain(QString::fromUtf8(problem)), false, true);
            else asking->fail(tr("The sign-in was cancelled."), true);
        });
        return;
    }
#endif
    Q_EMIT showPage(shown);
}

bool SignIn::listen()
{
    server = new QTcpServer(this);
    if (!server->listen(QHostAddress::LocalHost, answerPort)) {
        server->deleteLater();
        server = nullptr;
        return false;
    }
    answer = QString("http://localhost:%1").arg(server->serverPort());
    connect(server, &QTcpServer::newConnection, this, [this] {
        while (server && server->hasPendingConnections()) {
            auto socket = server->nextPendingConnection();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                if (socket->bytesAvailable() > 65536) { socket->abort(); return; }
                if (!socket->canReadLine()) return;
                const auto line = socket->readLine().split(' ');
                socket->readAll();
                const QUrl address(answer + QString::fromLatin1(line.value(1)));
                // A browser also asks for an icon; other programs may knock too.
                const bool ours = busy() && line.value(0) == "GET" && !state.isEmpty()
                    && QUrlQuery(address).queryItemValue("state").toLatin1() == state;
                const auto text = ours ? tr("You can close this page and return to BizLink.").toHtmlEscaped().toUtf8() : QByteArray();
                socket->write(QByteArray(ours ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found")
                    + "\r\nContent-Type: text/html; charset=utf-8\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(text.size()) + "\r\n\r\n" + text);
                socket->disconnectFromHost();
                // not from the handler of the server this closes
                if (ours) QMetaObject::invokeMethod(this, [this, address, number = serial] {
                    if (number == serial) answered(address);
                }, Qt::QueuedConnection);
            });
        }
    });
    return true;
}

void SignIn::answered(const QUrl &address)
{
    const QUrlQuery query(address);
    const auto value = [&](const char *name) {
        return QUrl::fromPercentEncoding(query.queryItemValue(name, QUrl::FullyEncoded).replace('+', ' ').toLatin1());
    };
    if (state.isEmpty() || value("state").toLatin1() != state) { fail(tr("The sign-in page gave a wrong answer.")); return; }
    if (const auto code = value("code"); !code.isEmpty()) {
        state.clear();   // for one answer
        exchange({{"grant_type", "authorization_code"}, {"code", code}, {"redirect_uri", answer},
                  {"code_verifier", QString::fromLatin1(verifier)}}, false);
        return;
    }
    const auto why = value("error_description");
    fail(plain(why.isEmpty() ? value("error") : why), value("error") == "access_denied" && why.isEmpty());
}

void SignIn::exchange(const QUrlQuery &form, bool refreshing)
{
    auto address = page;
    address.setQuery(QString());
    address.setPath(address.path().chopped(int(qstrlen("authorize"))) + "token");
    if (address.scheme() != "https" || !page.path().endsWith("/authorize")) {
        fail(tr("The server gave a wrong address of the sign-in page."));
        return;
    }
    QByteArray body;
    auto items = form.queryItems(QUrl::FullyDecoded);
    items << qMakePair(QString("client_id"), client) << qMakePair(QString("resource"), wanted);
    for (const auto &item : items) {
        if (!body.isEmpty()) body += '&';
        body += item.first.toUtf8() + '=' + QUrl::toPercentEncoding(item.second);
    }
    QNetworkRequest request(address);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(30000);
    auto reply = net->post(request, body);
    wipe(body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, refreshing, number = serial] {
        reply->deleteLater();
        if (number != serial) return;
        const auto told = QJsonDocument::fromJson(reply->readAll()).object();
        const auto token = told["access_token"].toString().toLatin1();
        if (token.isEmpty() || token.contains('\r') || token.contains('\n')) {
            const auto error = told["error"].toString();
            if (error.isEmpty()) {
                fail(tr("The sign-in server did not answer: %1").arg(plain(reply->errorString())), false, true);
            } else if (refreshing) {   // it is too old, or the password was changed: sign in anew
                wipe(refresh);
                ask();
            } else {
                const auto why = told["error_description"].toString();
                fail(plain(why.isEmpty() ? error : why));
            }
            return;
        }
        // a string from ADFS, a number from others
        const auto seconds = told["expires_in"].toVariant().toLongLong();
        given[wanted] = {{token, now() + (seconds > 0 ? seconds : 3600)}, now()};
        if (const auto next = told["refresh_token"].toString().toLatin1(); !next.isEmpty()) setRefreshToken(next);
        const auto resource = wanted;
        cancel();
        Q_EMIT done(resource);
    });
}

void SignIn::fail(const QString &reason, bool cancelled, bool network)
{
    cancel();
    Q_EMIT failed(reason, cancelled, network);
}
