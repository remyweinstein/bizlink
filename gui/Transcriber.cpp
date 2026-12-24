// GPLv2+
#include "Transcriber.h"
#include "Dictation.h"
#include <QFile>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#ifdef BIZLINK_DICTATION
#include <whisper.h>
#endif

namespace {
constexpr int rate = 16000, window = rate / 10;   // 100 ms
constexpr qint64 header = 44;                     // see sfb-record.c
constexpr int longest = 600;    // windows in a piece: the memory is not for a whole call
constexpr int batch = 280;      // the model listens to 30 seconds at a time, however little is in them
constexpr int pause = 10;       // between the pieces of a batch

// The quietest place near a wanted cut: not in the middle of a word.
int quietest(const std::vector<float> &loudness, int from, int to)
{
    return int(std::min_element(loudness.begin() + from, loudness.begin() + to) - loudness.begin());
}
}

Transcriber::Transcriber(QObject *parent) : QObject(parent)
{
    worker.moveToThread(&thread);
}

Transcriber::~Transcriber()
{
    ++wanted;
    thread.quit();
    thread.wait();
}

void Transcriber::stop()
{
    ++wanted;
    running = false;
}

std::vector<Transcriber::Piece> Transcriber::speech(const std::vector<float> &loudness, const std::vector<int> &cuts)
{
    std::vector<Piece> found;
    const int count = int(loudness.size());
    // Louder than the noise of the line, which is there all the time.
    std::vector<float> heard;
    for (const float l : loudness) if (l > 0.0005f) heard.push_back(l);
    if (heard.empty()) return found;
    const auto low = heard.begin() + qsizetype(heard.size() / 5);
    std::nth_element(heard.begin(), low, heard.end());
    const float threshold = std::max(0.004f, std::min(*low * 3, 0.02f));

    for (int i = 0; i < count; ++i) {
        if (loudness[size_t(i)] <= threshold) continue;
        int end = i + 1, loud = 1;
        for (int j = end; j < count && j - end < 7; ++j)   // a breath does not end a phrase
            if (loudness[size_t(j)] > threshold) { end = j + 1; ++loud; }
        if (loud >= 2) {   // not a click
            // Quiet sounds begin and end words.
            const int from = std::max(found.empty() ? 0 : found.back().to, i - 3);
            found.push_back({from, std::min(count, end + 3)});
        }
        i = end;
    }
    std::vector<Piece> pieces;
    for (auto piece : found) {
        for (const int cut : cuts) {
            if (cut - piece.from < 10 || piece.to - cut < 10) continue;
            const int at = quietest(loudness, std::max(piece.from + 5, cut - 7), std::min(piece.to - 5, cut + 7));
            pieces.push_back({piece.from, at});
            piece.from = at;
        }
        while (piece.to - piece.from > longest) {
            const int at = quietest(loudness, piece.from + longest - 100, piece.from + longest);
            pieces.push_back({piece.from, at});
            piece.from = at;
        }
        pieces.push_back(piece);
    }
    return pieces;
}

QVariantList Transcriber::joined(std::vector<Line> lines, const std::vector<Voice> &voices)
{
    std::stable_sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) { return a.from < b.from; });
    std::vector<Line> result;
    for (auto &line : lines) {
        if (!line.mine) {
            // Who spoke for the most of it.
            qint64 most = 0;
            for (size_t i = 0; i < voices.size(); ++i) {
                const auto until = i + 1 < voices.size() ? voices[i + 1].at : line.to;
                const auto shared = std::min(until, line.to) - std::max(voices[i].at, line.from);
                if (shared > most && !voices[i].who.isEmpty()) { most = shared; line.who = voices[i].who; }
            }
        }
        if (!result.empty()) {
            auto &last = result.back();
            if (last.mine == line.mine && last.who == line.who && line.from - last.to < 2000 && last.text.size() < 400) {
                last.text += " " + line.text;
                last.to = std::max(last.to, line.to);
                continue;
            }
        }
        result.push_back(line);
    }
    QVariantList rows;
    for (const auto &line : result) {
        QVariantMap row{{"at", line.from}, {"mine", line.mine}, {"text", line.text}};
        if (!line.who.isEmpty()) row["who"] = line.who;
        rows << row;
    }
    return rows;
}

#ifdef BIZLINK_DICTATION
namespace {
struct Job {
    std::atomic_uint &wanted;
    unsigned id;
    bool dropped() const { return wanted.load() != id; }
};

// One side of a stereo recording: 0 we, 1 the others.
bool readSide(QFile &file, int side, qint64 from, qint64 count, float *to)
{
    if (!file.seek(header + from * 4)) return false;
    const auto bytes = file.read(count * 4);
    if (bytes.size() != count * 4) return false;
    for (qint64 i = 0; i < count; ++i)
        to[i] = float(qFromLittleEndian<qint16>(bytes.constData() + i * 4 + side * 2)) / 32768.f;
    return true;
}

// It says these over noise: they come from the subtitles it was trained on.
bool madeUp(const QString &text)
{
    return text.contains("DimaTorzok", Qt::CaseInsensitive) || text.contains("Amara.org", Qt::CaseInsensitive);
}
}
#endif

void Transcriber::start(const QString &wav, const QString &model, const QString &language, const std::vector<Voice> &voices)
{
    const auto id = ++wanted;
    running = true;
#ifndef BIZLINK_DICTATION
    Q_UNUSED(wav) Q_UNUSED(model) Q_UNUSED(language) Q_UNUSED(voices) Q_UNUSED(id)
#else
    thread.start(QThread::LowPriority);
    QMetaObject::invokeMethod(&worker, [this, id, wav, model, voices, tongue = language.toLatin1()] {
        const Job job{wanted, id};
        const auto tell = [this, id](auto what) {
            QMetaObject::invokeMethod(this, [this, id, what] { if (wanted == id) what(); }, Qt::QueuedConnection);
        };
        const auto fail = [&](const QString &why) { tell([this, why] { running = false; Q_EMIT failed(why); }); };
        if (job.dropped()) return;

        QFile file(wav);
        if (!file.open(QIODevice::ReadOnly) || !file.read(header).startsWith("RIFF")) { fail(tr("Could not read the recording.")); return; }
        const qint64 windows = (file.size() - header) / 4 / window;

        struct Batch { int side; std::vector<Piece> pieces; int length; };
        std::vector<Batch> batches;
        double all = 0;
        for (int side = 0; side < 2; ++side) {
            std::vector<float> loudness, sound(window);
            loudness.reserve(size_t(windows));
            for (qint64 i = 0; i < windows; ++i) {
                if (job.dropped()) return;
                if (!readSide(file, side, i * window, window, sound.data())) { fail(tr("Could not read the recording.")); return; }
                double sum = 0;
                for (const float s : sound) sum += double(s) * s;
                loudness.push_back(float(std::sqrt(sum / window)));
            }
            std::vector<int> cuts;
            if (side == 1) for (const auto &voice : voices) cuts.push_back(int(voice.at / 100));
            bool fresh = true;
            for (const auto &piece : speech(loudness, cuts)) {
                const int length = piece.to - piece.from;
                all += length;
                if (fresh || batches.back().length + pause + length > batch) batches.push_back({side, {}, 0});
                fresh = false;
                auto &last = batches.back();
                last.length += length + (last.pieces.empty() ? 0 : pause);
                last.pieces.push_back(piece);
            }
        }
        if (batches.empty()) { tell([this] { running = false; Q_EMIT done({}); }); return; }

        const std::unique_ptr<whisper_context, decltype(&whisper_free)> context(loadSpeechModel(model), whisper_free);
        if (!context) { fail(tr("Could not read the speech model. Delete it in Settings and download it again.")); return; }

        std::vector<Line> lines;
        double ready = 0;
        for (const auto &part : batches) {
            // whisper.cpp refuses less than a second.
            std::vector<float> sound(size_t(std::max(part.length, 13)) * window);
            std::vector<int> places;   // of the pieces in this sound
            int place = 0;
            for (const auto &piece : part.pieces) {
                if (!readSide(file, part.side, qint64(piece.from) * window, qint64(piece.to - piece.from) * window,
                              sound.data() + size_t(place) * window)) { fail(tr("Could not read the recording.")); return; }
                places.push_back(place);
                place += piece.to - piece.from + pause;
            }
            auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
            params.n_threads = std::clamp(QThread::idealThreadCount() / 2, 2, 8);
            params.language = tongue.constData();
            params.print_progress = params.print_realtime = params.print_timestamps = params.print_special = false;
            params.no_context = true;
            params.suppress_nst = true;
            params.abort_callback = [](void *data) { return static_cast<const Job *>(data)->dropped(); };
            params.abort_callback_user_data = const_cast<Job *>(&job);
            const int result = whisper_full(context.get(), params, sound.data(), int(sound.size()));
            if (job.dropped()) return;
            if (result != 0) { fail(tr("Could not recognize the speech.")); return; }
            for (int i = 0, n = whisper_full_n_segments(context.get()); i < n; ++i) {
                if (whisper_full_get_segment_no_speech_prob(context.get(), i) > 0.8f) continue;
                const auto text = QString::fromUtf8(whisper_full_get_segment_text(context.get(), i)).simplified();
                if (text.isEmpty() || madeUp(text)) continue;
                // Back to its place in the call: the piece it shares the most with. Its times are in 10 ms.
                const double from = double(whisper_full_get_segment_t0(context.get(), i)) / 10, to = double(whisper_full_get_segment_t1(context.get(), i)) / 10;
                size_t best = 0;
                double most = -1e9;
                for (size_t p = 0; p < places.size(); ++p) {
                    const double end = places[p] + part.pieces[p].to - part.pieces[p].from;
                    const double shared = std::min(to, end) - std::max(from, double(places[p]));
                    if (shared > most) { most = shared; best = p; }
                }
                const auto &piece = part.pieces[best];
                const auto moment = [&](double at) {
                    return qint64(std::clamp(piece.from + at - places[best], double(piece.from), double(piece.to)) * 100);
                };
                lines.push_back({moment(from), moment(to), part.side == 0, {}, text});
            }
            for (const auto &piece : part.pieces) ready += piece.to - piece.from;
            tell([this, fraction = ready / all] { Q_EMIT progressed(fraction); });
        }
        tell([this, rows = joined(std::move(lines), voices)] { running = false; Q_EMIT done(rows); });
    });
#endif
}
