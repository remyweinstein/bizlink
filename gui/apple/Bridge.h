#pragma once
#include "csipe.h"
extern "C" {
double apple_idle();
void apple_watch(void *, void (*)(void *, bool));
char *apple_presence(uint32_t, const char *, bool);
char *apple_symbol(const char *, uint32_t);
bool apple_other_copy();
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
}
