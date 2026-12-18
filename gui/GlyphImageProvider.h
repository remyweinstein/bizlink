#pragma once

#include <QPainter>
#include <QQuickImageProvider>
#include <QSvgRenderer>

class GlyphImageProvider final : public QQuickImageProvider {
public:
    GlyphImageProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override
    {
        const int edge = qBound(16, requestedSize.width(), 512);
        const QSize dimensions(edge, edge);
        QSvgRenderer renderer(QByteArray::fromPercentEncoding(id.toLatin1()));
        if (!renderer.isValid())
            return {};
        QImage image(dimensions, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        // Keep the vector renderer local so concurrent image requests share no state.
        renderer.render(&painter);
        painter.end();
        if (size)
            *size = dimensions;
        return image;
    }
};
