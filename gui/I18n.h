// GPLv2+
#pragma once
#include <QHash>
#include <QJsonValue>
#include <QObject>
#include <QTranslator>

class QQmlEngine;

// Translations kept as JSON in the resources (i18n/<language>.json):
// "English source": "translation", or a list of plural forms for "%n" strings.
// The sources are English, so English needs only its plural forms.
class JsonTranslator final : public QTranslator {
public:
    bool load(const QString &language);
    QString translate(const char *context, const char *source, const char *disambiguation, int n) const override;
    bool isEmpty() const override { return table.isEmpty(); }
    static int pluralForm(const QString &language, int n);
private:
    QString language;
    QHash<QString, QJsonValue> table;
};

// The interface language: the user's choice in Settings, or the system's.
class Languages final : public QObject {
    Q_OBJECT
    // "system" or one of available()
    Q_PROPERTY(QString choice READ choice NOTIFY changed)
    // The language in use, one of available()
    Q_PROPERTY(QString current READ current NOTIFY changed)
public:
    explicit Languages(QObject *parent = nullptr);
    ~Languages() override;
    static QString systemLanguage();
    static QStringList available() { return {"en", "de", "es", "fr", "pt_BR", "ru", "zh_CN"}; }
    QString choice() const;
    QString current() const { return active; }
    // Saves the choice and switches the interface at once.
    Q_INVOKABLE void choose(const QString &code);
    void setEngine(QQmlEngine *qml) { engine = qml; }
Q_SIGNALS:
    void changed();
private:
    void apply();
    JsonTranslator translator;
    QString active;
    QQmlEngine *engine = nullptr;
};
