#pragma once
#include <QFontDatabase>
#include <QGuiApplication>

// Linux takes an emoji from the first font that has it, often a black and white
// one (DejaVu, Symbola). The colour font goes right after the interface font.
inline void preferColorEmoji()
{
#ifdef Q_OS_LINUX
    const QString emoji = QStringLiteral("Noto Color Emoji");
    if (!QFontDatabase::hasFamily(emoji)) return;
    QFont font = QGuiApplication::font();
    QStringList families = font.families();
    if (families.contains(emoji)) return;
    families << emoji;
    font.setFamilies(families);
    QGuiApplication::setFont(font);
#endif
}
