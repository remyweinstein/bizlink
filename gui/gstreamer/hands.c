// GPLv2+
#include "hands.h"
#include "csipe.h"
#ifdef _WIN32
#include <windows.h>
#elif defined(HAVE_XTEST)
#include <stdlib.h>
#include <xcb/xcb.h>
#include <xcb/xtest.h>
#endif

// Up to F12 the two are the same.
static const struct { short evdev, scan; } others[]={
    {89,0x73},{92,0x79},{93,0x70},{94,0x7b},{96,0x11c},{97,0x11d},{98,0x135},{99,0x137},{100,0x138},
    {102,0x147},{103,0x148},{104,0x149},{105,0x14b},{106,0x14d},{107,0x14f},{108,0x150},{109,0x151},
    {110,0x152},{111,0x153},{113,0x120},{114,0x12e},{115,0x130},{124,0x7d},{125,0x15b},{126,0x15c},{127,0x15d}};

int hands_evdev(int scan)
{
    if (scan>0 && scan<=88) return scan;
    for (guint i=0;i<G_N_ELEMENTS(others);++i) if (others[i].scan==scan) return others[i].evdev;
    return 0;
}

int hands_scan(int evdev)
{
    if (evdev>0 && evdev<=88) return evdev;
    for (guint i=0;i<G_N_ELEMENTS(others);++i) if (others[i].evdev==evdev) return others[i].scan;
    return 0;
}

struct hands {
    guint8 keys[512], buttons[3];
    int turned[2];   // less than a notch so far
#if !defined(_WIN32) && defined(HAVE_XTEST)
    xcb_connection_t *x11;
    xcb_window_t root;
    int width,height;
#endif
#ifdef HAVE_PORTAL
    XdpSession *session;
    guint stream;
    int area_width,area_height;
#endif
};

#ifdef _WIN32
static void send_mouse(DWORD flags,int x,int y,int data)
{
    INPUT in={.type=INPUT_MOUSE};
    in.mi.dx=x; in.mi.dy=y; in.mi.mouseData=(DWORD)data; in.mi.dwFlags=flags;
    SendInput(1,&in,sizeof in);
}
// The main display, as is captured.
static void place(struct hands *h,double x,double y)
{
    (void) h;
    send_mouse(MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE,(int)(x*65536),(int)(y*65536),0);
}
static void button(struct hands *h,int n,bool down)
{
    (void) h;
    static const DWORD flags[][2]={{MOUSEEVENTF_LEFTUP,MOUSEEVENTF_LEFTDOWN},{MOUSEEVENTF_RIGHTUP,MOUSEEVENTF_RIGHTDOWN},
                                   {MOUSEEVENTF_MIDDLEUP,MOUSEEVENTF_MIDDLEDOWN}};
    // for a left-handed user Windows swaps ours too
    if (n<2 && GetSystemMetrics(SM_SWAPBUTTON)) n=1-n;
    send_mouse(flags[n][down],0,0,0);
}
static void wheel(struct hands *h,bool across,int value)
{
    (void) h;
    send_mouse(across?MOUSEEVENTF_HWHEEL:MOUSEEVENTF_WHEEL,0,0,value);
}
static void key(struct hands *h,int scan,bool down)
{
    (void) h;
    INPUT in={.type=INPUT_KEYBOARD};
    in.ki.wScan=(WORD)(scan&0xff);
    in.ki.dwFlags=KEYEVENTF_SCANCODE|(scan&0x100?KEYEVENTF_EXTENDEDKEY:0)|(down?0:KEYEVENTF_KEYUP);
    SendInput(1,&in,sizeof in);
}
struct hands *hands_open(void) { return g_new0(struct hands,1); }
#else
#ifdef HAVE_XTEST
static void fake(struct hands *h,int type,int detail,int x,int y)
{
    xcb_test_fake_input(h->x11,(uint8_t)type,(uint8_t)detail,XCB_CURRENT_TIME,h->root,(int16_t)x,(int16_t)y,0);
    xcb_flush(h->x11);
}
#endif
static void place(struct hands *h,double x,double y)
{
#ifdef HAVE_PORTAL
    if (h->session) {
        xdp_session_pointer_position(h->session,h->stream,x*h->area_width,y*h->area_height);
        return;
    }
#endif
#ifdef HAVE_XTEST
    fake(h,XCB_MOTION_NOTIFY,0,(int)(x*h->width),(int)(y*h->height));
#endif
}
static void button(struct hands *h,int n,bool down)
{
#ifdef HAVE_PORTAL
    static const int codes[]={0x110,0x111,0x112};   // BTN_LEFT, _RIGHT, _MIDDLE
    if (h->session) {
        xdp_session_pointer_button(h->session,codes[n],down?XDP_BUTTON_PRESSED:XDP_BUTTON_RELEASED);
        return;
    }
#endif
#ifdef HAVE_XTEST
    static const int numbers[]={1,3,2};
    fake(h,down?XCB_BUTTON_PRESS:XCB_BUTTON_RELEASE,numbers[n],0,0);
#endif
}
static void wheel(struct hands *h,bool across,int value)
{
    int *turned=&h->turned[across];
    if ((*turned>0)!=(value>0)) *turned=0;
    *turned+=value;
    const int steps=*turned/120;
    *turned-=steps*120;
    if (!steps) return;
#ifdef HAVE_PORTAL
    if (h->session) {   // down and to the right are positive
        xdp_session_pointer_axis_discrete(h->session,across?XDP_AXIS_HORIZONTAL_SCROLL:XDP_AXIS_VERTICAL_SCROLL,across?steps:-steps);
        return;
    }
#endif
#ifdef HAVE_XTEST
    const int number=across?(steps>0?7:6):(steps>0?4:5);
    for (int i=0;i<ABS(steps);++i) {
        fake(h,XCB_BUTTON_PRESS,number,0,0);
        fake(h,XCB_BUTTON_RELEASE,number,0,0);
    }
#endif
}
static void key(struct hands *h,int scan,bool down)
{
    const int code=hands_evdev(scan);
    if (!code) return;
#ifdef HAVE_PORTAL
    if (h->session) {
        xdp_session_keyboard_key(h->session,FALSE,code,down?XDP_KEY_PRESSED:XDP_KEY_RELEASED);
        return;
    }
#endif
#ifdef HAVE_XTEST
    fake(h,down?XCB_KEY_PRESS:XCB_KEY_RELEASE,code+8,0,0);
#endif
}

struct hands *hands_open(void)
{
#ifdef HAVE_XTEST
    if (g_getenv("WAYLAND_DISPLAY")) return NULL;   // XWayland moves nothing but its own
    int number=0;
    xcb_connection_t *x11=xcb_connect(NULL,&number);
    const xcb_query_extension_reply_t *test=xcb_connection_has_error(x11)?NULL:xcb_get_extension_data(x11,&xcb_test_id);
    if (!test || !test->present) { xcb_disconnect(x11); return NULL; }
    xcb_screen_iterator_t at=xcb_setup_roots_iterator(xcb_get_setup(x11));
    while (number-- && at.rem>1) xcb_screen_next(&at);
    struct hands *h=g_new0(struct hands,1);
    h->x11=x11;
    h->root=at.data->root;
    h->width=at.data->width_in_pixels;
    h->height=at.data->height_in_pixels;
    return h;
#else
    return NULL;
#endif
}
#ifdef HAVE_PORTAL
struct hands *hands_open_portal(XdpSession *session,guint stream,int width,int height)
{
    const XdpDeviceType both=XDP_DEVICE_POINTER|XDP_DEVICE_KEYBOARD;
    if (width<=0 || height<=0 || (xdp_session_get_devices(session)&both)!=both) return NULL;
    struct hands *h=g_new0(struct hands,1);
    h->session=g_object_ref(session);
    h->stream=stream;
    h->area_width=width; h->area_height=height;
    return h;
}
#endif
#endif

static void press(struct hands *h,int n,bool down)
{
    if (!down && !h->buttons[n]) return;
    h->buttons[n]=down;
    button(h,n,down);
}
static void strike(struct hands *h,int scan,bool down)
{
    if (scan<=0 || scan>=(int)G_N_ELEMENTS(h->keys) || (!down && !h->keys[scan])) return;
#ifndef _WIN32
    if (down && h->keys[scan]) return;   // a key held is repeated here by itself
#endif
    h->keys[scan]=down;
    key(h,scan,down);
}

void hands_let_go(struct hands *h)
{
    for (int i=0;i<(int)G_N_ELEMENTS(h->keys);++i) strike(h,i,false);
    for (int i=0;i<3;++i) press(h,i,false);
}

void hands_act(struct hands *h,int kind,double x,double y,int value,int scan)
{
    if (kind==SFB_INPUT_KEY) { strike(h,scan,value!=0); return; }
    if (kind==SFB_INPUT_LET_GO) { hands_let_go(h); return; }
    place(h,CLAMP(x,0,1),CLAMP(y,0,1));
    switch (kind) {
    case SFB_INPUT_LEFT: press(h,0,value!=0); break;
    case SFB_INPUT_RIGHT: press(h,1,value!=0); break;
    case SFB_INPUT_MIDDLE: press(h,2,value!=0); break;
    case SFB_INPUT_WHEEL: wheel(h,false,value); break;
    case SFB_INPUT_HWHEEL: wheel(h,true,value); break;
    default: break;
    }
}

void hands_close(struct hands *h)
{
    if (!h) return;
    hands_let_go(h);
#if !defined(_WIN32) && defined(HAVE_XTEST)
    if (h->x11) {
        // An answer means that all is done: of a connection closed too early the server may
        // drop what it has not read yet, and a key would stay pressed.
        free(xcb_get_input_focus_reply(h->x11,xcb_get_input_focus(h->x11),NULL));
        xcb_disconnect(h->x11);
    }
#endif
#ifdef HAVE_PORTAL
    if (h->session) g_object_unref(h->session);
#endif
    g_free(h);
}
