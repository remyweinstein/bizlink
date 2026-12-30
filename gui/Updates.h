// GPLv2+
#pragma once
#include <QObject>
#include <QTimer>
#include <QJsonObject>
#include <QCryptographicHash>

class QNetworkAccessManager;
class QFile;

// Looks for a newer BizLink in the GitHub releases of the project. After the
// user agrees, downloads the file for this system, checks its SHA-256 and
// replaces the application, then restarts it.
class Updates final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString current READ current CONSTANT)
    // idle, checking, latest, available, downloading, installing, error
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString latest READ latest NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString checked READ checked NOTIFY changed)
    Q_PROPERTY(QString asset READ asset NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    // This copy of BizLink can replace itself with the release file.
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)
    Q_PROPERTY(bool automatic READ automatic WRITE setAutomatic NOTIFY changed)
    // A newer version the user has not closed the notice for.
    Q_PROPERTY(bool banner READ banner NOTIFY changed)
public:
    explicit Updates(QObject *parent = nullptr);
    ~Updates() override;
    QString current() const;
    QString state() const { return status; }
    QString latest() const { return version; }
    QString notes() const { return body; }
    QString error() const { return problem; }
    QString checked() const { return checkedAt; }
    QString asset() const { return assetName; }
    double progress() const { return fraction; }
    bool canInstall() const;
    bool automatic() const;
    void setAutomatic(bool on);
    bool banner() const;
    Q_INVOKABLE void check();
    Q_INVOKABLE void install();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void download();
    Q_INVOKABLE void openRelease();
    Q_INVOKABLE void dismiss();
    // Exposed for tests.
    static int compare(const QString &a, const QString &b);
    static QString platformSuffix();
    // The AppImage file this process runs from, if any.
    static QString appImage();
    static QString debSuffix(const QString &architecture, const QString &osRelease);
    // A new folder in the temporary one that only this user can open; empty if there is none.
    static QString privateFolder();
    void apply(const QJsonObject &release);
#ifdef Q_OS_WIN
    // Replaces the folder app with staged once the process pid has ended, then starts it.
    static bool startWindowsHelper(qint64 pid, const QString &staged, const QString &app, const QString &work, const QString &log);
#endif
Q_SIGNALS:
    void changed();
    // The new version waits for this process to end: close the window and quit.
    void restartRequested();
private:
    void finish(QString state, QString error = {});
    void fail(const QString &error);
    void unpack(const QString &file);
    void replace(const QString &staged);
    QString target() const;
    static QString notInstalledText();
    QNetworkAccessManager *net = nullptr;
    class QNetworkReply *transfer = nullptr;
    QFile *output = nullptr;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    QTimer timer;
    double fraction = 0;
    QString status = "idle", version, body, problem, checkedAt, page, assetUrl, assetName, digest, workDir;
};
