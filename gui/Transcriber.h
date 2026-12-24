// GPLv2+
#pragma once
#include <QObject>
#include <QThread>
#include <QVariant>
#include <atomic>
#include <memory>
#include <vector>

// Turns a recorded call (Recordings) into text on this computer, with the
// speech model of the voice input. The two sides are recognized apart, so it is
// known who speaks, and are put together by time.
class Transcriber final : public QObject {
    Q_OBJECT
public:
    // ms from the beginning; who: the name of one of several others, if it is known
    struct Line { qint64 from, to; bool mine; QString who, text; };
    // From this moment on (ms) this one of the others speaks.
    struct Voice { qint64 at; QString who; };
    explicit Transcriber(QObject *parent = nullptr);
    ~Transcriber() override;
    bool busy() const { return running; }
    // One at a time. progressed() and then done() or failed() follow, unless it is stopped.
    void start(const QString &wav, const QString &model, const QString &language, const std::vector<Voice> &voices);
    void stop();
Q_SIGNALS:
    void progressed(double fraction);
    void done(QVariantList lines);
    void failed(QString why);
private:
    friend class UiTest;
    // Places in the sound, in windows of 100 ms.
    struct Piece { int from, to; };
    // Where there is speech. cuts: where another one begins to speak.
    static std::vector<Piece> speech(const std::vector<float> &loudness, const std::vector<int> &cuts);
    static QVariantList joined(std::vector<Line> lines, const std::vector<Voice> &voices);
    QThread thread;
    QObject worker;                  // for calls on the thread
    std::atomic_uint wanted{0};      // the job that is still needed
    bool running = false;
};
