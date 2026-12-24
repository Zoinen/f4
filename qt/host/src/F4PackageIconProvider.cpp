#include "F4PackageIconProvider.h"
#include "F4IconProvider.h"
#include "../../../third_party/ZoinGallery/Decoders/WebpCodec.h"

#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QUrlQuery>

#include <algorithm>

namespace {
constexpr int RasterEdge = 256;
constexpr int MaxSourceEdge = 2048;

QImage decodeLayer(const QVariantMap &layer)
{
    const auto format = layer.value(QStringLiteral("format")).toString();
    QByteArray data = layer.value(QStringLiteral("data")).toByteArray();
    if (data.isEmpty() || data.size() > 768 * 1024)
        return {};
    if (format == QStringLiteral("color")) {
        const QColor color(QString::fromLatin1(data));
        if (!color.isValid())
            return {};
        QImage image(1, 1, QImage::Format_ARGB32_Premultiplied);
        image.fill(color);
        return image;
    }
    if (format == QStringLiteral("svg")) {
        QSvgRenderer renderer(data);
        if (!renderer.isValid())
            return {};
        QImage image(RasterEdge, RasterEdge, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        renderer.render(&painter);
        return image;
    }
    if (format == QStringLiteral("webp")) {
        const auto features = WebpCodec::readFeatures(data);
        if (!features.isValid() || features.hasAnimation ||
            features.size.width() > MaxSourceEdge || features.size.height() > MaxSourceEdge)
            return {};
        return WebpCodec::decode(data, QSize(RasterEdge, RasterEdge));
    }
    if (format != QStringLiteral("png") && format != QStringLiteral("jpeg"))
        return {};
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, format.toLatin1());
    reader.setAutoDetectImageFormat(false);
    const QSize size = reader.size();
    if (size.isEmpty() || size.width() > MaxSourceEdge || size.height() > MaxSourceEdge)
        return {};
    if (qMax(size.width(), size.height()) > RasterEdge)
        reader.setScaledSize(size.scaled(RasterEdge, RasterEdge, Qt::KeepAspectRatio));
    return reader.read();
}

QImage artwork(const QVariantList &layers)
{
    if (layers.size() == 1)
        return decodeLayer(layers.first().toMap());
    if (layers.size() != 2)
        return {};
    const QImage background = decodeLayer(layers.first().toMap());
    const QImage foreground = decodeLayer(layers.last().toMap());
    if (foreground.isNull() || background.isNull())
        return {};
    QImage image(RasterEdge, RasterEdge, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QPainterPath mask;
    mask.addRoundedRect(image.rect(), RasterEdge / 5, RasterEdge / 5);
    painter.setClipPath(mask);
    // Adaptive icons reserve the outer 18 of 108 units on each side for motion.
    constexpr int inset = RasterEdge / 4;
    const QRect bounds = image.rect().adjusted(-inset, -inset, inset, inset);
    painter.drawImage(bounds, background);
    painter.drawImage(bounds, foreground);
    return image;
}

QImage packageFallback(bool ipk)
{
    QImage image(128, 128, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    if (ipk) {
        QSvgRenderer renderer(QStringLiteral(":/F4QtHost/icons/zoin/archives.svg"));
        renderer.setAspectRatioMode(Qt::KeepAspectRatio);
        renderer.render(&painter);
        return image;
    }
    QSvgRenderer renderer(QStringLiteral(":/F4QtHost/icons/streamline/android-logo.svg"));
    renderer.render(&painter);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(image.rect(), QColor(0x65, 0xc4, 0x66));
    return image;
}
}

class F4PackageIconProvider::Response final : public QQuickImageResponse
{
public:
    explicit Response(QSize size) : target(size) {}
    void cancel() override { canceled.store(true); }
    QQuickTextureFactory *textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(image);
    }
    void complete(const QImage &source)
    {
        if (!canceled.load() && !source.isNull())
            image = F4IconProvider::imageAtPhysicalSize(source, target);
        emit finished();
    }
    std::atomic_bool canceled{false};
    const QSize target;
    QImage image;
};

F4PackageIconProvider::F4PackageIconProvider(Fetch fetch) : m_fetch(std::move(fetch))
{
    m_pool.setMaxThreadCount(2);
    m_resizePool.setMaxThreadCount(1);
}

F4PackageIconProvider::~F4PackageIconProvider()
{
    m_stopping.store(true);
    m_pool.waitForDone();
    m_resizePool.waitForDone();
}

QQuickImageResponse *F4PackageIconProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    const QUrl url(QStringLiteral("image://f4package/") + id);
    const QUrlQuery query(url);
    // Share both workers and the cache budget. Include the kind in the key
    // because packages without artwork use different fallback icons.
    const QString resource = url.path().section('/', 2);
    QSize size = requestedSize;
    if (size.isEmpty())
        size = F4IconProvider::physicalSize(query.queryItemValue("size").toInt(),
                                            query.queryItemValue("dpr").toDouble());
    auto *response = new Response(size.boundedTo(QSize(1024, 1024)));
    QMutexLocker locker(&m_mutex);
    if (const auto *cached = m_cache.object(resource)) {
        // A warm resize must not queue behind two slow range requests.
        const QImage image = *cached;
        locker.unlock();
        m_resizePool.start([response, image] { response->complete(image); });
        return response;
    }
    auto &requests = m_pending[resource];
    requests.append(response);
    if (requests.size() == 1)
        m_pool.start([this, resource] { load(resource); });
    return response;
}

void F4PackageIconProvider::load(const QString &resource)
{
    QImage image;
    QList<Response *> requests;
    // Once cancellation is observed, detach this batch. New demand can start
    // another request while the canceled transport operation unwinds.
    auto canceled = [&] {
        QMutexLocker locker(&m_mutex);
        if (!requests.isEmpty())
            return true;
        auto it = m_pending.find(resource);
        if (!m_stopping.load() && std::any_of(it->cbegin(), it->cend(),
                [](Response *r) { return !r->canceled.load(); }))
            return false;
        requests = m_pending.take(resource);
        return true;
    };
    if (!canceled()) {
        const auto result = m_fetch(resource.section('/', -1), canceled);
        if (!canceled()) {
            image = artwork(result.entries);
            // Trim once on the decode worker, after composing adaptive layers
            // so that their relative positions and shadows survive resizing.
            const QRect bounds = F4IconProvider::nonTransparentBounds(image);
            if (bounds.isEmpty()) {
                static const QImage android = packageFallback(false);
                static const QImage archive = packageFallback(true);
                image = resource.startsWith(QStringLiteral("ipk/")) ? archive : android;
            } else if (bounds != image.rect()) {
                image = image.copy(bounds);
            }
            // IDs include the source version. Cache negative results for a
            // malformed package, but never a timeout or a lost connection.
            if (result.ok) {
                QMutexLocker locker(&m_mutex);
                m_cache.insert(resource, new QImage(image), qMax<qsizetype>(4096, image.sizeInBytes()));
            }
        }
    }
    if (requests.isEmpty()) {
        QMutexLocker locker(&m_mutex);
        requests = m_pending.take(resource);
    }
    for (auto *response : std::as_const(requests))
        response->complete(image);
}
