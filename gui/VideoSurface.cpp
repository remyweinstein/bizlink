#include "VideoSurface.h"
#include "csipe.h"

#include <QPainter>
#include <QQuickWindow>
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(SFB_QT_MEDIA)
#include "gstreamer/devices.h"
extern "C" int hands_scan(int evdev);
#endif

VideoSurface::VideoSurface(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    timer.setInterval(33);
    connect(&timer,&QTimer::timeout,this,&VideoSurface::refreshFrame);
    connect(this,&QQuickItem::visibleChanged,this,&VideoSurface::updateTimer);
    connect(this,&QQuickItem::windowChanged,this,&VideoSurface::updateTimer);
    // Another window, another program: nothing stays pressed on the other side.
    connect(this,&QQuickItem::windowChanged,this,[this](QQuickWindow *now) {
        disconnect(activity);
        if (now) activity=connect(now,&QWindow::activeChanged,this,[this,now]{ if (!now->isActive()) letGo(); });
    });
}

VideoSurface::~VideoSurface()
{
    disconnect(this,nullptr,this,nullptr);   // the item leaves its window after this
    disconnect(activity);
    detach();
}

void VideoSurface::detach()
{
#ifdef SFB_QT_MAC
    if (!key.isEmpty())
        (own?apple_embed_preview:apple_embed_video)(reinterpret_cast<void*>(key.toULongLong(nullptr,16)),nullptr,0,0,0,0);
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
    (own?apple_embed_preview:apple_embed_video)(call,reinterpret_cast<void*>(window()->winId()),
                      rect.x(),rect.y(),rect.width(),rect.height());
#elif defined(SFB_QT_MEDIA)
    if (own) {
        gst_take_preview_frame(call,[](void *context,const uint8_t *pixels,int width,int height,int stride){
            auto surface=static_cast<VideoSurface*>(context);
            surface->frame=QImage(pixels,width,height,stride,QImage::Format_RGB32).mirrored(true,false);
            surface->update();
        },this);
        return;
    }
    gst_take_video_frame(call,[](void *context,const uint8_t *pixels,int width,int height,int stride){
        if (stride<=0) return;
        auto surface=static_cast<VideoSurface*>(context);
        surface->frame=QImage(pixels,width,height,stride,QImage::Format_RGB32).copy();
        surface->update();
    },this,frame.isNull());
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

void VideoSurface::setControlling(bool on)
{
    if (control==on) return;
    if (!on) letGo();
    control=on;
    wheel={};
    setAcceptedMouseButtons(on?Qt::LeftButton|Qt::RightButton|Qt::MiddleButton:Qt::NoButton);
    setAcceptHoverEvents(on);
    if (!on) setFocus(false);
    Q_EMIT controllingChanged();
}

// The picture keeps its shape: there are bands around it. The nearest pixel, and whether it is on it.
bool VideoSurface::onPicture(QPointF at,QPoint *pixel) const
{
    if (picture.isEmpty() || width()<1 || height()<1) return false;
    const auto scale=qMin(width()/picture.width(),height()/picture.height());
    const auto x=(at.x()-(width()-picture.width()*scale)/2)/scale;
    const auto y=(at.y()-(height()-picture.height()*scale)/2)/scale;
    *pixel={qBound(0,int(x),picture.width()-1),qBound(0,int(y),picture.height()-1)};
    return x>=0 && y>=0 && x<picture.width() && y<picture.height();
}

void VideoSurface::letGo(bool onlyKeys)
{
    if (control) Q_EMIT input(SFB_INPUT_LET_GO,0,0,onlyKeys);
}

void VideoSurface::button(QMouseEvent *event,int value)
{
    QPoint at;
    const bool on=onPicture(event->position(),&at);
    if (!control || (value && !on)) { event->ignore(); return; }
    const auto kind=event->button()==Qt::RightButton?SFB_INPUT_RIGHT:
                    event->button()==Qt::MiddleButton?SFB_INPUT_MIDDLE:SFB_INPUT_LEFT;
    if (value) forceActiveFocus(Qt::MouseFocusReason);
    Q_EMIT input(kind,at.x(),at.y(),value);
}

void VideoSurface::mousePressEvent(QMouseEvent *event) { button(event,1); }
void VideoSurface::mouseReleaseEvent(QMouseEvent *event) { button(event,0); }
void VideoSurface::mouseUngrabEvent() { letGo(); }

void VideoSurface::mouseMoveEvent(QMouseEvent *event)
{
    QPoint at;
    onPicture(event->position(),&at);   // dragged beyond the edge: along the edge
    if (control && !picture.isEmpty()) Q_EMIT input(SFB_INPUT_MOVE,at.x(),at.y(),0);
}

void VideoSurface::hoverMoveEvent(QHoverEvent *event)
{
    QPoint at;
    if (control && onPicture(event->position(),&at)) Q_EMIT input(SFB_INPUT_MOVE,at.x(),at.y(),0);
}

void VideoSurface::wheelEvent(QWheelEvent *event)
{
    QPoint at;
    if (!control || !onPicture(event->position(),&at)) { event->ignore(); return; }
    // a touchpad gives small pieces: whole notches are what every program understands
    wheel+=event->angleDelta();
    for (; qAbs(wheel.y())>=120; wheel.ry()-=wheel.y()>0?120:-120)
        Q_EMIT input(SFB_INPUT_WHEEL,at.x(),at.y(),wheel.y()>0?120:-120);
    for (; qAbs(wheel.x())>=120; wheel.rx()-=wheel.x()>0?120:-120)
        Q_EMIT input(SFB_INPUT_HWHEEL,at.x(),at.y(),wheel.x()>0?-120:120);
}

bool VideoSurface::event(QEvent *event)
{
    // our own shortcuts are keys for the other side now
    if (event->type()==QEvent::ShortcutOverride && control) { event->accept(); return true; }
    return QQuickPaintedItem::event(event);
}

void VideoSurface::sendKey(QKeyEvent *event,bool down)
{
    if (!control) { event->ignore(); return; }
#ifndef SFB_QT_MAC
#if defined(Q_OS_WIN)
    int code=int(event->nativeScanCode()&0x1ff);
    if (code==0x145) code=0x45;                 // Num Lock
    else if (code==0x45) return;                // Pause is a sequence of its own
    else if (code==0x136) code=0x36;
    // Windows tells only that Print Screen was released
    if (!down && event->key()==Qt::Key_Print) Q_EMIT input(SFB_INPUT_KEY,code,0,1);
#elif defined(SFB_QT_MEDIA)
    const int code=hands_scan(int(event->nativeScanCode())-8);   // X11 and Wayland: evdev and 8 more
#else
    const int code=0;
#endif
    if (code && (down || !event->isAutoRepeat())) Q_EMIT input(SFB_INPUT_KEY,code,0,down);
#else
    int code=int(event->nativeVirtualKey());
    switch (event->key()) {   // Qt calls Command "Control"
    case Qt::Key_Control: code=0x37; break;
    case Qt::Key_Meta: code=0x3b; break;
    case Qt::Key_Shift: code=0x38; break;
    case Qt::Key_Alt: code=0x3a; break;
    case Qt::Key_CapsLock:   // told once for each change of the light
        Q_EMIT input(SFB_INPUT_KEY,0x39,0,1);
        Q_EMIT input(SFB_INPUT_KEY,0x39,0,0);
        return;
    default: break;
    }
    if (!down && event->isAutoRepeat()) return;
    Q_EMIT input(SFB_INPUT_KEY,code,0,down);
    // macOS may not tell that a key was released while Command was down
    if (!down && event->key()==Qt::Key_Control) letGo(true);
#endif
}

void VideoSurface::keyPressEvent(QKeyEvent *event) { sendKey(event,true); }
void VideoSurface::keyReleaseEvent(QKeyEvent *event) { sendKey(event,false); }

void VideoSurface::focusOutEvent(QFocusEvent *event)
{
    letGo();
    QQuickPaintedItem::focusOutEvent(event);
}
