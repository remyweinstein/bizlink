#pragma once

#include <QImage>
#include <QQuickPaintedItem>
#include <QSize>
#include <QTimer>

class VideoSurface : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString callKey READ callKey WRITE setCallKey NOTIFY callKeyChanged)
    // Our own camera instead of what the other person sends, as in a mirror.
    Q_PROPERTY(bool own MEMBER own)
    // The size of the picture, when the mouse is to be followed on it.
    Q_PROPERTY(QSize picture MEMBER picture NOTIFY pictureChanged)
    // The user controls the screen shown: the mouse over the picture, and the keyboard
    // after a click on it, go out as input(). A bar or a chat keeps its own keys.
    Q_PROPERTY(bool controlling READ controlling WRITE setControlling NOTIFY controllingChanged)
public:
    explicit VideoSurface(QQuickItem *parent=nullptr);
    ~VideoSurface() override;
    QString callKey() const { return key; }
    void setCallKey(const QString &newKey);
    void paint(QPainter *painter) override;
    bool controlling() const { return control; }
    void setControlling(bool on);

Q_SIGNALS:
    void callKeyChanged();
    void pictureChanged();
    void controllingChanged();
    void input(int kind, int x, int y, int value);   // as sfb_screen_input()

protected:
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseUngrabEvent() override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    void refreshFrame();
    void detach();
    void updateTimer();
    bool onPicture(QPointF at, QPoint *pixel) const;
    void button(QMouseEvent *event, int value);
    void sendKey(QKeyEvent *event, bool down);
    void letGo(bool onlyKeys=false);

    QSize picture;
    bool control=false, own=false;
    QPoint wheel;
    QMetaObject::Connection activity;
    QString key;
    QImage frame;
    QTimer timer;
};
