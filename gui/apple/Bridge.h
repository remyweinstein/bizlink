#pragma once
#include "csipe.h"
extern "C" {
double apple_idle();
bool apple_mirrored();
void apple_watch(void *, void (*)(void *, bool));
char *apple_presence(uint32_t, const char *, bool);
char *apple_symbol(const char *, uint32_t);
bool apple_other_copy();
void apple_pass_link(const char *);
// The program for conf: links: 1 is BizLink, 0 another one, -1 there is no other.
int apple_links();
// True once, when the links are still to be taken from another program.
bool apple_links_first();
// The system may ask the user; the answer comes on the main thread.
void apple_open_links(bool, void *, void (*)(void *, bool));
void apple_alerts();
void apple_notify(const char *, const char *, const char *, bool);
void apple_window(void *);
void apple_strings(const char *);
void apple_session(sfb_client *);
void apple_mic(const char *);
// May the microphone be used; the answer comes on the main thread.
void apple_microphone(void (*)(bool));
void apple_video(void *, int);
void apple_control(void *, int, const char *);
void apple_displays();
void apple_share_display(uint32_t);
void apple_embed_video(void *, void *, double, double, double, double);
void apple_embed_preview(void *, void *, double, double, double, double);
void apple_badge(int);
void apple_call_sound(const char *, int, const char *);
void apple_alert_sound(const char *, int, const char *);
void apple_dock_offline(bool);
void apple_dock_status(const void *, int);
void apple_details(const char *);
void apple_ews(int, const char *);
void apple_calendar(const char *, const char *, const char *);
char *apple_events();
char *apple_password(const char *, const char *);
// The sign-in page in a window until it goes to the address given second. The answer, on the main
// thread: the number, that address in full or why the page did not open; neither if the user closed it.
void apple_sign_in(const char *, const char *, int, void (*)(int, const char *, const char *));
void apple_sign_in_close();
}
