#pragma once

#include "QtMediaClient.h"

#include <QCache>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickAsyncImageProvider>
#include <QThreadPool>

// Separate from Qt's shared asynchronous image loader so a slow archive
// cannot delay normal icons or contend for the native shell provider lock.
class F4PackageIconProvider final : public QQuickAsyncImageProvider
{
public:
    using Fetch = std::function<QtMediaResult(const QString &, const std::function<bool()> &)>;
    explicit F4PackageIconProvider(Fetch fetch);
    ~F4PackageIconProvider() override;
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    class Response;
    void load(const QString &resource);

    Fetch m_fetch;
    QMutex m_mutex;
    QHash<QString, QList<Response *>> m_pending;
    QCache<QString, QImage> m_cache{16 * 1024 * 1024};
    std::atomic_bool m_stopping{false};
    QThreadPool m_pool;
    QThreadPool m_resizePool;
};
