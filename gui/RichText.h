// GPLv2+
#pragma once
#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextList>
#include <QVariantMap>
#include <functional>

// The formatting of a TextArea with rich text, for the editor of an invitation. Qt before 6.7 has none for QML.
class RichText : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    Q_PROPERTY(int cursor MEMBER at NOTIFY moved)
    Q_PROPERTY(int selectionStart MEMBER from NOTIFY moved)
    Q_PROPERTY(int selectionEnd MEMBER to NOTIFY moved)
    // For the buttons: "bold", "italic", "underline", "bullets", "numbers", "size", "color", "mark" (empty: the usual).
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
public:
    explicit RichText(QObject *parent = nullptr);
    QQuickTextDocument *document() const { return source; }
    void setDocument(QQuickTextDocument *next);
    QVariantMap state() const;
    // "bold", "italic", "underline", "bullets", "numbers"
    Q_INVOKABLE void toggle(const QString &what);
    // "size" in pixels, "color" or "mark" (the background); empty or 0: the usual.
    Q_INVOKABLE void put(const QString &what, const QVariant &value);
    Q_INVOKABLE void indent(int step);
    Q_INVOKABLE bool leaveList();   // out of an empty item; false if it is not one
    Q_INVOKABLE void insert(const QString &text);
    Q_INVOKABLE void paste();
    Q_INVOKABLE QString html() const;   // for a mail; empty if there is no text
    // Only what the editor can do itself: no pictures, styles or scripts of a page something was copied from.
    static QString clean(const QTextDocument &text, bool sizes);
    static constexpr int usualSize = 13;
Q_SIGNALS:
    void documentChanged();
    void moved();
    void stateChanged();
private:
    QTextDocument *text() const { return source ? source->textDocument() : nullptr; }
    QTextCursor selection() const;
    QTextCharFormat here() const;
    void change(const std::function<void(QTextCharFormat &)> &edit);
    QList<QTextBlock> blocks() const;
    static void enlist(QTextBlock block, bool numbers, int level);
    static void unlist(QTextBlock block, int level);
    QPointer<QQuickTextDocument> source;
    int at = 0, from = 0, to = 0;
    // A format chosen with nothing selected: for what is typed next at this place.
    QTextCharFormat pending;
    int pendingAt = -1, typed = 0;
};
