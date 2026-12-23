#pragma once

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QImage>
#include <QWindow>
#include <windows.h>
#include <shobjidl.h>

// The status over the taskbar button. Windows forgets it with the button (the window
// was hidden, Explorer restarted), so it is set again for every new one.
class TaskbarMark final : public QAbstractNativeEventFilter {
    QWindow *window;
    ITaskbarList3 *taskbar=nullptr;
    HICON icon=nullptr;
    const UINT created=RegisterWindowMessageW(L"TaskbarButtonCreated");

    void apply()
    {
        if (taskbar) taskbar->SetOverlayIcon(reinterpret_cast<HWND>(window->winId()),icon,L"");
    }
public:
    explicit TaskbarMark(QWindow *w) : window(w)
    {
        if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList,nullptr,CLSCTX_INPROC_SERVER,IID_ITaskbarList3,
                                       reinterpret_cast<void**>(&taskbar))) && FAILED(taskbar->HrInit())) {
            taskbar->Release();
            taskbar=nullptr;
        }
        qApp->installNativeEventFilter(this);
    }
    ~TaskbarMark() override
    {
        qApp->removeNativeEventFilter(this);
        if (taskbar) taskbar->Release();
        if (icon) DestroyIcon(icon);
    }
    static int side() { return GetSystemMetrics(SM_CXSMICON); }
    void set(const QImage &image)
    {
        const HICON old=icon;
        icon=image.isNull()?nullptr:image.toHICON();
        apply();
        if (old) DestroyIcon(old);
    }
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
        const auto msg=static_cast<MSG*>(message);
        if (created && msg->message==created && msg->hwnd==reinterpret_cast<HWND>(window->winId())) apply();
        return false;
    }
};
