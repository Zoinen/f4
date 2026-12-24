#include "QtMediaClient.h"
#include "QtMediaClientWire.h"

#include <ZoinGallery/MediaTimingTrace.h>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QMetaObject>
#include <QMutex>
#include <QPointer>
#include <QTcpSocket>
#include <QTimer>
#include <QWaitCondition>

#include <msgpack.hpp>

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

namespace
{
constexpr quint32 MaxMediaFrameSize = 2 * 1024 * 1024;
constexpr qint64 DefaultMaxChunkSize = 512 * 1024;
constexpr qint64 MaxQueuedWriteBytes = 4 * 1024 * 1024;
constexpr int MaxOutstandingRequests = 256;
constexpr qsizetype MaxPendingReleases = 1024;
constexpr int HandshakeTimeoutMs = 5000;

bool directoryOperation(const QString &operation)
{
    return operation == QStringLiteral("enumerateDirectoryPreview")
        || operation == QStringLiteral("resolveDirectoryPreview");
}

bool leasedOperation(const QString &operation)
{
    return operation == QStringLiteral("materialize") || directoryOperation(operation);
}

QVariantMap mediaRequestFields(const QString &requestId,
                               const QString &traceId,
                               const QString &operation,
                               const QString &resourceId,
                               qint64 offset, qint64 length)
{
    return {
        {QStringLiteral("requestId"), requestId},
        {QStringLiteral("traceId"), traceId},
        {QStringLiteral("operation"), operation},
        {QStringLiteral("resourceId"), resourceId},
        {QStringLiteral("offset"), offset},
        {QStringLiteral("requestedBytes"), length},
    };
}

bool parseEndpoint(const QString &endpoint, QString *host, quint16 *port)
{
    const int split = endpoint.lastIndexOf(QLatin1Char(':'));
    if (split <= 0 || split == endpoint.size() - 1) {
        return false;
    }
    bool ok = false;
    const int parsedPort = endpoint.mid(split + 1).toInt(&ok);
    if (!ok || parsedPort <= 0 || parsedPort > 65535) {
        return false;
    }
    QString parsedHost = endpoint.left(split);
    if (parsedHost.startsWith(QLatin1Char('['))
        && parsedHost.endsWith(QLatin1Char(']'))) {
        parsedHost = parsedHost.mid(1, parsedHost.size() - 2);
    }
    if (parsedHost.isEmpty()) {
        return false;
    }
    const QHostAddress parsedAddress(parsedHost);
    if (parsedHost.compare(QStringLiteral("localhost"),
                           Qt::CaseInsensitive) != 0
        && (parsedAddress.isNull() || !parsedAddress.isLoopback())) {
        return false;
    }
    *host = parsedHost;
    *port = static_cast<quint16>(parsedPort);
    return true;
}

struct BlockingState {
    QMutex mutex;
    QWaitCondition changed;
    QtMediaResult result;
    bool done = false;
    // The waiting decoder marks the request abandoned before it queues cancel.
    // Completion runs on the media worker, so this flag is the ownership
    // hand-off for a materialization which wins that queueing race.
    bool abandoned = false;
};
}

class QtMediaWorker final : public QObject
{
public:
    // False means the blocking caller has already abandoned the result. In
    // particular, finish() must not publish a materialized path after its lease
    // has been handed to the release queue.
    using Completion = std::function<bool(const QtMediaResult &)>;

    explicit QtMediaWorker(QtMediaClient *client)
        : m_client(client)
    {
    }

    void setInteractiveResource(const QString &resourceId)
    {
        m_interactiveResource = resourceId;
        m_focusPending = true;
        flushInteractiveFocus();
    }

    void flushInteractiveFocus()
    {
        if (m_ready && m_focusPending
            && sendMap({{QStringLiteral("type"), QStringLiteral("focus")},
                        {QStringLiteral("resourceId"), m_interactiveResource}}))
            m_focusPending = false;
    }

    void configure(QVariantMap advertisement)
    {
        const int protocol = advertisement.value(
            QStringLiteral("protocol")).toInt();
        QString host;
        quint16 port = 0;
        const QString endpoint = advertisement.value(
            QStringLiteral("endpoint")).toString();
        const QString nonce = advertisement.value(
            QStringLiteral("nonce")).toString();
        qint64 maxChunk = advertisement.value(
            QStringLiteral("maxChunkSize"), DefaultMaxChunkSize).toLongLong();
        maxChunk = std::clamp(maxChunk, qint64(1),
                              qint64(MaxMediaFrameSize - 1024));

        if (protocol != 1 || nonce.isEmpty()
            || !parseEndpoint(endpoint, &host, &port)) {
            discardPendingReleases();
            advanceReleaseScope();
            resetTransport(QStringLiteral("invalid media advertisement"),
                           false);
            m_configured = false;
            return;
        }

        const bool sameBroker = m_configured && m_host == host
            && m_port == port && m_nonce == nonce;
        if (!sameBroker) {
            discardPendingReleases();
            advanceReleaseScope();
#if defined(F4_MEDIA_CLIENT_TESTING)
            m_testRejectNextReleaseTransport = advertisement.value(
                QStringLiteral("_testRejectReleaseWritesUntilReconnect"))
                    .toBool();
            m_testSuccessfulMaterializeCompletionDelayMs = advertisement.value(
                QStringLiteral("_testSuccessfulMaterializeCompletionDelayMs"))
                    .toInt();
#endif
        }
        const bool unchanged = sameBroker && m_maxChunkSize == maxChunk;
        if (unchanged && m_socket
            && m_socket->state() != QAbstractSocket::UnconnectedState) {
            return;
        }

        resetTransport(QStringLiteral("media endpoint changed"), false);
        m_host = host;
        m_port = port;
        m_nonce = nonce;
        m_maxChunkSize = maxChunk;
        m_configured = true;
        ensureTimers();
        connectSocket();
    }

    void clearConfiguration()
    {
        m_configured = false;
        discardPendingReleases();
        advanceReleaseScope();
        resetTransport(QStringLiteral("media endpoint removed"), false);
    }

    void submit(const QString &requestId, const QString &traceId,
                const QString &operation,
                const QString &resourceId, qint64 offset, qint64 length,
                int timeoutMs, Completion completion, const QVariantMap &arguments = {})
    {
        if (requestId.isEmpty() || resourceId.isEmpty()
            || (operation != QStringLiteral("readRange")
                && operation != QStringLiteral("office")
                && operation != QStringLiteral("officeThumbnail")
                && operation != QStringLiteral("packageIcon")
                && !leasedOperation(operation))) {
            failDirect(requestId, operation, QStringLiteral("invalidRequest"),
                       QStringLiteral("invalid media request"),
                       std::move(completion));
            return;
        }
        if (operation == QStringLiteral("readRange")
            && (offset < 0 || length <= 0 || length > m_maxChunkSize)) {
            failDirect(requestId, operation, QStringLiteral("invalidRange"),
                       QStringLiteral("media range exceeds advertised bounds"),
                       std::move(completion));
            return;
        }
        if (!m_configured) {
            failDirect(requestId, operation, QStringLiteral("unavailable"),
                       QStringLiteral("media endpoint is unavailable"),
                       std::move(completion));
            return;
        }
        if (m_pending.size() >= MaxOutstandingRequests) {
            failDirect(requestId, operation, QStringLiteral("backpressure"),
                       QStringLiteral("too many outstanding media requests"),
                       std::move(completion));
            return;
        }

        Pending pending;
        pending.arguments = arguments;
        pending.traceId = traceId;
        pending.operation = operation;
        pending.resourceId = resourceId;
        pending.offset = offset;
        pending.length = length;
        pending.deadline = QDeadlineTimer(std::max(timeoutMs, 1));
        pending.completion = std::move(completion);
        pending.releaseScope = m_releaseScope;
        pending.queuedNs =
            ZoinGallery::MediaTimingTrace::monotonicNanoseconds();
        ZoinGallery::MediaTimingTrace::eventAt(
            QStringLiteral("qt.media.request.queued"), pending.queuedNs,
            ZoinGallery::MediaTimingTrace::mergedFields(
                mediaRequestFields(requestId, traceId, operation,
                                   resourceId, offset, length), {
                    {QStringLiteral("ready"), m_ready},
                    {QStringLiteral("pendingRequests"), m_pending.size() + 1},
                    {QStringLiteral("transportEpoch"),
                     QVariant::fromValue<qulonglong>(m_transportEpoch)},
                }));
        m_pending.insert(requestId, std::move(pending));
        scheduleDeadlineTimer();
        if (m_ready) {
            sendPending(requestId);
        } else if (!m_socket
                   || m_socket->state() == QAbstractSocket::UnconnectedState) {
            connectSocket();
        }
    }

    void cancel(const QString &requestId)
    {
        auto it = m_pending.find(requestId);
        if (it == m_pending.end()) {
            return;
        }
        if (it->sent) {
            sendMap({
                {QStringLiteral("type"), QStringLiteral("cancel")},
                {QStringLiteral("requestId"), requestId},
            });
        }
        releaseProvisional(it.value());
        Pending pending = std::move(it.value());
        m_pending.erase(it);
        scheduleDeadlineTimer();
        QtMediaResult result;
        result.errorCode = QStringLiteral("cancelled");
        result.error = QStringLiteral("media request canceled");
        finish(requestId, pending.operation, result,
               std::move(pending.completion));
    }

    void release(const QString &resourceId, const QString &leaseId,
                 quint64 releaseScope)
    {
        if (!m_configured || resourceId.isEmpty()) {
            return;
        }
        const quint64 effectiveScope = releaseScope != 0
            ? releaseScope : m_releaseScope;
        if (effectiveScope != m_releaseScope) {
            return;
        }
        for (const PendingRelease &pending : std::as_const(m_pendingReleases)) {
            if (pending.resourceId == resourceId
                && pending.leaseId == leaseId
                && pending.releaseScope == effectiveScope) {
                return;
            }
        }
        if (m_pendingReleases.size() >= MaxPendingReleases) {
            if (!m_releaseOverflowReported) {
                m_releaseOverflowReported = true;
                notifyTransportError(QStringLiteral(
                    "pending media release queue is full"));
            }
            return;
        }
        m_pendingReleases.push_back({
            QStringLiteral("release-%1").arg(++m_nextReleaseRequestId),
            resourceId, leaseId, effectiveScope, 0, false});
        flushPendingReleases();
    }

    void shutdown()
    {
        m_configured = false;
        discardPendingReleases();
        advanceReleaseScope();
        resetTransport(QStringLiteral("media client stopped"), false);
        if (m_deadlineTimer) {
            m_deadlineTimer->stop();
        }
        if (m_reconnectTimer) {
            m_reconnectTimer->stop();
        }
    }

private:
    struct Pending {
        QVariantMap arguments;
        QString traceId;
        QString operation;
        QString resourceId;
        qint64 offset = 0;
        qint64 length = 0;
        QDeadlineTimer deadline;
        Completion completion;
        QtMediaResult provisionalResult;
        quint64 transportEpoch = 0;
        quint64 releaseScope = 0;
        qint64 queuedNs = 0;
        qint64 sentNs = 0;
        bool sent = false;
        bool awaitingMaterializeAck = false;
        bool materializeAckSent = false;
    };

    struct PendingRelease {
        QString requestId;
        QString resourceId;
        QString leaseId;
        quint64 releaseScope = 0;
        quint64 transportEpoch = 0;
        bool sent = false;
    };

    void ensureTimers()
    {
        if (!m_deadlineTimer) {
            m_deadlineTimer = new QTimer(this);
            m_deadlineTimer->setSingleShot(true);
            m_deadlineTimer->setTimerType(Qt::PreciseTimer);
            connect(m_deadlineTimer, &QTimer::timeout, this,
                    [this]() {
#if defined(F4_MEDIA_CLIENT_TESTING)
                        ++m_deadlineTimerWakeCount;
#endif
                        expireRequests();
                    });
        }
        if (!m_reconnectTimer) {
            m_reconnectTimer = new QTimer(this);
            m_reconnectTimer->setSingleShot(true);
            connect(m_reconnectTimer, &QTimer::timeout, this,
                    [this]() { connectSocket(); });
        }
    }

    void scheduleDeadlineTimer()
    {
        if (!m_deadlineTimer) {
            return;
        }

        qint64 nearestMs = -1;
        const auto includeDeadline = [&nearestMs](const QDeadlineTimer &deadline) {
            const qint64 remainingMs = deadline.remainingTime();
            if (remainingMs < 0) {
                return;
            }
            if (nearestMs < 0 || remainingMs < nearestMs) {
                nearestMs = remainingMs;
            }
        };

        if (!m_ready && m_socket
            && m_socket->state() == QAbstractSocket::ConnectedState) {
            includeDeadline(m_handshakeDeadline);
        }
        for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it) {
            includeDeadline(it->deadline);
        }

        if (nearestMs < 0) {
            m_deadlineTimer->stop();
            return;
        }
        // QDeadlineTimer and QTimer may use different rounding rules. A
        // minimum one-millisecond delay prevents an early coarse deadline
        // observation from immediately re-queuing a zero-timer spin.
        m_deadlineTimer->start(static_cast<int>(std::clamp<qint64>(
            std::max<qint64>(nearestMs, 1), 1,
            std::numeric_limits<int>::max())));
    }

    void connectSocket()
    {
        if (!m_configured) {
            return;
        }
        if (m_socket
            && m_socket->state() != QAbstractSocket::UnconnectedState) {
            return;
        }
        if (m_socket) {
            m_socket->deleteLater();
        }
        m_socket = new QTcpSocket(this);
        m_socket->setReadBufferSize(MaxMediaFrameSize + 4);
        ++m_transportEpoch;
        m_handshakeDeadline = QDeadlineTimer(QDeadlineTimer::Forever);
#if defined(F4_MEDIA_CLIENT_TESTING)
        if (m_testRejectNextReleaseTransport) {
            m_testRejectedReleaseTransportEpoch = m_transportEpoch;
            m_testRejectNextReleaseTransport = false;
        }
#endif
        m_header.clear();
        m_payload.clear();
        m_expectedSize = 0;
        m_ready = false;
        notifyReady();

        ZoinGallery::MediaTimingTrace::event(
            QStringLiteral("qt.media.transport.connect.begin"), {
                {QStringLiteral("transportEpoch"),
                 QVariant::fromValue<qulonglong>(m_transportEpoch)},
                {QStringLiteral("pendingRequests"), m_pending.size()},
            });

        connect(m_socket, &QTcpSocket::connected, this, [this]() {
            ZoinGallery::MediaTimingTrace::event(
                QStringLiteral("qt.media.transport.connected"), {
                    {QStringLiteral("transportEpoch"),
                     QVariant::fromValue<qulonglong>(m_transportEpoch)},
                });
            m_handshakeDeadline = QDeadlineTimer(HandshakeTimeoutMs);
            scheduleDeadlineTimer();
            sendMap({
                {QStringLiteral("type"), QStringLiteral("hello")},
                {QStringLiteral("protocol"), 1},
                {QStringLiteral("nonce"), m_nonce},
            });
        });
        connect(m_socket, &QTcpSocket::readyRead, this,
                [this]() { processInput(); });
        connect(m_socket, &QTcpSocket::bytesWritten, this,
                [this](qint64) {
                    flushInteractiveFocus();
                    flushPendingAcks();
                    flushPendingReleases();
                });
        connect(m_socket, &QTcpSocket::disconnected, this, [this]() {
            handleDisconnect(QStringLiteral("media connection closed"));
        });
        connect(m_socket, &QTcpSocket::errorOccurred, this,
                [this](QAbstractSocket::SocketError) {
            handleDisconnect(m_socket ? m_socket->errorString()
                                      : QStringLiteral("media socket error"));
        });
        m_socket->connectToHost(m_host, m_port);
        scheduleDeadlineTimer();
    }

    bool sendMap(const QVariantMap &message)
    {
        if (!m_socket
            || m_socket->state() != QAbstractSocket::ConnectedState) {
            return false;
        }
        const QByteArray frame = QtMediaClientWire::frameFor(message,
                                                             MaxMediaFrameSize);
        if (frame.isEmpty()) {
            return false;
        }
        if (frame.size() > MaxQueuedWriteBytes
            || m_socket->bytesToWrite()
                > MaxQueuedWriteBytes - frame.size()) {
            return false;
        }
        const qint64 written = m_socket->write(frame);
        return written == frame.size();
    }

    bool sendRelease(const PendingRelease &pending)
    {
#if defined(F4_MEDIA_CLIENT_TESTING)
        if (m_transportEpoch == m_testRejectedReleaseTransportEpoch) {
            return false;
        }
#endif
        QVariantMap message{
            {QStringLiteral("type"), QStringLiteral("release")},
            {QStringLiteral("requestId"), pending.requestId},
            {QStringLiteral("resourceId"), pending.resourceId},
        };
        if (!pending.leaseId.isEmpty()) {
            message.insert(QStringLiteral("leaseId"), pending.leaseId);
        }
        return sendMap(message);
    }

    void flushPendingReleases()
    {
        if (!m_ready || m_flushingReleases) {
            return;
        }
        m_flushingReleases = true;
        for (qsizetype index = 0; index < m_pendingReleases.size();) {
            PendingRelease &pending = m_pendingReleases[index];
            if (pending.releaseScope != m_releaseScope) {
                m_pendingReleases.removeAt(index);
                continue;
            }
            if (pending.sent &&
                pending.transportEpoch == m_transportEpoch) {
                ++index;
                continue;
            }
            if (!sendRelease(pending)) {
                break;
            }
            pending.sent = true;
            pending.transportEpoch = m_transportEpoch;
            ++index;
        }
        m_flushingReleases = false;
        if (m_pendingReleases.size() < MaxPendingReleases) {
            m_releaseOverflowReported = false;
        }
    }

    void discardPendingReleases()
    {
        m_pendingReleases.clear();
        m_releaseOverflowReported = false;
    }

    void resetReleaseTransmissions()
    {
        for (PendingRelease &pending : m_pendingReleases) {
            pending.sent = false;
            pending.transportEpoch = 0;
        }
    }

    void releaseProvisional(const Pending &pending)
    {
        if (leasedOperation(pending.operation)
            && !pending.provisionalResult.leaseId.isEmpty()) {
            release(pending.resourceId,
                    pending.provisionalResult.leaseId,
                    pending.releaseScope);
        }
    }

    void advanceReleaseScope()
    {
        ++m_releaseScope;
        if (m_releaseScope == 0) {
            ++m_releaseScope;
        }
    }

    void sendPending(const QString &requestId)
    {
        auto it = m_pending.find(requestId);
        if (it == m_pending.end() || it->sent || !m_ready) {
            return;
        }
        QVariantMap message{
            {QStringLiteral("type"), QStringLiteral("request")},
            {QStringLiteral("requestId"), requestId},
            {QStringLiteral("op"), it->operation},
            {QStringLiteral("resourceId"), it->resourceId},
        };
        if (directoryOperation(it->operation)) {
            for (auto arg = it->arguments.cbegin(); arg != it->arguments.cend(); ++arg)
                if (arg.key() == QStringLiteral("names") || arg.key() == QStringLiteral("listingLeaseId"))
                    message.insert(arg.key(), arg.value());
        }
        if (it->operation == QStringLiteral("office")) {
            message.insert(QStringLiteral("query"), it->arguments.value(QStringLiteral("query")));
            message.insert(QStringLiteral("offset"), it->offset);
        }
        if (it->operation == QStringLiteral("readRange")) {
            message.insert(QStringLiteral("offset"), it->offset);
            message.insert(QStringLiteral("length"), it->length);
        }
        if (!it->traceId.isEmpty()) {
            message.insert(QStringLiteral("traceId"), it->traceId);
        }
        const qint64 sendStartedNs =
            ZoinGallery::MediaTimingTrace::monotonicNanoseconds();
        if (!sendMap(message)) {
            ZoinGallery::MediaTimingTrace::eventAt(
                QStringLiteral("qt.media.request.send_failed"),
                ZoinGallery::MediaTimingTrace::monotonicNanoseconds(),
                ZoinGallery::MediaTimingTrace::mergedFields(
                    mediaRequestFields(requestId, it->traceId,
                                       it->operation, it->resourceId,
                                       it->offset, it->length), {
                        {QStringLiteral("queueNs"),
                         sendStartedNs - it->queuedNs},
                    }));
            Pending pending = std::move(it.value());
            m_pending.erase(it);
            scheduleDeadlineTimer();
            QtMediaResult result;
            result.errorCode = QStringLiteral("backpressure");
            result.error = QStringLiteral("media request write queue is full");
            finish(requestId, pending.operation, result,
                   std::move(pending.completion));
            return;
        }
        it->sent = true;
        it->sentNs = sendStartedNs;
        it->transportEpoch = m_transportEpoch;
        ZoinGallery::MediaTimingTrace::eventAt(
            QStringLiteral("qt.media.request.sent"), sendStartedNs,
            ZoinGallery::MediaTimingTrace::mergedFields(
                mediaRequestFields(requestId, it->traceId, it->operation,
                                   it->resourceId, it->offset, it->length), {
                    {QStringLiteral("queueNs"), sendStartedNs - it->queuedNs},
                    {QStringLiteral("transportEpoch"),
                     QVariant::fromValue<qulonglong>(m_transportEpoch)},
                }));
    }

    void sendMaterializeAck(const QString &requestId)
    {
        auto it = m_pending.find(requestId);
        if (it == m_pending.end() || !it->awaitingMaterializeAck
            || it->materializeAckSent || !m_ready
            || it->transportEpoch != m_transportEpoch) {
            return;
        }
        const QtMediaResult &provisional = it->provisionalResult;
        if (!sendMap({
                {QStringLiteral("type"), QStringLiteral("ack")},
                {QStringLiteral("requestId"), requestId},
                {QStringLiteral("resourceId"), it->resourceId},
                {QStringLiteral("leaseId"), provisional.leaseId},
            })) {
            return;
        }
        it->materializeAckSent = true;
    }

    void flushPendingAcks()
    {
        if (!m_ready) {
            return;
        }
        const QStringList ids = m_pending.keys();
        for (const QString &requestId : ids) {
            sendMaterializeAck(requestId);
        }
    }

    void processInput()
    {
        while (m_socket && m_socket->bytesAvailable() > 0) {
            if (m_expectedSize == 0) {
                m_header.append(m_socket->read(4 - m_header.size()));
                if (m_header.size() < 4) {
                    return;
                }
                m_expectedSize = QtMediaClientWire::readBigEndianSize(m_header);
                m_header.clear();
                if (m_expectedSize == 0
                    || m_expectedSize > MaxMediaFrameSize) {
                    protocolFailure(QStringLiteral("invalid media frame size"));
                    return;
                }
                m_payload.clear();
                m_payload.reserve(static_cast<qsizetype>(m_expectedSize));
            }
            m_payload.append(m_socket->read(
                static_cast<qint64>(m_expectedSize) - m_payload.size()));
            if (m_payload.size() < static_cast<qsizetype>(m_expectedSize)) {
                return;
            }

            const QByteArray payload = std::move(m_payload);
            m_payload = {};
            m_expectedSize = 0;
            try {
                const auto object = msgpack::unpack(
                    payload.constData(), static_cast<size_t>(payload.size()));
                const QVariant decoded = QtMediaClientWire::unpackObject(object.get());
                if (decoded.metaType().id() != QMetaType::QVariantMap) {
                    protocolFailure(QStringLiteral("media frame is not a map"));
                    return;
                }
                handleMessage(decoded.toMap());
            } catch (const std::exception &error) {
                protocolFailure(QStringLiteral("invalid media MessagePack: %1")
                                    .arg(QString::fromUtf8(error.what())));
                return;
            }
        }
    }

    void handleMessage(const QVariantMap &message)
    {
        const QString type = message.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("hello")) {
            if (message.value(QStringLiteral("protocol")).toInt() != 1) {
                protocolFailure(QStringLiteral("unsupported media protocol"));
                return;
            }
            const qint64 serverMax = message.value(
                QStringLiteral("maxChunkSize"), m_maxChunkSize).toLongLong();
            m_maxChunkSize = std::clamp(serverMax, qint64(1),
                std::min(m_maxChunkSize,
                         qint64(MaxMediaFrameSize - 1024)));
            m_ready = true;
            if (!m_interactiveResource.isEmpty())
                setInteractiveResource(m_interactiveResource);
            else
                flushInteractiveFocus();
            m_handshakeDeadline = QDeadlineTimer(QDeadlineTimer::Forever);
            m_reconnectDelayMs = 100;
            notifyReady();
            ZoinGallery::MediaTimingTrace::event(
                QStringLiteral("qt.media.transport.ready"), {
                    {QStringLiteral("transportEpoch"),
                     QVariant::fromValue<qulonglong>(m_transportEpoch)},
                    {QStringLiteral("maxChunkSize"), m_maxChunkSize},
                    {QStringLiteral("pendingRequests"), m_pending.size()},
                });
            flushPendingAcks();
            flushPendingReleases();
            const QStringList ids = m_pending.keys();
            for (const QString &requestId : ids) {
                sendPending(requestId);
            }
            scheduleDeadlineTimer();
            return;
        }
        if (type == QStringLiteral("ack")) {
            handleMaterializeAck(message);
            return;
        }
        if (type == QStringLiteral("releaseAck")) {
            handleReleaseAck(message);
            return;
        }
        if (type != QStringLiteral("response") || !m_ready) {
            protocolFailure(QStringLiteral("unexpected media message"));
            return;
        }

        const QString requestId = message.value(
            QStringLiteral("requestId")).toString();
        auto it = m_pending.find(requestId);
        if (it == m_pending.end() || !it->sent
            || it->transportEpoch != m_transportEpoch) {
            // Late responses to timeout/cancel and responses from a replaced
            // transport are deliberately harmless.
            return;
        }
        if (it->awaitingMaterializeAck) {
            protocolFailure(QStringLiteral(
                "duplicate media response while awaiting lease ack"));
            return;
        }

        QtMediaResult result;
        result.ok = message.value(QStringLiteral("ok")).toBool();
        result.releaseScope = it->releaseScope;
        if (result.ok) {
            result.data = message.value(QStringLiteral("data")).toByteArray();
            result.path = message.value(QStringLiteral("path")).toString();
            result.leaseId = message.value(QStringLiteral("leaseId")).toString();
            result.entries = message.value(QStringLiteral("entries")).toList();
            result.size = message.value(QStringLiteral("size"), -1).toLongLong();
            result.endOfFile = message.value(QStringLiteral("endOfFile"),
                it->operation == QStringLiteral("readRange")
                    && result.data.size() < it->length).toBool();
            if (it->operation == QStringLiteral("readRange")
                && result.data.size() > it->length) {
                result.ok = false;
                result.errorCode = QStringLiteral("protocolError");
                result.error = QStringLiteral("media response exceeds requested range");
            } else if (it->operation == QStringLiteral("materialize")
                       && (result.path.isEmpty()
                           || result.leaseId.isEmpty())) {
                result.ok = false;
                result.errorCode = QStringLiteral("protocolError");
                result.error = QStringLiteral(
                    "materialize response has no path or lease id");
            }
            if (directoryOperation(it->operation)
                && (result.leaseId.isEmpty() || !message.contains(QStringLiteral("entries"))
                    || result.entries.size() > (it->operation == QStringLiteral("enumerateDirectoryPreview") ? 200 : 16))) {
                result.ok = false;
                result.errorCode = QStringLiteral("protocolError");
                result.error = QStringLiteral("invalid directory preview response");
            }
        } else {
            result.errorCode = message.value(
                QStringLiteral("errorCode"),
                QStringLiteral("requestFailed")).toString();
            result.error = message.value(
                QStringLiteral("error"),
                QStringLiteral("media request failed")).toString();
        }
        const qint64 receivedNs =
            ZoinGallery::MediaTimingTrace::monotonicNanoseconds();
        ZoinGallery::MediaTimingTrace::eventAt(
            QStringLiteral("qt.media.response.received"), receivedNs,
            ZoinGallery::MediaTimingTrace::mergedFields(
                mediaRequestFields(requestId, it->traceId, it->operation,
                                   it->resourceId, it->offset, it->length), {
                    {QStringLiteral("transportNs"), receivedNs - it->sentNs},
                    {QStringLiteral("totalNs"), receivedNs - it->queuedNs},
                    {QStringLiteral("bytes"), result.data.size()},
                    {QStringLiteral("materializedBytes"), result.size},
                    {QStringLiteral("ok"), result.ok},
                    {QStringLiteral("errorCode"), result.errorCode},
                    {QStringLiteral("error"), result.error},
                }));
        if (result.ok
            && leasedOperation(it->operation)) {
            it->provisionalResult = result;
            it->awaitingMaterializeAck = true;
            sendMaterializeAck(requestId);
            return;
        }
        if (!result.ok && leasedOperation(it->operation)
            && !result.leaseId.isEmpty()) {
            release(it->resourceId, result.leaseId, it->releaseScope);
        }
        Pending pending = std::move(it.value());
        m_pending.erase(it);
        scheduleDeadlineTimer();
        finish(requestId, pending.operation, result,
               std::move(pending.completion));
    }

    void handleMaterializeAck(const QVariantMap &message)
    {
        if (!m_ready) {
            protocolFailure(QStringLiteral("unexpected media lease ack"));
            return;
        }
        const QString requestId = message.value(
            QStringLiteral("requestId")).toString();
        auto it = m_pending.find(requestId);
        if (it == m_pending.end()) {
            // A confirmation racing timeout/cancel is stale and harmless.
            return;
        }
        const QString leaseId = message.value(
            QStringLiteral("leaseId")).toString();
        if (!it->sent || it->transportEpoch != m_transportEpoch
            || !it->awaitingMaterializeAck || !it->materializeAckSent
            || leaseId.isEmpty()
            || leaseId != it->provisionalResult.leaseId) {
            protocolFailure(QStringLiteral("invalid media lease ack"));
            return;
        }

        QtMediaResult result = it->provisionalResult;
        if (!message.value(QStringLiteral("ok")).toBool()) {
            releaseProvisional(it.value());
            result = {};
            result.errorCode = message.value(
                QStringLiteral("errorCode"),
                QStringLiteral("leaseAckFailed")).toString();
            result.error = message.value(
                QStringLiteral("error"),
                QStringLiteral("media lease acknowledgment failed"))
                               .toString();
        }
        const qint64 acknowledgedNs =
            ZoinGallery::MediaTimingTrace::monotonicNanoseconds();
        ZoinGallery::MediaTimingTrace::eventAt(
            QStringLiteral("qt.media.materialize.acknowledged"),
            acknowledgedNs,
            ZoinGallery::MediaTimingTrace::mergedFields(
                mediaRequestFields(requestId, it->traceId, it->operation,
                                   it->resourceId, it->offset, it->length), {
                    {QStringLiteral("totalNs"),
                     acknowledgedNs - it->queuedNs},
                    {QStringLiteral("bytes"), result.size},
                    {QStringLiteral("ok"), result.ok},
                    {QStringLiteral("errorCode"), result.errorCode},
                }));
        Pending pending = std::move(it.value());
        m_pending.erase(it);
        scheduleDeadlineTimer();
        finish(requestId, pending.operation, result,
               std::move(pending.completion));
    }

    void handleReleaseAck(const QVariantMap &message)
    {
        const QString requestId = message.value(
            QStringLiteral("requestId")).toString();
        if (requestId.isEmpty()) {
            protocolFailure(QStringLiteral("invalid media release ack"));
            return;
        }
        for (qsizetype index = 0; index < m_pendingReleases.size(); ++index) {
            const PendingRelease &pending = m_pendingReleases.at(index);
            if (pending.requestId != requestId) {
                continue;
            }
            const QString leaseId = message.value(
                QStringLiteral("leaseId")).toString();
            if (!message.value(QStringLiteral("ok")).toBool() ||
                leaseId != pending.leaseId) {
                protocolFailure(QStringLiteral("invalid media release ack"));
                return;
            }
            m_pendingReleases.removeAt(index);
            if (m_pendingReleases.size() < MaxPendingReleases) {
                m_releaseOverflowReported = false;
            }
            flushPendingReleases();
            return;
        }
        // Duplicate/late confirmation after a reconnect is idempotent.
    }

    void expireRequests()
    {
        if (!m_ready && m_socket
            && m_socket->state() == QAbstractSocket::ConnectedState
            && m_handshakeDeadline.hasExpired()) {
            protocolFailure(QStringLiteral("media handshake timed out"));
            return;
        }
        const QStringList ids = m_pending.keys();
        bool timedOutSentRequest = false;
        for (const QString &requestId : ids) {
            auto it = m_pending.find(requestId);
            if (it == m_pending.end() || !it->deadline.hasExpired()) {
                continue;
            }
            if (it->sent) {
                timedOutSentRequest = true;
                sendMap({
                    {QStringLiteral("type"), QStringLiteral("cancel")},
                    {QStringLiteral("requestId"), requestId},
                });
            }
            releaseProvisional(it.value());
            Pending pending = std::move(it.value());
            m_pending.erase(it);
            QtMediaResult result;
            result.errorCode = QStringLiteral("timeout");
            result.error = QStringLiteral("media request timed out");
            finish(requestId, pending.operation, result,
                   std::move(pending.completion));
        }
        // A timed-out request means the peer (or the VFS transport behind it)
        // is no longer making progress.  Do not leave the old socket around:
        // subsequent probes would otherwise reuse the same poisoned channel
        // and repeatedly consume the timeout budget.  Reconnect after all
        // expired completions have been delivered.
        if (timedOutSentRequest && m_socket) {
            protocolFailure(QStringLiteral("media request timed out; reconnecting"));
            return;
        }
        flushPendingAcks();
        flushPendingReleases();
        scheduleDeadlineTimer();
    }

    void handleDisconnect(const QString &message)
    {
        if (m_handlingDisconnect
            || (!m_ready && m_reconnectTimer
                && m_reconnectTimer->isActive())) {
            return;
        }
        m_handlingDisconnect = true;
        m_ready = false;
        m_handshakeDeadline = QDeadlineTimer(QDeadlineTimer::Forever);
        notifyReady();
        m_header.clear();
        m_payload.clear();
        m_expectedSize = 0;
        resetReleaseTransmissions();

        const QStringList ids = m_pending.keys();
        for (const QString &requestId : ids) {
            auto it = m_pending.find(requestId);
            if (it == m_pending.end() || !it->sent) {
                continue;
            }
            releaseProvisional(it.value());
            Pending pending = std::move(it.value());
            m_pending.erase(it);
            QtMediaResult result;
            result.errorCode = QStringLiteral("transportLost");
            result.error = message;
            finish(requestId, pending.operation, result,
                   std::move(pending.completion));
        }
        notifyTransportError(message);
        if (m_configured && m_reconnectTimer
            && !m_reconnectTimer->isActive()) {
            m_reconnectTimer->start(m_reconnectDelayMs);
            m_reconnectDelayMs = std::min(m_reconnectDelayMs * 2, 2000);
        }
        scheduleDeadlineTimer();
        m_handlingDisconnect = false;
    }

    void protocolFailure(const QString &message)
    {
        if (m_socket) {
            m_socket->blockSignals(true);
            m_socket->abort();
            m_socket->blockSignals(false);
        }
        handleDisconnect(message);
    }

    void resetTransport(const QString &message, bool reconnect)
    {
        m_ready = false;
        m_handshakeDeadline = QDeadlineTimer(QDeadlineTimer::Forever);
        notifyReady();
        if (m_socket) {
            m_socket->blockSignals(true);
            m_socket->abort();
            m_socket->deleteLater();
            m_socket = nullptr;
        }
        m_header.clear();
        m_payload.clear();
        m_expectedSize = 0;
        const auto pending = std::exchange(m_pending, {});
        scheduleDeadlineTimer();
        for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
            releaseProvisional(it.value());
            QtMediaResult result;
            result.errorCode = QStringLiteral("transportReset");
            result.error = message;
            finish(it.key(), it->operation, result, it->completion);
        }
        if (reconnect && m_configured) {
            connectSocket();
        }
    }

    void failDirect(const QString &requestId, const QString &operation,
                    const QString &code, const QString &message,
                    Completion completion)
    {
        QtMediaResult result;
        result.errorCode = code;
        result.error = message;
        finish(requestId, operation, result, std::move(completion));
    }

    void finish(const QString &requestId, const QString &operation,
                const QtMediaResult &result, Completion completion)
    {
#if defined(F4_MEDIA_CLIENT_TESTING)
        if (completion && result.ok
            && operation == QStringLiteral("materialize")
            && m_testSuccessfulMaterializeCompletionDelayMs > 0) {
            QThread::msleep(static_cast<unsigned long>(
                m_testSuccessfulMaterializeCompletionDelayMs));
        }
#endif
        bool publish = true;
        if (completion) {
            publish = completion(result);
        }
        if (publish) {
            if (QPointer<QtMediaClient> client = m_client) {
                QMetaObject::invokeMethod(client,
                    [client, requestId, operation, result]() {
                        if (client) {
                            client->completeFromWorker(
                                requestId, operation, result);
                        }
                    });
            }
        }
    }

    void notifyReady()
    {
        if (QPointer<QtMediaClient> client = m_client) {
            const bool ready = m_ready;
            // The negotiated/advertised bound remains useful while a new
            // connection is handshaking: decode workers can already split a
            // large logical range into requests the broker will accept.
            const qint64 maxChunk = m_maxChunkSize;
            QMetaObject::invokeMethod(client, [client, ready, maxChunk]() {
                if (client) {
                    client->setReadyFromWorker(ready, maxChunk);
                }
            });
        }
    }

    void notifyTransportError(const QString &message)
    {
        if (QPointer<QtMediaClient> client = m_client) {
            QMetaObject::invokeMethod(client, [client, message]() {
                if (client) {
                    client->transportErrorFromWorker(message);
                }
            });
        }
    }

    QPointer<QtMediaClient> m_client;
    QTcpSocket *m_socket = nullptr;
    QTimer *m_deadlineTimer = nullptr;
    QTimer *m_reconnectTimer = nullptr;
    QString m_host;
    quint16 m_port = 0;
    QString m_nonce;
    qint64 m_maxChunkSize = DefaultMaxChunkSize;
    QHash<QString, Pending> m_pending;
    QList<PendingRelease> m_pendingReleases;
    QByteArray m_header;
    QByteArray m_payload;
    quint32 m_expectedSize = 0;
    quint64 m_transportEpoch = 0;
    quint64 m_releaseScope = 0;
    quint64 m_nextReleaseRequestId = 0;
    QDeadlineTimer m_handshakeDeadline;
    int m_reconnectDelayMs = 100;
    bool m_configured = false;
    bool m_ready = false;
    QString m_interactiveResource;
    bool m_focusPending = false;
    bool m_handlingDisconnect = false;
    bool m_flushingReleases = false;
    bool m_releaseOverflowReported = false;
#if defined(F4_MEDIA_CLIENT_TESTING)
public:
    quint64 deadlineTimerWakeCountForTest() const
    {
        return m_deadlineTimerWakeCount;
    }

    bool deadlineTimerActiveForTest() const
    {
        return m_deadlineTimer && m_deadlineTimer->isActive();
    }

    int deadlineTimerRemainingTimeForTest() const
    {
        return m_deadlineTimer ? m_deadlineTimer->remainingTime() : -1;
    }

private:
    quint64 m_deadlineTimerWakeCount = 0;
    quint64 m_testRejectedReleaseTransportEpoch = 0;
    bool m_testRejectNextReleaseTransport = false;
    int m_testSuccessfulMaterializeCompletionDelayMs = 0;
#endif
};

QtMediaClient::QtMediaClient(QObject *parent)
    : QObject(parent)
    , m_worker(new QtMediaWorker(this))
{
    m_thread.setObjectName(QStringLiteral("f4-media-client"));
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
}

QtMediaClient::~QtMediaClient()
{
    if (m_worker && m_thread.isRunning()) {
        QMetaObject::invokeMethod(m_worker,
                                  [worker = m_worker]() { worker->shutdown(); },
                                  Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }
    m_worker = nullptr;
}

bool QtMediaClient::ready() const
{
    return m_ready.load(std::memory_order_acquire);
}

qint64 QtMediaClient::maxChunkSize() const
{
    return m_maxChunkSize.load(std::memory_order_acquire);
}

#if defined(F4_MEDIA_CLIENT_TESTING)
quint64 QtMediaClient::deadlineTimerWakeCountForTest() const
{
    quint64 wakeCount = 0;
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, &wakeCount]() {
            wakeCount = worker->deadlineTimerWakeCountForTest();
        }, Qt::BlockingQueuedConnection);
    }
    return wakeCount;
}

bool QtMediaClient::deadlineTimerActiveForTest() const
{
    bool active = false;
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, &active]() {
            active = worker->deadlineTimerActiveForTest();
        }, Qt::BlockingQueuedConnection);
    }
    return active;
}

int QtMediaClient::deadlineTimerRemainingTimeForTest() const
{
    int remainingTime = -1;
    if (m_worker) {
        QMetaObject::invokeMethod(
            m_worker, [worker = m_worker, &remainingTime]() {
                remainingTime = worker->deadlineTimerRemainingTimeForTest();
            }, Qt::BlockingQueuedConnection);
    }
    return remainingTime;
}
#endif

void QtMediaClient::configure(const QVariantMap &advertisement)
{
    if (!m_worker) {
        return;
    }
    const Qt::ConnectionType connectionType =
        QThread::currentThread() == &m_thread
        ? Qt::DirectConnection : Qt::BlockingQueuedConnection;
    QMetaObject::invokeMethod(m_worker,
        [worker = m_worker, advertisement]() {
            worker->configure(advertisement);
        }, connectionType);
}

void QtMediaClient::clearConfiguration()
{
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker,
            [worker = m_worker]() { worker->clearConfiguration(); });
    }
}

QString QtMediaClient::readRange(const QString &resourceId, qint64 offset,
                                 qint64 length, int timeoutMs)
{
    const QString requestId = nextRequestId();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker,
            [worker = m_worker, requestId, resourceId, offset, length,
             timeoutMs]() {
                worker->submit(requestId, {}, QStringLiteral("readRange"),
                               resourceId, offset, length, timeoutMs, {});
            });
    }
    return requestId;
}

QString QtMediaClient::officeChunk(const QString &resourceId, const QString &query, int offset)
{
    const QString id = nextRequestId();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, id, resourceId, query, offset] {
            worker->submit(id, {}, QStringLiteral("office"), resourceId, offset, 0,
                           65000, {}, {{QStringLiteral("query"), query}});
        });
    }
    return id;
}

QString QtMediaClient::materialize(const QString &resourceId, int timeoutMs)
{
    const QString requestId = nextRequestId();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker,
            [worker = m_worker, requestId, resourceId, timeoutMs]() {
                worker->submit(requestId, {}, QStringLiteral("materialize"),
                               resourceId, 0, 0, timeoutMs, {});
            });
    }
    return requestId;
}

void QtMediaClient::cancel(const QString &requestId)
{
    if (m_worker && !requestId.isEmpty()) {
        QMetaObject::invokeMethod(m_worker,
            [worker = m_worker, requestId]() { worker->cancel(requestId); });
    }
}

void QtMediaClient::setInteractiveResource(const QString &resourceId)
{
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker,
            [worker = m_worker, resourceId]() {
                worker->setInteractiveResource(resourceId);
            });
    }
}

void QtMediaClient::release(const QString &resourceId,
                            const QString &leaseId,
                            quint64 releaseScope)
{
    if (m_worker && !resourceId.isEmpty()) {
        QMetaObject::invokeMethod(m_worker,
            [worker = m_worker, resourceId, leaseId, releaseScope]() {
                worker->release(resourceId, leaseId, releaseScope);
            });
    }
}

QtMediaResult QtMediaClient::readRangeBlocking(
    const QString &resourceId, qint64 offset, qint64 length, int timeoutMs,
    const std::function<bool()> &isCanceled, const QString &traceId)
{
    return requestBlocking(QStringLiteral("readRange"), resourceId,
                           offset, length, timeoutMs, isCanceled, traceId);
}

QtMediaResult QtMediaClient::materializeBlocking(
    const QString &resourceId, int timeoutMs,
    const std::function<bool()> &isCanceled, const QString &traceId)
{
    return requestBlocking(QStringLiteral("materialize"), resourceId,
                           0, 0, timeoutMs, isCanceled, traceId);
}

QString QtMediaClient::nextRequestId()
{
    const quint64 value = m_nextRequest.fetch_add(1, std::memory_order_relaxed);
    return QStringLiteral("qt-%1").arg(value);
}

void QtMediaClient::setReadyFromWorker(bool nextReady, qint64 maxChunk)
{
    const bool changed = m_ready.exchange(nextReady,
        std::memory_order_acq_rel) != nextReady;
    m_maxChunkSize.store(maxChunk, std::memory_order_release);
    if (changed) {
        emit readyChanged();
    }
}

void QtMediaClient::completeFromWorker(const QString &requestId,
                                       const QString &operation,
                                       const QtMediaResult &result)
{
    if (!result.ok) {
        emit requestFailed(requestId, result.errorCode, result.error);
    } else if (operation == QStringLiteral("office")) {
        emit officeReady(requestId, result.data, result.size);
    } else if (operation == QStringLiteral("readRange")) {
        emit rangeReady(requestId, result.data, result.endOfFile);
    } else if (operation == QStringLiteral("materialize")) {
        emit materialized(requestId, result.path, result.leaseId, result.size);
    }
}

void QtMediaClient::transportErrorFromWorker(const QString &message)
{
    emit transportError(message);
}

QtMediaResult QtMediaClient::requestBlocking(
    const QString &operation, const QString &resourceId,
    qint64 offset, qint64 length, int timeoutMs,
    const std::function<bool()> &isCanceled, const QString &traceId, const QVariantMap &arguments)
{
    QtMediaResult immediateFailure;
    if (!m_worker) {
        immediateFailure.errorCode = QStringLiteral("unavailable");
        immediateFailure.error = QStringLiteral("media client is stopped");
        return immediateFailure;
    }
    if (QThread::currentThread() == thread()) {
        immediateFailure.errorCode = QStringLiteral("wrongThread");
        immediateFailure.error = QStringLiteral(
            "blocking media request cannot run on the client owner thread");
        return immediateFailure;
    }

    const auto state = std::make_shared<BlockingState>();
    const QString requestId = nextRequestId();
    ZoinGallery::MediaTimingTrace::Span blockingSpan(
        QStringLiteral("qt.media.blocking"),
        mediaRequestFields(requestId, traceId, operation, resourceId,
                           offset, length));
    QMetaObject::invokeMethod(m_worker,
        [worker = m_worker, state, requestId, traceId, operation, resourceId,
         offset, length, timeoutMs, arguments]() {
            worker->submit(requestId, traceId, operation, resourceId, offset, length,
                timeoutMs, [worker, state, operation, resourceId](
                               const QtMediaResult &result) {
                    bool accepted = false;
                    bool releaseMaterialization = false;
                    {
                        QMutexLocker locker(&state->mutex);
                        if (!state->done) {
                            accepted = !state->abandoned;
                            if (accepted) {
                                state->result = result;
                            } else {
                                releaseMaterialization = result.ok
                                    && leasedOperation(operation)
                                    && !result.leaseId.isEmpty();
                            }
                            state->done = true;
                            state->changed.wakeAll();
                        }
                    }
                    if (releaseMaterialization) {
                        worker->release(resourceId, result.leaseId,
                                        result.releaseScope);
                    }
                    return accepted;
                }, arguments);
        });

    QDeadlineTimer deadline(std::max(timeoutMs, 1));
    QMutexLocker locker(&state->mutex);
    while (!state->done && !deadline.hasExpired()) {
        if (isCanceled && isCanceled()) {
            state->abandoned = true;
            break;
        }
        state->changed.wait(&state->mutex,
                            static_cast<unsigned long>(std::min<qint64>(
                                std::max<qint64>(deadline.remainingTime(), 1),
                                50)));
    }
    if (!state->done) {
        // Mark abandonment while holding the same mutex as completion. If the
        // broker has already promoted a materialized lease and its worker is
        // merely waiting to complete this call, the callback above now owns
        // the responsibility to release that otherwise-unobservable lease.
        state->abandoned = true;
        locker.unlock();
        cancel(requestId);
        immediateFailure.errorCode = deadline.hasExpired()
            ? QStringLiteral("timeout") : QStringLiteral("cancelled");
        immediateFailure.error = deadline.hasExpired()
            ? QStringLiteral("media request timed out")
            : QStringLiteral("media request canceled");
        blockingSpan.set(QStringLiteral("ok"), false);
        blockingSpan.set(QStringLiteral("errorCode"),
                         immediateFailure.errorCode);
        return immediateFailure;
    }
    blockingSpan.set(QStringLiteral("ok"), state->result.ok);
    blockingSpan.set(QStringLiteral("bytes"), state->result.data.size());
    blockingSpan.set(QStringLiteral("materializedBytes"), state->result.size);
    blockingSpan.set(QStringLiteral("errorCode"), state->result.errorCode);
    return state->result;
}

QtMediaResult QtMediaClient::officeThumbnailBlocking(
    const QString &resourceId, const std::function<bool()> &isCanceled)
{
    return requestBlocking(QStringLiteral("officeThumbnail"), resourceId, 0, 0, 15000, isCanceled, {});
}

QtMediaResult QtMediaClient::packageIconBlocking(
    const QString &resourceId, const std::function<bool()> &isCanceled)
{
    return requestBlocking(QStringLiteral("packageIcon"), resourceId, 0, 0, 4000, isCanceled, {});
}

QtMediaResult QtMediaClient::directoryPreviewBlocking(
    const QString &operation, const QString &resourceId,
    const QVariantMap &arguments, int timeoutMs,
    const std::function<bool()> &isCanceled)
{
    return requestBlocking(operation, resourceId, 0, 0, timeoutMs, isCanceled, {}, arguments);
}
