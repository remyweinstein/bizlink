// GPLv2+
#include "Updates.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTime>
#include <QUrl>
#include <cstdio>

#ifndef BIZLINK_VERSION
#define BIZLINK_VERSION "0.0.0"
#endif

namespace {
const char *project = "https://github.com/remyweinstein/bizlink";

QUrl feed()
{
    // Another feed (a fork, a local test server) can be given in the environment.
    const auto custom = qEnvironmentVariable("BIZLINK_UPDATE_URL");
    return QUrl(custom.isEmpty() ? QStringLiteral("https://api.github.com/repos/remyweinstein/bizlink/releases/latest")
                                 : custom);
}

bool writable(const QString &dir)
{
    // QFileInfo::isWritable does not see ACLs on Windows: try it.
    QTemporaryFile probe(dir + "/.bizlink-XXXXXX");
    return probe.open();
}

// Replaces the application once this process has ended, then starts the new one.
// Arguments: process id, the unpacked new application, the application to replace.
const char *macHelper = R"sh(#!/bin/sh
pid=$1 new=$2 app=$3 work=$4
while kill -0 "$pid" 2>/dev/null; do sleep 0.3; done
old="$app.old-$$"
if mv "$app" "$old"; then
    if mv "$new" "$app"; then rm -rf "$old"; else mv "$old" "$app"; fi
fi
rm -rf "$work"
open "$app"
)sh";

#ifdef Q_OS_WIN
// Must not run with the application folder as its working directory: Windows does
// not rename a folder that is the working directory of a process.
const char *windowsHelper = R"ps(param($procId, $new, $app, $work, $log)
function Say($text) {
    Add-Content -LiteralPath $log -Encoding UTF8 -ErrorAction SilentlyContinue -Value ((Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + ' ' + $text)
}
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue
Say "Updating $app"
try { Wait-Process -Id $procId -Timeout 120 -ErrorAction Stop } catch {}
if (Get-Process -Id $procId -ErrorAction SilentlyContinue) { Say "Process $procId is still running" }
$old = "$app.old"
Remove-Item -LiteralPath $old -Recurse -Force -ErrorAction SilentlyContinue
$moved = $false
$problem = ''
for ($i = 0; $i -lt 40 -and -not $moved; $i++) {
    try { Rename-Item -LiteralPath $app -NewName (Split-Path $old -Leaf) -ErrorAction Stop; $moved = $true }
    catch { $problem = "$_"; Start-Sleep -Milliseconds 500 }
}
if ($moved) {
    try {
        Move-Item -LiteralPath $new -Destination $app -ErrorAction Stop
        Say 'Installed'
        Remove-Item -LiteralPath $old -Recurse -Force -ErrorAction SilentlyContinue
    } catch {
        Say "Could not move the new version in: $_"
        try { Rename-Item -LiteralPath $old -NewName (Split-Path $app -Leaf) -ErrorAction Stop }
        catch { Say "Could not put the old version back: $_" }
    }
} else { Say "Could not rename the old version, a program may be using the folder: $problem" }
try { Start-Process -FilePath (Join-Path $app 'BizLink.exe') -ErrorAction Stop }
catch { Say "Could not start BizLink: $_" }
Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
)ps";
#endif

QString logFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/update.log";
}

// The version handed to the installer, while this process is still an older one.
bool notInstalled()
{
    const auto version = QSettings().value("updates/installing").toString();
    return !version.isEmpty() && Updates::compare(version, QStringLiteral(BIZLINK_VERSION)) > 0;
}
}

Updates::Updates(QObject *parent) : QObject(parent)
{
    if (notInstalled()) {
        status = "error";
        problem = notInstalledText();
    }
    // First check soon after start, then twice a day while the app runs.
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, [this] {
        if (automatic() && (status == "idle" || status == "latest" || status == "available" || status == "error")) check();
        timer.start(12 * 3600 * 1000);
    });
    if (!qEnvironmentVariableIsSet("BIZLINK_NO_UPDATE_CHECK")) timer.start(15 * 1000);
}

Updates::~Updates()
{
    if (transfer) transfer->abort();
}

QString Updates::current() const { return QStringLiteral(BIZLINK_VERSION); }

bool Updates::automatic() const { return QSettings().value("updates/automatic", true).toBool(); }

void Updates::setAutomatic(bool on)
{
    if (on == automatic()) return;
    QSettings().setValue("updates/automatic", on);
    Q_EMIT changed();
    if (on && status == "idle") check();
}

bool Updates::banner() const
{
    return (status == "available" || status == "downloading" || status == "installing")
        && QSettings().value("updates/dismissed").toString() != version;
}

int Updates::compare(const QString &a, const QString &b)
{
    // 1.2.10 > 1.2.9; a leading "v" and a "-suffix" are ignored.
    static const QRegularExpression strip("^[vV]|[-+].*$");
    auto x = QString(a).remove(strip).split('.'), y = QString(b).remove(strip).split('.');
    for (int i = 0; i < qMax(x.size(), y.size()); ++i) {
        const int m = i < x.size() ? x[i].toInt() : 0, n = i < y.size() ? y[i].toInt() : 0;
        if (m != n) return m < n ? -1 : 1;
    }
    return 0;
}

QString Updates::platformSuffix()
{
#if defined(Q_OS_MACOS)
#if defined(Q_PROCESSOR_X86_64)
    // Not in the releases: an Intel Mac runs its own build and is shown the page.
    return QStringLiteral("-macos-x86_64.zip");
#else
    return QStringLiteral("-macos-arm64.zip");
#endif
#elif defined(Q_OS_WIN)
    return QStringLiteral("-windows-x64.zip");
#else
    // scripts/make-appimage.sh gives this name; one file for every system.
    if (!appImage().isEmpty()) {
        const auto arch = QSysInfo::currentCpuArchitecture();
        return "-" + (arch == "arm64" ? QStringLiteral("aarch64") : arch) + ".AppImage"; // as uname -m
    }
    QFile file("/etc/os-release");
    const auto system = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    return debSuffix(QSysInfo::currentCpuArchitecture(), system);
#endif
}

QString Updates::appImage()
{
#if defined(Q_OS_LINUX)
    // The variables come from the AppImage runtime, and every program started from an
    // AppImage gets them too: ours is the one this executable is in.
    const auto file = qEnvironmentVariable("APPIMAGE"), dir = qEnvironmentVariable("APPDIR");
    if (!file.isEmpty() && !dir.isEmpty() && QFileInfo(file).isFile()
        && QCoreApplication::applicationDirPath().startsWith(QFileInfo(dir).canonicalFilePath() + '/')) return file;
#endif
    return {};
}

// The end of the package name scripts/make-deb.sh gives on this system. The code
// name also tells the base of a derivative, such as Linux Mint.
QString Updates::debSuffix(const QString &architecture, const QString &osRelease)
{
    static const QRegularExpression codename("^(?:VERSION|UBUNTU|DEBIAN)_CODENAME=\"?(trixie|resolute)\"?\\s*$",
                                             QRegularExpression::MultilineOption);
    const auto base = codename.match(osRelease).captured(1);
    const auto system = base == "trixie" ? QStringLiteral("-debian13")
                      : base == "resolute" ? QStringLiteral("-ubuntu26.04") : QString();
    const auto arch = architecture == "x86_64" ? QStringLiteral("amd64") : architecture;
    return "_" + arch + system + ".deb";
}

// What an update replaces: the .app bundle, the portable folder, the AppImage or the packaged binary.
QString Updates::target() const
{
    // Tests install into a copy instead of the running application.
    if (qEnvironmentVariableIsSet("BIZLINK_UPDATE_TARGET")) return qEnvironmentVariable("BIZLINK_UPDATE_TARGET");
    const auto dir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_MACOS)
    const auto bundle = QDir::cleanPath(dir + "/../..");
    return bundle.endsWith(".app") && QFileInfo(dir).fileName() == "MacOS" ? bundle : QString();
#elif defined(Q_OS_WIN)
    return QFileInfo::exists(dir + "/qt.conf") ? QDir::cleanPath(dir) : QString(); // the portable folder
#else
    if (const auto file = appImage(); !file.isEmpty()) return file;
    return QCoreApplication::applicationFilePath() == "/usr/bin/bizlink" ? QStringLiteral("/usr/bin/bizlink") : QString();
#endif
}

bool Updates::canInstall() const
{
    if (assetUrl.isEmpty() || digest.isEmpty()) return false;
    const auto app = target();
    if (app.isEmpty()) return false;
#if defined(Q_OS_LINUX)
    if (app != "/usr/bin/bizlink") return writable(QFileInfo(app).absolutePath());
    return !QStandardPaths::findExecutable("pkexec").isEmpty() && !QStandardPaths::findExecutable("apt-get").isEmpty();
#else
    return writable(QFileInfo(app).absolutePath());
#endif
}

void Updates::check()
{
    if (status == "checking" || status == "downloading" || status == "installing") return;
    if (!net) net = new QNetworkAccessManager(this);
    status = "checking";
    problem.clear();
    Q_EMIT changed();
    QNetworkRequest request(feed());
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("BizLink/%1").arg(current()));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setTransferTimeout(20000);
    auto reply = net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        checkedAt = QTime::currentTime().toString("HH:mm");
        if (code == 404) { finish("latest"); return; } // no releases yet
        if (reply->error() != QNetworkReply::NoError) {
            finish("error", code == 403 || code == 429 ? tr("GitHub is limiting requests for now. Try again later.")
                                                       : tr("Could not check for updates: %1").arg(reply->errorString()));
            return;
        }
        const auto doc = QJsonDocument::fromJson(reply->readAll());
        if (!doc.isObject() || doc.object().value("tag_name").toString().isEmpty()) {
            finish("error", tr("Could not read the GitHub answer."));
            return;
        }
        apply(doc.object());
    });
}

void Updates::apply(const QJsonObject &release)
{
    version = release.value("tag_name").toString();
    version.remove(QRegularExpression("^[vV]"));
    body = release.value("body").toString().left(4000);
    page = release.value("html_url").toString();
    if (page.isEmpty()) page = QString(project) + "/releases/latest";
    assetUrl.clear();
    assetName.clear();
    digest.clear();
    const auto suffix = platformSuffix();
    for (const auto &item : release.value("assets").toArray()) {
        const auto asset = item.toObject();
        if (asset.value("name").toString().endsWith(suffix)) {
            assetName = asset.value("name").toString();
            assetUrl = asset.value("browser_download_url").toString();
            // GitHub gives "sha256:<hex>" for every uploaded file.
            const auto sum = asset.value("digest").toString();
            if (sum.startsWith("sha256:")) digest = sum.mid(7).toLower();
            break;
        }
    }
    if (compare(version, current()) > 0) finish("available", notInstalled() ? notInstalledText() : QString());
    else finish("latest");
}

QString Updates::notInstalledText()
{
    return tr("The update was not installed. Details: %1").arg(QDir::toNativeSeparators(logFile()));
}

void Updates::finish(QString state, QString error)
{
    status = std::move(state);
    problem = std::move(error);
    Q_EMIT changed();
}

void Updates::fail(const QString &error)
{
    if (output) { output->remove(); delete output; output = nullptr; }
    if (!workDir.isEmpty()) QDir(workDir).removeRecursively();
    workDir.clear();
    fraction = 0;
    // The release stays available: the user can try again or download it by hand.
    finish("available", error);
}

// The package is installed as root, after its checksum was compared: nobody else on this
// computer may replace it in between. So the folder is a new one, open to its owner only.
QString Updates::privateFolder()
{
    QTemporaryDir dir(QDir::tempPath() + "/BizLink-update-XXXXXX");
    dir.setAutoRemove(false);
    return dir.isValid() ? dir.path() : QString();
}

void Updates::install()
{
    if (status != "available" || !canInstall()) return;
    const auto app = target();
    // Next to the application, so the new copy is moved in on the same volume.
    workDir = QFileInfo(app).absolutePath() + "/.BizLink-update";
#if defined(Q_OS_LINUX)
    if (app == "/usr/bin/bizlink") { // apt takes the package from anywhere
        workDir = privateFolder();
        if (workDir.isEmpty()) { fail(tr("Could not create the folder %1.").arg(QDir::tempPath() + "/BizLink-update")); return; }
    } else
#endif
    QDir(workDir).removeRecursively();
    if (!QDir().mkpath(workDir)) { fail(tr("Could not create the folder %1.").arg(workDir)); return; }
    output = new QFile(workDir + "/" + assetName);
    if (!output->open(QIODevice::WriteOnly)) { fail(tr("Could not save %1.").arg(output->fileName())); return; }
    hash.reset();
    fraction = 0;
    finish("downloading");
    if (!net) net = new QNetworkAccessManager(this);
    QNetworkRequest request{QUrl(assetUrl)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("BizLink/%1").arg(current()));
    request.setTransferTimeout(60000);
    transfer = net->get(request);
    connect(transfer, &QNetworkReply::readyRead, this, [this] {
        const auto chunk = transfer->readAll();
        hash.addData(chunk);
        if (output->write(chunk) != chunk.size()) transfer->abort();
    });
    connect(transfer, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        if (total > 0) { fraction = double(got) / total; Q_EMIT changed(); }
    });
    connect(transfer, &QNetworkReply::finished, this, [this] {
        auto reply = transfer;
        transfer = nullptr;
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError && status != "downloading") return; // cancelled
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("Could not download the update: %1").arg(reply->errorString()));
            return;
        }
        const auto chunk = reply->readAll();
        hash.addData(chunk);
        output->write(chunk);
        output->close();
        const auto file = output->fileName();
        delete output;
        output = nullptr;
        if (QString::fromLatin1(hash.result().toHex()) != digest) {
            QFile::remove(file);
            fail(tr("The downloaded file is damaged: its checksum does not match GitHub."));
            return;
        }
        fraction = 1;
        finish("installing");
        unpack(file);
    });
}

void Updates::cancel()
{
    if (status != "downloading") return;
    status = "available";
    if (transfer) transfer->abort();
    fail({});
}

void Updates::unpack(const QString &file)
{
#if defined(Q_OS_LINUX)
    if (target() != "/usr/bin/bizlink") { replace(file); return; } // the AppImage is ready as it is
#endif
    auto process = new QProcess(this);
    const auto staged = workDir + "/new";
    QString expected;
#if defined(Q_OS_MACOS)
    process->setProgram("/usr/bin/ditto");
    process->setArguments({"-x", "-k", file, staged});
    expected = staged + "/BizLink.app";
#elif defined(Q_OS_WIN)
    process->setProgram("powershell");
    // -Command takes no separate arguments: the paths go through the environment.
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("BIZLINK_ZIP", QDir::toNativeSeparators(file));
    env.insert("BIZLINK_DEST", QDir::toNativeSeparators(staged));
    process->setProcessEnvironment(env);
    process->setArguments({"-NoProfile", "-NonInteractive", "-Command",
                           "Expand-Archive -LiteralPath $env:BIZLINK_ZIP -DestinationPath $env:BIZLINK_DEST -Force"});
    expected = staged + "/BizLink";
#else
    // The package manager replaces /usr/bin/bizlink; pkexec asks for the password.
    process->setProgram("pkexec");
    process->setArguments({"apt-get", "install", "-y", file});
#endif
    connect(process, &QProcess::finished, this, [this, process, expected](int code, QProcess::ExitStatus exit) {
        process->deleteLater();
        if (exit != QProcess::NormalExit || code != 0) {
#if defined(Q_OS_LINUX)
            fail(code == 126 || code == 127 ? tr("The installation was cancelled.")
                                            : tr("apt-get could not install the package (code %1).").arg(code));
#else
            fail(tr("Could not unpack the update (code %1).").arg(code));
#endif
            return;
        }
#if defined(Q_OS_MACOS)
        if (!QFileInfo::exists(expected + "/Contents/MacOS/BizLink")) { fail(tr("The archive has no %1.").arg("BizLink.app")); return; }
#elif defined(Q_OS_WIN)
        if (!QFileInfo::exists(expected + "/BizLink.exe")) { fail(tr("The archive has no %1.").arg("BizLink.exe")); return; }
#endif
        replace(expected);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        process->deleteLater();
        fail(tr("Could not start %1.").arg(process->program()));
    });
    process->start();
}

#ifdef Q_OS_WIN
bool Updates::startWindowsHelper(qint64 pid, const QString &staged, const QString &app, const QString &work, const QString &log)
{
    QFile file(work + "/install.ps1");
    if (!file.open(QIODevice::WriteOnly) || file.write(windowsHelper) < 0) return false;
    file.close();
    QDir().mkpath(QFileInfo(log).absolutePath());
    // Without a working directory of its own the helper would get ours, usually the
    // application folder, and could not rename it.
    return QProcess::startDetached("powershell", {"-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
                                                  "-WindowStyle", "Hidden", "-File", QDir::toNativeSeparators(file.fileName()),
                                                  QString::number(pid), QDir::toNativeSeparators(staged),
                                                  QDir::toNativeSeparators(app), QDir::toNativeSeparators(work),
                                                  QDir::toNativeSeparators(log)},
                                   QFileInfo(app).absolutePath());
}
#endif

void Updates::replace(const QString &staged)
{
    [[maybe_unused]] const auto pid = QString::number(QCoreApplication::applicationPid());
    const auto app = target();
    bool started = false;
#if defined(Q_OS_LINUX)
    if (app != "/usr/bin/bizlink") {
        // rename() puts the new file in place of the old one at once; this process
        // keeps running from the old one until it ends.
        const auto mode = QFile::permissions(app) | QFile::ReadOwner | QFile::ExeOwner;
        if (!QFile::setPermissions(staged, mode)
            || std::rename(QFile::encodeName(staged).constData(), QFile::encodeName(app).constData()) != 0) {
            fail(tr("Could not save %1.").arg(app));
            return;
        }
    }
    QDir(workDir).removeRecursively();
    started = QProcess::startDetached("/bin/sh", {"-c", "while kill -0 \"$1\" 2>/dev/null; do sleep 0.3; done; exec \"$2\"",
                                                  "sh", pid, app});
#elif defined(Q_OS_WIN)
    started = startWindowsHelper(QCoreApplication::applicationPid(), staged, app, workDir, logFile());
    // If the older version starts again, it tells about the failure.
    if (started) QSettings().setValue("updates/installing", version);
#else
    const auto script = workDir + "/install.sh";
    QFile file(script);
    if (!file.open(QIODevice::WriteOnly) || file.write(macHelper) < 0) { fail(tr("Could not prepare the installation.")); return; }
    file.close();
    started = QProcess::startDetached("/bin/sh", {script, pid, QDir::toNativeSeparators(staged), app, workDir});
#endif
    if (!started) { fail(tr("Could not start the installation.")); return; }
    QSettings().remove("updates/dismissed");
    Q_EMIT restartRequested();
}

void Updates::download()
{
    // Without a file for this system, the release page lists what there is.
    QDesktopServices::openUrl(QUrl(assetUrl.isEmpty() ? page : assetUrl));
}

void Updates::openRelease()
{
    QDesktopServices::openUrl(QUrl(page.isEmpty() ? QString(project) + "/releases/latest" : page));
}

void Updates::dismiss()
{
    QSettings().setValue("updates/dismissed", version);
    Q_EMIT changed();
}
