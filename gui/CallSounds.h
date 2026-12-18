#pragma once

#include "Client.h"

#if defined(SFB_QT_MEDIA) && !defined(SFB_QT_MAC)
struct _GstElement;
#endif

class CallSounds {
public:
    ~CallSounds();
    void setTone(Client::CallTone tone);

private:
    Client::CallTone playing=Client::CallTone::Silent;
#if defined(SFB_QT_MEDIA) && !defined(SFB_QT_MAC)
    _GstElement *pipeline=nullptr;
#endif
};
