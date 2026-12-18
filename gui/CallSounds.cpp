#include "CallSounds.h"

#include <QDataStream>
#include <QIODevice>
#include <algorithm>
#include <cmath>

#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(SFB_QT_MEDIA)
#include <gst/app/gstappsrc.h>
#endif

namespace {
constexpr int sampleRate=16000;

void addTone(QByteArray &pcm,int startMs,int durationMs,double frequency,int amplitude)
{
    const int start=startMs*sampleRate/1000;
    const int length=durationMs*sampleRate/1000;
    constexpr int fadeSamples=sampleRate/100;
    constexpr double phasePerHz=6.283185307179586/sampleRate;
    for (int i=0;i<length;++i) {
        const double fade=std::min({i,length-i-1,fadeSamples})/double(fadeSamples);
        const auto sample=static_cast<quint16>(
            static_cast<qint16>(std::sin(phasePerHz*frequency*i)*amplitude*fade));
        const int offset=(start+i)*2;
        pcm[offset]=char(sample & 0xff);
        pcm[offset+1]=char(sample >> 8);
    }
}

QByteArray makeTone(Client::CallTone tone)
{
    if (tone==Client::CallTone::Ringback) {
        QByteArray pcm(sampleRate*5*2,'\0');
        addTone(pcm,0,1000,425,5700);
        return pcm;
    }
    QByteArray pcm(sampleRate*3*2,'\0');
    addTone(pcm,0,180,660,7600);
    addTone(pcm,200,230,880,7600);
    addTone(pcm,620,180,660,7600);
    addTone(pcm,820,230,880,7600);
    return pcm;
}

#ifdef SFB_QT_MAC
QByteArray asWave(const QByteArray &pcm)
{
    QByteArray wave;
    QDataStream out(&wave,QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF",4);
    out << quint32(36+pcm.size());
    out.writeRawData("WAVEfmt ",8);
    out << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate)
        << quint32(sampleRate*2) << quint16(2) << quint16(16);
    out.writeRawData("data",4);
    out << quint32(pcm.size());
    out.writeRawData(pcm.constData(),pcm.size());
    return wave;
}
#elif defined(SFB_QT_MEDIA)
struct ToneSource {
    QByteArray pcm;
    int offset=0;
    GstClockTime pts=0;
};

void pushTone(GstAppSrc *source,guint,gpointer data)
{
    auto tone=static_cast<ToneSource*>(data);
    constexpr int samples=sampleRate/50;
    constexpr int bytes=samples*2;
    GstBuffer *buffer=gst_buffer_new_allocate(nullptr,bytes,nullptr);
    if (!buffer) return;
    gst_buffer_fill(buffer,0,tone->pcm.constData()+tone->offset,bytes);
    GST_BUFFER_PTS(buffer)=tone->pts;
    GST_BUFFER_DURATION(buffer)=20*GST_MSECOND;
    tone->offset=(tone->offset+bytes)%tone->pcm.size();
    tone->pts+=GST_BUFFER_DURATION(buffer);
    gst_app_src_push_buffer(source,buffer);
}
#endif
}

CallSounds::~CallSounds()
{
    setTone(Client::CallTone::Silent);
}

void CallSounds::setTone(Client::CallTone tone)
{
    if (tone==playing) return;
    playing=tone;
#ifdef SFB_QT_MAC
    if (tone==Client::CallTone::Silent) {
        apple_call_sound(nullptr,0);
        return;
    }
    const auto wave=asWave(makeTone(tone));
    apple_call_sound(wave.constData(),wave.size());
#elif defined(SFB_QT_MEDIA)
    if (pipeline) {
        gst_element_set_state(pipeline,GST_STATE_NULL);
        gst_object_unref(pipeline);
        pipeline=nullptr;
    }
    if (tone==Client::CallTone::Silent || !gst_is_initialized()) return;
#ifdef Q_OS_WIN
    constexpr auto output="wasapisink";
#else
    constexpr auto output="autoaudiosink";
#endif
    const auto description=QByteArray("appsrc name=tone is-live=true format=time max-bytes=3200 "
        "caps=audio/x-raw,format=S16LE,channels=1,layout=interleaved,rate=16000 ! "
        "audioconvert ! audioresample ! ")+output+" async=false";
    GError *error=nullptr;
    pipeline=gst_parse_launch(description.constData(),&error);
    if (error || !pipeline) {
        qWarning("Call sounds: %s",error?error->message:"no audio pipeline");
        g_clear_error(&error);
        if (pipeline) gst_object_unref(pipeline);
        pipeline=nullptr;
        return;
    }
    auto element=gst_bin_get_by_name(GST_BIN(pipeline),"tone");
    GstAppSrcCallbacks callbacks{};
    callbacks.need_data=pushTone;
    gst_app_src_set_callbacks(GST_APP_SRC(element),&callbacks,new ToneSource{makeTone(tone)},
                              [](gpointer data){ delete static_cast<ToneSource*>(data); });
    gst_object_unref(element);
    if (gst_element_set_state(pipeline,GST_STATE_PLAYING)==GST_STATE_CHANGE_FAILURE)
        setTone(Client::CallTone::Silent);
#endif
}
