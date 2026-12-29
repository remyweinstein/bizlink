// GPLv2+
#pragma once
#include "Transcriber.h"
#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QVariant>

// The recorded calls of the account that is signed in: the sound in a WAV file,
// whose call it was in a JSON file beside it. The files are the list, there is
// no other: one that was deleted by hand is gone from here too. The text of a
// recording is kept in its JSON file.
class Recordings final : public QObject {
    Q_OBJECT
    // file, title, uri, start (unix), seconds, size, transcribed; the newest first
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(qint64 size READ size NOTIFY changed)
    // Being turned into text: the file, those that wait for it, and how far it is (0 to 1).
    Q_PROPERTY(QString working READ working NOTIFY workChanged)
    Q_PROPERTY(QStringList waiting READ waiting NOTIFY workChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressed)
    // Why the last one did not work out.
    Q_PROPERTY(QString error READ error NOTIFY workChanged)
public:
    explicit Recordings(QObject *parent = nullptr);
    // Empty: nobody is signed in.
    void setFolder(const QString &path);
    QString folder() const { return dir; }
    QVariantList items() const { return rows; }
    qint64 size() const;
    // A name for a new recording, with what is known of the call written beside it. Empty: no way to write there.
    QString prepare(const QString &uri, const QString &title, bool group = false,
                    const QDateTime &start = QDateTime::currentDateTime());
    // Who of the others spoke from which moment on: at (ms), who.
    void setVoices(const QString &file, const QVariantList &voices);
    // Drops what prepare() wrote for a recording that did not begin.
    void forget(const QString &file);
    Q_INVOKABLE void refresh();
    // For good, not into the trash: a conversation is not to be left there.
    Q_INVOKABLE bool remove(const QString &file);
    QString working() const { return current; }
    QStringList waiting() const;
    double progress() const { return fraction; }
    QString error() const { return problem; }
    // model: the file of the speech model, language: as whisper calls it, or "auto"
    Q_INVOKABLE void transcribe(const QString &file, const QString &model, const QString &language);
    Q_INVOKABLE void cancel(const QString &file);
    // time, who, mine, text
    Q_INVOKABLE QVariantList text(const QString &file) const;
    // The same to paste somewhere.
    Q_INVOKABLE QString plainText(const QString &file) const;
    // Into a file of the user: a Word document, or plain text if its name ends with .txt.
    bool exportText(const QString &file, const QString &to) const;
Q_SIGNALS:
    void changed();
    void workChanged();
    void progressed();
    void transcribed(QString file);
private:
    friend class UiTest;
    static QString noteOf(const QString &file);
    static QJsonObject note(const QString &file);
    static bool write(const QString &file, const QJsonObject &note);
    void next();
    struct Job { QString file, model, language; };
    QList<Job> queue;
    QString current, problem;
    double fraction = 0;
    Transcriber transcriber;
    QString dir;
    QVariantList rows;
};
