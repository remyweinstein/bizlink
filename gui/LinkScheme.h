// GPLv2+
#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif
#include "Updates.h"

// BizLink as the program for conf: links. A Linux package tells the system of it itself;
// the Windows folder and an AppImage are not installed, so the user turns it on in the
// settings. For macOS see gui/apple/LinkProgram.swift.
namespace LinkScheme {

// ---- Windows: `software` is HKEY_CURRENT_USER\Software
inline QString commandFor(const QString &program) { return '"'+QDir::toNativeSeparators(program)+"\" \"%1\""; }
inline const QString commandKey=QStringLiteral("Classes/conf/shell/open/command/.");

// The program of a command made here, empty for one of another program.
inline QString ownProgram(QSettings &software)
{
    const auto command=software.value(commandKey).toString();
    if (!software.value("Classes/conf/BizLink").toBool() || !command.startsWith('"')) return {};
    const auto program=command.section('"',1,1);
    return command==commandFor(program) && command==software.value("Classes/BizLink.conf/shell/open/command/.").toString()
        ? program : QString();
}

inline void add(QSettings &software,const QString &program)
{
    const auto command=commandFor(program), icon=QDir::toNativeSeparators(program)+",0";
    // The user's own choice of another program comes back when this is turned off.
    const auto before=software.value(commandKey).toString();
    if (ownProgram(software).isEmpty()) {
        if (before.isEmpty()) software.remove("Classes/conf/BizLinkBefore");
        else software.setValue("Classes/conf/BizLinkBefore",before);
    }
    for (const QString key:{"Classes/BizLink.conf","Classes/conf"}) {
        software.setValue(key+"/.","URL:Skype for Business meeting");
        software.setValue(key+"/URL Protocol","");
        software.setValue(key+"/shell/open/command/.",command);
    }
    software.setValue("Classes/BizLink.conf/DefaultIcon/.",icon);
    software.setValue("Classes/conf/BizLink",true);
    // For the list in Settings, Default apps: there the user chooses if Skype is there too.
    software.setValue("BizLink/Capabilities/ApplicationName","BizLink");
    software.setValue("BizLink/Capabilities/ApplicationDescription","Skype for Business Server client");
    software.setValue("BizLink/Capabilities/UrlAssociations/conf","BizLink.conf");
    software.setValue("RegisteredApplications/BizLink","Software\\BizLink\\Capabilities");
}

inline void drop(QSettings &software)
{
    const bool ours=!ownProgram(software).isEmpty();
    const auto before=software.value("Classes/conf/BizLinkBefore").toString();
    software.remove("Classes/BizLink.conf");
    software.remove("BizLink/Capabilities");
    software.remove("RegisteredApplications/BizLink");
    if (ours && before.isEmpty()) { software.remove("Classes/conf"); return; }
    if (ours) software.setValue(commandKey,before);
    software.remove("Classes/conf/BizLink");   // another program has taken it since
    software.remove("Classes/conf/BizLinkBefore");
}

// ---- Linux: the entry of an AppImage among the user's applications
inline QString desktopQuoted(const QString &path)
{
    QString out;
    for (const auto c:path) {
        // Twice: for the command line and for the string in the file.
        if (c=='"' || c=='`' || c=='$') out+="\\\\";
        if (c=='\\') out+="\\\\\\";
        if (c=='%') out+='%';
        out+=c;
    }
    return '"'+out+'"';
}

inline QByteArray desktopEntry(const QString &appImage)
{
    // Hidden from the menu: it is only there to open the links.
    return ("[Desktop Entry]\nType=Application\nName=BizLink\nNoDisplay=true\nTerminal=false\n"
            "Exec="+desktopQuoted(appImage)+" %u\nMimeType=x-scheme-handler/conf;\nX-BizLink-AppImage="
            +QString::fromLatin1(appImage.toUtf8().toPercentEncoding("/"))+"\n").toUtf8();
}

// The AppImage an entry starts, empty if it is not ours.
inline QString entryProgram(const QByteArray &entry)
{
    for (const auto &line:entry.split('\n'))
        if (line.startsWith("X-BizLink-AppImage=")) return QString::fromUtf8(QByteArray::fromPercentEncoding(line.mid(19)));
    return {};
}

inline const QString entryName=QStringLiteral("bizlink-appimage.desktop");
inline QString entryFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/applications/"+entryName;
}

// ---- both
// The file to register, empty where the system knows of BizLink without this.
inline QString program()
{
#if defined(Q_OS_WIN)
    return QCoreApplication::applicationFilePath();
#else
    return Updates::appImage();
#endif
}

inline QString registered()
{
#if defined(Q_OS_WIN)
    QSettings software("HKEY_CURRENT_USER\\Software",QSettings::NativeFormat);
    return QDir::fromNativeSeparators(ownProgram(software));
#elif defined(Q_OS_LINUX)
    QFile file(entryFile());
    return file.open(QIODevice::ReadOnly) ? entryProgram(file.readAll()) : QString();
#else
    return {};
#endif
}

inline bool set(bool on)
{
    const auto file=program();
    if (file.isEmpty()) return false;
#if defined(Q_OS_WIN)
    QSettings software("HKEY_CURRENT_USER\\Software",QSettings::NativeFormat);
    if (on) add(software,file); else drop(software);
    software.sync();
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
    return software.status()==QSettings::NoError;
#elif defined(Q_OS_LINUX)
    // The desktop skips a program that is no longer there, and takes the next one.
    if (!on) return !QFileInfo::exists(entryFile()) || QFile::remove(entryFile());
    QDir().mkpath(QFileInfo(entryFile()).path());
    QSaveFile entry(entryFile());
    if (!entry.open(QIODevice::WriteOnly)) return false;
    entry.write(desktopEntry(file));
    if (!entry.commit()) return false;
    QProcess::execute("update-desktop-database",{QFileInfo(entryFile()).path()});   // not everywhere, not needed everywhere
    return QProcess::execute("xdg-mime",{"default",entryName,"x-scheme-handler/conf"})==0;
#else
    Q_UNUSED(on)
    return false;
#endif
}

// At the start: the folder or the AppImage was moved, or the update has another name.
inline void refresh()
{
    const auto before=registered(), now=program();
    if (!before.isEmpty() && !now.isEmpty() && before!=now && !QFileInfo::exists(before)) set(true);
}
}
