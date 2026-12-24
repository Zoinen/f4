#pragma once

#include <QCoreApplication>
#include <QKeyEvent>
#include <QWindow>

inline void dispatchLocalPopupKey(QObject *target, int key, int modifiers)
{
    auto *window = qobject_cast<QWindow *>(target);
    if (!window)
        return;
    const auto flags = Qt::KeyboardModifiers(modifiers);
    QKeyEvent press(QEvent::KeyPress, key, flags);
    QKeyEvent release(QEvent::KeyRelease, key, flags);
    QCoreApplication::sendEvent(window, &press);
    QCoreApplication::sendEvent(window, &release);
}
