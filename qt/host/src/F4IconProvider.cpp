#include "F4IconProvider.h"

#include <QAbstractFileIconProvider>
#include <QByteArray>
#include <QColor>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QRegularExpression>
#include <QSet>
#include <QSvgRenderer>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <objbase.h>
// wingdi.h (pulled in transitively) #defines DocumentProperties to the ANSI/
// wide entry point; QIcon::ThemeIcon::DocumentProperties below is an
// unrelated enumerator that must not be macro-substituted.
#undef DocumentProperties
#endif

namespace
{
constexpr QStringView shellBitmapPrefix = u"shell-rgba:";

bool isF4BundledLucideIcon(const QString &source)
{
    static const QString normalPrefix =
        QStringLiteral("qrc:/F4QtHost/icons/lucide/");
    static const QString galleryPrefix =
        QStringLiteral("qrc:/F4QtHost/icons/lucide-gallery/");
    return source.startsWith(normalPrefix)
        || source.startsWith(galleryPrefix);
}

bool isZoinGalleryDefaultIcon(const QString &source)
{
    static const QSet<QString> defaults{
        QStringLiteral("qrc:/ZoinGallery/resources/FileIcon.svg"),
        QStringLiteral("qrc:/ZoinGallery/resources/FolderIcon.svg"),
        QStringLiteral("qrc:/ZoinGallery/resources/ImageIcon.svg"),
    };
    return defaults.contains(source);
}

bool isF4SystemFileIcon(const QString &source, const QString &providerId)
{
    const QUrl url(source);
    return url.scheme() == QStringLiteral("image")
        && url.host().compare(providerId, Qt::CaseInsensitive) == 0
        && url.path().startsWith(QStringLiteral("/file/"));
}

QString factoryCatalogReference(const QString &theme, const QString &key)
{
    static const QHash<QString, QString> references = [] {
        QHash<QString, QString> result;
        QFile file(QStringLiteral(":/F4QtHost/icons/filegroups.default.ini"));
        if (!file.open(QIODevice::ReadOnly)) return result;
        QString theme;
        for (const auto &raw : file.readAll().split('\n')) {
            const QString line = QString::fromUtf8(raw).trimmed();
            if (line.startsWith(u'[')) {
                theme = line.startsWith(QStringLiteral("[IconTheme.")) ? line.mid(11, line.size()-12) : QString();
            } else if (!theme.isEmpty() && line.contains(u'=') && !line.startsWith(u'#')) {
                const auto equal = line.indexOf(u'=');
                result.insert(theme + u'/' + line.left(equal).trimmed(),line.mid(equal+1).trimmed());
            }
        }
        return result;
    }();
    return references.value(theme+u'/'+key);
}

// Filename matching is Go-owned. Standalone callers receive only the declared
// generic fallback; normal panel/header rows carry the compiled group choice.
QString factoryFileIcon(const QString &name, bool directory, const QString &theme)
{
    const QString role = directory ? (name == QStringLiteral("..")
        ? QStringLiteral("parent") : QStringLiteral("folder")) : QStringLiteral("file");
    return factoryCatalogReference(theme, QStringLiteral("Fallback.") + role).mid(6);
}
#ifdef Q_OS_WIN
// QAbstractFileIconProvider's Windows shell backend
// (SHGetFileInfo/IExtractIcon), which needs COM initialized on the calling
// thread. Qt Quick's asynchronous image-loader threads are not COM
// initialized by default: the very first shell query on a fresh worker
// thread silently auto-initializes COM apartment-style and can hand back the
// generic "unknown file" icon instead of the real one, while a later query
// on that now-initialized thread returns the correct icon. That is why a
// folder can flash a file glyph for a single frame right after the fast
// generic pass already showed the correct folder icon. Keep one apartment
// alive for the lifetime of each worker thread that reaches here.
struct ComApartmentGuard
{
    ComApartmentGuard()
    {
        const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        // S_FALSE means COM was already initialized on this thread (for
        // instance by Qt itself); only balance the calls this guard made.
        initialized = (result == S_OK || result == S_FALSE);
    }
    ~ComApartmentGuard()
    {
        if (initialized) {
            CoUninitialize();
        }
    }
    bool initialized = false;
};

void ensureComInitializedForCurrentThread()
{
    thread_local const ComApartmentGuard guard;
    Q_UNUSED(guard);
}
#endif

constexpr int MinLogicalIconSize = 1;
constexpr int MaxLogicalIconSize = 1024;
constexpr qreal MinDevicePixelRatio = 0.5;
constexpr qreal MaxDevicePixelRatio = 8.0;
constexpr int LargeLucideIconThreshold = 48;
constexpr qreal DetailsLucideIconSize = 16.0;
// The default Masonry preview is (150 density - 8 item gap) * 0.55. The
// corresponding IconImage snaps to 78 logical pixels at 1x.
constexpr qreal DefaultMasonryLucideIconSize = (150.0 - 8.0) * 0.55;
constexpr qreal ThickLucideStrokeWidth = 2.0;
constexpr qreal ThinLucideStrokeWidth = 1.0;
constexpr qreal MinLucideStrokeWidth = 0.5;
constexpr qreal MaxLucideStrokeWidth = 4.0;

const QSet<QString> &lucideIconNames()
{
    static const QSet<QString> names = [] {
        QSet<QString> result;
        const QDir directory(QStringLiteral(":/F4QtHost/icons/lucide"));
        for (const auto &file : directory.entryList({QStringLiteral("*.svg")}, QDir::Files))
            result.insert(file.chopped(4));
        return result;
    }();
    return names;
}

const QSet<QString> &streamlineIconNames()
{
    static const QSet<QString> names{
        QStringLiteral("android-logo"),
        QStringLiteral("apple-logo"),
        QStringLiteral("microsoft-windows-logo"),
    };
    return names;
}

bool isStreamlineIconName(QStringView name)
{
    return streamlineIconNames().contains(name.toString());
}

QUrl streamlineSource(const QString &iconName)
{
    return QUrl(QStringLiteral("qrc:/F4QtHost/icons/streamline/%1.svg")
                    .arg(iconName));
}

QIcon firstThemeIcon(std::initializer_list<QString> names)
{
    for (const QString &name : names) {
        QIcon icon = QIcon::fromTheme(name);
        if (!icon.isNull()) {
            return icon;
        }
    }
    return {};
}

class QtIconProviderBackend final : public F4IconProviderBackend
{
public:
    QIcon iconForName(const QString &rawName) const override
    {
        const QString name = F4IconProvider::normalizedIconName(rawName);
        if (name == QStringLiteral("folder")
            || name == QStringLiteral("folder-kanban")) {
            QIcon icon = name == QStringLiteral("folder-kanban")
                ? firstThemeIcon({QStringLiteral("system-file-manager")})
                : QIcon();
            return icon.isNull()
                ? m_fileIcons.icon(QAbstractFileIconProvider::Folder)
                : icon;
        }
        if (name == QStringLiteral("folder-up")) {
            return QIcon::fromTheme(QIcon::ThemeIcon::GoUp,
                                    m_fileIcons.icon(QAbstractFileIconProvider::Folder));
        }
        if (name == QStringLiteral("folder-lock")) {
            QIcon icon = firstThemeIcon({QStringLiteral("folder-locked"),
                                         QStringLiteral("folder-private")});
            return icon.isNull()
                ? m_fileIcons.icon(QAbstractFileIconProvider::Folder)
                : icon;
        }
        if (name == QStringLiteral("file")) {
            return m_fileIcons.icon(QAbstractFileIconProvider::File);
        }

        QIcon icon;
        if (name == QStringLiteral("square-terminal")) {
            icon = firstThemeIcon({QStringLiteral("utilities-terminal")});
        } else if (name == QStringLiteral("file-code")) {
            icon = firstThemeIcon({QStringLiteral("accessories-text-editor"),
                                   QStringLiteral("text-x-script")});
            if (icon.isNull()) {
                icon = QIcon::fromTheme(QIcon::ThemeIcon::DocumentNew);
            }
        } else if (name == QStringLiteral("file-text")) {
            icon = firstThemeIcon({QStringLiteral("text-x-generic")});
        } else if (name == QStringLiteral("file-clock")) {
            icon = QIcon::fromTheme(QIcon::ThemeIcon::DocumentOpenRecent);
        } else if (name == QStringLiteral("file-cog")) {
            icon = QIcon::fromTheme(QIcon::ThemeIcon::DocumentProperties);
        } else if (name == QStringLiteral("file-lock")) {
            icon = QIcon::fromTheme(QIcon::ThemeIcon::DialogPassword);
        } else if (name == QStringLiteral("image")) {
            icon = QIcon::fromTheme(QIcon::ThemeIcon::InsertImage);
        } else if (name == QStringLiteral("video")) {
            icon = QIcon::fromTheme(QIcon::ThemeIcon::CameraVideo);
        } else if (name == QStringLiteral("music")) {
            icon = QIcon::fromTheme(QIcon::ThemeIcon::MultimediaPlayer);
        } else if (name == QStringLiteral("globe")) {
            icon = firstThemeIcon({QStringLiteral("applications-internet"),
                                   QStringLiteral("network-workgroup")});
        } else if (name == QStringLiteral("library")
                   || name == QStringLiteral("book-open")) {
            icon = firstThemeIcon({QStringLiteral("accessories-dictionary"),
                                   QStringLiteral("emblem-documents")});
        } else if (name == QStringLiteral("database")) {
            icon = firstThemeIcon({QStringLiteral("server-database"),
                                   QStringLiteral("drive-harddisk")});
        } else if (name == QStringLiteral("archive")) {
            icon = firstThemeIcon({QStringLiteral("package-x-generic"),
                                   QStringLiteral("application-x-archive")});
        }

        // A platform or Freedesktop theme can know a name that is not in the
        // common mapping above. The Lucide resource remains the final fallback.
        if (icon.isNull()) {
            icon = QIcon::fromTheme(name);
        }
        return icon;
    }

    QIcon iconForFile(const QString &localPath,
                      const QString &fileName,
                      bool directory) const override
    {
        if (!localPath.isEmpty()) {
            const QFileInfo info(localPath);
#ifdef Q_OS_WIN
            // Resolve only on the icon worker. Broken and virtual shell links
            // keep the shell's own fallback artwork.
            if (!directory && info.suffix().compare(QStringLiteral("lnk"), Qt::CaseInsensitive) == 0) {
                const QString target = info.symLinkTarget();
                if (!target.isEmpty() && !target.startsWith(QStringLiteral("//"))) {
                    const QFileInfo targetInfo(target);
                    if (targetInfo.exists()) {
                        const QIcon icon = m_fileIcons.icon(targetInfo);
                        if (!icon.isNull())
                            return icon;
                    }
                }
            }
#endif
            // For a declared directory, avoid asking the MIME provider to
            // treat a temporarily missing path as an ordinary file. Existing
            // paths still go through the native provider so custom folder and
            // executable icons, aliases, and overlays are retained.
            if (!directory || info.exists()) {
                QIcon icon = m_fileIcons.icon(info);
                if (!icon.isNull()) {
                    return icon;
                }
            }
        }

        if (directory) {
            return m_fileIcons.icon(QAbstractFileIconProvider::Folder);
        }

        QString probeName = fileName;
        if (probeName.isEmpty()) {
            probeName = QFileInfo(localPath).fileName();
        }
        if (!probeName.isEmpty()) {
            const QMimeType mime = m_mimeDatabase.mimeTypeForFile(
                probeName, QMimeDatabase::MatchExtension);
            if (mime.isValid()) {
                QIcon icon;
                if (!mime.iconName().isEmpty()) {
                    icon = QIcon::fromTheme(mime.iconName());
                }
                if (icon.isNull() && !mime.genericIconName().isEmpty()) {
                    icon = QIcon::fromTheme(mime.genericIconName());
                }
                if (!icon.isNull()) {
                    return icon;
                }
            }
        }
        return m_fileIcons.icon(QAbstractFileIconProvider::File);
    }

private:
    mutable QAbstractFileIconProvider m_fileIcons;
    mutable QMimeDatabase m_mimeDatabase;
};

QString normalizedProviderId(QString providerId)
{
    providerId = providerId.trimmed().toLower();
    if (providerId.isEmpty()) {
        return F4IconSet::defaultProviderId();
    }
    for (const QChar character : std::as_const(providerId)) {
        if (!character.isLetterOrNumber()
            && character != u'-' && character != u'_') {
            return F4IconSet::defaultProviderId();
        }
    }
    return providerId;
}

QString resourceFileName(const QUrl &url)
{
    return url.scheme() == QStringLiteral("qrc")
        ? QStringLiteral(":") + url.path()
        : url.toString();
}

QString chromeResource(const QString &name)
{
    if (name == u"f4")
        return QStringLiteral(":/F4QtHost/icons/app/f4.svg");
    if (name == u"WindowMinimize" || name == u"WindowMaximize" || name == u"WindowRestore"
        || name == u"WindowFullscreen" || name == u"WindowClose")
        return QStringLiteral(":/ZoinGallery/resources/%1.svg").arg(name);
    return {};
}
}

QRect F4IconProvider::nonTransparentBounds(const QImage &image)
{
    if (!image.hasAlphaChannel())
        return image.rect();
    const QImage pixels = image.format() == QImage::Format_ARGB32_Premultiplied
        ? image : image.convertToFormat(QImage::Format_ARGB32);
    QRect bounds;
    for (int y = 0; y < pixels.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
        // Only the two edges matter. Keep even alpha=1 shadow pixels.
        int left = 0;
        while (left < pixels.width() && !qAlpha(row[left]))
            ++left;
        if (left == pixels.width())
            continue;
        int right = pixels.width() - 1;
        while (right > left && !qAlpha(row[right]))
            --right;
        bounds = bounds.united(QRect(left, y, right - left + 1, 1));
    }
    return bounds;
}

QImage F4IconProvider::imageAtPhysicalSize(QImage source, const QSize &targetSize)
{
    if (source.isNull() || targetSize.width() <= 0
        || targetSize.height() <= 0) {
        return {};
    }

    // QQuickImageProvider receives physical sourceSize pixels. Qt Quick owns
    // their device-independent interpretation, so do not let the QImage's DPR
    // apply a second scale when it becomes a scene-graph texture.
    source.setDevicePixelRatio(1.0);
    if (source.size() == targetSize) {
        return source;
    }

    const QImage scaled = source.scaled(targetSize,
                                        Qt::KeepAspectRatio,
                                        Qt::SmoothTransformation);
    if (scaled.size() == targetSize)
        return scaled;
    QImage result(targetSize, QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.drawImage((targetSize.width() - scaled.width()) / 2,
                      (targetSize.height() - scaled.height()) / 2,
                      scaled);
    return result;
}

namespace
{
QColor fallbackTintColor()
{
    QColor color(154, 167, 181);
    if (qGuiApp) {
        const QColor paletteText = qGuiApp->palette().color(QPalette::Text);
        if (paletteText.isValid() && paletteText.alpha() != 0
            && qGray(paletteText.rgb()) >= 96) {
            color = paletteText;
        }
    }
    return color;
}

void tintMask(QImage &image, const QColor &requestedColor)
{
    if (image.isNull()) {
        return;
    }
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(1.0);
    const QColor color = requestedColor.isValid()
        ? requestedColor
        : fallbackTintColor();
    for (int y = 0; y < image.height(); ++y) {
        auto *scanline = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int alpha = qAlpha(scanline[x]) * color.alpha() / 255;
            scanline[x] = qRgba(color.red() * alpha / 255,
                                color.green() * alpha / 255,
                                color.blue() * alpha / 255,
                                alpha);
        }
    }
}

qreal normalizedLucideStrokeWidth(qreal strokeWidth)
{
    if (!std::isfinite(strokeWidth) || strokeWidth <= 0) {
        return 0.0;
    }
    return std::clamp(qreal(qRound(strokeWidth * 2.0)) / 2.0,
                      MinLucideStrokeWidth, MaxLucideStrokeWidth);
}

QRectF fitSvgArtwork(const QSizeF &artwork, const QSize &targetSize, bool alignBottom)
{
    if (artwork.isEmpty())
        return QRectF(QPointF(), QSizeF(targetSize));
    const qreal scale = std::min(targetSize.width() / artwork.width(),
                                 targetSize.height() / artwork.height());
    const QSizeF fitted = artwork * scale;
    return QRectF((targetSize.width() - fitted.width()) / 2,
                  (targetSize.height() - fitted.height()) / (alignBottom ? 1 : 2),
                  fitted.width(), fitted.height());
}

QImage renderLucideImage(const QString &iconName, const QSize &targetSize,
                         int logicalSize, const QColor &tint,
                         qreal strokeWidth, bool fileArtwork, bool alignBottom)
{
    if (targetSize.width() <= 0 || targetSize.height() <= 0) {
        return {};
    }
    QUrl source = F4IconProvider::lucideSource(iconName, logicalSize);
    bool prepared = false;
    if (fileArtwork && !isStreamlineIconName(iconName)) {
        const qreal effectiveStroke = strokeWidth > 0 ? strokeWidth
            : (logicalSize >= LargeLucideIconThreshold ? 1.0 : 2.0);
        const QUrl fileSource(QStringLiteral("qrc:/F4QtHost/icons/files/%1/%2.svg")
            .arg(qRound(effectiveStroke * 2)).arg(iconName));
        if (QFile::exists(resourceFileName(fileSource))) {
            source = fileSource;
            prepared = true;
        }
    }
    QSvgRenderer renderer;
    if (!prepared && strokeWidth > 0.0 && !isStreamlineIconName(iconName)) {
        QFile svgFile(resourceFileName(source));
        if (!svgFile.open(QIODevice::ReadOnly)) {
            return {};
        }
        QString svg = QString::fromUtf8(svgFile.readAll());
        const QRegularExpression strokeAttribute(
            QStringLiteral(R"(stroke-width="[0-9.]+")"));
        svg.replace(strokeAttribute,
                    QStringLiteral("stroke-width=\"%1\"")
                        .arg(strokeWidth, 0, 'g', 12));
        if (!renderer.load(svg.toUtf8())) {
            return {};
        }
    } else if (!renderer.load(resourceFileName(source))) {
        return {};
    }

    QImage image(targetSize, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    if (!painter.isActive()) {
        return {};
    }
    const QRectF renderRect = fileArtwork
        ? fitSvgArtwork(renderer.viewBoxF().size(), targetSize, alignBottom)
        : QRectF(QPointF(), QSizeF(targetSize));
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter, renderRect);
    painter.end();
    tintMask(image, tint);
    return image;
}

QPixmap paletteTintedMask(QPixmap pixmap)
{
    if (pixmap.isNull()) {
        return {};
    }

    // Lucide resources use currentColor. When they are loaded directly by
    // QIcon's SVG engine that resolves to black, whereas a system file icon is
    // intentionally shown by QML as an untinted, full-color Image. Tint only
    // this final fallback here so it remains legible with a dark palette while
    // leaving native multicolor icons completely untouched.
    // The QML frontend uses a deliberately dark surface independently of the
    // desktop's light/dark setting. Start with its muted foreground so a
    // missing native icon never becomes an invisible black Lucide fallback
    // under a light OS palette. A sufficiently bright application text color
    // still follows live palette/theme changes.
    const qreal devicePixelRatio = pixmap.devicePixelRatio();
    QImage tinted = pixmap.toImage().convertToFormat(
        QImage::Format_ARGB32_Premultiplied);
    tintMask(tinted, fallbackTintColor());
    QPixmap result = QPixmap::fromImage(tinted);
    result.setDevicePixelRatio(devicePixelRatio);
    return result;
}

QString queryValue(const QUrlQuery &query, const QString &name)
{
    return query.queryItemValue(name, QUrl::FullyDecoded);
}
}

F4IconProvider::F4IconProvider(std::unique_ptr<F4IconProviderBackend> backend,
                               bool testPatternEnabled)
    : QQuickImageProvider(
          QQuickImageProvider::Image,
          QQmlImageProviderBase::ForceAsynchronousImageLoading)
    , m_backend(backend ? std::move(backend)
                        : std::make_unique<QtIconProviderBackend>())
    , m_testPatternEnabled(testPatternEnabled)
{
}

F4IconProvider::~F4IconProvider() = default;

QImage F4MenuBitmapProvider::requestImage(const QString &id, QSize *size,
                                          const QSize &requestedSize)
{
    if (size) *size = {};
    // Two dimension bytes followed by top-down premultiplied RGBA.
    constexpr int maxEdge = 64;
    constexpr int maxBytes = 2 + maxEdge * maxEdge * 4;
    if (id.size() > (maxBytes + 2) / 3 * 4
        || requestedSize.width() > 256 || requestedSize.height() > 256)
        return {};
    const auto bytes = QByteArray::fromBase64(id.toLatin1(),
        QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (bytes.size() < 2)
        return {};
    const int w = quint8(bytes[0]), h = quint8(bytes[1]);
    if (!w || !h || w > maxEdge || h > maxEdge || bytes.size() != 2 + w * h * 4)
        return {};
    QImage pixels(w, h, QImage::Format_RGBA8888_Premultiplied);
    std::copy_n(bytes.constData() + 2, w * h * 4, pixels.bits());
    if (size) *size = pixels.size();
    return requestedSize.isEmpty() ? pixels
        : F4IconProvider::imageAtPhysicalSize(std::move(pixels), requestedSize);
}

QImage F4IconProvider::requestImage(const QString &id,
                                    QSize *size,
                                    const QSize &requestedSize)
{
    if (size) {
        *size = {};
    }

    ImageRequest request;
    if (!parseImageRequest(id, requestedSize, request)) {
        return {};
    }

    if (m_testPatternEnabled) {
        return renderTestPattern(request, size);
    }
    if (request.route == QStringLiteral("tag-dot")) {
        const QColor color(request.primary);
        if (!color.isValid()) return {};
        QImage dot(request.targetSize, QImage::Format_ARGB32_Premultiplied);
        dot.fill(Qt::transparent);
        const int extent = std::min(dot.width(), dot.height());
        const int inset = qRound(extent / 6.0);
        QPainter painter(&dot);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(QRectF((dot.width() - extent) / 2 + inset,
                                   (dot.height() - extent) / 2 + inset,
                                   extent - 2 * inset, extent - 2 * inset));
        painter.end();
        if (size) *size = dot.size();
        return dot;
    }
    if (request.route == QStringLiteral("lucide"))
        return renderLucideRequest(request, size);
    if (request.route == u"zoin" || request.route == u"chrome")
        return renderArtworkRequest(request, size);
    return renderNativeRequest(request, size);
}

bool F4IconProvider::parseImageRequest(
    const QString &id, const QSize &requestedSize,
    ImageRequest &request) const
{
    const QUrl url = QUrl::fromEncoded(
        QByteArrayLiteral("f4icon://provider/") + id.toUtf8(),
        QUrl::StrictMode);
    if (!url.isValid()) {
        return false;
    }
    QString path = url.path();
    if (path.startsWith(u'/')) {
        path.remove(0, 1);
    }
    const qsizetype separator = path.indexOf(u'/');
    if (separator <= 0 || separator == path.size() - 1) {
        return false;
    }
    request.route = path.left(separator);
    bool primaryOk = false;
    request.primary = decodeRouteValue(
        path.mid(separator + 1), &primaryOk);
    if (!primaryOk) {
        return false;
    }
    request.query = QUrlQuery(url);
    bool logicalOk = false;
    const int logicalSize = normalizedLogicalSize(queryValue(
        request.query, QStringLiteral("size")).toInt(&logicalOk));
    request.logicalSize = logicalOk ? logicalSize : 16;
    request.devicePixelRatio = normalizedDevicePixelRatio(queryValue(
        request.query, QStringLiteral("dpr")).toDouble());
    bool strokeWidthOk = false;
    const qreal requestedStrokeWidth = queryValue(
        request.query, QStringLiteral("strokeWidth")).toDouble(
            &strokeWidthOk);
    if (strokeWidthOk) {
        request.strokeWidth = normalizedLucideStrokeWidth(requestedStrokeWidth);
    }
    request.targetSize = requestedSize;
    if (request.targetSize.width() <= 0
        && request.targetSize.height() > 0) {
        request.targetSize.setWidth(request.targetSize.height());
    } else if (request.targetSize.height() <= 0
               && request.targetSize.width() > 0) {
        request.targetSize.setHeight(request.targetSize.width());
    }
    if (request.targetSize.width() <= 0
        || request.targetSize.height() <= 0) {
        request.targetSize = physicalSize(
            request.logicalSize, request.devicePixelRatio);
    }
    request.renderDevicePixelRatio = request.devicePixelRatio;
    if (requestedSize.isValid() && request.logicalSize > 0) {
        request.renderDevicePixelRatio = normalizedDevicePixelRatio(
            qreal(std::max(request.targetSize.width(),
                           request.targetSize.height()))
            / qreal(request.logicalSize));
    }
    return true;
}

QImage F4IconProvider::renderTestPattern(
    const ImageRequest &request, QSize *size) const
{
    QSize target = request.targetSize;
    target.setWidth(std::max(1, target.width()));
    target.setHeight(std::max(1, target.height()));
    QImage image(target, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    for (int x = 0; x < target.width(); ++x) {
        image.setPixelColor(x, 0, Qt::black);
        image.setPixelColor(x, target.height() - 1, Qt::black);
    }
    for (int y = 0; y < target.height(); ++y) {
        image.setPixelColor(0, y, Qt::black);
        image.setPixelColor(target.width() - 1, y, Qt::black);
    }
    image.setDevicePixelRatio(request.devicePixelRatio);
    if (size) {
        *size = QSize(request.logicalSize, request.logicalSize);
    }
    return image;
}

QImage F4IconProvider::renderLucideRequest(
    const ImageRequest &request, QSize *size) const
{
    const QColor tint(queryValue(
        request.query, QStringLiteral("color")));
    QImage image = renderLucideImage(
        normalizedIconName(request.primary), request.targetSize,
        request.logicalSize,
        tint.isValid() ? tint : fallbackTintColor(), request.strokeWidth,
        queryValue(request.query, QStringLiteral("fileArt")) == u"1",
        queryValue(request.query, QStringLiteral("alignBottom")) == u"1");
    if (size && !image.isNull()) {
        *size = image.size();
    }
    return image;
}

QImage F4IconProvider::renderArtworkRequest(const ImageRequest &request, QSize *size) const
{
    if (request.primary.contains(u'/') || request.primary.contains(u'\\'))
        return {};
    const QString resource = request.route == u"chrome"
        ? chromeResource(request.primary)
        : QStringLiteral(":/F4QtHost/icons/zoin/%1.svg").arg(request.primary);
    if (resource.isEmpty())
        return {};
    QSvgRenderer renderer(resource);
    if (!renderer.isValid())
        return {};

    // The default SVG image loader fits using an integer intrinsic size.
    // The authored viewBox retains the exact aspect of tightly cropped art.
    QImage image(request.targetSize, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter, fitSvgArtwork(renderer.viewBoxF().size(), image.size(), false));
    painter.end();
    if (size)
        *size = image.size();
    return image;
}

QImage F4IconProvider::renderNativeRequest(
    const ImageRequest &request, QSize *size)
{
    std::lock_guard lock(m_mutex);
#ifdef Q_OS_WIN
    ensureComInitializedForCurrentThread();
#endif
    QString fallbackName;
    QIcon icon;
    if (request.route == QStringLiteral("theme")) {
        fallbackName = normalizedIconName(request.primary);
        icon = m_backend->iconForName(request.primary);
    } else if (request.route == QStringLiteral("file")) {
        bool fileNameOk = false;
        const QString fileName = decodeRouteValue(queryValue(
            request.query, QStringLiteral("name")), &fileNameOk);
        if (!fileNameOk) {
            return {};
        }
        const bool directory = queryValue(
            request.query, QStringLiteral("dir")) == QStringLiteral("1");
        fallbackName = normalizedIconName(queryValue(
            request.query, QStringLiteral("fallback")));
        icon = m_backend->iconForFile(
            request.primary, fileName, directory);
    } else {
        return {};
    }
    QPixmap pixmap;
    if (!icon.isNull()) {
        if (request.route == QStringLiteral("file")) {
            // Bitmap-backed QIcons resize before returning a pixmap. Preserve
            // their largest source canvas until after trimming native padding;
            // shrinking first and enlarging the cropped result loses detail.
            const auto sizes = icon.availableSizes(QIcon::Normal, QIcon::Off);
            QSize largest(0, 0);
            for (const QSize &candidate : sizes) {
                if (qint64(candidate.width()) * candidate.height()
                    > qint64(largest.width()) * largest.height()) {
                    largest = candidate;
                }
            }
            if (!largest.isEmpty())
                pixmap = icon.pixmap(largest, 1.0, QIcon::Normal, QIcon::Off);
        }
        if (pixmap.isNull()) {
            pixmap = icon.pixmap(
                QSize(request.logicalSize, request.logicalSize),
                request.renderDevicePixelRatio, QIcon::Normal, QIcon::Off);
        }
    }
    if (pixmap.isNull()) {
        QIcon fallbackIcon(resourceFileName(lucideSource(
            fallbackName, request.logicalSize)));
        pixmap = fallbackIcon.pixmap(
            QSize(request.logicalSize, request.logicalSize),
            request.renderDevicePixelRatio, QIcon::Normal, QIcon::Off);
        pixmap = paletteTintedMask(std::move(pixmap));
    }
    QImage artwork = pixmap.toImage();
    if (request.route == QStringLiteral("file") && !artwork.isNull()) {
        // Native artwork is dynamic, unlike our pre-normalized SVG assets.
        // Cache its bounds per bitmap; layout and theme/menu icons never scan.
        const qint64 key = pixmap.cacheKey();
        const QRect *cachedBounds = m_nativeArtworkBounds.object(key);
        if (!cachedBounds) {
            m_nativeArtworkBounds.insert(key, new QRect(nonTransparentBounds(artwork)));
            cachedBounds = m_nativeArtworkBounds.object(key);
        }
        if (cachedBounds && !cachedBounds->isEmpty()
            && *cachedBounds != artwork.rect()) {
            artwork = artwork.copy(*cachedBounds);
        }
    }
    QImage image = imageAtPhysicalSize(artwork, request.targetSize);
    if (request.route == QStringLiteral("file")
        && qEnvironmentVariableIsSet("F4_NATIVE_ICON_DEBUG")) {
        qDebug() << "[FIX] native-icon-resolution" << request.primary
                 << "source" << pixmap.size() << "cropped" << artwork.size()
                 << "target" << request.targetSize;
    }
    if (size && !image.isNull()) {
        *size = image.size();
    }
    return image;
}

QString F4IconProvider::encodeRouteValue(QStringView value)
{
    const QByteArray utf8 = value.toString().toUtf8();
    if (utf8.isEmpty()) {
        return QStringLiteral("-");
    }
    return QString::fromLatin1(utf8.toBase64(
        QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString F4IconProvider::decodeRouteValue(QStringView value, bool *ok)
{
    const QString encoded = value.toString();
    if (encoded == QStringLiteral("-")) {
        if (ok) {
            *ok = true;
        }
        return {};
    }

    bool valid = !encoded.isEmpty();
    for (const QChar character : encoded) {
        if (!character.isLetterOrNumber()
            && character != u'-' && character != u'_') {
            valid = false;
            break;
        }
    }
    if (encoded.size() % 4 == 1) {
        valid = false;
    }

    const QByteArray decodedBytes = valid
        ? QByteArray::fromBase64(encoded.toLatin1(),
                                 QByteArray::Base64UrlEncoding)
        : QByteArray();
    const QString decoded = QString::fromUtf8(decodedBytes);
    valid = valid
        && decoded.toUtf8() == decodedBytes
        && encodeRouteValue(decoded) == encoded;
    if (ok) {
        *ok = valid;
    }
    return valid ? decoded : QString();
}

QString F4IconProvider::routeId(const QUrl &url)
{
    const QString withoutPrefix = url.toString(
        QUrl::RemoveScheme | QUrl::RemoveAuthority);
    return withoutPrefix.startsWith(u'/')
        ? withoutPrefix.mid(1)
        : withoutPrefix;
}

int F4IconProvider::normalizedLogicalSize(int logicalSize)
{
    return std::clamp(logicalSize, MinLogicalIconSize, MaxLogicalIconSize);
}

qreal F4IconProvider::normalizedDevicePixelRatio(qreal devicePixelRatio)
{
    if (!std::isfinite(devicePixelRatio) || devicePixelRatio <= 0) {
        return 1.0;
    }
    return std::clamp(devicePixelRatio,
                      MinDevicePixelRatio,
                      MaxDevicePixelRatio);
}

QSize F4IconProvider::physicalSize(int logicalSize, qreal devicePixelRatio)
{
    const int normalizedSize = normalizedLogicalSize(logicalSize);
    const qreal normalizedRatio = normalizedDevicePixelRatio(devicePixelRatio);
    const int pixels = std::max(1, qRound(normalizedSize * normalizedRatio));
    return QSize(pixels, pixels);
}

qreal F4IconProvider::lucideStrokeWidth(qreal logicalSize)
{
    if (!std::isfinite(logicalSize)) {
        logicalSize = DetailsLucideIconSize;
    }
    const qreal span = DefaultMasonryLucideIconSize - DetailsLucideIconSize;
    const qreal normalized = span > 0.0
        ? std::clamp((logicalSize - DetailsLucideIconSize) / span,
                     0.0, 1.0)
        : 0.0;
    const qreal interpolated = ThickLucideStrokeWidth
        + (ThinLucideStrokeWidth - ThickLucideStrokeWidth) * normalized;
    return normalizedLucideStrokeWidth(interpolated);
}

QString F4IconProvider::normalizedIconName(QStringView rawName)
{
    QString name = rawName.toString().trimmed().toLower();
    if (name.endsWith(QStringLiteral(".svg"))) {
        name.chop(4);
    }
    name.replace(u'_', u'-');
    if (name == QStringLiteral("terminal")) {
        name = QStringLiteral("square-terminal");
    } else if (name == QStringLiteral("directory")) {
        name = QStringLiteral("folder");
    } else if (name == QStringLiteral("up")) {
        name = QStringLiteral("folder-up");
    } else if (name == QStringLiteral("code")) {
        name = QStringLiteral("file-code");
    } else if (name == QStringLiteral("text")) {
        name = QStringLiteral("file-text");
    }
    return lucideIconNames().contains(name) || isStreamlineIconName(name)
        ? name
        : QStringLiteral("file");
} // architecture-check: allow-function-lines flat immutable extension-to-icon table

QString F4IconProvider::lucideFileIconName(QStringView rawFileName, bool directory)
{
    const QString key = factoryFileIcon(rawFileName.toString(), directory, QStringLiteral("lucide"));
    return factoryCatalogReference(QStringLiteral("lucide"), QStringLiteral("Asset.") + key).mid(6);
}

QUrl F4IconProvider::lucideSource(QStringView rawName, int logicalSize)
{
    const QString iconName = normalizedIconName(rawName);
    if (isStreamlineIconName(iconName)) {
        return streamlineSource(iconName);
    }
    const QString group = normalizedLogicalSize(logicalSize)
            >= LargeLucideIconThreshold
        ? QStringLiteral("lucide-gallery")
        : QStringLiteral("lucide");
    return QUrl(QStringLiteral("qrc:/F4QtHost/icons/%1/%2.svg")
                    .arg(group, iconName));
}

F4IconSet::F4IconSet(QObject *parent)
    : F4IconSet(defaultProviderId(), parent)
{
}

F4IconSet::F4IconSet(QString providerId, QObject *parent)
    : QObject(parent)
    , m_providerId(normalizedProviderId(std::move(providerId)))
{
    if (qGuiApp) {
        qGuiApp->installEventFilter(this);
    }
}

QStringList F4IconSet::workspaceIcons() const
{
    // Read the canonical file names, not the legacy aliases in the resource tree.
    static const QStringList icons = [] {
        QStringList result;
        QFile manifest(QStringLiteral(":/F4QtHost/icons/zoin/manifest.json"));
        if (manifest.open(QIODevice::ReadOnly)) {
            const auto files = QJsonDocument::fromJson(manifest.readAll()).object().value("icons").toArray();
            for (const auto &entry : files) {
                const QString file = entry.toObject().value("file").toString();
                if (file.endsWith(".svg"))
                    result.append(QStringLiteral("file:") + file.chopped(4));
            }
        }
        for (const auto &name : lucideIconNames())
            result.append(QStringLiteral("lucide:") + name);
        result.sort();
        return result;
    }();
    return icons;
}

QString F4IconSet::folderArtworkColor() const
{
    if (!zoin())
        return {};
    static const QString folderColor = []() -> QString {
        QFile manifest(QStringLiteral(":/F4QtHost/icons/zoin/manifest.json"));
        if (!manifest.open(QIODevice::ReadOnly))
            return {};
        const auto entries = QJsonDocument::fromJson(manifest.readAll())
            .object().value("icons").toArray();
        for (const auto &entry : entries) {
            const auto record = entry.toObject();
            if (record.value("kind").toString() == QStringLiteral("folder")) {
                const QColor color(record.value("color").toString());
                return color.isValid() ? color.name() : QString{};
            }
        }
        return {};
    }();
    return folderColor;
}

QString F4IconSet::name() const
{
    if (zoin()) return QStringLiteral("zoin");
    return m_iconSet == System
        ? QStringLiteral("system")
        : QStringLiteral("lucide");
}

void F4IconSet::setIconSet(IconSet iconSet)
{
    if (iconSet != Lucide && iconSet != System && iconSet != Zoin) {
        iconSet = Lucide;
    }
    if (m_iconSet == iconSet) {
        return;
    }
    m_iconSet = iconSet;
    emit iconSetChanged();
    advanceRevision();
}

void F4IconSet::setName(const QString &setName)
{
    const QString normalized = normalizedSetName(setName);
    setIconSet(normalized == QStringLiteral("system") ? System
        : normalized == QStringLiteral("zoin") ? Zoin : Lucide);
}

QUrl F4IconSet::iconSource(const QString &rawName,
                           int logicalSize,
                           qreal devicePixelRatio) const
{
    if (rawName.startsWith(shellBitmapPrefix)) {
        QUrl url;
        url.setScheme(QStringLiteral("image"));
        url.setHost(F4MenuBitmapProvider::providerId());
        url.setPath(u'/' + rawName.mid(shellBitmapPrefix.size()));
        return url;
    }
    const QString iconName = F4IconProvider::normalizedIconName(rawName);
    // These two drive-menu symbols are deliberately bundled brand marks, not
    // names delegated to a platform icon theme.  Keep their source stable
    // when the user switches between the Lucide and System icon sets.
    if (isStreamlineIconName(iconName)) {
        return streamlineSource(iconName);
    }
    if (m_iconSet != System) {
        return F4IconProvider::lucideSource(iconName, logicalSize);
    }
    return systemIconSource(QStringLiteral("theme"),
                            F4IconProvider::encodeRouteValue(iconName),
                            logicalSize,
                            devicePixelRatio,
                            0);
}

QUrl F4IconSet::rasterizedChromeSource(const QString &name, int logicalSize,
                                      qreal devicePixelRatio) const
{
    if (chromeResource(name).isEmpty())
        return {};
    return systemIconSource(QStringLiteral("chrome"), F4IconProvider::encodeRouteValue(name),
                            logicalSize, devicePixelRatio, 0);
}

QUrl F4IconSet::rasterizedLucideSource(const QString &rawName,
                                       int logicalSize,
                                       qreal devicePixelRatio) const
{
    const QString iconName = F4IconProvider::normalizedIconName(rawName);
    return systemIconSource(QStringLiteral("lucide"),
                            F4IconProvider::encodeRouteValue(iconName),
                            logicalSize,
                            devicePixelRatio,
                            0);
}

QUrl F4IconSet::rasterizedLucideSource(const QString &rawName,
                                       int logicalSize,
                                       qreal devicePixelRatio,
                                       const QColor &tint) const
{
    if (!tint.isValid()) {
        return rasterizedLucideSource(rawName, logicalSize,
                                     devicePixelRatio);
    }

    const QString iconName = F4IconProvider::normalizedIconName(rawName);
    return systemIconSource(
        QStringLiteral("lucide"),
        F4IconProvider::encodeRouteValue(iconName),
        logicalSize,
        devicePixelRatio,
        0,
        {{QStringLiteral("color"), tint.name(QColor::HexArgb)}});
}

QUrl F4IconSet::rasterizedLucideSource(const QString &rawName,
                                       int logicalSize,
                                       qreal devicePixelRatio,
                                       const QColor &tint,
                                       qreal strokeWidth) const
{
    const qreal normalizedStrokeWidth = normalizedLucideStrokeWidth(
        strokeWidth);
    if (normalizedStrokeWidth <= 0.0) {
        return rasterizedLucideSource(rawName, logicalSize,
                                     devicePixelRatio, tint);
    }

    const QString iconName = F4IconProvider::normalizedIconName(rawName);
    QList<QPair<QString, QString>> extraQuery{
        {QStringLiteral("strokeWidth"), QString::number(
            normalizedStrokeWidth, 'g', 12)}};
    if (tint.isValid()) {
        extraQuery.append({QStringLiteral("color"),
                           tint.name(QColor::HexArgb)});
    }
    return systemIconSource(
        QStringLiteral("lucide"),
        F4IconProvider::encodeRouteValue(iconName),
        logicalSize,
        devicePixelRatio,
        0,
        extraQuery);
}

qreal F4IconSet::lucideStrokeWidth(qreal logicalSize) const
{
    return F4IconProvider::lucideStrokeWidth(logicalSize);
}

QUrl F4IconSet::fileIconSource(const QString &localPath,
                               const QString &fileName,
                               bool directory,
                               int logicalSize,
                               qreal devicePixelRatio,
                               qulonglong version) const
{
    if (!system()) return fileAssetSource(factoryFileIcon(fileName, directory, name()),
                                          logicalSize, devicePixelRatio);
    return nativeFileSource(localPath, fileName, directory, logicalSize, devicePixelRatio, version);
}

QUrl F4IconSet::nativeFileSource(const QString &localPath, const QString &fileName,
                                 bool directory, int logicalSize, qreal devicePixelRatio,
                                 qulonglong version) const
{
    const QString catalog = QStringLiteral("system");
    const QString key = factoryFileIcon(fileName, directory, catalog);
    const QString fallback = factoryCatalogReference(catalog, QStringLiteral("Asset.") + key).mid(6);
    return systemIconSource(QStringLiteral("file"),
        F4IconProvider::encodeRouteValue(localPath), logicalSize, devicePixelRatio, version,
        {{QStringLiteral("name"), F4IconProvider::encodeRouteValue(fileName)},
         {QStringLiteral("dir"), directory ? QStringLiteral("1") : QStringLiteral("0")},
         {QStringLiteral("fallback"), fallback}});
}

QUrl F4IconSet::compactFileArtworkSource(const QString &source, int logicalSize,
                                      qreal devicePixelRatio) const
{
    const auto prefix = QStringLiteral("qrc:/F4QtHost/icons/zoin/");
    if (!source.startsWith(prefix) || !source.endsWith(QStringLiteral(".svg")))
        return QUrl(source);
    const auto asset = QStringView(source).sliced(prefix.size(), source.size() - prefix.size() - 4);
    if (asset.isEmpty() || asset.contains(u'/') || asset.contains(u'\\'))
        return QUrl(source);
    return systemIconSource(QStringLiteral("zoin"), F4IconProvider::encodeRouteValue(asset),
                            logicalSize, devicePixelRatio, 0);
}

QUrl F4IconSet::fileAssetSource(const QString &asset, int logicalSize, qreal devicePixelRatio) const
{
    QString reference = factoryCatalogReference(name(), QStringLiteral("Asset.") + asset);
    if (reference.isEmpty()) reference = factoryCatalogReference(name(), QStringLiteral("LegacyAsset.") + asset);
    if (reference.isEmpty()) {
        const QString fallback = factoryCatalogReference(name(), QStringLiteral("Fallback.file")).mid(6);
        reference = factoryCatalogReference(name(), QStringLiteral("Asset.") + fallback);
    }
    if (reference.startsWith(QStringLiteral("qrc:"))) return QUrl(reference);
    if (reference.startsWith(QStringLiteral("asset:"))) {
        return rasterizedLucideSource(reference.mid(6), logicalSize, devicePixelRatio);
    }
    return rasterizedLucideSource(asset, logicalSize, devicePixelRatio);
}

QUrl F4IconSet::catalogIconSource(const QString &theme, const QString &reference,
                                   int logicalSize, qreal devicePixelRatio) const
{
    if (reference.isEmpty() || reference==QStringLiteral("none")) return {};
    if (reference == QStringLiteral("apk:launcher"))
        return streamlineSource(QStringLiteral("android-logo"));
    if (reference == QStringLiteral("ipk:launcher"))
        return QUrl(QStringLiteral("qrc:/F4QtHost/icons/zoin/archives.svg"));
    if (reference == QStringLiteral("system:file"))
        return nativeFileSource({}, {}, false, logicalSize, devicePixelRatio, 0);
    if (reference.startsWith(QStringLiteral("asset:"))) {
        const QString asset=reference.mid(6);
        QString declared = factoryCatalogReference(theme,QStringLiteral("Asset.")+asset);
        if (declared.isEmpty()) declared = factoryCatalogReference(theme,QStringLiteral("LegacyAsset.")+asset);
        if (theme==QStringLiteral("zoin")) return QUrl(declared);
        if (theme!=QStringLiteral("lucide") && theme!=QStringLiteral("system")) return {};
        return rasterizedLucideSource(declared.startsWith(QStringLiteral("asset:")) ? declared.mid(6) : asset,logicalSize,devicePixelRatio);
    }
    if (reference.startsWith(QStringLiteral("native:"))) {
        if (theme!=QStringLiteral("system")) return {};
        return systemIconSource(QStringLiteral("theme"),F4IconProvider::encodeRouteValue(reference.mid(7)),logicalSize,devicePixelRatio,0);
    }
    if (reference.startsWith(QStringLiteral("file:"))) return QUrl::fromUserInput(reference.mid(5));
    return QUrl::fromUserInput(reference);
}

QVariantMap F4IconSet::previewFileStyle(const QString &catalog, QVariantMap style,
                                      const QVariantMap &context, int logicalSize,
                                      qreal devicePixelRatio)
{
    if (catalog != QStringLiteral("lucide") && catalog != QStringLiteral("zoin")
        && catalog != QStringLiteral("system")) {
        style.remove(QStringLiteral("icon"));
        return style;
    }
    auto *resolver = m_previewSets.value(catalog, nullptr);
    if (!resolver) {
        resolver = new F4IconSet(m_providerId, this);
        resolver->setName(catalog);
        m_previewSets.insert(catalog, resolver);
    }
    // Separate resolver context, shared policy: never change the live theme.
    return resolver->resolveFileStyle(std::move(style), context, logicalSize,
                                      devicePixelRatio, 0, false);
}

QVariantMap F4IconSet::resolveFileStyle(QVariantMap style, const QVariantMap &context,
                                          int logicalSize, qreal devicePixelRatio,
                                          qulonglong mtimeNanos, bool metadataDeferred) const
{
    const QVariantMap choices = style.value(QStringLiteral("iconChoices")).toMap();
    QVariantMap choice = choices.value(name()).toMap();
    const QVariantMap generic = choices.value(QStringLiteral("*")).toMap();
    if (!generic.isEmpty() && (choice.isEmpty()
        || generic.value(QStringLiteral("order")).toInt() < choice.value(QStringLiteral("order")).toInt())) {
        choice = generic;
    }
    const bool supplied = style.value(QStringLiteral("iconSource")).toString() == QStringLiteral("plugin");
    const bool overrideNative = choice.value(QStringLiteral("overrideNative")).toBool();
    const QString configuredIcon = style.value(QStringLiteral("icon")).toString();
    const QString semanticIcon = style.value(QStringLiteral("iconKey")).toString();
    // Finder tag dots are full-color swatches, including in monochrome themes.
    if (semanticIcon.startsWith(QStringLiteral("tag-dot:#")) && semanticIcon.size() == 15) {
        const QColor color(semanticIcon.mid(8));
        if (color.isValid()) {
            const auto source = systemIconSource(QStringLiteral("tag-dot"),
                F4IconProvider::encodeRouteValue(color.name()), logicalSize, devicePixelRatio, 0);
            style.insert(QStringLiteral("tintIcon"), false);
            style.remove(QStringLiteral("iconKey"));
            style.insert(QStringLiteral("icon"), source.toString());
            return style;
        }
    }
    const QString kind = choice.value(QStringLiteral("kind")).toString();
    const QString value = choice.value(QStringLiteral("value")).toString();
    const bool launcher = (kind == QStringLiteral("apk") || kind == QStringLiteral("ipk"))
        && value == QStringLiteral("launcher");
    if (!choice.isEmpty() && ((!supplied && (!system() || launcher)) || overrideNative)) {
        if (kind == QStringLiteral("none")) {
            style.remove(QStringLiteral("icon"));
            style.remove(QStringLiteral("iconKey"));
            style.insert(QStringLiteral("iconSource"), QStringLiteral("group"));
            return style;
        }
        QUrl source;
        if (launcher) {
            // A resource ID is versioned and authorized by the media broker.
            // Generating this URL never opens an archive or probes its path.
            QString resource = context.value(QStringLiteral("resourceId")).toString();
            if (resource.isEmpty())
                resource = context.value(QStringLiteral("source")).toMap().value(QStringLiteral("resourceId")).toString();
            if (resource.isEmpty()) {
                source = catalogIconSource(name(), kind + QStringLiteral(":launcher"), logicalSize, devicePixelRatio);
            } else {
                source = systemIconSource(QStringLiteral("file"), kind + u'/' + resource,
                                          logicalSize, devicePixelRatio, 0);
                source.setHost(QStringLiteral("f4package"));
            }
        } else if (kind == QStringLiteral("system") && value == QStringLiteral("file")) {
            const bool directory = context.value(QStringLiteral("isDir")).toBool()
                || context.value(QStringLiteral("isUp")).toBool();
            source = nativeFileSource(metadataDeferred ? QString() : context.value(QStringLiteral("localPath")).toString(),
                                      metadataDeferred ? QString() : context.value(QStringLiteral("name")).toString(),
                                      directory, logicalSize, devicePixelRatio, metadataDeferred ? 0 : mtimeNanos);
        }
        else if (kind == QStringLiteral("asset")) source = fileAssetSource(value, logicalSize, devicePixelRatio);
        else if (kind == QStringLiteral("file")) source = QUrl::fromUserInput(value);
        else if (kind == QStringLiteral("native") && system()) source = iconSource(value, logicalSize, devicePixelRatio);
        if (!source.isEmpty()) {
            style.remove(QStringLiteral("iconKey"));
            style.insert(QStringLiteral("icon"), source.toString());
            style.insert(QStringLiteral("iconSource"), QStringLiteral("group"));
            return style;
        }
    }
    if (supplied || choices.isEmpty()) {
        // Compatibility only: v1 styles had no provenance. New group choices
        // never use URL heuristics to decide priority.
        const bool legacyFallback = choices.isEmpty() && !supplied
            && (isZoinGalleryDefaultIcon(configuredIcon)
                || isF4SystemFileIcon(configuredIcon, providerId())
                || (system() && isF4BundledLucideIcon(configuredIcon)));
        if (!configuredIcon.isEmpty() && !legacyFallback) return style;
        if (!semanticIcon.isEmpty()) {
            style.insert(QStringLiteral("icon"), iconSource(semanticIcon, logicalSize, devicePixelRatio).toString());
            if (system()) style.remove(QStringLiteral("iconKey"));
            return style;
        }
    }
    style.remove(QStringLiteral("iconKey"));
    const bool isUp = context.value(QStringLiteral("isUp")).toBool();
    const bool directory =
        isUp || context.value(QStringLiteral("isDir")).toBool();
    const QString fileName = isUp
        ? QStringLiteral("..")
        : context.value(QStringLiteral("name")).toString();
    const bool genericSystemIcon = metadataDeferred && system();
    const QUrl iconSource = fileIconSource(
        genericSystemIcon
            ? QString()
            : context.value(QStringLiteral("localPath")).toString(),
        genericSystemIcon ? QString() : fileName,
        directory, logicalSize, devicePixelRatio,
        genericSystemIcon ? 0 : mtimeNanos);
    style.insert(QStringLiteral("icon"), iconSource.toString());
    return style;
}

void F4IconSet::refresh()
{
    advanceRevision();
}

QString F4IconSet::defaultProviderId()
{
    return QStringLiteral("f4icons");
}

QString F4IconSet::normalizedSetName(QStringView rawName)
{
    const QString name = rawName.toString().trimmed().toLower();
    if (name.isEmpty()) return QStringLiteral("zoin");
    // Preserve the previously saved name of the renamed theme.
    if (name == QStringLiteral("codex")) return QStringLiteral("zoin");
    return name == QStringLiteral("system") || name == QStringLiteral("zoin")
        ? name : QStringLiteral("lucide");
}

bool F4IconSet::eventFilter(QObject *watched, QEvent *event)
{
    if (event
        && (event->type() == QEvent::ThemeChange
            || (watched == qGuiApp
                && event->type() == QEvent::ApplicationPaletteChange))) {
        refresh();
    }
    return QObject::eventFilter(watched, event);
}

QUrl F4IconSet::systemIconSource(
    const QString &route,
    const QString &encodedValue,
    int logicalSize,
    qreal devicePixelRatio,
    qulonglong version,
    const QList<QPair<QString, QString>> &extraQuery) const
{
    QUrl url;
    url.setScheme(QStringLiteral("image"));
    url.setHost(m_providerId);
    url.setPath(QStringLiteral("/%1/%2").arg(route, encodedValue));

    QUrlQuery query;
    query.addQueryItem(QStringLiteral("size"), QString::number(
        F4IconProvider::normalizedLogicalSize(logicalSize)));
    query.addQueryItem(QStringLiteral("dpr"), QString::number(
        F4IconProvider::normalizedDevicePixelRatio(devicePixelRatio), 'g', 12));
    query.addQueryItem(QStringLiteral("revision"), QString::number(m_revision));
    if (version != 0) {
        query.addQueryItem(QStringLiteral("version"), QString::number(version));
    }
    for (const auto &[name, value] : extraQuery) {
        query.addQueryItem(name, value);
    }
    url.setQuery(query);
    return url;
}

void F4IconSet::advanceRevision()
{
    if (m_revision == std::numeric_limits<qulonglong>::max()) {
        m_revision = 1;
    } else {
        ++m_revision;
    }
    emit revisionChanged();
}
