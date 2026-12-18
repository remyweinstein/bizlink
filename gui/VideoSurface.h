#pragma once

#include <QImage>
#include <QQuickPaintedItem>
#include <QTimer>

class VideoSurface : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString callKey READ callKey WRITE setCallKey NOTIFY callKeyChanged)
public:
    explicit VideoSurface(QQuickItem *parent=nullptr);
    ~VideoSurface() override;
    QString callKey() const { return key; }
    void setCallKey(const QString &newKey);
    void paint(QPainter *painter) override;

Q_SIGNALS:
    void callKeyChanged();

private:
    void refreshFrame();
    void detach();
    void updateTimer();

    QString key;
    QImage frame;
    QTimer timer;
};
