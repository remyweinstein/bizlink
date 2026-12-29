#pragma once

#include <QFont>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>

// The look of a status, one for the avatars (Presence.qml) and the application icon.
namespace PresenceMark {

inline QString glyph(int status)
{
    switch (status) {
    case 1: case 2: return QStringLiteral("tick");
    case 3: case 7: case 8: case 9: return QStringLiteral("clock");
    case 6: case 16: case 17: return QStringLiteral("minus");
    default: return {};
    }
}

inline QString tone(int status)
{
    switch (status) {
    case 1: case 2: return QStringLiteral("#5cb838");
    case 4: case 5: case 12: case 13: case 14: return QStringLiteral("#db382e");
    case 6: case 16: case 17: return QStringLiteral("#990000");
    case 3: case 7: case 8: case 9: case 15: return QStringLiteral("#fabd1a");
    default: return QStringLiteral("#99808080");
    }
}

// The mark for the application icon; none while the status is unknown (0).
inline QImage image(int status, int side)
{
    if (status<=0) return {};
    QImage result(side,side,QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter p(&result);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side/24.0,side/24.0);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawEllipse(QRectF(0,0,24,24));
    QColor color(tone(status));
    color.setAlpha(255); // over a picture, not over the plain window
    p.setBrush(color);
    p.drawEllipse(QRectF(2,2,20,20));
    QPainterPath path;
    const auto mark=glyph(status);
    if (mark=="tick") { path.moveTo(7,12.5); path.lineTo(10.5,16); path.lineTo(17,8.5); }
    else if (mark=="clock") { path.moveTo(12,6.5); path.lineTo(12,12.5); path.lineTo(16,14.5); }
    else if (mark=="minus") { path.moveTo(7,12); path.lineTo(17,12); }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::white,2.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.drawPath(path);
    return result;
}

// The number of unread messages, in the place of the status while there are any.
inline QImage unread(int count, int side)
{
    if (count<=0) return {};
    QImage result(side,side,QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter p(&result);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side/24.0,side/24.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#ff3b30"));
    p.drawEllipse(QRectF(0,0,24,24));
    // More than one digit cannot be read at 16 pixels.
    QFont font;
    font.setBold(true);
    font.setPixelSize(count>9?15:19);
    QPainterPath text;
    text.addText(0,0,font,count>9?QStringLiteral("9+"):QString::number(count));
    text.translate(QPointF(12,12)-text.boundingRect().center());
    p.setBrush(Qt::white);
    p.drawPath(text);
    return result;
}

// The icon with the mark in its lower right corner, for the system tray.
inline QIcon over(const QIcon &icon, int status, int count=0)
{
    if (status<=0 && count<=0) return icon;
    QIcon result;
    for (int size : {16,20,24,32,48,64}) {
        QPixmap picture(size,size);
        picture.fill(Qt::transparent);
        QPainter p(&picture);
        icon.paint(&p,0,0,size,size);
        const int side=qRound(size*(count>0?0.7:0.56));
        p.drawImage(size-side,size-side,count>0?unread(count,side):image(status,side));
        p.end();
        result.addPixmap(picture);
    }
    return result;
}

}
