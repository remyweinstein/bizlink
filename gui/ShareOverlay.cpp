// GPLv2+
#include "ShareOverlay.h"
#include <QAbstractButton>
#include <QApplication>
#include <QBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScreen>
#include <QSocketNotifier>
#include <QSvgRenderer>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <cstdio>
#include <cstring>
#ifdef Q_OS_WIN
#include <windows.h>
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#elif defined(Q_OS_LINUX)
#include "AppImage.h"
#include <unistd.h>
#include <xcb/xcb.h>
#include <cstdlib>
#endif

static const QColor pens[]={{0xff,0x3b,0x30},{0xff,0xcc,0x00},{0x28,0xcd,0x41},{0x00,0x7a,0xff},Qt::white,Qt::black};
static const int edge=5;        // the frame
static const char helperFlag[]="--share-overlay";
static const int stopped=10;    // exit code of the helper: the user stops the sharing

// Above everything, on no taskbar, placed exactly where asked. The window manager is
// passed by on X11: it would keep a window of the size of the screen off the panels.
static void floating(QWidget *w,Qt::WindowFlags more={})
{
    Qt::WindowFlags flags=Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::NoDropShadowWindowHint|more;
#ifdef Q_OS_LINUX
    flags|=Qt::X11BypassWindowManagerHint;
#endif
    w->setWindowFlags(flags);
    w->setAttribute(Qt::WA_ShowWithoutActivating);
    w->setAttribute(Qt::WA_QuitOnClose,false);
}

// The viewer does not see the window (Windows 10 2004 and later; older ones show it).
static void hideFromCapture(QWidget *w)
{
#ifdef Q_OS_WIN
    SetWindowDisplayAffinity(reinterpret_cast<HWND>(w->winId()),WDA_EXCLUDEFROMCAPTURE);
#else
    (void) w;
#endif
}

// Without a compositor a transparent window over the screen would be a black one.
static bool canBeTransparent()
{
#ifdef Q_OS_LINUX
    if (qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) return true;
    auto x11=qApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!x11 || !x11->connection()) return true;
    static const char name[]="_NET_WM_CM_S0";
    auto atom=xcb_intern_atom_reply(x11->connection(),
        xcb_intern_atom(x11->connection(),false,sizeof name-1,name),nullptr);
    if (!atom) return false;
    auto owner=xcb_get_selection_owner_reply(x11->connection(),
        xcb_get_selection_owner(x11->connection(),atom->atom),nullptr);
    const bool running=owner && owner->owner!=XCB_NONE;
    std::free(owner); std::free(atom);
    return running;
#else
    return true;
#endif
}

// XWayland gives the keyboard only to windows of the window manager, ours are not:
// it stays with the program being shown.
static bool hasKeyboard()
{
#ifdef Q_OS_LINUX
    return !qEnvironmentVariableIsSet("WAYLAND_DISPLAY");
#else
    return true;
#endif
}

// One side of the frame: four opaque strips need no transparency.
class Strip final : public QWidget {
public:
    explicit Strip(const QRect &place)
    {
        floating(this,Qt::WindowTransparentForInput|Qt::WindowDoesNotAcceptFocus);
        setGeometry(place);
    }
protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(),QColor(0xff,0xcc,0x00)); }
};

class InkCanvas final : public QWidget {
public:
    std::function<void()> changed, touched, finished;

    explicit InkCanvas(const QRect &place)
    {
        floating(this);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_NoSystemBackground);
        setCursor(Qt::CrossCursor);
        setGeometry(place);
    }
    bool isEmpty() const { return strokes.isEmpty(); }
    void setColor(const QColor &c) { color=c; }
    void setDrawing(bool on)
    {
        drawing=on;
        refresh();
        if (on && hasKeyboard()) activateWindow();
    }
    void undo() { if (!isEmpty()) { strokes.removeLast(); refresh(); changed(); } }
    void clear() { strokes.clear(); refresh(); changed(); }
protected:
    void mousePressEvent(QMouseEvent *e) override
    {
        touched();
        if (e->button()==Qt::RightButton) { finished(); return; }
        if (!drawing || e->button()!=Qt::LeftButton) return;
        strokes.append({color,{e->position()}});
        update();
        changed();
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!drawing || !(e->buttons()&Qt::LeftButton) || isEmpty()) return;
        auto &points=strokes.last().points;
        const auto from=points.last();
        points.append(e->position());
        update(QRectF(from,e->position()).normalized().adjusted(-6,-6,6,6).toAlignedRect());
    }
    bool event(QEvent *e) override
    {
        const bool done=QWidget::event(e);
        if (e->type()==QEvent::WindowActivate) touched();
        return done;
    }
    void paintEvent(QPaintEvent *e) override
    {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        // Windows passes clicks through fully transparent points: while drawing there are none.
        p.fillRect(e->rect(),QColor(0,0,0,drawing?1:0));
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setRenderHint(QPainter::Antialiasing);
        for (const auto &s:strokes) {
            QPainterPath path(s.points.first());
            if (s.points.size()==1) path.lineTo(s.points.first()+QPointF(0.1,0));
            for (int i=1;i<s.points.size();++i) path.lineTo(s.points[i]);
            // a dark rim keeps light colours visible on light backgrounds
            p.strokePath(path,QPen(QColor(0,0,0,90),7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            p.strokePath(path,QPen(s.color,5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        }
    }
private:
    struct Stroke { QColor color; QList<QPointF> points; };
    QList<Stroke> strokes;
    QColor color=pens[0];
    bool drawing=false;

    // With nothing to show and nothing to draw there is no window over the screen at all.
    void refresh()
    {
        if (!drawing && isEmpty()) { hide(); return; }
        if (!isVisible()) show();
#ifdef Q_OS_WIN
        // Only this bit: setting Qt's flag makes the layered window anew.
        const auto window=reinterpret_cast<HWND>(winId());
        const auto style=GetWindowLongPtrW(window,GWL_EXSTYLE);
        SetWindowLongPtrW(window,GWL_EXSTYLE,drawing ? style&~LONG_PTR(WS_EX_TRANSPARENT) : style|WS_EX_TRANSPARENT);
#else
        windowHandle()->setFlag(Qt::WindowTransparentForInput,!drawing);
#endif
        update();
        touched();
    }
};

class PanelButton final : public QAbstractButton {
public:
    PanelButton(const char *path,const QString &tip,const QString &caption={}) : shape(path)
    {
        setToolTip(tip);
        setAccessibleName(tip);
        setFocusPolicy(Qt::NoFocus);
        setText(caption);
        setFixedSize(caption.isEmpty()?30:fontMetrics().horizontalAdvance(caption)+44,32);
    }
    PanelButton(const QColor &pen,int number) : color(pen)
    {
        setFocusPolicy(Qt::NoFocus);
        setObjectName(QStringLiteral("pen%1").arg(number));
        setFixedSize(26,32);
    }
    void setCurrent(bool on) { current=on; update(); }
protected:
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF box=QRectF(rect()).adjusted(0.5,0.5,-0.5,-0.5);
        if (!shape) {
            const QRectF dot(box.center()-QPointF(9,9),QSizeF(18,18));
            p.setBrush(color);
            p.setPen(QPen(QColor(255,255,255,current?240:80),current?2.5:1));
            p.drawEllipse(dot);
            return;
        }
        if (isEnabled() && (isChecked() || underMouse())) {
            p.setPen(Qt::NoPen);
            p.setBrush(isChecked()?QColor(0x0a,0x6c,0xe0):QColor(255,255,255,30));
            p.drawRoundedRect(box,6,6);
        }
        const bool stop=!text().isEmpty();
        const QColor ink=stop?QColor(0xff,0x6b,0x63):QColor(255,255,255,isEnabled()?235:80);
        const QByteArray name=ink.name().toLatin1(), alpha=QByteArray::number(ink.alphaF());
        QSvgRenderer svg("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><path opacity=\""+alpha+
            (stop?"\" fill=\""+name:"\" fill=\"none\" stroke=\""+name)+
            "\" stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\" d=\""+shape+"\"/></svg>");
        svg.render(&p,QRectF(stop?9:(width()-18)/2.0,(height()-18)/2.0,18,18));
        if (stop) {
            p.setPen(ink);
            p.drawText(rect().adjusted(32,0,0,0),Qt::AlignVCenter|Qt::AlignLeft,text());
        }
    }
private:
    const char *shape=nullptr;
    QColor color;
    bool current=false;
};

class InkPanel final : public QWidget {
public:
    std::function<void(bool)> draw;
    std::function<void(QColor)> choose;
    std::function<void()> undo, clear, stop;

    explicit InkPanel(bool drawing)
    {
        floating(this,Qt::WindowDoesNotAcceptFocus);
        setObjectName("sharePanel");
        auto row=new QHBoxLayout(this);
        row->setContentsMargins(12,8,8,8);
        row->setSpacing(6);
        if (drawing) {
            pen=add(row,"M4 20 L5 15 L16 4 Q18 2 20 4 Q22 6 20 8 L9 19 Z M14 6 L18 10",
                    QCoreApplication::translate("Overlay","Draw over the screen"),"drawButton");
            pen->setCheckable(true);
            QObject::connect(pen,&QAbstractButton::toggled,this,[this](bool on){
                pen->setToolTip(!on?QCoreApplication::translate("Overlay","Draw over the screen")
                    :hasKeyboard()?QCoreApplication::translate("Overlay","Stop drawing (Esc or right click)")
                                  :QCoreApplication::translate("Overlay","Stop drawing (right click)"));
                draw(on);
            });
            int number=0;
            for (const auto &color:pens) {
                auto dot=new PanelButton(color,number++);
                dots.append(dot);
                row->addWidget(dot);
                QObject::connect(dot,&QAbstractButton::clicked,this,[this,dot,color]{
                    for (auto other:dots) other->setCurrent(other==dot);
                    choose(color);
                    pen->setChecked(true);
                });
            }
            dots.first()->setCurrent(true);
            back=add(row,"M8 5 L3 10 L8 15 M3 10 H14 A6 5 0 0 1 14 20 H10",
                     hasKeyboard()?QCoreApplication::translate("Overlay","Undo the last stroke (Ctrl+Z)")
                                  :QCoreApplication::translate("Overlay","Undo the last stroke"),"undoButton");
            wipe=add(row,"M4 6 H20 M9 6 V3 H15 V6 M6 6 L7 21 H17 L18 6 M10 10 V17 M14 10 V17",
                     QCoreApplication::translate("Overlay","Erase everything"),"clearButton");
            QObject::connect(back,&QAbstractButton::clicked,this,[this]{ undo(); });
            QObject::connect(wipe,&QAbstractButton::clicked,this,[this]{ clear(); });
            setCanUndo(false);
        }
        auto end=new PanelButton("M6 5 H18 Q19 5 19 6 V18 Q19 19 18 19 H6 Q5 19 5 18 V6 Q5 5 6 5 Z",
            QCoreApplication::translate("Overlay","Stop sharing the screen"),
            QCoreApplication::translate("Overlay","Stop presenting"));
        end->setObjectName("stopButton");
        row->addWidget(end);
        QObject::connect(end,&QAbstractButton::clicked,this,[this]{ stop(); });
        adjustSize();
        setFixedSize(size());
    }
    void setCanUndo(bool on) { if (back) { back->setEnabled(on); wipe->setEnabled(on); } }
    bool drawing() const { return pen && pen->isChecked(); }
    void setDrawing(bool on) { if (pen) pen->setChecked(on); }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(),QColor(0x2b,0x2b,0x2e));
        p.setPen(QColor(0x5a,0x5a,0x5e));
        p.drawRect(rect().adjusted(0,0,-1,-1));
    }
    // The panel is moved by any free place of it.
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button()==Qt::LeftButton) grip=e->globalPosition().toPoint()-pos();
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (e->buttons()&Qt::LeftButton) move(e->globalPosition().toPoint()-grip);
    }
private:
    PanelButton *add(QBoxLayout *row,const char *path,const QString &tip,const char *name)
    {
        auto button=new PanelButton(path,tip);
        button->setObjectName(QString::fromLatin1(name));
        row->addWidget(button);
        return button;
    }
    PanelButton *pen=nullptr,*back=nullptr,*wipe=nullptr;
    QList<PanelButton*> dots;
    QPoint grip;
};

// Under the panel: somebody asks for the control of the screen, or has it.
class AskPanel final : public QWidget {
public:
    AskPanel(bool has,const QString &who,std::function<void(bool)> answer)
    {
        floating(this,Qt::WindowDoesNotAcceptFocus);
        setObjectName("askPanel");
        auto row=new QHBoxLayout(this);
        row->setContentsMargins(14,8,8,8);
        row->setSpacing(8);
        auto text=new QLabel((has?QCoreApplication::translate("Overlay","%1 controls the screen")
                                 :QCoreApplication::translate("Overlay","%1 asks for control of the screen")).arg(who));
        text->setTextFormat(Qt::PlainText);   // the name comes from the other side
        text->setStyleSheet("color:white");
        row->addWidget(text);
        const auto add=[&](const QString &caption,const char *name,bool yes,const char *colour){
            auto button=new QPushButton(caption);
            button->setObjectName(QString::fromLatin1(name));
            button->setFocusPolicy(Qt::NoFocus);
            button->setStyleSheet(QStringLiteral("QPushButton{color:white;background:%1;border:none;border-radius:6px;padding:7px 14px}").arg(QString::fromLatin1(colour)));
            row->addWidget(button);
            // the answer deletes this panel
            QObject::connect(button,&QPushButton::clicked,qApp,[answer,yes]{ QTimer::singleShot(0,qApp,[answer,yes]{ answer(yes); }); });
        };
        if (has) add(QCoreApplication::translate("Overlay","Take the control back"),"takeBack",false,"#0a6ce0");
        else {
            add(QCoreApplication::translate("Overlay","Allow"),"allowControl",true,"#0a6ce0");
            add(QCoreApplication::translate("Overlay","Decline"),"declineControl",false,"#5a5a5e");
        }
        adjustSize();
        setFixedSize(size());
    }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(),QColor(0x2b,0x2b,0x2e));
        p.setPen(QColor(0xff,0xcc,0x00));
        p.drawRect(rect().adjusted(0,0,-1,-1));
    }
};

// Esc and Ctrl+Z while drawing, whichever window of BizLink has the keyboard.
class InkKeys final : public QObject {
    InkCanvas *canvas;
    InkPanel *panel;
public:
    InkKeys(InkCanvas *c,InkPanel *p) : canvas(c), panel(p) { qApp->installEventFilter(this); }
    bool eventFilter(QObject *,QEvent *event) override
    {
        if ((event->type()!=QEvent::KeyPress && event->type()!=QEvent::ShortcutOverride) || !panel->drawing()) return false;
        const auto key=static_cast<QKeyEvent*>(event);
        const bool escape=key->key()==Qt::Key_Escape, undo=key->matches(QKeySequence::Undo);
        if (!escape && !undo) return false;
        event->accept();
        if (event->type()==QEvent::KeyPress) {
            if (escape) panel->setDrawing(false);
            else canvas->undo();
        }
        return true;
    }
};

ShareOverlay::ShareOverlay(Area area,QPoint corner,std::function<void()> stop,Decide decided) : decide(std::move(decided))
{
    auto screen=QGuiApplication::primaryScreen();
    if (area==Monitor)
        for (auto other:QGuiApplication::screens())
            if (other->geometry().topLeft()==corner) screen=other;
    const auto place=area==Desktop?screen->virtualGeometry():screen->geometry();

    if (area!=Window) {
        const int w=place.width(),h=place.height();
        for (const QRect &side:{QRect(0,0,w,edge),QRect(0,h-edge,w,edge),QRect(0,edge,edge,h-2*edge),QRect(w-edge,edge,edge,h-2*edge)}) {
            frame.push_back(std::make_unique<Strip>(side.translated(place.topLeft())));
            hideFromCapture(frame.back().get());
            frame.back()->show();
        }
    }
    const bool ink=area!=Window && canBeTransparent();
    panel=std::make_unique<InkPanel>(ink);
    panel->stop=[stop,done=false]() mutable {
        if (done) return;
        done=true;
        QTimer::singleShot(0,qApp,stop);    // it deletes the panel with the clicked button
    };
    if (ink) {
        canvas=std::make_unique<InkCanvas>(place);
        canvas->changed=[this]{ panel->setCanUndo(!canvas->isEmpty()); };
        canvas->finished=[this]{ panel->setDrawing(false); };
        canvas->touched=[this]{ panel->raise(); if (asked) asked->raise(); };   // a click brings the canvas above the panel
        panel->draw=[this](bool on){ canvas->setDrawing(on); };
        panel->choose=[this](QColor color){ canvas->setColor(color); };
        panel->undo=[this]{ canvas->undo(); };
        panel->clear=[this]{ canvas->clear(); };
        keys=std::make_unique<InkKeys>(canvas.get(),panel.get());
    }
    const auto free=screen->availableGeometry();
    panel->move(free.center().x()-panel->width()/2,free.top()+12);
    hideFromCapture(panel.get());
    panel->show();
    panel->raise();
}

void ShareOverlay::control(int now,const QString &who)
{
    if (!who.isEmpty()) person=who;
    if (state==now) return;
    state=now;
    asked.reset();
    if (now!=2 && now!=3) return;
    if (now==3) panel->setDrawing(false);   // the ink layer would take the clicks
    asked=std::make_unique<AskPanel>(now==3,person,[this,alive=std::weak_ptr<int>(life)](bool yes){
        if (!alive.expired() && decide) decide(yes);
    });
    asked->move(panel->x()+(panel->width()-asked->width())/2,panel->y()+panel->height()+8);
    hideFromCapture(asked.get());
    asked->show();
    asked->raise();
}

ShareOverlay::~ShareOverlay()
{
    keys.reset();
    // Hiding a window may still activate another one and call touched().
    if (canvas) canvas->touched=[]{};
}

namespace {
struct Here final : ShareOverlay::Handle {
    ShareOverlay overlay;
    Here(ShareOverlay::Area area,QPoint corner,std::function<void()> stop,ShareOverlay::Decide decide)
        : overlay(area,corner,std::move(stop),std::move(decide)) {}
    void control(int state,const QString &who) override { overlay.control(state,who); }
};

struct Helper final : ShareOverlay::Handle {
    QProcess process;
    Helper(ShareOverlay::Area area,QPoint corner,std::function<void()> stop,ShareOverlay::Decide decide)
    {
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM","xcb");
        process.setProcessEnvironment(env);
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        QObject::connect(&process,&QProcess::finished,&process,[stop](int code,QProcess::ExitStatus status){
            if (status==QProcess::NormalExit && code==stopped) QTimer::singleShot(0,qApp,stop);
        });
        QObject::connect(&process,&QProcess::readyReadStandardOutput,&process,[this,decide]{
            while (process.canReadLine()) {
                const auto line=process.readLine().trimmed();
                if (line=="allow" || line=="decline")
                    QTimer::singleShot(0,&process,[decide,yes=line=="allow"]{ decide(yes); });
            }
        });
#ifdef Q_OS_LINUX
        const auto program=bizlinkProgram();
#else
        const auto program=QCoreApplication::applicationFilePath();
#endif
        process.start(program,{QString::fromLatin1(helperFlag),
            QString::number(area),QString::number(corner.x()),QString::number(corner.y())});
    }
    void control(int state,const QString &who) override
    {
        process.write("control "+QByteArray::number(state)+' '+who.simplified().toUtf8()+'\n');
    }
    ~Helper() override
    {
        process.disconnect();
        process.closeWriteChannel();    // its end of input: leave
        if (process.state()!=QProcess::NotRunning && !process.waitForFinished(500)) process.kill();
    }
};
}

std::unique_ptr<ShareOverlay::Handle> ShareOverlay::open(Area area,QPoint corner,std::function<void()> stop,Decide decide)
{
    if (QGuiApplication::platformName().startsWith("wayland"))
        return std::make_unique<Helper>(area,corner,std::move(stop),std::move(decide));
    return std::make_unique<Here>(area,corner,std::move(stop),std::move(decide));
}

bool ShareOverlay::isHelper(int argc,char **argv)
{
    return argc==5 && !std::strcmp(argv[1],helperFlag);
}

int ShareOverlay::runHelper()
{
#ifdef Q_OS_LINUX
    const auto args=QCoreApplication::arguments();
    QGuiApplication::setQuitOnLastWindowClosed(false);
    ShareOverlay overlay(Area(args[2].toInt()),QPoint(args[3].toInt(),args[4].toInt()),[]{ QCoreApplication::exit(stopped); },
        [](bool yes){ std::puts(yes?"allow":"decline"); std::fflush(stdout); });
    QByteArray heard;
    QSocketNotifier input(STDIN_FILENO,QSocketNotifier::Read);
    QObject::connect(&input,&QSocketNotifier::activated,qApp,[&]{
        char bytes[512];
        const auto n=read(STDIN_FILENO,bytes,sizeof bytes);
        if (n<=0) { QCoreApplication::quit(); return; }
        heard.append(bytes,n);
        for (int end;(end=heard.indexOf('\n'))>=0;heard.remove(0,end+1)) {
            const auto line=heard.left(end);
            if (line.startsWith("control ")) overlay.control(line.mid(8,1).toInt(),QString::fromUtf8(line.mid(10)));
        }
    });
    return QCoreApplication::exec();
#else
    return 1;
#endif
}
