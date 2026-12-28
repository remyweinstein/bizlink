// GPLv2+
#pragma once
#include <QEvent>
#include <QFileOpenEvent>
#include <QObject>
#include <QUrl>
#include <functional>

// The links macOS opens with the application, at its start and later.
class LinkWatch final : public QObject {
    std::function<void(QUrl)> opened;
public:
    explicit LinkWatch(std::function<void(QUrl)> f) : opened(std::move(f)) {}
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type()!=QEvent::FileOpen) return false;
        const auto url=static_cast<QFileOpenEvent*>(event)->url();
        if (url.isEmpty() || url.isLocalFile()) return false;
        opened(url);
        return true;
    }
};
