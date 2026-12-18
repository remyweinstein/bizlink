#include "VideoSurface.h"

#include <QPainter>
#include <QQuickWindow>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(SFB_QT_MEDIA)
#include "gstreamer/devices.h"
#endif

VideoSurface::VideoSurface(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    timer.setInterval(33);
    connect(&timer,&QTimer::timeout,this,&VideoSurface::refreshFrame);
    connect(this,&QQuickItem::visibleChanged,this,&VideoSurface::updateTimer);
    connect(this,&QQuickItem::windowChanged,this,&VideoSurface::updateTimer);
}

VideoSurface::~VideoSurface()
{
    detach();
}

void VideoSurface::detach()
{
#ifdef SFB_QT_MAC
    if (!key.isEmpty())
        apple_embed_video(reinterpret_cast<void*>(key.toULongLong(nullptr,16)),nullptr,0,0,0,0);
#endif
}

void VideoSurface::setCallKey(const QString &newKey)
{
    if (key==newKey) return;
    detach();
    key=newKey;
    frame={};
    update();
    updateTimer();
    Q_EMIT callKeyChanged();
}

void VideoSurface::updateTimer()
{
    if (isVisible() && window() && !key.isEmpty()) {
        if (!timer.isActive()) timer.start();
    } else {
        timer.stop();
        detach();
    }
}

void VideoSurface::refreshFrame()
{
    const auto call=reinterpret_cast<void*>(key.toULongLong(nullptr,16));
    if (!call || !window()) return;
#ifdef SFB_QT_MAC
    if (!window()->isVisible()) { detach(); return; }
    const auto rect=mapRectToScene(boundingRect());
    apple_embed_video(call,reinterpret_cast<void*>(window()->winId()),
                      rect.x(),rect.y(),rect.width(),rect.height());
#elif defined(SFB_QT_MEDIA)
    gst_take_video_frame(call,[](void *context,const uint8_t *pixels,int width,int height,int stride){
        if (stride<=0) return;
        auto surface=static_cast<VideoSurface*>(context);
        surface->frame=QImage(pixels,width,height,stride,QImage::Format_RGB32).copy();
        surface->update();
    },this);
#endif
}

void VideoSurface::paint(QPainter *painter)
{
    if (frame.isNull()) return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    const auto size=frame.size().scaled(boundingRect().size().toSize(),Qt::KeepAspectRatio);
    const QRectF target(boundingRect().center()-QPointF(size.width()/2.0,size.height()/2.0),size);
    painter->drawImage(target,frame);
}
