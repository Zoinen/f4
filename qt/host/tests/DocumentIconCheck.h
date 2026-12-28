#pragma once

#include <QPainter>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>

namespace DocumentIconCheck {
// Predictable file artwork independent of the OS icon cache and installed apps.
class ColorProvider final : public QQuickImageProvider
{
public:
    ColorProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}

    QImage requestImage(const QString &, QSize *size, const QSize &requestedSize) override
    {
        const int side = requestedSize.width() > 0 ? requestedSize.width() : 16;
        QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::red);
        QPainter(&image).fillRect(side / 2, 0, side - side / 2, side, Qt::green);
        if (size)
            *size = image.size();
        return image;
    }
};

inline void verifyFileColors(QQuickWindow *window, QQuickItem *art, QQuickItem *glyph)
{
    QVERIFY(art && glyph);
    QTRY_VERIFY_WITH_TIMEOUT(art->isVisible() && art->property("status").toInt() == 1, 1500);
    QTRY_VERIFY(!glyph->isVisible());
    auto *root = window->contentItem();
    const qreal dpr = window->devicePixelRatio();
    const auto origin = art->mapToItem(root, QPointF());
    QCOMPARE(art->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(art->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
    const QRect slot((origin * dpr).toPoint(), (art->size() * dpr).toSize());
    QVERIFY((origin * dpr - QPointF(slot.topLeft())).manhattanLength() < 0.001);
    QCOMPARE(art->size() * dpr, QSizeF(slot.size()));
    const QImage image = window->grabWindow().copy(slot);
    QVERIFY(!image.isNull());
    QCOMPARE(image.pixelColor(image.width() / 4, image.height() / 2), QColor(Qt::red));
    QCOMPARE(image.pixelColor(3 * image.width() / 4, image.height() / 2), QColor(Qt::green));
}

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
