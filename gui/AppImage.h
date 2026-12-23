#pragma once
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QDir>
#include <fcntl.h>
#include <gio/gio.h>
#include <openssl/provider.h>
#ifdef SFB_QT_MEDIA
#include <gst/gst.h>
#endif

// An AppImage (scripts/bundle-linux.py) carries its own libraries and modules in
// usr/lib/bizlink. Empty for a package or a build from the sources.
inline QString bundledModules()
{
    const auto exe = QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget();
    const auto dir = QDir::cleanPath(QFileInfo(exe).path() + "/../lib/bizlink");
    return QFileInfo(dir + "/gio/modules").isDir() ? dir : QString();
}

// What to start for one more process of BizLink. In an AppImage it is AppRun: on an older
// system the executable of this process is the bundled loader, not BizLink.
inline QString bizlinkProgram()
{
    const auto dir = bundledModules();
    return dir.isEmpty() ? QCoreApplication::applicationFilePath() : QDir::cleanPath(dir + "/../../../AppRun");
}

// Points GIO, OpenSSL, GStreamer and Qt at the bundled modules. To be called before
// QApplication; call restoreEnvironment() after it: programs that BizLink opens
// (a browser, a video player) must not load the modules of the AppImage.
class BundledEnvironment final {
    QList<QPair<QByteArray, QByteArray>> before;
    QByteArrayList unset;
    void set(const char *name, const QString &value)
    {
        if (qEnvironmentVariableIsSet(name)) before.append({name, qgetenv(name)});
        else unset.append(name);
        if (value.isNull()) qunsetenv(name);
        else qputenv(name, QFile::encodeName(value));
    }
public:
    explicit BundledEnvironment(bool media)
    {
        const auto dir = bundledModules();
        if (dir.isEmpty()) return;
        // The runtime unmounts the AppImage when the last copy of its pipe is closed: a
        // browser opened from here, or the new version after an update, must not have one.
        for (const auto &name : QDir("/proc/self/fd").entryList(QDir::Files | QDir::System))
            if (const int fd = name.toInt(); fd > 2) fcntl(fd, F_SETFD, FD_CLOEXEC);
        // Plugins of another Qt do not fit this one.
        for (auto name : {"QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QML_IMPORT_PATH", "QML2_IMPORT_PATH"}) set(name, {});
        set("QT_QPA_PLATFORMTHEME", "xdgdesktopportal"); // the file dialogs of the desktop
        set("GIO_MODULE_DIR", dir + "/gio/modules");
        set("GIO_EXTRA_MODULES", {});
        auto tls = g_tls_backend_get_default(); // loads the modules now
        // The bundled GnuTLS knows only where Debian and Ubuntu keep the certificates.
        if (!QFileInfo::exists("/etc/ssl/certs/ca-certificates.crt"))
            for (auto file : {"/etc/pki/tls/certs/ca-bundle.crt", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
                              "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem"}) {
                auto trusted = QFileInfo::exists(file) ? g_tls_file_database_new(file, nullptr) : nullptr;
                if (!trusted) continue;
                g_tls_backend_set_default_database(tls, G_TLS_DATABASE(trusted));
                g_object_unref(trusted);
                break;
            }
        OSSL_PROVIDER_set_default_search_path(nullptr, QFile::encodeName(dir + "/ossl-modules").constData());
#ifdef SFB_QT_MEDIA
        if (media) {
            const auto cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/BizLink";
            QDir().mkpath(cache);
            set("GST_PLUGIN_SYSTEM_PATH_1_0", dir + "/gstreamer-1.0");
            set("GST_PLUGIN_SYSTEM_PATH", {});
            set("GST_PLUGIN_PATH_1_0", {});
            set("GST_PLUGIN_PATH", {});
            // Its own list of plugins: the one of the system stays as it is.
            set("GST_REGISTRY_1_0", cache + "/gstreamer-registry.bin");
            set("GST_REGISTRY_FORK", "no");
            gst_init(nullptr, nullptr);
        }
#else
        Q_UNUSED(media)
#endif
    }
    void restoreEnvironment()
    {
        for (const auto &[name, value] : std::as_const(before)) qputenv(name.constData(), value);
        for (const auto &name : std::as_const(unset)) qunsetenv(name.constData());
        before.clear();
        unset.clear();
    }
};
