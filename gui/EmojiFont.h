#pragma once
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>

// Linux takes an emoji from the first font that has it, often a black and white
// one (DejaVu, Symbola). The colour font goes right after the interface font.
// An AppImage brings the font for systems that do not have it.
inline void preferColorEmoji(const QString &bundled = {})
{
#ifdef Q_OS_LINUX
    const QString emoji = QStringLiteral("Noto Color Emoji");
    if (!QFontDatabase::hasFamily(emoji)
        && (bundled.isEmpty() || QFontDatabase::addApplicationFont(bundled) < 0)) return;
    QFont font = QGuiApplication::font();
    QStringList families = font.families();
    if (families.contains(emoji)) return;
    // A general name ("Sans Serif") is no font to look in: without a real one before
    // it, the emoji font would also draw the digits and the spaces.
    const auto real = QFontInfo(font).family();
    if (!families.contains(real)) families << real;
    families << emoji;
    font.setFamilies(families);
    QGuiApplication::setFont(font);
#endif
}
