// The mouse and the keyboard of hands.c, as the system tells of them. Types and clicks for
// real, so it runs only with BIZLINK_TEST_INPUT set (on X11 xvfb-run gives a display). GPLv2+.
#include "hands.h"
#include "csipe.h"
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <stdlib.h>
#include <xcb/xcb.h>
#endif

static GString *seen;
static int width,height;

static void act(struct hands *h)
{
    hands_act(h,SFB_INPUT_MOVE,0.5,0.25,0,0);
    hands_act(h,SFB_INPUT_LEFT,0.5,0.25,1,0);
    hands_act(h,SFB_INPUT_LEFT,0.5,0.25,0,0);
    hands_act(h,SFB_INPUT_LEFT,0.5,0.25,0,0);     // is up already
    hands_act(h,SFB_INPUT_WHEEL,0.5,0.25,120,0);
    hands_act(h,SFB_INPUT_WHEEL,0.5,0.25,-120,0);
    hands_act(h,SFB_INPUT_KEY,0x1e,0,1,0x1e);
    hands_act(h,SFB_INPUT_KEY,0x1e,0,0,0x1e);
    hands_act(h,SFB_INPUT_KEY,0x14b,0,1,0x14b);   // left arrow
    hands_act(h,SFB_INPUT_RIGHT,0.5,0.25,1,0);
    hands_close(h);                               // nothing stays pressed
}
static const char wanted[]="l+ l- w+ w- k1e+ k1e- k14b+ r+ k14b- r- ";

static void place(int x,int y)
{
    g_assert_cmpint(ABS(x-width/2),<=,1);
    g_assert_cmpint(ABS(y-height/4),<=,1);
}

#ifdef _WIN32
// The hooks also keep the events from everybody else.
static LRESULT CALLBACK on_mouse(int code,WPARAM what,LPARAM data)
{
    const MSLLHOOKSTRUCT *m=(const void*)data;
    if (code<0 || !(m->flags&LLMHF_INJECTED)) return CallNextHookEx(NULL,code,what,data);
    switch (what) {
    case WM_MOUSEMOVE: place(m->pt.x,m->pt.y); return CallNextHookEx(NULL,code,what,data);
    case WM_LBUTTONDOWN: g_string_append(seen,"l+ "); break;
    case WM_LBUTTONUP: g_string_append(seen,"l- "); break;
    case WM_RBUTTONDOWN: g_string_append(seen,"r+ "); break;
    case WM_RBUTTONUP: g_string_append(seen,"r- "); break;
    case WM_MOUSEWHEEL: g_string_append(seen,(short)HIWORD(m->mouseData)>0?"w+ ":"w- "); break;
    }
    return 1;
}
static LRESULT CALLBACK on_key(int code,WPARAM what,LPARAM data)
{
    const KBDLLHOOKSTRUCT *k=(const void*)data;
    if (code<0 || !(k->flags&LLKHF_INJECTED)) return CallNextHookEx(NULL,code,what,data);
    g_string_append_printf(seen,"k%x%s ",(unsigned)(k->scanCode&0xff)|(k->flags&LLKHF_EXTENDED?0x100u:0u),
                           k->flags&LLKHF_UP?"-":"+");
    return 1;
}
static gpointer run(gpointer thread)
{
    g_usleep(200000);
    act(hands_open());
    g_usleep(300000);
    PostThreadMessage(GPOINTER_TO_UINT(thread),WM_QUIT,0,0);
    return NULL;
}
static int look(void)
{
    width=GetSystemMetrics(SM_CXSCREEN);
    height=GetSystemMetrics(SM_CYSCREEN);
    MSG msg;
    PeekMessage(&msg,NULL,0,0,PM_NOREMOVE);
    HHOOK mouse=SetWindowsHookEx(WH_MOUSE_LL,on_mouse,GetModuleHandle(NULL),0);
    HHOOK keys=SetWindowsHookEx(WH_KEYBOARD_LL,on_key,GetModuleHandle(NULL),0);
    g_assert_true(mouse && keys);
    GThread *hands=g_thread_new("hands",run,GUINT_TO_POINTER(GetCurrentThreadId()));
    while (GetMessage(&msg,NULL,0,0)>0) ;
    g_thread_join(hands);
    UnhookWindowsHookEx(mouse);
    UnhookWindowsHookEx(keys);
    return 0;
}
#else
static int look(void)
{
    if (!g_getenv("DISPLAY")) return 77;
    xcb_connection_t *c=xcb_connect(NULL,NULL);
    g_assert_false(xcb_connection_has_error(c));
    const xcb_screen_t *s=xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    width=s->width_in_pixels;
    height=s->height_in_pixels;
    const uint32_t values[]={1,XCB_EVENT_MASK_KEY_PRESS|XCB_EVENT_MASK_KEY_RELEASE|XCB_EVENT_MASK_BUTTON_PRESS|
                               XCB_EVENT_MASK_BUTTON_RELEASE|XCB_EVENT_MASK_POINTER_MOTION};
    const xcb_window_t w=xcb_generate_id(c);
    xcb_create_window(c,XCB_COPY_FROM_PARENT,w,s->root,0,0,s->width_in_pixels,s->height_in_pixels,0,
        XCB_WINDOW_CLASS_INPUT_OUTPUT,s->root_visual,XCB_CW_OVERRIDE_REDIRECT|XCB_CW_EVENT_MASK,values);
    xcb_map_window(c,w);
    xcb_flush(c);
    g_usleep(200000);
    xcb_set_input_focus(c,XCB_INPUT_FOCUS_PARENT,w,XCB_CURRENT_TIME);
    xcb_flush(c);
    struct hands *h=hands_open();
    g_assert_nonnull(h);
    act(h);
    g_usleep(300000);
    for (xcb_generic_event_t *e;(e=xcb_poll_for_event(c));free(e)) {
        const xcb_button_press_event_t *b=(const void*)e;
        static const char *const buttons[]={"","l","m","r","w+","w-"};
        switch (e->response_type&0x7f) {
        case XCB_MOTION_NOTIFY: place(b->root_x,b->root_y); break;
        case XCB_BUTTON_PRESS:
        case XCB_BUTTON_RELEASE: {
            const bool down=(e->response_type&0x7f)==XCB_BUTTON_PRESS;
            g_assert_cmpint(b->detail,<=,5);
            if (b->detail<4) g_string_append_printf(seen,"%s%s ",buttons[b->detail],down?"+":"-");
            else if (down) g_string_append_printf(seen,"%s ",buttons[b->detail]);
            break;
        }
        case XCB_KEY_PRESS: g_string_append_printf(seen,"k%x+ ",hands_scan(b->detail-8)); break;
        case XCB_KEY_RELEASE: g_string_append_printf(seen,"k%x- ",hands_scan(b->detail-8)); break;
        }
    }
    xcb_disconnect(c);
    return 0;
}
#endif

int main(void)
{
    if (!g_getenv("BIZLINK_TEST_INPUT")) return 77;
    seen=g_string_new(NULL);
    const int result=look();
    if (!result) g_assert_cmpstr(seen->str,==,wanted);
    return result;
}
