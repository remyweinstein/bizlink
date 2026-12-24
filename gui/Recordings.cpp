// GPLv2+
#include "Recordings.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSaveFile>
#include <QRegularExpression>
#include <algorithm>

namespace {
// As sfb-record.c writes it: 16 kHz, two sides, 16 bits.
constexpr qint64 header = 44, bytesPerSecond = 16000 * 2 * 2;
const auto stamp = QStringLiteral("yyyy-MM-dd HH-mm-ss");
}

QString Recordings::noteOf(const QString &file) { return file.chopped(4) + ".json"; }

QJsonObject Recordings::note(const QString &file)
{
    QFile json(noteOf(file));
    return json.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(json.readAll()).object() : QJsonObject();
}

bool Recordings::write(const QString &file, const QJsonObject &note)
{
    QSaveFile json(noteOf(file));
    if (!json.open(QIODevice::WriteOnly)) return false;
    json.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    json.write(QJsonDocument(note).toJson());
    return json.commit();
}

Recordings::Recordings(QObject *parent) : QObject(parent)
{
    connect(&transcriber, &Transcriber::progressed, this, [this](double now) { fraction = now; Q_EMIT progressed(); });
    connect(&transcriber, &Transcriber::failed, this, [this](const QString &why) { problem = why; next(); });
    connect(&transcriber, &Transcriber::done, this, [this](const QVariantList &lines) {
        const auto file = current;
        auto known = note(file);
        known["lines"] = QJsonArray::fromVariantList(lines);
        // Deleted meanwhile: its text must not stay.
        const bool kept = QFileInfo::exists(file) && write(file, known);
        if (!kept && QFileInfo::exists(file)) problem = tr("Could not save %1.").arg(noteOf(file));
        next();
        refresh();
        if (kept) Q_EMIT transcribed(file);
    });
}

void Recordings::setFolder(const QString &path)
{
    transcriber.stop();
    queue.clear();
    current.clear();
    problem.clear();
    Q_EMIT workChanged();
    dir = path;
    refresh();
}

qint64 Recordings::size() const
{
    qint64 sum = 0;
    for (const auto &row : rows) sum += row.toMap().value("size").toLongLong();
    return sum;
}

void Recordings::refresh()
{
    rows.clear();
    if (!dir.isEmpty()) {
        for (const auto &wav : QDir(dir).entryInfoList({"*.wav"}, QDir::Files | QDir::NoSymLinks)) {
            const auto path = wav.absoluteFilePath();
            const auto known = note(path);
            const auto start = known["start"].toInteger(wav.lastModified().toSecsSinceEpoch());
            rows << QVariantMap{{"file", path}, {"title", known["title"].toString(wav.completeBaseName())}, {"uri", known["uri"].toString()},
                {"transcribed", known.contains("lines")},
                {"start", start}, {"size", wav.size()}, {"seconds", qMax<qint64>(0, wav.size() - header) / bytesPerSecond}};
        }
        std::stable_sort(rows.begin(), rows.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value("start").toLongLong() > b.toMap().value("start").toLongLong();
        });
    }
    Q_EMIT changed();
}

QString Recordings::prepare(const QString &uri, const QString &title, bool group, const QDateTime &start)
{
    if (dir.isEmpty() || !QDir().mkpath(dir)) return {};
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    static const QRegularExpression unsafe(QStringLiteral("[^\\p{L}\\p{N} ()-]"), QRegularExpression::UseUnicodePropertiesOption);
    auto name = title;
    name = start.toString(stamp) + " " + name.replace(unsafe, "_").simplified().left(60);
    name = name.trimmed();
    auto file = dir + "/" + name + ".wav";
    for (int i = 2; QFileInfo::exists(file) || QFileInfo::exists(noteOf(file)); ++i)
        file = dir + "/" + name + QStringLiteral(" (%1).wav").arg(i);
    return write(file, {{"uri", uri}, {"title", title}, {"group", group}, {"start", start.toSecsSinceEpoch()}}) ? file : QString();
}

void Recordings::setVoices(const QString &file, const QVariantList &voices)
{
    if (voices.isEmpty() || !QFileInfo::exists(file)) return;
    auto known = note(file);
    known["voices"] = QJsonArray::fromVariantList(voices);
    write(file, known);
}

QStringList Recordings::waiting() const
{
    QStringList files;
    for (const auto &job : queue) files << job.file;
    return files;
}

void Recordings::transcribe(const QString &file, const QString &model, const QString &language)
{
    if (file == current || waiting().contains(file) || !QFileInfo::exists(file)) return;
    queue.append({file, model, language});
    problem.clear();
    if (current.isEmpty()) next();
    else Q_EMIT workChanged();
}

void Recordings::next()
{
    current.clear();
    fraction = 0;
    if (!queue.isEmpty()) {
        const auto job = queue.takeFirst();
        current = job.file;
        std::vector<Transcriber::Voice> voices;
        const auto known = note(job.file)["voices"].toArray();
        for (const auto &row : known) {
            const auto voice = row.toObject();
            voices.push_back({voice["at"].toInteger(), voice["who"].toString()});
        }
        transcriber.start(job.file, job.model, job.language, voices);
    }
    Q_EMIT progressed();
    Q_EMIT workChanged();
}

void Recordings::cancel(const QString &file)
{
    for (int i = int(queue.size()) - 1; i >= 0; --i) if (queue.at(i).file == file) queue.removeAt(i);
    if (file == current) { transcriber.stop(); next(); }
    else Q_EMIT workChanged();
}

QVariantList Recordings::text(const QString &file) const
{
    const auto known = note(file);
    const auto other = known["group"].toBool() ? tr("Participant") : known["title"].toString(tr("Participant"));
    QVariantList rows;
    const auto lines = known["lines"].toArray();
    for (const auto &entry : lines) {
        const auto line = entry.toObject();
        const auto sec = line["at"].toInteger() / 1000;
        const auto two = [](qint64 n) { return QStringLiteral("%1").arg(n, 2, 10, QChar('0')); };
        rows << QVariantMap{{"time", sec < 3600 ? QString::number(sec / 60) + ":" + two(sec % 60)
                                                : QString::number(sec / 3600) + ":" + two(sec / 60 % 60) + ":" + two(sec % 60)},
            {"mine", line["mine"].toBool()}, {"who", line["mine"].toBool() ? tr("You") : line["who"].toString(other)}, {"text", line["text"].toString()}};
    }
    return rows;
}

QString Recordings::plainText(const QString &file) const
{
    QStringList lines;
    for (const auto &row : text(file)) {
        const auto line = row.toMap();
        lines << QStringLiteral("[%1] %2: ").arg(line["time"].toString(), line["who"].toString()) + line["text"].toString();
    }
    return lines.join('\n');
}

void Recordings::forget(const QString &file)
{
    if (!file.isEmpty() && !QFileInfo::exists(file)) QFile::remove(noteOf(file));
}

bool Recordings::remove(const QString &file)
{
    // Only what is in the list: the path comes from the interface.
    const bool known = std::any_of(rows.cbegin(), rows.cend(), [&](const QVariant &row) { return row.toMap().value("file") == file; });
    if (known) cancel(file);
    const bool gone = known && (QFile::remove(file) || !QFileInfo::exists(file));
    if (gone) QFile::remove(noteOf(file));
    refresh();
    return gone;
}
