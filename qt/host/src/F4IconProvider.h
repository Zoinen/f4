#pragma once

#include <QHash>

#include <QColor>
#include <QCache>
#include <QIcon>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPair>
#include <QQuickImageProvider>
#include <QRegularExpression>
#include <QString>
#include <QStringView>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantMap>

#include <memory>
#include <mutex>

// The native icon lookup is kept behind this small interface so the image
// provider can be tested without depending on the host desktop's icon theme.
class F4IconProviderBackend
{
public:
    virtual ~F4IconProviderBackend() = default;

    virtual QIcon iconForName(const QString &name) const = 0;
    virtual QIcon iconForFile(const QString &localPath,
                              const QString &fileName,
                              bool directory) const = 0;
};

class F4IconProvider final : public QQuickImageProvider
{
public:
    explicit F4IconProvider(
        std::unique_ptr<F4IconProviderBackend> backend = {},
        bool testPatternEnabled = false);
    ~F4IconProvider() override;

    QImage requestImage(const QString &id,
                        QSize *size,
                        const QSize &requestedSize) override;

    // Public helpers keep URL construction/parsing and high-DPI behavior
    // deterministic in unit tests and in future non-QML callers.
    static QString encodeRouteValue(QStringView value);
    static QString decodeRouteValue(QStringView value, bool *ok = nullptr);
    static QString routeId(const QUrl &url);
    static int normalizedLogicalSize(int logicalSize);
    static qreal normalizedDevicePixelRatio(qreal devicePixelRatio);
    static QSize physicalSize(int logicalSize, qreal devicePixelRatio);
    // Shared by native files and package launchers. Measure the source once,
    // then fit the cropped artwork to each requested physical pixel size.
    static QRect nonTransparentBounds(const QImage &image);
    static QImage imageAtPhysicalSize(QImage source, const QSize &targetSize);
    static qreal lucideStrokeWidth(qreal logicalSize);
    static QString normalizedIconName(QStringView name);
    static QString lucideFileIconName(QStringView fileName, bool directory);
    static QUrl lucideSource(QStringView name, int logicalSize);

private:
    struct ImageRequest {
        QString route;
        QString primary;
        QUrlQuery query;
        int logicalSize = 16;
        qreal devicePixelRatio = 1.0;
        qreal renderDevicePixelRatio = 1.0;
        qreal strokeWidth = 0.0;
        QSize targetSize;
    };

    bool parseImageRequest(const QString &id,
                           const QSize &requestedSize,
                           ImageRequest &request) const;
    QImage renderTestPattern(const ImageRequest &request,
                             QSize *size) const;
    QImage renderLucideRequest(const ImageRequest &request,
                               QSize *size) const;
    QImage renderArtworkRequest(const ImageRequest &request, QSize *size) const;
    QImage renderNativeRequest(const ImageRequest &request,
                               QSize *size);

    std::unique_ptr<F4IconProviderBackend> m_backend;
    QCache<qint64, QRect> m_nativeArtworkBounds{4096};
    bool m_testPatternEnabled = false;
    std::mutex m_mutex;
};

// Ready, bounded menu pixels bypass the asynchronous native/file lookup queue.
// This provider never performs I/O or calls into a Shell extension.
class F4MenuBitmapProvider final : public QQuickImageProvider
{
public:
    F4MenuBitmapProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    static QString providerId() { return QStringLiteral("f4menubitmap"); }
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};

class F4IconSet final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(IconSet iconSet READ iconSet WRITE setIconSet NOTIFY iconSetChanged)
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY iconSetChanged)
    Q_PROPERTY(bool system READ system NOTIFY iconSetChanged)
    Q_PROPERTY(bool fileIconsAreFullColor READ fileIconsAreFullColor
               NOTIFY iconSetChanged)
    Q_PROPERTY(QString folderArtworkColor READ folderArtworkColor NOTIFY iconSetChanged)
    Q_PROPERTY(qulonglong revision READ revision NOTIFY revisionChanged)

public:
    enum IconSet {
        Lucide,
        System,
        Zoin,
    };
    Q_ENUM(IconSet)

    explicit F4IconSet(QObject *parent = nullptr);
    explicit F4IconSet(QString providerId, QObject *parent = nullptr);

    IconSet iconSet() const { return m_iconSet; }
    QString name() const;
    bool system() const { return m_iconSet == System; }
    // Lucide SVGs are masks and are intentionally tinted by QML. Native file
    // icons may contain several colors and must be displayed by an Image
    // without IconLabel.icon.color/SourceIn recoloring.
    bool fileIconsAreFullColor() const { return m_iconSet != Lucide; }
    bool zoin() const { return m_iconSet == Zoin; }
    QString folderArtworkColor() const;
    qulonglong revision() const { return m_revision; }
    QString providerId() const { return m_providerId; }

    void setIconSet(IconSet iconSet);
    void setName(const QString &name);

    Q_INVOKABLE QUrl iconSource(const QString &name,
                                int logicalSize,
                                qreal devicePixelRatio) const;
    Q_INVOKABLE QUrl rasterizedChromeSource(const QString &name,
                                            int logicalSize,
                                            qreal devicePixelRatio) const;
    Q_INVOKABLE QUrl rasterizedLucideSource(const QString &name,
                                            int logicalSize,
                                            qreal devicePixelRatio) const;
    Q_INVOKABLE QUrl rasterizedLucideSource(const QString &name,
                                            int logicalSize,
                                            qreal devicePixelRatio,
                                            const QColor &tint) const;
    Q_INVOKABLE QUrl rasterizedLucideSource(const QString &name,
                                            int logicalSize,
                                            qreal devicePixelRatio,
                                            const QColor &tint,
                                            qreal strokeWidth) const;
    Q_INVOKABLE qreal lucideStrokeWidth(qreal logicalSize) const;
    Q_INVOKABLE QUrl compactFileArtworkSource(const QString &source, int logicalSize,
                                             qreal devicePixelRatio) const;
    Q_INVOKABLE QUrl fileIconSource(const QString &localPath,
                                    const QString &fileName,
                                    bool directory,
                                    int logicalSize,
                                    qreal devicePixelRatio,
                                    qulonglong version = 0) const;
    Q_INVOKABLE void refresh();
    Q_INVOKABLE QStringList workspaceIcons() const;
    Q_INVOKABLE QUrl fileAssetSource(const QString &asset, int logicalSize, qreal devicePixelRatio) const;
    Q_INVOKABLE QUrl catalogIconSource(const QString &theme, const QString &reference,
                                       int logicalSize, qreal devicePixelRatio) const;
    Q_INVOKABLE QVariantMap resolveFileStyle(QVariantMap style, const QVariantMap &context,
                                             int logicalSize, qreal devicePixelRatio,
                                             qulonglong mtimeNanos = 0, bool metadataDeferred = false) const;
    Q_INVOKABLE QVariantMap previewFileStyle(const QString &catalog, QVariantMap style,
                                             const QVariantMap &context, int logicalSize,
                                             qreal devicePixelRatio);

    static QString defaultProviderId();
    static QString normalizedSetName(QStringView name);

signals:
    void iconSetChanged();
    void revisionChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QUrl nativeFileSource(const QString &localPath, const QString &fileName,
                          bool directory, int logicalSize, qreal devicePixelRatio,
                          qulonglong version) const;
    QUrl systemIconSource(const QString &route,
                          const QString &encodedValue,
                          int logicalSize,
                          qreal devicePixelRatio,
                          qulonglong version,
                          const QList<QPair<QString, QString>> &extraQuery = {}) const;
    void advanceRevision();

    QString m_providerId;
    IconSet m_iconSet = Zoin;
    qulonglong m_revision = 1;
    QHash<QString, F4IconSet *> m_previewSets;
};
