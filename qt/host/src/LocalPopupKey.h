#pragma once

#include <QCoreApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QVariantMap>
#include <QWindow>

inline QVariantMap standardLocalPopupKey(int standardKey)
{
    const QKeySequence sequence(static_cast<QKeySequence::StandardKey>(standardKey));
    if (sequence.count() != 1)
        return {};
    const auto chord = sequence[0];
    return {{QStringLiteral("key"), sequence.toString(QKeySequence::NativeText)},
            {QStringLiteral("qtKey"), int(chord.key())},
            {QStringLiteral("modifiers"), chord.keyboardModifiers().toInt()}};
}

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
