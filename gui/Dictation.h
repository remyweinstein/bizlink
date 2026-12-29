// GPLv2+
#pragma once
#include <QCryptographicHash>
#include <QObject>
#include <QThread>
#include <QTimer>
#include <QVariant>
#include <memory>
#include <vector>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
struct sfb_audio;
#ifdef BIZLINK_DICTATION
struct whisper_context;
// NULL if the file is not a model; whisper_free() ends it.
whisper_context *loadSpeechModel(const QString &file);
#endif

// Voice input: records the microphone and turns the speech into text on this
// computer (whisper.cpp). The sound stays in memory and is dropped once it is
// recognized. The speech model is downloaded after the user agrees.
class Dictation final : public QObject {
    Q_OBJECT
    // This build and this processor can do it.
    Q_PROPERTY(bool available READ available CONSTANT)
    // idle, downloading, starting, recording, recognizing
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // The chosen model is on the disk.
    Q_PROPERTY(bool installed READ installed NOTIFY changed)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY changed)
    // id, size (MB), installed
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    // The file of the chosen model, for the recorded calls.
    Q_PROPERTY(QString modelFile READ modelFile NOTIFY changed)
    Q_PROPERTY(int modelSize READ modelSize NOTIFY changed)
    // Tell the language by the speech, not by the interface.
    Q_PROPERTY(bool anyLanguage READ anyLanguage WRITE setAnyLanguage NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY progressed)
    Q_PROPERTY(int seconds READ seconds NOTIFY progressed)
    Q_PROPERTY(double level READ level NOTIFY progressed)
public:
    explicit Dictation(QObject *parent = nullptr);
    ~Dictation() override;
    static bool available();
    QString state() const { return status; }
    QString error() const { return problem; }
    bool installed() const;
    QString model() const;
    void setModel(const QString &id);
    QVariantList models() const;
    int modelSize() const;
    QString modelFile() const { return path(chosen()); }
    bool anyLanguage() const;
    void setAnyLanguage(bool on);
    // The language to expect. Under "public:", or QML cannot call it.
    Q_INVOKABLE QString tongue(const QString &interfaceLanguage) const;
    double progress() const { return fraction; }
    int seconds() const;
    double level() const { return loudness; }
    // The text comes later with recognized(target, text). language: of the interface.
    Q_INVOKABLE void start(const QString &target, const QString &language);
    // Ends the recording and recognizes what was said.
    Q_INVOKABLE void stop();
    // Drops the recording, the recognition or the download.
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void download();
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE void dismiss();
Q_SIGNALS:
    void changed();
    void progressed();
    void recognized(QString target, QString text);
private:
    friend class UiTest;
    struct Model { QString id, file, digest; qint64 size; };
    struct Capture;
    struct Engine;
    QList<Model> catalogue;
    const Model &chosen() const;
    static QString folder();
    static QString path(const Model &model);
    static bool present(const Model &model);
    static bool audible(const std::vector<float> &sound);
    void set(const QString &state, const QString &error = {});
    void record();
    void closeMicrophone();
    void watch();
    void recognize(std::vector<float> sound);
    void downloaded();

    QString status = "idle", problem, target, language;
    double fraction = 0, loudness = 0;
    unsigned job = 0;          // what a late answer belongs to
    size_t heardSamples = 0;
    int silentTicks = 0;
    std::unique_ptr<Capture> capture;
    sfb_audio *microphone = nullptr;
    QTimer ticker, unloading;
    QThread thread;
    std::unique_ptr<Engine> engine;   // lives on the thread
    QNetworkAccessManager *net = nullptr;
    QNetworkReply *transfer = nullptr;
    std::unique_ptr<QFile> output;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    Model fetching;
};
