// The mouse and the keyboard of a person whom the user lets control this screen. GPLv2+.
#pragma once
#include <glib.h>
#ifdef HAVE_PORTAL
#include <libportal/portal.h>
#endif

// PC scan codes (set 1, 0x100 = extended) and the key codes of Linux (evdev). 0: none.
int hands_evdev(int scan);
int hands_scan(int evdev);

struct hands;
struct hands *hands_open(void);   // NULL: this system does not let us
#ifdef HAVE_PORTAL
// Wayland: stream and its size are those the portal has told.
struct hands *hands_open_portal(XdpSession *session,guint stream,int width,int height);
#endif
// kind: sfb_input; x, y: 0 to 1, across the screen shown
void hands_act(struct hands *h,int kind,double x,double y,int value,int scan);
void hands_let_go(struct hands *h);   // nothing stays pressed
void hands_close(struct hands *h);
