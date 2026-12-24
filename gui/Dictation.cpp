// GPLv2+
#include "Dictation.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <atomic>
#include <cmath>
#ifdef BIZLINK_DICTATION
#include <whisper.h>
extern "C" {
#include "../Sources/CSipe/backend/sfb-audio.h"
}
#ifdef SFB_QT_MAC
#include "apple/Bridge.h"
#else
#include "gstreamer/devices.h"
#endif
#endif

#ifndef BIZLINK_VERSION
#define BIZLINK_VERSION "0.0.0"
#endif

namespace {
#if defined(BIZLINK_DICTATION) && defined(SFB_QT_MAC)
// Who waits for the answer of the system about the microphone, and its job.
Dictation *asking = nullptr;
unsigned question = 0;
#endif
constexpr int rate = 16000;            // what the models take
constexpr int longest = 5 * 60;        // seconds; then the recording ends by itself
constexpr int tick = 100;              // ms
constexpr int window = rate / 10;      // the loudness is measured over 100 ms

double loudnessOf(const float *sound, size_t count)
{
    double sum = 0;
    for (size_t i = 0; i < count; ++i) sum += double(sound[i]) * sound[i];
    return count ? std::sqrt(sum / double(count)) : 0;
}
}

#ifdef BIZLINK_DICTATION
whisper_context *loadSpeechModel(const QString &file)
{
    // Read here, not by whisper: it opens files by a name in the ANSI code page on Windows.
    QFile model(file);
    if (!model.open(QIODevice::ReadOnly)) return nullptr;
    // whisper.cpp looks at it only after it has set up the graphics card, which takes seconds.
    if (model.peek(4) != "lmgg") return nullptr;
    whisper_model_loader loader{};
    loader.context = &model;
    loader.read = [](void *from, void *to, size_t size) {
        const auto got = static_cast<QFile *>(from)->read(static_cast<char *>(to), qint64(size));
        return got > 0 ? size_t(got) : size_t(0);
    };
    loader.eof = [](void *from) { return static_cast<QFile *>(from)->atEnd(); };
    loader.close = [](void *) {};
    return whisper_init_with_params(&loader, whisper_context_default_params());
}
#endif

// Filled on the thread of the sound device.
struct Dictation::Capture {
    QMutex lock;
    std::vector<float> sound;
    static void frame(void *self, const int16_t *pcm, size_t samples)
    {
        auto that = static_cast<Capture *>(self);
        QMutexLocker guard(&that->lock);
        if (that->sound.size() >= size_t(rate) * longest) return;
        for (size_t i = 0; i < samples; ++i) that->sound.push_back(float(pcm[i]) / 32768.f);
    }
};

struct Dictation::Engine {
    QObject worker;                // for calls on the thread
    std::atomic_uint wanted{0};    // the job that is still needed
#ifdef BIZLINK_DICTATION
    whisper_context *context = nullptr;
    QString loaded;

    void unload()
    {
        if (context) whisper_free(context);
        context = nullptr;
        loaded.clear();
    }
    bool load(const QString &file)
    {
        if (context && loaded == file) return true;
        unload();
        context = loadSpeechModel(file);
        if (context) loaded = file;
        return context != nullptr;
    }
    // false: it did not work out. An empty text: there was no speech.
    bool run(unsigned job, const std::vector<float> &sound, const QByteArray &language, QString *text)
    {
        struct Watch { std::atomic_uint *wanted; unsigned job; } watch{&wanted, job};
        auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        params.n_threads = std::clamp(QThread::idealThreadCount() / 2, 2, 8);
        params.language = language.constData();
        params.print_progress = params.print_realtime = params.print_timestamps = params.print_special = false;
        params.no_context = true;
        params.suppress_nst = true;    // no "[music]" and "(laughs)"
        params.abort_callback = [](void *data) {
            const auto w = static_cast<Watch *>(data);
            return w->wanted->load() != w->job;
        };
        params.abort_callback_user_data = &watch;
        if (whisper_full(context, params, sound.data(), int(sound.size())) != 0) return false;
        QByteArray all;
        for (int i = 0, n = whisper_full_n_segments(context); i < n; ++i) {
            // Over noise the model makes phrases up, but knows it was not speech.
            if (whisper_full_get_segment_no_speech_prob(context, i) > 0.8f) continue;
            all += whisper_full_get_segment_text(context, i);
        }
        *text = QString::fromUtf8(all).simplified();
        return true;
    }
#endif
};

Dictation::Dictation(QObject *parent) : QObject(parent), engine(std::make_unique<Engine>())
{
    // Models of whisper.cpp, MIT. A new file needs a new name: clients keep the old ones.
    catalogue = {
        {"small", "ggml-small-q5_1.bin", "ae85e4a935d7a567bd102fe55afc16bb595bdb618e11b2fc7591bc08120411bb", 190085487},
        {"base", "ggml-base-q5_1.bin", "422f1ae452ade6f30a004d7e5c6a43195e4433bc370bf23fac9cc591f01a8898", 59707625},
    };
    ticker.setInterval(tick);
    connect(&ticker, &QTimer::timeout, this, &Dictation::watch);
    // The model takes hundreds of megabytes of memory: not kept when it is not in use.
    unloading.setSingleShot(true);
    unloading.setInterval(3 * 60 * 1000);
#ifdef BIZLINK_DICTATION
    whisper_log_set([](ggml_log_level, const char *, void *) {}, nullptr);
    engine->worker.moveToThread(&thread);
    connect(&unloading, &QTimer::timeout, this, [this] {
        if (status != "recording" && status != "recognizing")
            QMetaObject::invokeMethod(&engine->worker, [e = engine.get()] { e->unload(); });
    });
#endif
}

Dictation::~Dictation()
{
#if defined(BIZLINK_DICTATION) && defined(SFB_QT_MAC)
    if (asking == this) asking = nullptr;
#endif
    ++engine->wanted;
    closeMicrophone();
    if (transfer) { transfer->disconnect(this); transfer->abort(); }
    if (output) output->remove();
#ifdef BIZLINK_DICTATION
    if (thread.isRunning()) {
        thread.quit();
        thread.wait();
    }
    engine->unload();   // before the program ends: Metal does not take it later
#endif
}

bool Dictation::available()
{
#ifndef BIZLINK_DICTATION
    return false;
#elif defined(__x86_64__) && !defined(__APPLE__)
    // What the release builds of whisper.cpp use without asking.
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") && __builtin_cpu_supports("bmi2");
#else
    return true;
#endif
}

QString Dictation::folder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/Speech";
}

QString Dictation::path(const Model &model) { return folder() + "/" + model.file; }

// The checksum was compared after the download.
bool Dictation::present(const Model &model) { return QFileInfo(path(model)).size() == model.size; }

const Dictation::Model &Dictation::chosen() const
{
    const auto id = QSettings().value("dictationModel").toString();
    for (const auto &m : catalogue) if (m.id == id) return m;
    return catalogue.first();
}

bool Dictation::installed() const { return present(chosen()); }
QString Dictation::model() const { return chosen().id; }
int Dictation::modelSize() const { return int(std::lround(double(chosen().size) / 1e6)); }

void Dictation::setModel(const QString &id)
{
    if (id == model()) return;
    QSettings().setValue("dictationModel", id);
    Q_EMIT changed();
}

QVariantList Dictation::models() const
{
    QVariantList list;
    for (const auto &m : catalogue)
        list << QVariantMap{{"id", m.id}, {"size", int(std::lround(double(m.size) / 1e6))}, {"installed", present(m)}};
    return list;
}

bool Dictation::anyLanguage() const { return QSettings().value("dictationAnyLanguage").toBool(); }
void Dictation::setAnyLanguage(bool on)
{
    if (on == anyLanguage()) return;
    QSettings().setValue("dictationAnyLanguage", on);
    Q_EMIT changed();
}

QString Dictation::tongue(const QString &interfaceLanguage) const
{
    return anyLanguage() ? QStringLiteral("auto") : interfaceLanguage.section('_', 0, 0);
}

int Dictation::seconds() const { return int(heardSamples / rate); }

void Dictation::set(const QString &state, const QString &error)
{
    status = state;
    problem = error;
    Q_EMIT changed();
}

void Dictation::dismiss()
{
    if (!problem.isEmpty()) set(status);
}

void Dictation::start(const QString &to, const QString &interfaceLanguage)
{
    if (status != "idle" || !available() || !installed()) return;
    target = to;
    language = tongue(interfaceLanguage);
    heardSamples = 0;
    silentTicks = 0;
    loudness = 0;
    set("starting");
#if defined(BIZLINK_DICTATION) && defined(SFB_QT_MAC)
    // The system asks once; the answer may come after the user has cancelled.
    asking = this;
    question = ++job;
    apple_microphone([](bool allowed) {
        if (!asking || asking->job != question || asking->status != "starting") return;
        if (allowed) asking->record();
        else asking->set("idle", tr("No access to the microphone") + ". "
                         + tr("Allow it in the system settings: Privacy & Security → Microphone."));
    });
#else
    ++job;
    record();
#endif
}

void Dictation::record()
{
#ifdef BIZLINK_DICTATION
    capture = std::make_unique<Capture>();
    capture->sound.reserve(size_t(rate) * 30);
#ifdef SFB_QT_MAC
    const char *why = nullptr;
    microphone = sfb_audio_start(rate, &Capture::frame, capture.get(), &why);
#else
    microphone = gst_microphone_start(rate, &Capture::frame, capture.get());
#endif
    if (!microphone) {
        capture.reset();
        set("idle", tr("The microphone does not work. Check it in the sound settings of the system."));
        return;
    }
    // The model is read while the user speaks.
    unloading.stop();
    thread.start();
    QMetaObject::invokeMethod(&engine->worker, [e = engine.get(), file = path(chosen())] { e->load(file); });
    ticker.start();
    set("recording");
#endif
}

void Dictation::closeMicrophone()
{
    ticker.stop();
#ifdef BIZLINK_DICTATION
    if (microphone) sfb_audio_stop(microphone);
#endif
    microphone = nullptr;
}

void Dictation::watch()
{
    if (!capture) return;
    size_t now;
    {
        QMutexLocker guard(&capture->lock);
        now = capture->sound.size();
        const auto count = std::min<size_t>(now, window);
        loudness = std::min(1.0, loudnessOf(capture->sound.data() + now - count, count) * 8);
    }
    silentTicks = now == heardSamples ? silentTicks + 1 : 0;
    heardSamples = now;
    Q_EMIT progressed();
    if (now >= size_t(rate) * longest) { stop(); return; }
    // Not a sample for 3 seconds: a device that is gone or forbidden gives none.
    if (silentTicks * tick < 3000) return;
    if (now) { stop(); return; }
    closeMicrophone();
    capture.reset();
    unloading.start();
    set("idle", tr("The microphone does not work. Check it in the sound settings of the system."));
}

void Dictation::stop()
{
    if (status == "starting") { cancel(); return; }
    if (status != "recording") return;
    closeMicrophone();
    auto sound = std::move(capture->sound);
    capture.reset();
    recognize(std::move(sound));
}

bool Dictation::audible(const std::vector<float> &sound)
{
    for (size_t at = 0; at + window <= sound.size(); at += window)
        if (loudnessOf(sound.data() + at, window) > 0.004) return true;
    return false;
}

void Dictation::recognize(std::vector<float> sound)
{
#ifdef BIZLINK_DICTATION
    unloading.start();
    // In silence the model hears phrases from the subtitles it was trained on.
    if (!audible(sound)) { set("idle", tr("No speech was heard.")); return; }
    // whisper.cpp refuses less than a second.
    if (sound.size() < size_t(rate) * 5 / 4) sound.resize(size_t(rate) * 5 / 4);
    const auto id = ++job;
    engine->wanted = id;
    set("recognizing");
    thread.start();
    QMetaObject::invokeMethod(&engine->worker,
        [this, e = engine.get(), id, file = path(chosen()), tongue = language.toLatin1(), sound = std::move(sound)] {
        if (e->wanted != id) return;
        QString text;
        const bool read = e->load(file);
        const bool done = read && e->run(id, sound, tongue, &text);
        QMetaObject::invokeMethod(this, [this, id, read, done, text] {
            if (job != id || status != "recognizing") return;   // cancelled
            unloading.start();
            if (!read) set("idle", tr("Could not read the speech model. Delete it in Settings and download it again."));
            else if (!done) set("idle", tr("Could not recognize the speech."));
            else if (text.isEmpty()) set("idle", tr("No speech was heard."));
            else { set("idle"); Q_EMIT recognized(target, text); }
        }, Qt::QueuedConnection);
    });
#else
    Q_UNUSED(sound)
#endif
}

void Dictation::cancel()
{
    if (status == "downloading") {
        transfer->abort();   // downloaded() cleans up
        return;
    }
    if (status == "idle") return;
    ++job;
    ++engine->wanted;
    closeMicrophone();
    capture.reset();
    unloading.start();
    set("idle");
}

void Dictation::download()
{
    if (status != "idle" || installed()) return;
    fetching = chosen();
    if (!QDir().mkpath(folder())) { set("idle", tr("Could not create the folder %1.").arg(folder())); return; }
    output = std::make_unique<QFile>(path(fetching) + ".part");
    if (!output->open(QIODevice::WriteOnly)) {
        const auto name = output->fileName();
        output.reset();
        set("idle", tr("Could not save %1.").arg(name));
        return;
    }
    hash.reset();
    fraction = 0;
    if (!net) net = new QNetworkAccessManager(this);
    const auto base = qEnvironmentVariable("BIZLINK_SPEECH_URL",
        "https://github.com/remyweinstein/bizlink/releases/download/speech-models-1");
    QNetworkRequest request{QUrl(base + "/" + fetching.file)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("BizLink/" BIZLINK_VERSION));
    request.setTransferTimeout(60000);
    transfer = net->get(request);
    connect(transfer, &QNetworkReply::readyRead, this, [this] {
        const auto chunk = transfer->readAll();
        hash.addData(chunk);
        // More than the model has is not the model.
        if (output->write(chunk) != chunk.size() || output->size() > fetching.size) {
            output->setProperty("failed", true);
            transfer->abort();
            return;
        }
        fraction = double(output->size()) / double(fetching.size);
        Q_EMIT progressed();
    });
    connect(transfer, &QNetworkReply::finished, this, &Dictation::downloaded);
    set("downloading");
}

void Dictation::downloaded()
{
    auto reply = transfer;
    transfer = nullptr;
    reply->deleteLater();
    const auto part = std::move(output);
    const auto fail = [&](const QString &error) { part->remove(); set("idle", error); };
    if (part->property("failed").toBool()) { fail(tr("Could not save %1.").arg(path(fetching))); return; }
    if (reply->error() == QNetworkReply::OperationCanceledError) { fail({}); return; }
    if (reply->error() != QNetworkReply::NoError) {
        fail(tr("Could not download the speech model: %1").arg(reply->errorString()));
        return;
    }
    const auto rest = reply->readAll();
    hash.addData(rest);
    const bool written = part->write(rest) == rest.size() && part->flush();
    part->close();
    if (!written) { fail(tr("Could not save %1.").arg(path(fetching))); return; }
    if (QString::fromLatin1(hash.result().toHex()) != fetching.digest) {
        fail(tr("The downloaded speech model is damaged: its checksum does not match."));
        return;
    }
    QFile::remove(path(fetching));
    if (!part->rename(path(fetching))) { fail(tr("Could not save %1.").arg(path(fetching))); return; }
    fraction = 1;
    set("idle");
}

void Dictation::remove(const QString &id)
{
    if (status != "idle") return;
    for (const auto &m : catalogue) if (m.id == id) QFile::remove(path(m));
#ifdef BIZLINK_DICTATION
    if (thread.isRunning()) QMetaObject::invokeMethod(&engine->worker, [e = engine.get()] { e->unload(); });
#endif
    Q_EMIT changed();
}
