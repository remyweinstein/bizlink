// GPLv2+
#pragma once
#include <QByteArray>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// The built-in sounds are computed, the same on every system: 16-bit mono.
namespace Tones {
inline constexpr int sampleRate=48000;

// Adds a tone to what is already there: decay fades it out exponentially,
// endFrequency glides the pitch.
inline void addTone(QByteArray &pcm,int startMs,int durationMs,double frequency,int amplitude,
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

inline QByteArray silence(int ms) { return QByteArray(sampleRate*ms/1000*2,'\0'); }

struct Note { int start, duration; double frequency, decay, strength=1; };

// The loud sounds, for people hard of hearing. No sound can be stronger than the largest sample,
// so these are made to seem louder: many overtones, spread to where the ear hears best, and the
// quiet parts raised (tanh). The ground tones are low, as hearing loss mostly takes the high ones.
inline QByteArray loud(int ms, const std::vector<Note> &notes)
{
    constexpr double turn=6.283185307179586;
    std::vector<double> sum(size_t(sampleRate)*ms/1000);
    for (const auto &note:notes) {
        const size_t start=size_t(sampleRate)*note.start/1000;
        const size_t length=std::min(size_t(sampleRate)*note.duration/1000,sum.size()-start);
        for (int overtone=1;overtone*note.frequency<5000;++overtone)
            for (double voice:{.998,1.002}) {   // two voices, slightly apart: a fuller sound
                const double step=turn*note.frequency*overtone*voice/sampleRate;
                const double strength=note.strength*.5/std::pow(overtone,.85);
                for (size_t i=0;i<length;++i) {
                    const double t=double(i)/sampleRate, left=double(length-i)/sampleRate;
                    // the overtones fade sooner, as those of a struck bell do
                    sum[start+i]+=std::sin(step*i)*strength*std::exp(-note.decay*t*(1+.25*(overtone-1)))
                        *std::min({1.,t/.004,left/.05});
                }
            }
    }
    QByteArray pcm(qsizetype(sum.size())*2,'\0');
    for (size_t i=0;i<sum.size();++i) {
        const auto sample=quint16(qint16(std::lround(std::tanh(sum[i]*3)*32000)));
        pcm[qsizetype(i)*2]=char(sample & 0xff);
        pcm[qsizetype(i)*2+1]=char(sample >> 8);
    }
    return pcm;
}

// A built-in sound: one period of a ringtone, or a whole message sound.
inline QByteArray builtIn(const QString &id)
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
    if (id=="loud")   // a fanfare: up the chord, and once more
        return loud(2000,{{0,190,523.25,3},{120,190,659.25,3},{240,190,783.99,3},{360,560,1046.5,2},{360,560,523.25,2,.6},
                          {960,190,523.25,3},{1080,190,659.25,3},{1200,190,783.99,3},{1320,680,1046.5,2},{1320,680,523.25,2,.6}});
    if (id=="loudbells")   // a door bell, twice
        return loud(2400,{{0,480,783.99,1.2},{0,480,1567.98,2,.35},{430,740,523.25,1.2},{430,740,1046.5,1.6,.5},
                          {1150,480,783.99,1.2},{1150,480,1567.98,2,.35},{1580,820,523.25,1.2},{1580,820,1046.5,1.6,.5}});
    if (id=="loudring") {   // a telephone bell: a quick trill, two rings and a pause
        std::vector<Note> notes;
        for (int ring:{0,1150})
            for (int n=0;n<14;++n) notes.push_back({ring+n*62,n==13?260:85,n%2?987.77:783.99,2});
        return loud(3200,notes);
    }
    if (id=="loudmelody") {   // a tune of twelve notes, the last one held
        std::vector<Note> notes;
        const std::array tune{523.25,783.99,659.25,783.99,880.,783.99,659.25,523.25,587.33,659.25,783.99,1046.5};
        for (int n=0;n<int(tune.size());++n) {
            const bool last=n+1==int(tune.size());
            notes.push_back({n*180,last?700:230,tune[n],2});
            if (n%4==0 || last) notes.push_back({n*180,last?700:420,tune[n]/2,2,.5});   // a bass
        }
        return loud(3600,notes);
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
}
