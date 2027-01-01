#include "F4IconProvider.h"

#include <QAbstractFileIconProvider>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIconEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>

#include <cmath>
#include <limits>
#include <memory>

namespace
{
struct BackendRecord {
    QString requestedName;
    QString localPath;
    QString fileName;
    bool directory = false;
    int namedRequests = 0;
    int fileRequests = 0;
    QSize renderedLogicalSize;
    qreal renderedDevicePixelRatio = 0;
    int scaledPixmapRequests = 0;
};

class RecordingIconEngine final : public QIconEngine
{
public:
    explicit RecordingIconEngine(std::shared_ptr<BackendRecord> record)
        : m_record(std::move(record))
    {
    }

    RecordingIconEngine *clone() const override
    {
        return new RecordingIconEngine(m_record);
    }

    void paint(QPainter *painter,
               const QRect &rect,
               QIcon::Mode,
               QIcon::State) override
    {
        if (!painter) {
            return;
        }
        painter->fillRect(rect, QColor(24, 110, 180));
    }

    QPixmap pixmap(const QSize &size,
                   QIcon::Mode,
                   QIcon::State) override
    {
        return makePixmap(size, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size,
                         QIcon::Mode,
                         QIcon::State,
                         qreal scale) override
    {
        m_record->renderedLogicalSize = size;
        m_record->renderedDevicePixelRatio = scale;
        ++m_record->scaledPixmapRequests;
        return makePixmap(size, scale);
    }

private:
    static QSize physicalSize(const QSize &logicalSize, qreal scale)
    {
        return QSize(std::max(1, qRound(logicalSize.width() * scale)),
                     std::max(1, qRound(logicalSize.height() * scale)));
    }

    static QPixmap makePixmap(const QSize &logicalSize, qreal scale)
    {
        QPixmap pixmap(physicalSize(logicalSize, scale));
        pixmap.fill(Qt::transparent);
        pixmap.setDevicePixelRatio(scale);

        // Deliberately multicolor: a provider regression that recolors native
        // icons as masks is caught without relying on any installed theme.
        QPainter painter(&pixmap);
        const QRect left(0, 0, pixmap.width() / 2, pixmap.height());
        const QRect right(left.right() + 1, 0,
                          pixmap.width() - left.width(), pixmap.height());
        painter.fillRect(left, QColor(220, 42, 52));
        painter.fillRect(right, QColor(35, 112, 214));
        return pixmap;
    }

    std::shared_ptr<BackendRecord> m_record;
};

class RecordingBackend final : public F4IconProviderBackend
{
public:
    explicit RecordingBackend(std::shared_ptr<BackendRecord> record)
        : m_record(std::move(record))
    {
    }

    QIcon iconForName(const QString &name) const override
    {
        m_record->requestedName = name;
        ++m_record->namedRequests;
        return QIcon(new RecordingIconEngine(m_record));
    }

    QIcon iconForFile(const QString &localPath,
                      const QString &fileName,
                      bool directory) const override
    {
        m_record->localPath = localPath;
        m_record->fileName = fileName;
        m_record->directory = directory;
        ++m_record->fileRequests;
        return QIcon(new RecordingIconEngine(m_record));
    }

private:
    std::shared_ptr<BackendRecord> m_record;
};

class NullBackend final : public F4IconProviderBackend
{
public:
    QIcon iconForName(const QString &) const override { return {}; }
    QIcon iconForFile(const QString &, const QString &, bool) const override
    {
        return {};
    }
};

class PaddedArtworkBackend final : public F4IconProviderBackend
{
public:
    explicit PaddedArtworkBackend(const QImage &image)
        : icon(QPixmap::fromImage(image)) {}
    QIcon iconForName(const QString &) const override { return icon; }
    QIcon iconForFile(const QString &, const QString &, bool) const override
    { return icon; }
private:
    QIcon icon;
};

QImage renderTintedSvgReference(const QString &iconName,
                                int logicalSize,
                                const QSize &physicalSize,
                                const QColor &tint)
{
    const QUrl source = F4IconProvider::lucideSource(iconName, logicalSize);
    const QString resourcePath = QStringLiteral(":") + source.path();
    QSvgRenderer renderer(resourcePath);
    if (!renderer.isValid()) {
        return {};
    }

    QImage image(physicalSize, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter,
                    QRectF(QPointF(0, 0), QSizeF(physicalSize)));
    painter.end();

    for (int y = 0; y < image.height(); ++y) {
        auto *scanline = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int alpha = qAlpha(scanline[x]) * tint.alpha() / 255;
            scanline[x] = qRgba(tint.red() * alpha / 255,
                                tint.green() * alpha / 255,
                                tint.blue() * alpha / 255,
                                alpha);
        }
    }
    return image;
}

QString exactImageDifference(const QImage &actual, const QImage &expected)
{
    if (actual.size() != expected.size()) {
        return QStringLiteral("size %1x%2 != %3x%4")
            .arg(actual.width()).arg(actual.height())
            .arg(expected.width()).arg(expected.height());
    }

    const QImage actualArgb = actual.convertToFormat(
        QImage::Format_ARGB32_Premultiplied);
    const QImage expectedArgb = expected.convertToFormat(
        QImage::Format_ARGB32_Premultiplied);
    qsizetype mismatchCount = 0;
    QPoint firstMismatch(-1, -1);
    QRgb firstActual = 0;
    QRgb firstExpected = 0;
    for (int y = 0; y < actualArgb.height(); ++y) {
        const auto *actualLine = reinterpret_cast<const QRgb *>(
            actualArgb.constScanLine(y));
        const auto *expectedLine = reinterpret_cast<const QRgb *>(
            expectedArgb.constScanLine(y));
        for (int x = 0; x < actualArgb.width(); ++x) {
            if (actualLine[x] == expectedLine[x]) {
                continue;
            }
            if (mismatchCount == 0) {
                firstMismatch = QPoint(x, y);
                firstActual = actualLine[x];
                firstExpected = expectedLine[x];
            }
            ++mismatchCount;
        }
    }
    if (mismatchCount == 0) {
        return {};
    }
    return QStringLiteral(
        "%1 differing pixels; first at (%2,%3): actual #%4, expected #%5")
        .arg(mismatchCount)
        .arg(firstMismatch.x()).arg(firstMismatch.y())
        .arg(firstActual, 8, 16, QLatin1Char('0'))
        .arg(firstExpected, 8, 16, QLatin1Char('0'));
}
}

class F4IconProviderTests final : public QObject
{
    Q_OBJECT

private slots:
    void shellBitmapKeepsPixelsAndRejectsInvalidDimensions()
    {
        F4IconSet icons(QStringLiteral("test-icons"));
        F4MenuBitmapProvider provider;
        const auto render = [&](const QByteArray &bytes, QSize target = QSize(2, 1)) {
            const auto icon = QStringLiteral("shell-rgba:") + QString::fromLatin1(
                bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
            const QUrl url = icons.iconSource(icon, 15, 1.75);
            if (url.host() != F4MenuBitmapProvider::providerId())
                return QImage{};
            return provider.requestImage(F4IconProvider::routeId(url), nullptr, target);
        };
        for (auto theme : {F4IconSet::Lucide, F4IconSet::Zoin, F4IconSet::System}) {
            icons.setIconSet(theme);
            const auto pixels = QByteArray::fromHex("0201fa382aff00008080");
            const QImage raw = render(pixels);
            QCOMPARE(raw.size(), QSize(2, 1));
            QCOMPARE(raw.pixelColor(0, 0), QColor("#fa382a"));
            QCOMPARE(raw.pixelColor(1, 0), QColor(0, 0, 255, 128));
            const QImage scaled = render(pixels, QSize(26, 26));
            QCOMPARE(scaled.size(), QSize(26, 26));
            QCOMPARE(scaled.pixelColor(0, 0).alpha(), 0);
            QCOMPARE(scaled.pixelColor(0, 12), QColor("#fa382a"));
            QVERIFY(render(pixels.chopped(1)).isNull());
            QVERIFY(render(QByteArray::fromHex("0001")).isNull());
            QVERIFY(render(QByteArray::fromHex("4101") + QByteArray(65 * 4, 'x')).isNull());
        }
    }

    void previewUsesIndependentCatalogAndSharedPriority()
    {
        F4IconSet icons;
        icons.setName(QStringLiteral("zoin"));
        QVariantMap choice{{"kind","asset"},{"value","file"},{"overrideNative",true}};
        QVariantMap style{{"iconChoices",QVariantMap{{"lucide",choice}}}};
        const QVariantMap context{{"name","sample.txt"},{"isDir",false}};
        const auto rendered=icons.previewFileStyle(QStringLiteral("lucide"),style,context,24,1.75);
        QVERIFY(!rendered.value("icon").toString().isEmpty());
        QCOMPARE(icons.name(),QStringLiteral("zoin"));
        choice.insert("kind","none");
        style.insert("iconChoices",QVariantMap{{"lucide",choice}});
        const auto blank=icons.previewFileStyle(QStringLiteral("lucide"),style,context,24,1.75);
        QVERIFY(blank.value("icon").toString().isEmpty());
        QCOMPARE(icons.name(),QStringLiteral("zoin"));
        QVERIFY(icons.previewFileStyle(QString(),style,context,24,1.75).value("icon").toString().isEmpty());
        icons.setName(QStringLiteral("lucide"));
        const QVariantMap themeChoices{{"zoin",QVariantMap{{"kind","asset"},{"value","zip"}}},
                                      {"lucide",QVariantMap{{"kind","asset"},{"value","archive"}}}};
        const QVariantMap themeStyle{{"iconChoices",themeChoices}};
        const auto zoin = icons.previewFileStyle("zoin",themeStyle,context,24,1.75);
        QVERIFY(zoin.value("icon").toString().contains("/zoin/archives.svg"));
        const auto lucide = icons.previewFileStyle("lucide",themeStyle,context,24,1.75);
        QVERIFY(lucide.value("icon").toString() != zoin.value("icon").toString());
        QCOMPARE(icons.name(),QStringLiteral("lucide")); // Preview never changes the panel's theme.
    }
    void preparedFileIconsFitFinalPhysicalSlot();
    void preparedFileIconResourcesPreserveChromeOriginals();
    void requestsAlwaysRunOffTheGuiThread();
    void routeValuesRoundTripWithoutUrlAmbiguity();
    void routeValuesRejectNonCanonicalInput();
    void normalizationIsDeterministic();
    void lucideSourcesAndFileClassification();
    void lucideStrokeWidthFollowsMeasuredGallerySizes();
    void lucideStrokeWidthIsAppliedToRasterRoutes();
    void diskPluginBrandSourcesAndRasterRoutes();
    void largeLucideRouteRendersAVisibleDprAwareFallback();
    void chromeLucideRoutesRenderNamedResources();
    void lucideRoutesPreserveRequestedTint();
    void filledPlayRemainsSeparateFromOutline();
    void checkGlyphIsBoldAndOpticallyCentered();
    void lucideFramebufferMatchesDirectSvgRender();
    void iconSetPropertiesAndRevision();
    void diagnosticPatternIsOptInAndDprAware();
    void systemFileRoutePreservesMetadataAndColor();
    void systemNamedRoutePreservesName();
    void zeroRequestedSizeUsesLogicalFallback();
    void requestedPhysicalSizeOverridesStaleDevicePixelRatio();
    void nativePlatformFileIconSmoke();
    void markerDoesNotSuppressNativeIcon();
    void finderTagDotsKeepTheirColor();
    void nativeArtworkPreservesSourceResolution_data();
    void nativeArtworkPreservesSourceResolution();
    void nativeArtworkTrimsOnlyZeroAlpha_data();
    void nativeArtworkTrimsOnlyZeroAlpha();
    void zoinIconsAreBundledAndIndependent();
    void zoinArtworkHasTightNativeBounds();
    void zoinFolderSymlinkUsesHorizontalArrow();
    void zoinManifestReferencesBundledAssets();
    void zoinIsDefault();
    void zoinCatalogClassificationBudget();
    void renderingUsesLogicalSizeAndDevicePixelRatio_data();
    void renderingUsesLogicalSizeAndDevicePixelRatio();
};

void F4IconProviderTests::preparedFileIconsFitFinalPhysicalSlot()
{
    F4IconProvider provider;
    for (const QString &name : {QStringLiteral("folder"), QStringLiteral("folder-up"),
                               QStringLiteral("file")}) {
        QSize size;
        const QImage image = provider.requestImage(
            QStringLiteral("lucide/%1?size=160&dpr=1.75&fileArt=1&alignBottom=1")
                .arg(F4IconProvider::encodeRouteValue(name)),
            &size, QSize(280, 210));
        QVERIFY(!image.isNull());
        QRect ink;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y).alpha() > 0)
                    ink |= QRect(x, y, 1, 1);
            }
        }
        QCOMPARE(image.size(), QSize(280, 210));
        QVERIFY(qAbs(ink.height() - 210) <= 1);
        QCOMPARE(size, image.size());
        bool hasAntialiasing = false;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const int alpha = image.pixelColor(x, y).alpha();
                hasAntialiasing |= alpha > 0 && alpha < 255;
            }
        QVERIFY(hasAntialiasing);
    }
}

void F4IconProviderTests::preparedFileIconResourcesPreserveChromeOriginals()
{
    QFile manifest(":/F4QtHost/icons/files/names.txt");
    QVERIFY(manifest.open(QIODevice::ReadOnly));
    const auto names = QString::fromUtf8(manifest.readAll()).split(u'\n', Qt::SkipEmptyParts);
    F4IconProvider provider;
    F4IconSet icons;
    for (const QString &rawName : names) {
        const QString name = rawName.trimmed();
        // The shared factory can canonicalize an old artwork name to its
        // group alias. Chrome must still use the original (unprepared) SVG.
        const QUrl chromeSource = icons.iconSource(name, 16, 1);
        QVERIFY(chromeSource.toString().startsWith("qrc:/F4QtHost/icons/lucide/"));
        QFile original(":" + chromeSource.path());
        // The checkout and generated resources may use different line endings.
        QVERIFY2(original.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(chromeSource.toString()));
        const QByteArray originalSvg = original.readAll();
        for (int step = 1; step <= 8; ++step) {
            QFile prepared(QString(":/F4QtHost/icons/files/%1/%2.svg").arg(step).arg(name));
            QVERIFY2(prepared.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(prepared.fileName()));
            const QByteArray preparedSvg = prepared.readAll();
            QCOMPARE(preparedSvg.mid(preparedSvg.indexOf('>') + 1),
                     originalSvg.mid(originalSvg.indexOf('>') + 1));
            QSvgRenderer svg(preparedSvg);
            QVERIFY2(svg.isValid(), qPrintable(name));
            const QRectF viewBox = svg.viewBoxF();
            const QImage image = provider.requestImage(
                QString("lucide/%1?size=160&fileArt=1&strokeWidth=%2")
                    .arg(F4IconProvider::encodeRouteValue(name)).arg(step / 2.0),
                nullptr, QSize(280, 280));
            QVERIFY(!image.isNull());
            QRect ink;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y).alpha() > 0)
                        ink |= QRect(x, y, 1, 1);
            QVERIFY2(ink.width() >= 279 || ink.height() >= 279, qPrintable(name));
            const qreal expectedRatio = viewBox.width() / viewBox.height();
            QVERIFY2(qAbs(qreal(ink.width()) / ink.height() - expectedRatio) < 0.03,
                     qPrintable(QString("%1 stroke=%2 viewBox=%3x%4 ink=%5x%6")
                        .arg(name).arg(step / 2.0).arg(viewBox.width()).arg(viewBox.height())
                        .arg(ink.width()).arg(ink.height())));
        }
    }
}

void F4IconProviderTests::requestsAlwaysRunOffTheGuiThread()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    QVERIFY(provider.flags().testFlag(
        QQmlImageProviderBase::ForceAsynchronousImageLoading));
}

void F4IconProviderTests::routeValuesRoundTripWithoutUrlAmbiguity()
{
    const QStringList values{
        QString(),
        QStringLiteral("-"),
        QStringLiteral("/tmp/a file#with?delimiters&more.png"),
        QStringLiteral("C:\\Users\\A B\\иконка 🖥️.txt"),
        QStringLiteral("//server/share/folder/.."),
    };

    for (const QString &value : values) {
        const QString encoded = F4IconProvider::encodeRouteValue(value);
        QVERIFY2(!encoded.contains(u'/'), qPrintable(encoded));
        QVERIFY2(!encoded.contains(u'+'), qPrintable(encoded));
        QVERIFY2(!encoded.contains(u'='), qPrintable(encoded));

        bool ok = false;
        QCOMPARE(F4IconProvider::decodeRouteValue(encoded, &ok), value);
        QVERIFY(ok);
    }
}

void F4IconProviderTests::routeValuesRejectNonCanonicalInput()
{
    const QStringList invalid{
        QString(),
        QStringLiteral("a"),
        QStringLiteral("Zg=="),
        QStringLiteral("Zg%3D%3D"),
        QStringLiteral("not/a/token"),
        QStringLiteral("_w"), // invalid UTF-8
    };
    for (const QString &encoded : invalid) {
        bool ok = true;
        QCOMPARE(F4IconProvider::decodeRouteValue(encoded, &ok), QString());
        QVERIFY2(!ok, qPrintable(encoded));
    }
}

void F4IconProviderTests::normalizationIsDeterministic()
{
    QCOMPARE(F4IconProvider::normalizedLogicalSize(-20), 1);
    QCOMPARE(F4IconProvider::normalizedLogicalSize(24), 24);
    QCOMPARE(F4IconProvider::normalizedLogicalSize(9000), 1024);

    QCOMPARE(F4IconProvider::normalizedDevicePixelRatio(0), 1.0);
    QCOMPARE(F4IconProvider::normalizedDevicePixelRatio(
                 std::numeric_limits<qreal>::quiet_NaN()), 1.0);
    QCOMPARE(F4IconProvider::normalizedDevicePixelRatio(0.25), 0.5);
    QCOMPARE(F4IconProvider::normalizedDevicePixelRatio(1.25), 1.25);
    QCOMPARE(F4IconProvider::normalizedDevicePixelRatio(99), 8.0);
    QCOMPARE(F4IconProvider::physicalSize(17, 1.25), QSize(21, 21));

    QCOMPARE(F4IconProvider::normalizedIconName(u" terminal.svg "),
             QStringLiteral("square-terminal"));
    QCOMPARE(F4IconProvider::normalizedIconName(u"FOLDER_KANBAN"),
             QStringLiteral("folder-kanban"));
    QCOMPARE(F4IconProvider::normalizedIconName(u"not-an-icon"),
             QStringLiteral("file"));

    QCOMPARE(F4IconSet::normalizedSetName(u" SYSTEM "),
             QStringLiteral("system"));
    QCOMPARE(F4IconSet::normalizedSetName(u"native"),
             QStringLiteral("lucide"));

    F4IconSet validProvider(QStringLiteral(" My_Icons "));
    QCOMPARE(validProvider.providerId(), QStringLiteral("my_icons"));
    F4IconSet invalidProvider(QStringLiteral("contains/a/slash"));
    QCOMPARE(invalidProvider.providerId(), F4IconSet::defaultProviderId());
}

void F4IconProviderTests::lucideSourcesAndFileClassification()
{
    for (const QString &name : {QStringLiteral("smartphone"), QStringLiteral("tablet"),
                                QStringLiteral("arrow-right"), QStringLiteral("arrow-left"),
                                QStringLiteral("arrow-right-from-line"), QStringLiteral("arrow-left-from-line")}) {
        QCOMPARE(F4IconProvider::normalizedIconName(name), name);
        F4IconProvider provider(std::make_unique<NullBackend>());
        F4IconSet icons(QStringLiteral("test-icons"));
        const QUrl route = icons.rasterizedLucideSource(name, 16, 1.75, QColor(Qt::white));
        const QImage actual = provider.requestImage(F4IconProvider::routeId(route), nullptr, {});
        QCOMPARE(actual.size(), QSize(28, 28));
        const QImage expected = renderTintedSvgReference(name, 16, QSize(28, 28), QColor(Qt::white));
        QVERIFY2(exactImageDifference(actual, expected).isEmpty(), qPrintable(name));
    }
    QCOMPARE(F4IconProvider::lucideFileIconName(u"anything", true),
             QStringLiteral("folder"));
    QCOMPARE(F4IconProvider::lucideFileIconName(u"..", true),
             QStringLiteral("folder-up"));
    QCOMPARE(F4IconProvider::lucideFileIconName(u"photo.JPEG", false),
             QStringLiteral("file"));
    QCOMPARE(F4IconProvider::lucideFileIconName(u"source.QML", false),
             QStringLiteral("file"));
    QCOMPARE(F4IconProvider::lucideFileIconName(u"manual.pdf", false),
             QStringLiteral("file"));
    QCOMPARE(F4IconProvider::lucideFileIconName(u"unknown.bin", false),
             QStringLiteral("file"));
    QCOMPARE(F4IconProvider::lucideFileIconName(u"photos.ZIP", false),
             QStringLiteral("file"));
    for (const auto name : {u"app.EXE", u"tool.com", u"build.cmd", u"start.bat",
                           u"app.AppImage", u"setup.run", u"script.ps1", u"script.sh"}) {
        QCOMPARE(F4IconProvider::lucideFileIconName(name, false),
                 QStringLiteral("file"));
    }
    for (const auto name : {u"file-archive", u"file-terminal"}) {
        QCOMPARE(F4IconProvider::normalizedIconName(name), QString(name));
        for (int size : {20, 128}) {
            const QUrl source = F4IconProvider::lucideSource(name, size);
            QSvgRenderer renderer(QStringLiteral(":") + source.path());
            QVERIFY(renderer.isValid());
        }
    }

    QCOMPARE(F4IconProvider::lucideSource(u"folder", 16).toString(),
             QStringLiteral("qrc:/F4QtHost/icons/lucide/folder.svg"));
    QCOMPARE(F4IconProvider::lucideSource(u"folder", 128).toString(),
             QStringLiteral("qrc:/F4QtHost/icons/lucide-gallery/folder.svg"));

    F4IconSet icons;
    QCOMPARE(icons.iconSource(QStringLiteral("terminal"), 20, 2.0).toString(),
             QStringLiteral("qrc:/F4QtHost/icons/lucide/square-terminal.svg"));
    icons.setName("lucide");
    const QUrl gallerySource = icons.fileIconSource(
        QString(), QStringLiteral("a.zip"), false, 64, 2.0);
    QCOMPARE(gallerySource.scheme(), QStringLiteral("image"));
    QCOMPARE(gallerySource.host(), F4IconSet::defaultProviderId());
    QVERIFY(gallerySource.path().startsWith(QStringLiteral("/lucide/")));
    // A Lucide category icon depends only on its route, size, DPR and palette
    // revision. Per-file mtimes used to make every identical folder icon a
    // unique texture and defeated the Qt Quick image cache.
    const QUrl versionedGallerySource = icons.fileIconSource(
        QStringLiteral("/tmp/folder"), QStringLiteral("folder"), true,
        128, 2.0, 123456);
    const QUrlQuery galleryQuery(versionedGallerySource);
    QVERIFY(!galleryQuery.hasQueryItem(QStringLiteral("version")));
}

void F4IconProviderTests::lucideStrokeWidthFollowsMeasuredGallerySizes()
{
    // Details uses a fixed 16-DIP icon. Default Masonry uses
    // (150-DIP density - 8-DIP spacing) * 0.55 = 78.1 DIPs before the
    // physical-pixel snap in GalleryEntryDelegateBase::snapIconExtent().
    QCOMPARE(F4IconProvider::lucideStrokeWidth(16.0), qreal(2.0));
    QCOMPARE(F4IconProvider::lucideStrokeWidth(78.1), qreal(1.0));
    QCOMPARE(F4IconProvider::lucideStrokeWidth(47.0), qreal(1.5));
    QCOMPARE(F4IconProvider::lucideStrokeWidth(1.0), qreal(2.0));
    QCOMPARE(F4IconProvider::lucideStrokeWidth(200.0), qreal(1.0));
    QCOMPARE(F4IconProvider::lucideStrokeWidth(
                 std::numeric_limits<qreal>::quiet_NaN()), qreal(2.0));

    F4IconSet icons(QStringLiteral("test-icons"));
    QCOMPARE(icons.lucideStrokeWidth(16.0), qreal(2.0));
    QCOMPARE(icons.lucideStrokeWidth(47.0), qreal(1.5));
    QCOMPARE(icons.lucideStrokeWidth(78.1), qreal(1.0));
}

void F4IconProviderTests::lucideStrokeWidthIsAppliedToRasterRoutes()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    const QColor tint(QStringLiteral("#4e9bd4"));
    const QUrl fixed = icons.rasterizedLucideSource(
        QStringLiteral("folder"), 40, 1.0, tint);
    const QUrl dynamic = icons.rasterizedLucideSource(
        QStringLiteral("folder"), 40, 1.0, tint, 1.5);

    QCOMPARE(QUrlQuery(dynamic).queryItemValue(
                 QStringLiteral("strokeWidth")), QStringLiteral("1.5"));
    const QImage fixedImage = provider.requestImage(
        F4IconProvider::routeId(fixed), nullptr, {});
    const QImage dynamicImage = provider.requestImage(
        F4IconProvider::routeId(dynamic), nullptr, {});
    QVERIFY(!fixedImage.isNull());
    QVERIFY(!dynamicImage.isNull());
    QVERIFY2(!exactImageDifference(fixedImage, dynamicImage).isEmpty(),
             "a dynamic stroke route must not render the fixed-width SVG");
}

void F4IconProviderTests::diskPluginBrandSourcesAndRasterRoutes()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    const QColor tint(QStringLiteral("#4e9bd4"));
    constexpr int logicalSize = 16;
    constexpr qreal devicePixelRatio = 1.25;
    const QSize physicalSize = F4IconProvider::physicalSize(
        logicalSize, devicePixelRatio);
    const struct {
        QString name;
        QString source;
    } iconsToVerify[] = {
        {QStringLiteral("android-logo"),
         QStringLiteral("qrc:/F4QtHost/icons/streamline/android-logo.svg")},
        {QStringLiteral("apple-logo"),
         QStringLiteral("qrc:/F4QtHost/icons/streamline/apple-logo.svg")},
        {QStringLiteral("microsoft-windows-logo"),
         QStringLiteral("qrc:/F4QtHost/icons/streamline/microsoft-windows-logo.svg")},
    };

    for (const auto &icon : iconsToVerify) {
        QCOMPARE(F4IconProvider::normalizedIconName(icon.name), icon.name);
        QCOMPARE(F4IconProvider::lucideSource(icon.name, logicalSize).toString(),
                 icon.source);
        QCOMPARE(icons.iconSource(icon.name, logicalSize, devicePixelRatio).toString(),
                 icon.source);

        const QUrl rasterized = icons.rasterizedLucideSource(
            icon.name, logicalSize, devicePixelRatio, tint);
        const QImage actual = provider.requestImage(
            F4IconProvider::routeId(rasterized), nullptr, {});
        const QImage expected = renderTintedSvgReference(
            icon.name, logicalSize, physicalSize, tint);
        QVERIFY2(!actual.isNull(), qPrintable(icon.name));
        QVERIFY2(exactImageDifference(actual, expected).isEmpty(),
                 qPrintable(exactImageDifference(actual, expected)));
    }

    icons.setIconSet(F4IconSet::System);
    for (const auto &icon : iconsToVerify) {
        QCOMPARE(icons.iconSource(icon.name, logicalSize, devicePixelRatio).toString(),
                 icon.source);
    }
}

void F4IconProviderTests::largeLucideRouteRendersAVisibleDprAwareFallback()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setName("lucide");
    const QUrl source = icons.fileIconSource(
        QString(), QStringLiteral("archive.zip"), false, 128, 2.0);

    const QImage image = provider.requestImage(
        F4IconProvider::routeId(source), nullptr, {});
    QCOMPARE(image.size(), QSize(256, 256));

    QColor stroke;
    bool foundStroke = false;
    for (int y = 0; y < image.height() && !foundStroke; ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.alpha() > 192) {
                stroke = pixel;
                foundStroke = true;
                break;
            }
        }
    }
    QVERIFY(foundStroke);
    QVERIFY2(qGray(stroke.rgb()) >= 90,
             qPrintable(QStringLiteral("fallback stroke was too dark: %1")
                            .arg(stroke.name(QColor::HexArgb))));
}

void F4IconProviderTests::chromeLucideRoutesRenderNamedResources()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    const QColor tint(QStringLiteral("#4e9bd4"));
    const QStringList names{
        QStringLiteral("archive-restore"),
        QStringLiteral("cloud-download"),
        QStringLiteral("cloud-sync"),
        QStringLiteral("cloud-upload"),
        QStringLiteral("file-output"),
        QStringLiteral("monitor-cog"),
        QStringLiteral("package-check"),
        QStringLiteral("package-open"),
        QStringLiteral("package-plus"),
        QStringLiteral("replace"),
        QStringLiteral("save-pen"),
        QStringLiteral("arrow-down"),
        QStringLiteral("arrow-left"),
        QStringLiteral("arrow-down-a-z"),
        QStringLiteral("arrow-down-wide-narrow"),
        QStringLiteral("arrow-up"),
        QStringLiteral("binary"),
        QStringLiteral("check"),
        QStringLiteral("chevron-down"),
        QStringLiteral("chevron-up"),
        QStringLiteral("chevron-right"),
        QStringLiteral("slash"),
        QStringLiteral("circle-question-mark"),
        QStringLiteral("clock-3"),
        QStringLiteral("cloud"),
        QStringLiteral("columns-2"),
        QStringLiteral("columns-3"),
        QStringLiteral("copy"),
        QStringLiteral("eye"),
        QStringLiteral("file-pen-line"),
        QStringLiteral("file-plus"),
        QStringLiteral("file-type"),
        QStringLiteral("flask-conical"),
        QStringLiteral("folder-clock"),
        QStringLiteral("folder-input"),
        QStringLiteral("folder-plus"),
        QStringLiteral("folder-root"),
        QStringLiteral("git-fork"),
        QStringLiteral("grid-3x3"),
        QStringLiteral("hard-drive"),
        QStringLiteral("house"),
        QStringLiteral("images"),
        QStringLiteral("languages"),
        QStringLiteral("layout-dashboard"),
        QStringLiteral("list"),
        QStringLiteral("list-checks"),
        QStringLiteral("list-restart"),
        QStringLiteral("locate-fixed"),
        QStringLiteral("log-out"),
        QStringLiteral("maximize-2"),
        QStringLiteral("menu"),
        QStringLiteral("monitor"),
        QStringLiteral("network"),
        QStringLiteral("panel-left"),
        QStringLiteral("panel-right"),
        QStringLiteral("panels-top-left"),
        QStringLiteral("repeat"),
        QStringLiteral("pause"),
        QStringLiteral("pencil"),
        QStringLiteral("plug"),
        QStringLiteral("plus"),
        QStringLiteral("play"),
        QStringLiteral("play-filled"),
        QStringLiteral("space"),
        QStringLiteral("sparkles"),
        QStringLiteral("text-wrap"),
        QStringLiteral("volume-2"),
        QStringLiteral("volume-x"),
        QStringLiteral("x"),
    };

    for (const QString &name : names) {
        QCOMPARE(F4IconProvider::normalizedIconName(name), name);
        const QUrl source = icons.rasterizedLucideSource(
            name, 16, 1.25, tint);
        QCOMPARE(source.scheme(), QStringLiteral("image"));
        QCOMPARE(source.host(), QStringLiteral("test-icons"));
        QCOMPARE(QColor(QUrlQuery(source).queryItemValue(
                     QStringLiteral("color"))), tint);

        QSize reportedSize;
        const QImage image = provider.requestImage(
            F4IconProvider::routeId(source), &reportedSize, {});
        QVERIFY2(!image.isNull(), qPrintable(name));
        QCOMPARE(image.size(), QSize(20, 20));
        QCOMPARE(reportedSize, image.size());

        bool hasVisiblePixel = false;
        for (int y = 0; y < image.height() && !hasVisiblePixel; ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y).alpha() > 0) {
                    hasVisiblePixel = true;
                    break;
                }
            }
        }
        QVERIFY2(hasVisiblePixel, qPrintable(name));
    }
}

void F4IconProviderTests::lucideRoutesPreserveRequestedTint()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    const QColor blue(QStringLiteral("#287fd1"));
    const QColor amber(QStringLiteral("#e0a323"));

    const QUrl blueSource = icons.rasterizedLucideSource(
        QStringLiteral("folder"), 18, 1.75, blue);
    const QUrl amberSource = icons.rasterizedLucideSource(
        QStringLiteral("folder"), 18, 1.75, amber);
    QVERIFY(blueSource != amberSource);
    QCOMPARE(QColor(QUrlQuery(blueSource).queryItemValue(
                 QStringLiteral("color"))), blue);
    QCOMPARE(QColor(QUrlQuery(amberSource).queryItemValue(
                 QStringLiteral("color"))), amber);

    const QSize physicalSize = F4IconProvider::physicalSize(18, 1.75);
    const QImage blueImage = provider.requestImage(
        F4IconProvider::routeId(blueSource), nullptr, {});
    const QImage amberImage = provider.requestImage(
        F4IconProvider::routeId(amberSource), nullptr, {});
    const QImage expectedBlue = renderTintedSvgReference(
        QStringLiteral("folder"), 18, physicalSize, blue);
    const QImage expectedAmber = renderTintedSvgReference(
        QStringLiteral("folder"), 18, physicalSize, amber);

    QVERIFY2(exactImageDifference(blueImage, expectedBlue).isEmpty(),
             qPrintable(exactImageDifference(blueImage, expectedBlue)));
    QVERIFY2(exactImageDifference(amberImage, expectedAmber).isEmpty(),
             qPrintable(exactImageDifference(amberImage, expectedAmber)));
    QVERIFY(!exactImageDifference(blueImage, amberImage).isEmpty());
}

void F4IconProviderTests::checkGlyphIsBoldAndOpticallyCentered()
{
    QFile source(QStringLiteral(":/F4QtHost/icons/lucide/check.svg"));
    QVERIFY(source.open(QIODevice::ReadOnly));
    const QByteArray svg = source.readAll();
    QVERIFY(svg.contains("stroke-width=\"3\""));
    QVERIFY(svg.contains("M20 7 9 18l-5-5"));
    QVERIFY(svg.contains("shape-rendering=\"crispEdges\""));

    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    const QUrl route = icons.rasterizedLucideSource(
        QStringLiteral("check"), 12, 1.75, QColor(Qt::white));
    const QImage image = provider.requestImage(
        F4IconProvider::routeId(route), nullptr, {});
    QCOMPARE(image.size(), QSize(21, 21));

    int top = image.height();
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, y).alpha() < 16) {
                continue;
            }
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    QVERIFY(bottom >= top);
    const int doubledGlyphCenter = top + bottom;
    const int doubledImageCenter = image.height() - 1;
    QVERIFY2(std::abs(doubledGlyphCenter - doubledImageCenter) <= 1,
             qPrintable(QStringLiteral(
                 "check glyph vertical bounds %1..%2 are not centered in %3 px")
                            .arg(top).arg(bottom).arg(image.height())));
}

void F4IconProviderTests::lucideFramebufferMatchesDirectSvgRender()
{
    constexpr int iconPosition = 8;
    const QColor background(16, 32, 48);
    const QColor tint(41, 178, 96);

    QQuickView view;
    view.setColor(background);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(64, 64);
    view.engine()->addImageProvider(
        QStringLiteral("test-icons"),
        new F4IconProvider(std::make_unique<NullBackend>()));

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 64
            height: 64
            Image {
                objectName: "testedIcon"
                x: 8
                y: 8
                width: 16
                height: 16
                smooth: false
                cache: false
            }
        }
    )QML", QUrl(QStringLiteral("inline:IconFramebufferProbe.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading,
                             5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:IconFramebufferProbe.qml")),
                    &component, rootObject);

    QObject *icon = rootObject->findChild<QObject *>(
        QStringLiteral("testedIcon"));
    QVERIFY(icon);
    view.show();
    QTRY_VERIFY_WITH_TIMEOUT(view.isExposed(), 5000);

    const qreal dpr = view.devicePixelRatio();
    if (dpr <= 1.0 || qFuzzyCompare(dpr, qRound(dpr))) {
        QSKIP(qPrintable(QStringLiteral(
            "fractional-DPR invocation required, got %1").arg(dpr)));
    }

    F4IconSet icons(QStringLiteral("test-icons"));
    F4IconProvider directProvider(std::make_unique<NullBackend>());
    const QPoint physicalOrigin(qRound(iconPosition * dpr),
                                qRound(iconPosition * dpr));
    const qreal snappedPosition = physicalOrigin.x() / dpr;
    icon->setProperty("x", snappedPosition);
    icon->setProperty("y", snappedPosition);

    const QList<QPair<QString, int>> cases{
        {QStringLiteral("repeat"), 18},
        {QStringLiteral("check"), 12},
        {QStringLiteral("chevron-right"), 12},
        {QStringLiteral("slash"), 12},
        {QStringLiteral("chevron-down"), 11},
        {QStringLiteral("chevron-up"), 11},
        {QStringLiteral("arrow-up"), 14},
        {QStringLiteral("columns-2"), 16},
        {QStringLiteral("hard-drive"), 16},
    };
    for (const auto &[iconName, logicalIconSize] : cases) {
        const QSize physicalIconSize = F4IconProvider::physicalSize(
            logicalIconSize, dpr);
        const qreal snappedLogicalSize = physicalIconSize.width() / dpr;
        icon->setProperty("width", snappedLogicalSize);
        icon->setProperty("height", snappedLogicalSize);
        icon->setProperty("sourceSize",
                          QSize(logicalIconSize, logicalIconSize));
        icon->setProperty("source", QUrl());
        QCoreApplication::processEvents();

        const QUrl source = icons.rasterizedLucideSource(
            iconName, logicalIconSize, dpr, tint);
        icon->setProperty("source", source);
        QTRY_COMPARE_WITH_TIMEOUT(icon->property("status").toInt(), 1, 5000);

        const QImage providerImage = directProvider.requestImage(
            F4IconProvider::routeId(source), nullptr, {});
        const QImage directSvg = renderTintedSvgReference(
            iconName, logicalIconSize, physicalIconSize, tint);
        QVERIFY2(!providerImage.isNull(), qPrintable(iconName));
        QVERIFY2(!directSvg.isNull(), qPrintable(iconName));
        const QString providerDifference = exactImageDifference(providerImage,
                                                                 directSvg);
        QVERIFY2(providerDifference.isEmpty(),
                 qPrintable(iconName + QStringLiteral(": ")
                            + providerDifference));

        view.requestUpdate();
        QImage framebuffer;
        QTRY_VERIFY_WITH_TIMEOUT(
            !(framebuffer = view.grabWindow()).isNull(), 5000);
        QCOMPARE(framebuffer.size(),
                 QSize(qRound(view.width() * dpr),
                       qRound(view.height() * dpr)));

        const QRect physicalRect(physicalOrigin, physicalIconSize);
        QVERIFY(QRect(QPoint(), framebuffer.size()).contains(physicalRect));
        const QImage actual = framebuffer.copy(physicalRect);

        QImage expected(physicalIconSize,
                        QImage::Format_ARGB32_Premultiplied);
        expected.fill(background);
        QPainter expectedPainter(&expected);
        expectedPainter.drawImage(QPoint(), directSvg);
        expectedPainter.end();

        const QString framebufferDifference = exactImageDifference(actual,
                                                                    expected);
        if (!framebufferDifference.isEmpty()) {
            const QString prefix = QDir::tempPath()
                + QStringLiteral("/f4-icon-framebuffer-")
                + QGuiApplication::platformName()
                + u'-' + iconName + u'-'
                + QString::number(logicalIconSize);
            actual.save(prefix + QStringLiteral("-actual.png"));
            expected.save(prefix + QStringLiteral("-expected.png"));
        }
        QVERIFY2(framebufferDifference.isEmpty(),
                 qPrintable(iconName + QStringLiteral(": ")
                            + framebufferDifference));
    }
}

void F4IconProviderTests::iconSetPropertiesAndRevision()
{
    F4IconSet icons(QStringLiteral("test-icons"));
    QSignalSpy setSpy(&icons, &F4IconSet::iconSetChanged);
    QSignalSpy revisionSpy(&icons, &F4IconSet::revisionChanged);

    QCOMPARE(icons.iconSet(), F4IconSet::Zoin);
    QCOMPARE(icons.name(), QStringLiteral("zoin"));
    QVERIFY(!icons.system());
    QVERIFY(icons.fileIconsAreFullColor());
    QCOMPARE(icons.revision(), qulonglong(1));

    icons.setName(QStringLiteral("SyStEm"));
    QCOMPARE(icons.iconSet(), F4IconSet::System);
    QCOMPARE(icons.name(), QStringLiteral("system"));
    QVERIFY(icons.system());
    QVERIFY(icons.fileIconsAreFullColor());
    QCOMPARE(icons.revision(), qulonglong(2));
    QCOMPARE(setSpy.count(), 1);
    QCOMPARE(revisionSpy.count(), 1);

    icons.setName(QStringLiteral("system"));
    QCOMPARE(setSpy.count(), 1);
    QCOMPARE(revisionSpy.count(), 1);

    icons.refresh();
    QCOMPARE(icons.revision(), qulonglong(3));
    QCOMPARE(revisionSpy.count(), 2);

    const qulonglong revisionBeforeThemeChange = icons.revision();
    QEvent themeChange(QEvent::ThemeChange);
    QCoreApplication::sendEvent(qGuiApp, &themeChange);
    QVERIFY(icons.revision() > revisionBeforeThemeChange);
    QVERIFY(revisionSpy.count() >= 3);

    const QUrl url = icons.fileIconSource(
        QStringLiteral("/tmp/archive.zip"), QStringLiteral("archive.zip"),
        false, 20, 1.25, 77);
    QCOMPARE(url.scheme(), QStringLiteral("image"));
    QCOMPARE(url.host(), QStringLiteral("test-icons"));
    const QUrlQuery query(url);
    QCOMPARE(query.queryItemValue(QStringLiteral("size")), QStringLiteral("20"));
    QCOMPARE(query.queryItemValue(QStringLiteral("dpr")), QStringLiteral("1.25"));
    QCOMPARE(query.queryItemValue(QStringLiteral("revision")),
             QString::number(icons.revision()));
    QCOMPARE(query.queryItemValue(QStringLiteral("version")), QStringLiteral("77"));
    QCOMPARE(query.queryItemValue(QStringLiteral("fallback")),
             QStringLiteral("file")); // Native never activates Lucide classification rules.
}

void F4IconProviderTests::diagnosticPatternIsOptInAndDprAware()
{
    const auto record = std::make_shared<BackendRecord>();
    F4IconProvider provider(std::make_unique<RecordingBackend>(record), true);
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);

    const QUrl source = icons.iconSource(QStringLiteral("folder"), 20, 1.25);
    QSize reportedSize;
    const QImage image = provider.requestImage(
        F4IconProvider::routeId(source), &reportedSize, {});

    QCOMPARE(image.size(), QSize(25, 25));
    QCOMPARE(image.devicePixelRatio(), qreal(1.25));
    QCOMPARE(reportedSize, QSize(20, 20));
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::black));
    QCOMPARE(image.pixelColor(image.width() - 1, image.height() - 1),
             QColor(Qt::black));
    QCOMPARE(image.pixelColor(1, 1), QColor(Qt::white));
    QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2),
             QColor(Qt::white));
    QCOMPARE(record->namedRequests, 0);
    QCOMPARE(record->fileRequests, 0);
}

void F4IconProviderTests::systemFileRoutePreservesMetadataAndColor()
{
    const auto record = std::make_shared<BackendRecord>();
    F4IconProvider provider(std::make_unique<RecordingBackend>(record));
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);

    const QString path = QStringLiteral("/tmp/A file #?/фото.png");
    const QString name = QStringLiteral("фото #1.png");
    const QUrl source = icons.fileIconSource(path, name, false, 20, 1.25, 9);

    QSize reportedSize;
    const QImage image = provider.requestImage(
        F4IconProvider::routeId(source), &reportedSize, {});
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(25, 25));
    QCOMPARE(reportedSize, image.size());
    QCOMPARE(record->fileRequests, 1);
    QCOMPARE(record->namedRequests, 0);
    QCOMPARE(record->localPath, path);
    QCOMPARE(record->fileName, name);
    QVERIFY(!record->directory);

    // A true native icon must retain independent color channels.
    QCOMPARE(image.pixelColor(2, image.height() / 2), QColor(220, 42, 52));
    QCOMPARE(image.pixelColor(image.width() - 2, image.height() / 2),
             QColor(35, 112, 214));
}

void F4IconProviderTests::systemNamedRoutePreservesName()
{
    const auto record = std::make_shared<BackendRecord>();
    F4IconProvider provider(std::make_unique<RecordingBackend>(record));
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);

    const QUrl source = icons.iconSource(QStringLiteral("terminal.svg"), 18, 2);
    const QImage image = provider.requestImage(F4IconProvider::routeId(source),
                                               nullptr, {});
    QVERIFY(!image.isNull());
    QCOMPARE(record->namedRequests, 1);
    QCOMPARE(record->fileRequests, 0);
    QCOMPARE(record->requestedName, QStringLiteral("square-terminal"));
}

void F4IconProviderTests::filledPlayRemainsSeparateFromOutline()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    const auto render = [&](const QString &name) {
        return provider.requestImage(F4IconProvider::routeId(
            icons.rasterizedLucideSource(name, 32, 1.75, Qt::white)),
            nullptr, QSize(56, 56));
    };
    const QImage outline = render(QStringLiteral("play"));
    const QImage filled = render(QStringLiteral("play-filled"));
    QVERIFY(!outline.isNull());
    QVERIFY(!filled.isNull());
    QCOMPARE(outline.size(), QSize(56, 56));
    QCOMPARE(filled.size(), outline.size());
    QCOMPARE(outline.pixelColor(28, 28).alpha(), 0);
    QCOMPARE(filled.pixelColor(28, 28), QColor(Qt::white));
}

void F4IconProviderTests::zeroRequestedSizeUsesLogicalFallback()
{
    F4IconProvider provider(std::make_unique<NullBackend>());
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::Lucide);

    const QUrl source = icons.rasterizedLucideSource(
        QStringLiteral("folder"), 20, 1.25, QColor(Qt::white));
    QSize reportedSize;
    const QImage image = provider.requestImage(
        F4IconProvider::routeId(source), &reportedSize, QSize(0, 0));

    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(25, 25));
    QCOMPARE(reportedSize, image.size());
}

void F4IconProviderTests::requestedPhysicalSizeOverridesStaleDevicePixelRatio()
{
    const auto record = std::make_shared<BackendRecord>();
    F4IconProvider provider(std::make_unique<RecordingBackend>(record));
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);

    // The URL can have been created while the window was on a 1x screen.
    // A later 32px texture request for a 16-DIP icon must select the 2x
    // representation instead of scaling a stale 1x native pixmap.
    const QUrl source = icons.iconSource(QStringLiteral("folder"), 16, 1.0);
    const QImage image = provider.requestImage(
        F4IconProvider::routeId(source), nullptr, QSize(32, 32));

    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(32, 32));
    QCOMPARE(record->renderedLogicalSize, QSize(16, 16));
    QCOMPARE(record->renderedDevicePixelRatio, qreal(2));
}

void F4IconProviderTests::zoinArtworkHasTightNativeBounds()
{
    const QDir directory(QStringLiteral(":/F4QtHost/icons/zoin"));
    const QStringList names = directory.entryList({"*.svg"}, QDir::Files);
    QVERIFY(!names.isEmpty());
    for (const QString &name : names) {
        QSvgRenderer svg(directory.filePath(name));
        QVERIFY2(svg.isValid(), qPrintable(name));
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString source = QString::fromUtf8(file.readAll());
        const auto width = QRegularExpression(R"svg(\bwidth="([^"]+)")svg").match(source);
        const auto height = QRegularExpression(R"svg(\bheight="([^"]+)")svg").match(source);
        QVERIFY(width.hasMatch() && height.hasMatch());
        QCOMPARE(width.captured(1).toDouble(), svg.viewBoxF().width());
        QCOMPARE(height.captured(1).toDouble(), svg.viewBoxF().height());
        QImage image(512, 512, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        svg.render(&painter);
        painter.end();
        QRect ink;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y).alpha() > 0)
                    ink |= QRect(x, y, 1, 1);
        QVERIFY2(std::min(ink.width(), ink.height()) >= 510,
                 qPrintable(QString("%1: artwork only %2x%3 inside 512x512")
                     .arg(name).arg(ink.width()).arg(ink.height())));
        QVERIFY2(qAbs(ink.left() - (511 - ink.right())) <= 2, qPrintable(name));
        QVERIFY2(qAbs(ink.top() - (511 - ink.bottom())) <= 2, qPrintable(name));
    }
}

void F4IconProviderTests::zoinFolderSymlinkUsesHorizontalArrow()
{
    F4IconSet icons;
    icons.setName("zoin");
    const QVariantMap choice{{"kind", "asset"}, {"value", "folder-symlink"}};
    const QVariantMap style{{"iconChoices", QVariantMap{{"zoin", choice}}}};
    const QVariantMap context{{"name", "Folder"}, {"isDir", true}};
    const auto resolved = icons.previewFileStyle("zoin", style, context, 20, 1.75);
    const auto url = resolved.value("icon").toUrl();
    QCOMPARE(url, QUrl("qrc:/F4QtHost/icons/zoin/folder-symlink.svg"));
    QSvgRenderer svg(":" + url.path());
    QVERIFY(svg.isValid());
    // At 175%, the arrow is cut out of the opaque front of a 35 x 28 px folder.
    QImage image(35, 28, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    svg.render(&painter);
    painter.end();
    QCOMPARE(image.pixelColor(5, 17), QColor("#f79f57"));
    QVERIFY(image.pixelColor(14, 17).alpha() < 180);  // Shaft
    QVERIFY(image.pixelColor(22, 17).alpha() < 180);  // Tip on the right
    QVERIFY(image.pixelColor(18, 13).alpha() < 200);  // Upper diagonal
    QVERIFY(image.pixelColor(18, 21).alpha() < 200);  // Lower diagonal
    QCOMPARE(image.pixelColor(14, 13).alpha(), 255);
    QCOMPARE(image.pixelColor(14, 21).alpha(), 255);
}

void F4IconProviderTests::zoinIconsAreBundledAndIndependent()
{
    F4IconSet icons;
    icons.setName("lucide");
    const QUrl lucideFolder = icons.fileIconSource("/test", "test", true, 64, 2);
    const QUrl menuFolder = icons.iconSource("folder", 16, 1);
    icons.setName(" ZoIn ");
    QCOMPARE(icons.name(), QStringLiteral("zoin"));
    QCOMPARE(F4IconSet::normalizedSetName(u" CoDeX "), QStringLiteral("zoin"));
    icons.setName("lucide");
    icons.setName("codex");
    QCOMPARE(icons.name(), QStringLiteral("zoin"));
    QVERIFY(icons.fileIconsAreFullColor());
    QVERIFY(!icons.system());
    auto source = [&](const QString &name, bool directory = false) {
        return icons.fileIconSource("/test/" + name, name, directory, 64, 2);
    };
    // Without a Go-owned matching result, only generic fallbacks are allowed.
    QCOMPARE(source("test.json"), QUrl("qrc:/F4QtHost/icons/zoin/files.svg"));
    QCOMPARE(source(".babelrc.json"), QUrl("qrc:/F4QtHost/icons/zoin/files.svg"));
    QCOMPARE(source("unknown.xyz"), QUrl("qrc:/F4QtHost/icons/zoin/files.svg"));
    QCOMPARE(source("test", true), QUrl("qrc:/F4QtHost/icons/zoin/folders.svg"));
    QCOMPARE(source("..", true), QUrl("qrc:/F4QtHost/icons/zoin/parent-folder.svg"));
    const auto chosen = icons.resolveFileStyle(QVariantMap{{"iconChoices",QVariantMap{
        {"zoin",QVariantMap{{"kind","asset"},{"value","json"}}}}}},
        QVariantMap{{"name","test.json"}},64,2,0,false);
    QCOMPARE(chosen.value("icon").toString(),QStringLiteral("qrc:/F4QtHost/icons/zoin/json.svg"));
    QSvgRenderer folderSvg(QStringLiteral(":") + source("test", true).path());
    QVERIFY(folderSvg.isValid());
    QImage folderArtwork(100, 80, QImage::Format_ARGB32_Premultiplied);
    folderArtwork.fill(Qt::transparent);
    {
        QPainter painter(&folderArtwork);
        folderSvg.render(&painter);
    }
    const QColor body = folderArtwork.pixelColor(50, 45);
    QCOMPARE(body.alpha(), 255);
    QCOMPARE(QColor(icons.folderArtworkColor()), body);
    QVERIFY(qAbs(folderArtwork.pixelColor(20, 10).alphaF() - 0.5) <= 1.0 / 255.0);
    QCOMPARE(icons.iconSource("folder", 16, 1), menuFolder);
    for (const QString &name : {"test.json", ".babelrc.json", "unknown.xyz"}) {
        const QUrl url = source(name);
        QFile file(":" + url.path());
        QVERIFY(file.exists());
        QSvgRenderer svg(":" + url.path());
        QVERIFY(svg.isValid());
    }
    icons.setName("lucide");
    QVERIFY(icons.folderArtworkColor().isEmpty());
    QCOMPARE(F4IconProvider::routeId(source("test", true)).section('?', 0, 0),
             F4IconProvider::routeId(lucideFolder).section('?', 0, 0));
    QVERIFY(!icons.fileIconsAreFullColor());
    icons.setName("system");
    QVERIFY(icons.folderArtworkColor().isEmpty());
    QVERIFY(icons.system());
    QVERIFY(source("test", true).toString().startsWith("image://"));
}

void F4IconProviderTests::zoinCatalogClassificationBudget()
{
    F4IconSet icons;
    QStringList names;
    for (int i = 0; i < 184; ++i)
        names.append(QStringLiteral("IMG_%1.CR2").arg(i));
    QElapsedTimer timer;
    timer.start();
    for (const QString &name : names)
        QVERIFY(!icons.fileIconSource({}, name, false, 64, 1.75).isEmpty());
    const qint64 elapsed = timer.nsecsElapsed();
    qInfo() << "184 cold file-icon classifications (ns):" << elapsed;
    QVERIFY2(elapsed < 6250000,
             qPrintable(QStringLiteral("Catalog icon classification exceeded one 160 Hz frame: %1 ms")
                            .arg(elapsed / 1e6)));
}

void F4IconProviderTests::zoinIsDefault()
{
    F4IconSet icons;
    QCOMPARE(icons.name(), QStringLiteral("zoin"));
    QCOMPARE(F4IconSet::normalizedSetName(u""), QStringLiteral("zoin"));
    icons.setName("lucide");
    QCOMPARE(icons.name(), QStringLiteral("lucide"));
}

void F4IconProviderTests::zoinManifestReferencesBundledAssets()
{
    const QDir directory(QStringLiteral(":/F4QtHost/icons/zoin"));
    QFile manifest(directory.filePath("manifest.json"));
    QVERIFY(manifest.open(QIODevice::ReadOnly));
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(manifest.readAll(), &error);
    QCOMPARE(error.error, QJsonParseError::NoError);
    const auto entries = document.object().value("icons").toArray();
    QVERIFY(!entries.isEmpty());
    F4IconSet icons;
    icons.setName("zoin");
    QSet<QString> referenced;
    for (const auto &entry : entries) {
        const auto record = entry.toObject();
        const auto file = record.value("file").toString();
        QVERIFY2(QFile::exists(directory.filePath(file)), qPrintable(file));
        referenced.insert(file);
    }
    const auto names = directory.entryList({"*.svg"}, QDir::Files);
    // Compatibility aliases remain addressable, but all resolve to canonical artwork.
    for (const auto &name : names) {
        const QUrl url = icons.catalogIconSource("zoin","asset:" + QFileInfo(name).completeBaseName(),24,1);
        QVERIFY2(!url.isEmpty(),qPrintable(name));
        QVERIFY2(referenced.contains(QFileInfo(url.path()).fileName()),qPrintable(name));
    }
    QVERIFY(QFile::exists(directory.filePath("ICON_LICENSES.txt")));
    for (const auto &name : {"photo.JPG", "README.md", "script.sh", "file.txt",
                             "source.cpp", "package.json", "component.tsx",
                             ".babelrc.json", "vite.config.js", "removed.astro"}) {
        const auto url = icons.fileIconSource("/test", name, false, 64, 2);
        QVERIFY2(QFile::exists(":" + url.path()), name);
    }
    QCOMPARE(icons.fileIconSource("/test", "photo.JPG", false, 64, 2),
             QUrl("qrc:/F4QtHost/icons/zoin/files.svg"));
    QCOMPARE(icons.fileIconSource("/test", "README.md", false, 64, 2),
             QUrl("qrc:/F4QtHost/icons/zoin/files.svg"));
}

void F4IconProviderTests::nativeArtworkTrimsOnlyZeroAlpha_data()
{
    QTest::addColumn<int>("shadowAlpha");
    QTest::newRow("transparent-padding") << 0;
    QTest::newRow("faint-shadow") << 1;
    QTest::newRow("translucent-shadow") << 64;
    QTest::newRow("opaque-edge") << 255;
    QTest::newRow("empty-artwork") << -1;
}

void F4IconProviderTests::nativeArtworkTrimsOnlyZeroAlpha()
{
    QFETCH(int, shadowAlpha);
    QImage original(24, 24, QImage::Format_ARGB32);
    original.fill(Qt::transparent);
    if (shadowAlpha >= 0) {
        QPainter painter(&original);
        painter.fillRect(QRect(6, 6, 12, 12), QColor(220, 42, 52));
        painter.end();
        original.setPixelColor(5, 5, QColor(35, 112, 214, shadowAlpha));
        original.setPixelColor(18, 18, QColor(35, 112, 214, shadowAlpha));
    }
    F4IconProvider provider(std::make_unique<PaddedArtworkBackend>(original));
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);
    const QString fileRoute = F4IconProvider::routeId(
        icons.fileIconSource(QStringLiteral("/test"), QStringLiteral("test"), true, 24, 1));
    const QImage result = provider.requestImage(fileRoute, nullptr, {});
    QCOMPARE(result.size(), QSize(24, 24));
    QCOMPARE(result.pixelColor(0, 0).alpha(), std::max(0, shadowAlpha == 0 ? 255 : shadowAlpha));
    QCOMPARE(result.pixelColor(23, 23).alpha(), result.pixelColor(0, 0).alpha());
    QCOMPARE(provider.requestImage(fileRoute, nullptr, {}), result);

    // The same padded icon used by a menu must remain untouched.
    const QImage theme = provider.requestImage(F4IconProvider::routeId(
        icons.iconSource(QStringLiteral("folder"), 24, 1)), nullptr, {});
    QCOMPARE(theme.pixelColor(0, 0).alpha(), 0);
    if (shadowAlpha < 0)
        QCOMPARE(theme.pixelColor(6, 6).alpha(), 0);
    else
        QCOMPARE(theme.pixelColor(6, 6), QColor(220, 42, 52));
}

void F4IconProviderTests::nativeArtworkPreservesSourceResolution_data()
{
    QTest::addColumn<int>("logicalSize");
    QTest::addColumn<qreal>("dpr");
    QTest::newRow("native-pixels") << 128 << qreal(1);
    QTest::newRow("fractional-175") << 64 << qreal(1.75);
}

void F4IconProviderTests::nativeArtworkPreservesSourceResolution()
{
    QFETCH(int, logicalSize);
    QFETCH(qreal, dpr);
    // Shell artwork can occupy only part of its 256px image-list canvas.
    // Its fine detail must survive cropping before fitting to the display.
    QImage original(256, 256, QImage::Format_ARGB32_Premultiplied);
    original.fill(Qt::transparent);
    for (int y = 64; y < 192; ++y)
        for (int x = 64; x < 192; ++x)
            original.setPixelColor(x, y, (x + y) % 2 ? Qt::white : Qt::black);
    F4IconProvider provider(std::make_unique<PaddedArtworkBackend>(original));
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);
    const QSize physicalSize = F4IconProvider::physicalSize(logicalSize, dpr);
    const QImage expected = original.copy(64, 64, 128, 128).scaled(
        physicalSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const auto source = icons.fileIconSource("/test", "detail.test", false,
                                             logicalSize, dpr);
    const QImage actual = provider.requestImage(
        F4IconProvider::routeId(source), nullptr, physicalSize);
    QCOMPARE(actual.convertToFormat(QImage::Format_ARGB32),
             expected.convertToFormat(QImage::Format_ARGB32));
}

void F4IconProviderTests::finderTagDotsKeepTheirColor()
{
    F4IconSet icons(QStringLiteral("tag-icons"));
    F4IconProvider provider;
    const QVariantMap context{{"name", "Red"}, {"isDir", true}};
    for (auto theme : {F4IconSet::Lucide, F4IconSet::System, F4IconSet::Zoin}) {
        icons.setIconSet(theme);
        for (const auto &color : {QStringLiteral("#ff7b72"), QStringLiteral("#3fb950")}) {
            const QVariantMap style{{"iconKey", "tag-dot:" + color}, {"iconSource", "plugin"},
                                    {"tintIcon", true}};
            const auto resolved = icons.resolveFileStyle(style, context, 16, 1.75, 0, true);
            QCOMPARE(resolved.value("tintIcon"), QVariant(false));
            QVERIFY(!resolved.contains("iconKey"));
            const auto route = F4IconProvider::routeId(resolved.value("icon").toUrl());
            const QImage dot = provider.requestImage(route, nullptr, {});
            QCOMPARE(dot.size(), QSize(28, 28));
            QCOMPARE(dot.pixelColor(14, 14), QColor(color));
            QCOMPARE(dot.pixelColor(0, 0).alpha(), 0);
            QVERIFY(dot.pixelColor(14, 5).alpha() > 0);
            QCOMPARE(dot.pixelColor(14, 2).alpha(), 0);
        }
    }
}

void F4IconProviderTests::markerDoesNotSuppressNativeIcon()
{
    F4IconSet icons(QStringLiteral("marker-icons"));
    icons.setIconSet(F4IconSet::System);
    const QVariantMap style{{"marker", "*"}};
    const QVariantMap context{{"name", "Config.Msi"}, {"isDir", true},
                              {"localPath", "C:/Config.Msi"}};
    const auto resolved = icons.resolveFileStyle(style, context, 16, 1.75, 0, false);
    const QUrl source = resolved.value("icon").toUrl();
    QVERIFY2(!source.isEmpty(), "A filename marker must not hide a native directory icon");
    QCOMPARE(source, icons.fileIconSource("C:/Config.Msi", "Config.Msi", true, 16, 1.75, 0));
    QCOMPARE(resolved.value("marker").toString(), QString("*"));
    auto up = context;
    up["isDir"] = false;
    up["isUp"] = true;
    QVERIFY(!icons.resolveFileStyle(style, up, 16, 1.75, 0, false).value("icon").toString().isEmpty());
    const QVariantMap file{{"name", "1.py"}, {"isDir", false}, {"localPath", "C:/tmp/1.py"}};
    const auto resolvedFile = icons.resolveFileStyle(style, file, 16, 1.75, 0, false);
    const QUrl fileSource = resolvedFile.value("icon").toUrl();
    QVERIFY(!fileSource.isEmpty());
    QCOMPARE(fileSource, icons.fileIconSource("C:/tmp/1.py", "1.py", false, 16, 1.75, 0));
    QCOMPARE(resolvedFile.value("marker").toString(), QString("*"));
}

void F4IconProviderTests::nativePlatformFileIconSmoke()
{
    const QString platform = QGuiApplication::platformName();
    if (platform == QStringLiteral("offscreen")
        || platform == QStringLiteral("minimal")) {
        QSKIP("Native file icons require the real desktop QPA plugin");
    }

    const QString homePath = qEnvironmentVariable("F4_TEST_NATIVE_ICON_PATH", QDir::homePath());
    QAbstractFileIconProvider nativeSource;
    const QIcon nativeIcon = nativeSource.icon(QFileInfo(homePath));
    QVERIFY2(!nativeIcon.isNull(), qPrintable(
        QStringLiteral("%1 did not return a native home-folder icon")
            .arg(platform)));

    F4IconProvider provider;
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);
    const QUrl source = icons.fileIconSource(
        homePath, QFileInfo(homePath).fileName(), true, 64,
        QGuiApplication::primaryScreen()
            ? QGuiApplication::primaryScreen()->devicePixelRatio()
            : qreal(1));
    const QImage image = provider.requestImage(
        F4IconProvider::routeId(source), nullptr, {});
    QVERIFY(!image.isNull());
    bool visible = false;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            visible |= image.pixelColor(x, y).alpha() > 0;
    QVERIFY2(visible, qPrintable("Native folder icon has no visible pixels: " + homePath));
}

void F4IconProviderTests::renderingUsesLogicalSizeAndDevicePixelRatio_data()
{
    QTest::addColumn<int>("logicalSize");
    QTest::addColumn<qreal>("devicePixelRatio");
    QTest::addColumn<QSize>("expectedPhysicalSize");

    QTest::newRow("one-x") << 16 << qreal(1.0) << QSize(16, 16);
    QTest::newRow("fractional") << 17 << qreal(1.25) << QSize(21, 21);
    QTest::newRow("retina") << 20 << qreal(2.0) << QSize(40, 40);
    QTest::newRow("large-retina") << 128 << qreal(2.0) << QSize(256, 256);
}

void F4IconProviderTests::renderingUsesLogicalSizeAndDevicePixelRatio()
{
    QFETCH(int, logicalSize);
    QFETCH(qreal, devicePixelRatio);
    QFETCH(QSize, expectedPhysicalSize);

    const auto record = std::make_shared<BackendRecord>();
    F4IconProvider provider(std::make_unique<RecordingBackend>(record));
    F4IconSet icons(QStringLiteral("test-icons"));
    icons.setIconSet(F4IconSet::System);

    const QUrl source = icons.iconSource(QStringLiteral("folder"),
                                         logicalSize,
                                         devicePixelRatio);
    QSize reportedSize;
    const QImage image = provider.requestImage(
        F4IconProvider::routeId(source), &reportedSize, {});

    QVERIFY(!image.isNull());
    QCOMPARE(record->scaledPixmapRequests, 1);
    QCOMPARE(record->renderedLogicalSize, QSize(logicalSize, logicalSize));
    QVERIFY(qFuzzyCompare(record->renderedDevicePixelRatio,
                          devicePixelRatio));
    QCOMPARE(image.size(), expectedPhysicalSize);
    QCOMPARE(reportedSize, expectedPhysicalSize);
    QCOMPARE(image.devicePixelRatio(), 1.0);
}

QTEST_MAIN(F4IconProviderTests)

#include "F4IconProviderTests.moc"
