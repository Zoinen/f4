#pragma once

#include <QAbstractNativeEventFilter>
#include <QPointer>
#include <QWindow>
#include <qt_windows.h>

class WindowsTerminalZoomShortcut final : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT
    Q_PROPERTY(QWindow *targetWindow READ targetWindow WRITE setTargetWindow NOTIFY targetWindowChanged)

public:
    using QObject::QObject;
    ~WindowsTerminalZoomShortcut() override;

    QWindow *targetWindow() const { return m_window; }
    void setTargetWindow(QWindow *window);

signals:
    void targetWindowChanged();
    void activated();

private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;
    void registerShortcut();
    void unregisterShortcut();

    QPointer<QWindow> m_window;
    HWND m_registeredHandle = nullptr;
};
