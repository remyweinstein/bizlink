// Sign-in through a browser: OAuth 2.0 (authorization code, PKCE) with ADFS or Entra ID. GPLv2+
#pragma once
#include <QMap>
#include <QObject>
#include <QUrl>
#include <QUrlQuery>

class QNetworkAccessManager;
class QTcpServer;

class SignIn : public QObject
{
    Q_OBJECT
public:
    // Without an application ID of its own BizLink signs in as Microsoft Office does: every
    // ADFS and Entra ID set up for Skype knows it. Its answer goes to no web address, so
    // it needs a window of ours; other systems than macOS have none yet.
    static constexpr auto office = "d3590ed6-52b3-4102-aeff-aad2292ab01c";
    static constexpr auto officeAnswer = "urn:ietf:wg:oauth:2.0:oob";
    // For an application of the organization the page opens in the browser of the system, and
    // the answer comes here. ADFS wants the exact address registered; Entra ID ignores the port.
    static constexpr quint16 answerPort = 47815;
#ifdef SFB_QT_MAC
    static constexpr bool ownWindow = true;
#else
    static constexpr bool ownWindow = false;
#endif

    struct Token { QByteArray value; qint64 expires = 0; };

    explicit SignIn(QObject *parent = nullptr);
    ~SignIn() override;

    // A token for the resource: with the refresh token if there is one, else the user signs in on the page.
    void start(const QUrl &page, const QString &resource, const QString &user, const QString &application);
    bool busy() const { return !wanted.isEmpty(); }
    void cancel();
    void clear();   // and forget the tokens
    // Tokens still good, by resource.
    QMap<QString, Token> tokens() const;
    // Whether a token for it was given just now: a server that asks again does not like it.
    bool fresh(const QString &resource) const;
    QByteArray refreshToken() const { return refresh; }
    void setRefreshToken(const QByteArray &token) { wipe(refresh); refresh = token; }

Q_SIGNALS:
    void done(QString resource);
    // cancelled: by the user; network: worth another try.
    void failed(QString reason, bool cancelled, bool network);
    void showPage(QUrl page);   // in the browser of the system

private:
    friend class UiTest;
    void ask();
    void answered(const QUrl &address);
    void exchange(const QUrlQuery &form, bool refreshing);
    void fail(const QString &reason, bool cancelled = false, bool network = false);
    bool listen();
    static void wipe(QByteArray &secret);
    static QString plain(const QString &text);

    QUrl page;
    QString wanted, account, client, answer;
    QByteArray state, verifier, refresh;
    struct Given { Token token; qint64 at = 0; };
    QMap<QString, Given> given;
    QNetworkAccessManager *net;
    QTcpServer *server = nullptr;
    int serial = 0;   // answers to an earlier sign-in are not taken
    bool ownPage = ownWindow;
};
