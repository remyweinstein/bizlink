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

quint32 crc32(const QByteArray &data)
{
    quint32 crc = 0xffffffffu;
    for (const char c : data) {
        crc ^= quint8(c);
        for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return ~crc;
}

// A ZIP archive without compression: a document of Word is one.
QByteArray zipped(const QList<QPair<QByteArray, QByteArray>> &files)
{
    QByteArray body, list;
    const auto put = [](QByteArray &to, quint32 value, int bytes) { for (int i = 0; i < bytes; ++i) to.append(char(value >> 8 * i)); };
    for (const auto &[name, data] : files) {
        QByteArray common;   // what the entry and the list have alike
        put(common, 20, 2); put(common, 0, 2); put(common, 0, 2);     // version, flags, stored
        put(common, 0, 2); put(common, 0x21, 2);                      // 1 January 1980
        put(common, crc32(data), 4);
        put(common, quint32(data.size()), 4); put(common, quint32(data.size()), 4);
        put(common, quint32(name.size()), 2); put(common, 0, 2);
        const auto at = quint32(body.size());
        put(body, 0x04034b50, 4); body += common + name + data;
        put(list, 0x02014b50, 4); put(list, 20, 2); list += common;
        put(list, 0, 2); put(list, 0, 2); put(list, 0, 2); put(list, 0, 4); put(list, at, 4);
        list += name;
    }
    const auto start = quint32(body.size()), size = quint32(list.size());
    body += list;
    put(body, 0x06054b50, 4); put(body, 0, 2); put(body, 0, 2);
    put(body, quint32(files.size()), 2); put(body, quint32(files.size()), 2);
    put(body, size, 4); put(body, start, 4); put(body, 0, 2);
    return body;
}

// A piece of text in a paragraph of Word. size: in half points.
QString run(QString text, bool bold, int size, const QString &color = {})
{
    static const QRegularExpression control(QStringLiteral("[\\x{0}-\\x{8}\\x{b}\\x{c}\\x{e}-\\x{1f}\\x{fffe}\\x{ffff}]"));   // not allowed in XML
    return QStringLiteral("<w:r><w:rPr>") + (bold ? QStringLiteral("<w:b/>") : QString())
        + (color.isEmpty() ? QString() : "<w:color w:val=\"" + color + "\"/>")
        + "<w:sz w:val=\"" + QString::number(size) + "\"/></w:rPr><w:t xml:space=\"preserve\">"
        + text.remove(control).toHtmlEscaped() + "</w:t></w:r>";
}

QString paragraph(const QString &runs, int after, bool withNext = false)
{
    return QStringLiteral("<w:p><w:pPr>") + (withNext ? QStringLiteral("<w:keepNext/>") : QString())
        + "<w:spacing w:after=\"" + QString::number(after) + "\"/></w:pPr>" + runs + "</w:p>";
}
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

bool Recordings::exportText(const QString &file, const QString &to) const
{
    const auto known = note(file);
    const auto title = known["title"].toString(QFileInfo(file).completeBaseName());
    const auto when = QDateTime::fromSecsSinceEpoch(known["start"].toInteger(QFileInfo(file).lastModified().toSecsSinceEpoch()))
        .toString(QStringLiteral("dd.MM.yyyy HH:mm"));
    QByteArray data;
    if (to.endsWith(".txt", Qt::CaseInsensitive))
        data = "\xEF\xBB\xBF" + (title + "\n" + when + "\n\n" + plainText(file) + "\n").toUtf8();   // the mark is for Notepad
    else {
        auto body = paragraph(run(title, true, 32), 40) + paragraph(run(when, false, 20, "808080"), 240);
        for (const auto &row : text(file)) {
            const auto line = row.toMap();
            body += paragraph(run(line["who"].toString(), true, 22) + run("  " + line["time"].toString(), false, 18, "808080"), 20, true)
                + paragraph(run(line["text"].toString(), false, 22), 160);
        }
        const QByteArray xml = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
        data = zipped({
            {"[Content_Types].xml", xml + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/></Types>"},
            {"_rels/.rels", xml + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>"},
            {"word/document.xml", xml + "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>"
                + body.toUtf8() + "<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/>"
                "<w:pgMar w:top=\"1134\" w:right=\"1134\" w:bottom=\"1134\" w:left=\"1134\" w:header=\"709\" w:footer=\"709\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>"}});
    }
    QSaveFile out(to);
    return out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit();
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
