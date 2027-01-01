#include "WindowsTerminalZoomShortcut.h"

#include <QGuiApplication>
#include <QPlatformSurfaceEvent>

namespace {
constexpr int resetZoomId = 0x4634;
constexpr UINT resetModifiers = MOD_CONTROL | MOD_SHIFT;
}

WindowsTerminalZoomShortcut::~WindowsTerminalZoomShortcut()
{
    unregisterShortcut();
}

void WindowsTerminalZoomShortcut::setTargetWindow(QWindow *window)
{
    if (m_window == window)
        return;
    unregisterShortcut();
    if (m_window) {
        m_window->removeEventFilter(this);
        disconnect(m_window, &QObject::destroyed, this, nullptr);
    }
    m_window = window;
    if (window) {
        connect(window, &QObject::destroyed, this, [this] {
            unregisterShortcut();
            emit targetWindowChanged();
        });
        window->installEventFilter(this);
        registerShortcut();
    }
    emit targetWindowChanged();
}

void WindowsTerminalZoomShortcut::registerShortcut()
{
    if (m_registeredHandle || !m_window || !m_window->handle()
        || QGuiApplication::platformName() != QStringLiteral("windows"))
        return;
    const auto hwnd = reinterpret_cast<HWND>(m_window->winId());
    if (RegisterHotKey(hwnd, resetZoomId, resetModifiers | MOD_NOREPEAT, '0')) {
        m_registeredHandle = hwnd;
        qApp->installNativeEventFilter(this);
    }
}

void WindowsTerminalZoomShortcut::unregisterShortcut()
{
    if (!m_registeredHandle)
        return;
    qApp->removeNativeEventFilter(this);
    UnregisterHotKey(m_registeredHandle, resetZoomId);
    m_registeredHandle = nullptr;
}

bool WindowsTerminalZoomShortcut::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && event->type() == QEvent::PlatformSurface) {
        const auto *surface = static_cast<QPlatformSurfaceEvent *>(event);
        if (surface->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
            unregisterShortcut();
        else
            registerShortcut();
    }
    return false;
}

bool WindowsTerminalZoomShortcut::nativeEventFilter(const QByteArray &eventType, void *message,
                                                   qintptr *result)
{
    if (eventType != QByteArrayLiteral("windows_generic_MSG")
        && eventType != QByteArrayLiteral("windows_dispatcher_MSG"))
        return false;
    const auto *msg = static_cast<const MSG *>(message);
    if (msg->message != WM_HOTKEY || msg->hwnd != m_registeredHandle || msg->wParam != resetZoomId
        || HIWORD(msg->lParam) != '0' || (LOWORD(msg->lParam) & ~MOD_NOREPEAT) != resetModifiers)
        return false;
    if (m_window && QGuiApplication::focusWindow() == m_window
        && GetForegroundWindow() == m_registeredHandle)
        emit activated();
    if (result)
        *result = 0;
    return true;
}
