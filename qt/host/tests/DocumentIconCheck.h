#pragma once

#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>

namespace DocumentIconCheck {
inline QString wideSvg()
{
    const QByteArray svg = R"(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="16" viewBox="0 0 32 16"><rect width="32" height="16" fill="red"/></svg>)";
    return "data:image/svg+xml;base64," + QString::fromLatin1(svg.toBase64());
}

inline void verifyWide(QQuickWindow *window, QQuickItem *icon)
{
    QVERIFY(icon);
    QTRY_VERIFY(icon->isVisible());
    const qreal dpr = window->devicePixelRatio();
    const auto origin = icon->mapToScene({});
    QCOMPARE(icon->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(icon->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    QVERIFY((origin * dpr - QPointF((origin * dpr).toPoint())).manhattanLength() < 0.001);
    const QRect slot((origin * dpr).toPoint(), (icon->size() * dpr).toSize());
    const auto bounds = [&]() {
        const QImage image = window->grabWindow().copy(slot);
        QRect ink;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const QColor color = image.pixelColor(x, y);
                if (color.red() > 180 && color.green() < 100)
                    ink |= QRect(x, y, 1, 1);
            }
        return ink;
    };
    QTRY_VERIFY(!bounds().isEmpty());
    const QRect ink = bounds();
    QVERIFY2(qAbs(ink.width() - 2 * ink.height()) <= 2,
             qPrintable(QString("32x16 SVG rendered at %1x%2").arg(ink.width()).arg(ink.height())));
    QVERIFY(qAbs(ink.center().y() - QRect(QPoint(), slot.size()).center().y()) <= 1);
}
}
