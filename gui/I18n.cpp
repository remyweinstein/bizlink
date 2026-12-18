// GPLv2+
#include "I18n.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QQmlEngine>
#include <QSettings>

bool JsonTranslator::load(const QString &code)
{
    table.clear();
    language = code;
    QFile file(QStringLiteral(":/i18n/%1.json").arg(code));
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto doc = QJsonDocument::fromJson(file.readAll());
    const auto object = doc.object();
    for (auto it = object.begin(); it != object.end(); ++it)
        if (!it.key().startsWith('_')) table.insert(it.key(), it.value());
    return !table.isEmpty();
}

int JsonTranslator::pluralForm(const QString &code, int n)
{
    n = qAbs(n);
    if (code == "ru") {
        if (n % 10 == 1 && n % 100 != 11) return 0;
        if (n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14)) return 1;
        return 2;
    }
    if (code.startsWith("zh")) return 0;
    return n == 1 ? 0 : 1;
}

QString JsonTranslator::translate(const char *, const char *source, const char *, int n) const
{
    const auto value = table.value(QString::fromUtf8(source));
    if (value.isString()) return value.toString();
    if (value.isArray()) {
        // Qt puts the number in place of %n afterwards.
        const auto forms = value.toArray();
        if (forms.isEmpty()) return {};
        return forms.at(qMin(pluralForm(language, n), int(forms.size()) - 1)).toString();
    }
    // The sources are English: no other translator gets to answer instead.
    if (language == "en") return QString::fromUtf8(source);
    return {};
}

Languages::Languages(QObject *parent) : QObject(parent)
{
    apply();
}

Languages::~Languages()
{
    QCoreApplication::removeTranslator(&translator);
}

QString Languages::systemLanguage()
{
    // The first of the user's preferred languages that BizLink has.
    for (const auto &name : QLocale::system().uiLanguages()) {
        const auto lower = name.toLower();
        if (lower.startsWith("ru")) return "ru";
        if (lower.startsWith("zh")) return "zh_CN";
        if (lower.startsWith("en")) return "en";
    }
    return "en";
}

QString Languages::choice() const
{
    const auto value = QSettings().value("language", "system").toString();
    return available().contains(value) ? value : QStringLiteral("system");
}

void Languages::choose(const QString &code)
{
    QSettings().setValue("language", available().contains(code) ? code : QStringLiteral("system"));
    apply();
}

void Languages::apply()
{
    // Tests and support can force a language without touching the settings.
    auto wanted = qEnvironmentVariable("BIZLINK_LANGUAGE");
    if (!available().contains(wanted)) wanted = choice() == "system" ? systemLanguage() : choice();
    QCoreApplication::removeTranslator(&translator);
    translator.load(wanted);
    if (!translator.isEmpty()) QCoreApplication::installTranslator(&translator);
    active = wanted;
    QLocale::setDefault(QLocale(wanted == "zh_CN" ? QStringLiteral("zh_CN") : wanted));
    if (engine) engine->retranslate();
    Q_EMIT changed();
}
