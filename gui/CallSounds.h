#pragma once

#include "Client.h"
#include <QTimer>

#if defined(SFB_QT_MEDIA) && !defined(SFB_QT_MAC)
struct _GstElement;
#endif

// The ringing of calls and the sound of new messages, as chosen in Settings
// ("ringtone", "notifySound"): a built-in tone, a sound file or none.
class CallSounds {
public:
    CallSounds();
    ~CallSounds();
    void setTone(Client::CallTone tone);
    // The ringtone setting changed: a call that is ringing rings with the new one.
    void settingsChanged();
    // The sound of a new message. False when the notification itself should
    // make the system's sound instead.
    bool alert();
    static bool systemAlertSound();
    // Settings → listen: one pass of a sound.
    void preview(const QString &kind, const QString &id);

private:
    Client::CallTone playing=Client::CallTone::Silent;
    QString ringtone;
    void start(Client::CallTone tone);
    void play(const QString &id, bool ringing, bool loop);
#if defined(SFB_QT_MEDIA) && !defined(SFB_QT_MAC)
    struct Player { _GstElement *pipeline=nullptr; bool loop=false; };
    Player ring, once;
    QTimer watch;
    void stop(Player &player);
    void poll();
#endif
};
