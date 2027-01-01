#pragma once

#include <QScreen>
#include <QWindow>
#include <QtQml/qqml.h>

// Qt Quick's ScreenInfo omits the native screen's refreshRate property.
class WindowScreen : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_ATTACHED(WindowScreen)
    QML_UNCREATABLE("Attach WindowScreen to a window")
    Q_PROPERTY(QScreen *current READ current NOTIFY currentChanged FINAL)

public:
    static WindowScreen *qmlAttachedProperties(QObject *owner)
    {
        auto *window = qobject_cast<QWindow *>(owner);
        return window ? new WindowScreen(window) : nullptr;
    }

    QScreen *current() const { return m_window->screen(); }

signals:
    void currentChanged();

private:
    explicit WindowScreen(QWindow *window) : QObject(window), m_window(window)
    {
        connect(window, &QWindow::screenChanged, this, &WindowScreen::currentChanged);
    }

    QWindow *const m_window;
};

QML_DECLARE_TYPEINFO(WindowScreen, QML_HAS_ATTACHED_PROPERTIES)
