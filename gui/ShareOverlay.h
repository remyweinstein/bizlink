// GPLv2+
#pragma once
#include <QPoint>
#include <functional>
#include <memory>
#include <vector>

class QObject;
class QWidget;
class InkCanvas;
class InkPanel;

// What the presenter sees while showing a screen on Windows and Linux: a yellow
// frame around it, a transparent ink layer over it and a floating panel with the
// pens and the stop button (the Mac has its own, apple/ShareOverlay.swift).
// The ink is captured with the screen, so the drawing reaches the viewer.
// Windows leaves the frame and the panel out of the capture, Linux cannot.
class ShareOverlay {
public:
    enum Area {
        Primary = 0,   // the main display
        Desktop = 1,   // all displays together
        Monitor = 2,   // the display with this top left corner
        Window = 3     // a window: nothing to draw over, only the stop button
    };
    // stop runs once, from the event loop.
    ShareOverlay(Area area, QPoint corner, std::function<void()> stop);
    ~ShareOverlay();
    ShareOverlay(const ShareOverlay &) = delete;
    ShareOverlay &operator=(const ShareOverlay &) = delete;

    // Shows the overlay, on Wayland through a process of its own: only X11 windows
    // (XWayland) can place themselves and stay above the others there.
    class Handle {
    public:
        virtual ~Handle() = default;
    };
    static std::unique_ptr<Handle> open(Area area, QPoint corner, std::function<void()> stop);
    // That process: runs until the parent closes its input or the user stops.
    static bool isHelper(int argc, char **argv);
    static int runHelper();
private:
    friend class UiTest;
    std::vector<std::unique_ptr<QWidget>> frame;
    std::unique_ptr<InkCanvas> canvas;
    std::unique_ptr<InkPanel> panel;
    std::unique_ptr<QObject> keys;
};
