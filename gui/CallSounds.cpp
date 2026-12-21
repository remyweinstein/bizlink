#include "CallSounds.h"

#include <QDataStream>
#include <QIODevice>
#include <QSettings>
#include <QUrl>
#include <algorithm>
#include <array>
#include <cmath>

#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#elif defined(SFB_QT_MEDIA)
#include <gst/app/gstappsrc.h>
#endif

namespace {
constexpr int sampleRate=16000;

// Adds a tone to what is already there: decay fades it out exponentially,
// endFrequency glides the pitch.
void addTone(QByteArray &pcm,int startMs,int durationMs,double frequency,int amplitude,
             double decay=0,double endFrequency=0)
{
    const int start=startMs*sampleRate/1000;
    const int length=std::min(durationMs*sampleRate/1000,int(pcm.size()/2)-start);
    constexpr int fadeSamples=sampleRate/100;
    constexpr double turn=6.283185307179586;
    double phase=0;
    for (int i=0;i<length;++i) {
        const double fade=std::min({i,length-i-1,fadeSamples})/double(fadeSamples);
        const double t=double(i)/sampleRate;
        const double f=endFrequency>0?frequency+(endFrequency-frequency)*i/length:frequency;
        phase+=turn*f/sampleRate;
        const int offset=(start+i)*2;
        const auto before=qint16(quint16(quint8(pcm[offset]) | quint8(pcm[offset+1])<<8));
        const int value=std::clamp(int(before+std::sin(phase)*amplitude*fade*std::exp(-decay*t)),-32767,32767);
        const auto sample=quint16(qint16(value));
        pcm[offset]=char(sample & 0xff);
        pcm[offset+1]=char(sample >> 8);
    }
}

QByteArray silence(int ms) { return QByteArray(sampleRate*ms/1000*2,'\0'); }

// A built-in sound: one period of a ringtone, or a whole message sound.
QByteArray builtIn(const QString &id)
{
    if (id=="ringback") {
        auto pcm=silence(5000);
        addTone(pcm,0,1000,425,5700);
        return pcm;
    }
    if (id=="melody") {
        auto pcm=silence(3000);
        for (int pass:{0,700})
            for (int n=0;n<4;++n)
                addTone(pcm,pass+n*130,320,std::array{523.25,659.25,783.99,1046.5}[n],6200,6);
        return pcm;
    }
    if (id=="phone") {
        auto pcm=silence(3000);
        for (int at:{0,600}) {
            addTone(pcm,at,400,440,3800);
            addTone(pcm,at,400,480,3800);
        }
        return pcm;
    }
    if (id=="chime") {
        auto pcm=silence(900);
        addTone(pcm,0,500,880,6500,6);
        addTone(pcm,140,700,1318.5,6000,5);
        return pcm;
    }
    if (id=="drop") {
        auto pcm=silence(300);
        addTone(pcm,0,110,1400,7000,10,650);
        return pcm;
    }
    if (id=="ping") {
        auto pcm=silence(700);
        addTone(pcm,0,650,1568,7200,7);
        addTone(pcm,0,400,3136,1400,12);
        return pcm;
    }
    if (id=="classic") {
        auto pcm=silence(3000);
        addTone(pcm,0,180,660,7600);
        addTone(pcm,200,230,880,7600);
        addTone(pcm,620,180,660,7600);
        addTone(pcm,820,230,880,7600);
        return pcm;
    }
    return {};
}

QString ringtoneSetting()
{
    const auto id=QSettings().value("ringtone").toString();
    return id.isEmpty()?QStringLiteral("classic"):id;
}

QString notifySetting()
{
    const auto id=QSettings().value("notifySound").toString();
    return id.isEmpty()?QStringLiteral("system"):id;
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
    bool loop=true;
    int offset=0;
    GstClockTime pts=0;
};

void pushTone(GstAppSrc *source,guint,gpointer data)
{
    auto tone=static_cast<ToneSource*>(data);
    if (tone->offset>=tone->pcm.size()) {
        if (!tone->loop) { gst_app_src_end_of_stream(source); return; }
        tone->offset=0;
    }
    const int bytes=std::min(int(sampleRate/50*2),int(tone->pcm.size())-tone->offset);
    GstBuffer *buffer=gst_buffer_new_allocate(nullptr,bytes,nullptr);
    if (!buffer) return;
    gst_buffer_fill(buffer,0,tone->pcm.constData()+tone->offset,bytes);
    GST_BUFFER_PTS(buffer)=tone->pts;
    GST_BUFFER_DURATION(buffer)=GST_SECOND*bytes/2/sampleRate;
    tone->offset+=bytes;
    tone->pts+=GST_BUFFER_DURATION(buffer);
    gst_app_src_push_buffer(source,buffer);
}
#endif
}

CallSounds::CallSounds()
{
#if defined(SFB_QT_MEDIA) && !defined(SFB_QT_MAC)
    watch.setInterval(200);
    watch.callOnTimeout([this]{ poll(); });
#endif
}

CallSounds::~CallSounds()
{
    setTone(Client::CallTone::Silent);
#if defined(SFB_QT_MEDIA) && !defined(SFB_QT_MAC)
    stop(once);
#endif
}

void CallSounds::setTone(Client::CallTone tone)
{
    if (tone==playing) return;
    playing=tone;
    start(tone);
}

void CallSounds::settingsChanged()
{
    if (playing==Client::CallTone::Incoming && ringtone!=ringtoneSetting()) start(playing);
}

void CallSounds::start(Client::CallTone tone)
{
    ringtone.clear();
    if (tone==Client::CallTone::Silent) { play({},true,true); return; }
    if (tone==Client::CallTone::Ringback) { play("ringback",true,true); return; }
    ringtone=ringtoneSetting();
    play(ringtone,true,true);
}

bool CallSounds::systemAlertSound() { return notifySetting()=="system"; }

bool CallSounds::alert()
{
    const auto id=notifySetting();
    if (id=="system") return false;
    play(id,false,false);
    return true;
}

void CallSounds::preview(const QString &kind,const QString &id)
{
    if (id=="system") {
#ifdef SFB_QT_MAC
        // What a notification with the default sound plays.
        play("file:/System/Library/Sounds/Tink.aiff",false,false);
#endif
        return;
    }
    Q_UNUSED(kind)
    play(id,false,false);
}

// ringing: the call's sound, which loops; otherwise a single pass beside it.
void CallSounds::play(const QString &id,bool ringing,bool loop)
{
    const QString path=id.startsWith("file:")?id.mid(5):QString();
    const QByteArray pcm=path.isEmpty()?builtIn(id):QByteArray();
#ifdef SFB_QT_MAC
    const auto wave=pcm.isEmpty()?QByteArray():asWave(pcm);
    const auto file=path.toUtf8();
    const char *where=path.isEmpty()?nullptr:file.constData();
    if (ringing) apple_call_sound(wave.isEmpty()?nullptr:wave.constData(),int(wave.size()),where);
    else if (!wave.isEmpty() || where) apple_alert_sound(wave.isEmpty()?nullptr:wave.constData(),int(wave.size()),where);
#elif defined(SFB_QT_MEDIA)
    auto &player=ringing?ring:once;
    stop(player);
    if ((pcm.isEmpty() && path.isEmpty()) || !gst_is_initialized()) return;
#ifdef Q_OS_WIN
    constexpr auto output="wasapisink";
#else
    constexpr auto output="autoaudiosink";
#endif
    QByteArray description;
    if (!path.isEmpty()) {
        const auto uri=QUrl::fromLocalFile(path).toEncoded();
        description="uridecodebin uri=\""+uri+"\" ! audioconvert ! audioresample ! "+output;
    } else {
        description=QByteArray("appsrc name=tone is-live=true format=time max-bytes=3200 "
            "caps=audio/x-raw,format=S16LE,channels=1,layout=interleaved,rate=16000 ! "
            "audioconvert ! audioresample ! ")+output+" async=false";
    }
    GError *error=nullptr;
    auto pipeline=gst_parse_launch(description.constData(),&error);
    if (error || !pipeline) {
        qWarning("Call sounds: %s",error?error->message:"no audio pipeline");
        g_clear_error(&error);
        if (pipeline) gst_object_unref(pipeline);
        return;
    }
    if (!pcm.isEmpty()) {
        auto element=gst_bin_get_by_name(GST_BIN(pipeline),"tone");
        GstAppSrcCallbacks callbacks{};
        callbacks.need_data=pushTone;
        gst_app_src_set_callbacks(GST_APP_SRC(element),&callbacks,new ToneSource{pcm,loop},
                                  [](gpointer data){ delete static_cast<ToneSource*>(data); });
        gst_object_unref(element);
    }
    player={pipeline,loop};
    if (gst_element_set_state(pipeline,GST_STATE_PLAYING)==GST_STATE_CHANGE_FAILURE) { stop(player); return; }
    watch.start();
#endif
}

#if defined(SFB_QT_MEDIA) && !defined(SFB_QT_MAC)
void CallSounds::stop(Player &player)
{
    if (!player.pipeline) return;
    gst_element_set_state(player.pipeline,GST_STATE_NULL);
    gst_object_unref(player.pipeline);
    player.pipeline=nullptr;
}

// A file ends (or fails): loop it, or let it go.
void CallSounds::poll()
{
    for (auto *player:{&ring,&once}) {
        if (!player->pipeline) continue;
        auto bus=gst_element_get_bus(player->pipeline);
        while (auto message=gst_bus_pop_filtered(bus,GstMessageType(GST_MESSAGE_EOS|GST_MESSAGE_ERROR))) {
            const bool again=GST_MESSAGE_TYPE(message)==GST_MESSAGE_EOS && player->loop;
            gst_message_unref(message);
            if (again && gst_element_seek_simple(player->pipeline,GST_FORMAT_TIME,
                    GstSeekFlags(GST_SEEK_FLAG_FLUSH|GST_SEEK_FLAG_KEY_UNIT),0)) continue;
            stop(*player);
            break;
        }
        gst_object_unref(bus);
    }
    if (!ring.pipeline && !once.pipeline) watch.stop();
}
#endif
