#include "F4GalleryBridge.h"
#include "F4GallerySourceDescriptor.h"
#include "F4IconProvider.h"
#include "NavigationBenchmarkTrace.h"
#include "ViewerCoordinator.h"

#include <QGuiApplication>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include <ZoinGallery/GallerySession.h>
#include <ZoinGallery/GalleryRuntime.h>
#include <ZoinGallery/MediaTimingTrace.h>

#include <algorithm>
#include <utility>

namespace
{
constexpr int GalleryIconLogicalSize = 128;
constexpr int CatalogMetadataChunkLimit = 8;
constexpr int CatalogMetadataCursorWindowChunks = 8;
constexpr int MaximumDeferredCatalogPageRows = 256;

QVariantMap shellFromScene(const QVariantMap &scene)
{
    const QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    if (!shell.isEmpty()) {
        return shell;
    }

    const QVariantList frames = scene.value(QStringLiteral("frames")).toList();
    for (auto it = frames.crbegin(); it != frames.crend(); ++it) {
        const QVariantMap frame = it->toMap();
        const QString kind = frame.value(QStringLiteral("kind")).toString();
        if (kind == QStringLiteral("shell") || kind == QStringLiteral("panels")) {
            return frame;
        }
    }
    return {};
}

bool usefulLocalCatalogPreview(const QString &sourceKind,
                               bool previewCapable,
                               const QVariantList &entries)
{
    if (sourceKind != QStringLiteral("local") || !previewCapable) {
        return false;
    }
    return std::any_of(entries.cbegin(), entries.cend(),
                       [](const QVariant &value) {
        const QString name = value.toMap().value(
            QStringLiteral("name")).toString();
        return !name.isEmpty() && name != QStringLiteral("..");
    });
}


bool catalogIntegerValue(const QVariant &value, qlonglong *result = nullptr)
{
    const int type = value.metaType().id();
    const bool integer = type == QMetaType::Char
        || type == QMetaType::SChar || type == QMetaType::UChar
        || type == QMetaType::Short || type == QMetaType::UShort
        || type == QMetaType::Int || type == QMetaType::UInt
        || type == QMetaType::LongLong || type == QMetaType::ULongLong;
    if (!integer) {
        return false;
    }
    bool ok = false;
    const qlonglong converted = value.toLongLong(&ok);
    if (!ok) {
        return false;
    }
    if (result) {
        *result = converted;
    }
    return true;
}

using F4GallerySourceDescriptor::insertSourceDescriptorFields;

void insertCatalogDisplayFields(QVariantMap *entry,
                                const QVariantMap &source,
                                bool metadataDeferred)
{
    for (const QString &key : {QStringLiteral("displayFields"),
                               QStringLiteral("displayBaseName"),
                               QStringLiteral("displayExtension")}) {
        if (source.contains(key)) {
            entry->insert(key, source.value(key));
        }
    }
    if (source.contains(QStringLiteral("localPath"))) {
        entry->insert(QStringLiteral("localPath"),
                      source.value(QStringLiteral("localPath")));
    } else if (!metadataDeferred
               && source.contains(QStringLiteral("path"))) {
        entry->insert(QStringLiteral("localPath"),
                      source.value(QStringLiteral("path")));
    }
    for (const QString &key : {QStringLiteral("isHidden"),
                               QStringLiteral("isImage"),
                               QStringLiteral("thumbnailKind"),
                               QStringLiteral("sizeText"),
                               QStringLiteral("sizeCalculated"),
                               QStringLiteral("highlightStyleId")}) {
        if (source.contains(key)) {
            entry->insert(key, source.value(key));
        }
    }
    if (source.contains(QStringLiteral("mtimeNanos"))) {
        entry->insert(QStringLiteral("mtimeNs"),
                      source.value(QStringLiteral("mtimeNanos")));
    }
    if (source.contains(QStringLiteral("mtime"))) {
        entry->insert(QStringLiteral("mtimeText"),
                      source.value(QStringLiteral("mtime")));
    }
    if (source.contains(QStringLiteral("mode"))) {
        entry->insert(QStringLiteral("modeText"),
                      source.value(QStringLiteral("mode")));
    }
    // The gallery ignores top-level metadata aliases on deferred rows.
    // Publish known labels on the first frame of every catalog revision.
    if (metadataDeferred) {
        QVariantMap fields = entry->value(QStringLiteral("displayFields")).toMap();
        for (const QString &key : {QStringLiteral("sizeText"),
                                   QStringLiteral("mtimeText"),
                                   QStringLiteral("modeText")}) {
            const auto label = entry->constFind(key);
            if (label != entry->cend() && !label->toString().isEmpty()) {
                fields.insert(key, *label);
            }
        }
        if (!fields.isEmpty()) {
            entry->insert(QStringLiteral("displayFields"), fields);
        }
    }
}

QVariantMap resolveFileIconStyle(F4IconSet *iconSet, QVariantMap style,
                                 const QVariantMap &context, bool metadataDeferred,
                                 qreal devicePixelRatio, qulonglong mtimeNanos)
{
    return iconSet ? iconSet->resolveFileStyle(style, context, GalleryIconLogicalSize,
                                              devicePixelRatio, mtimeNanos, metadataDeferred) : style;
}

QVariantMap normalizedCatalogEntry(
    const QVariantMap &source, const QVariantMap &styles,
    bool metadataDeferred, qsizetype fallbackRow,
    F4IconSet *iconSet, qreal devicePixelRatio)
{
    QVariantMap entry{
        {QStringLiteral("entryId"),
         source.value(QStringLiteral("entryId"))},
        {QStringLiteral("index"),
         source.value(QStringLiteral("index"), fallbackRow)},
        {QStringLiteral("name"), source.value(QStringLiteral("name"))},
        {QStringLiteral("isDir"), source.value(QStringLiteral("isDir"))},
        {QStringLiteral("isUp"), source.value(QStringLiteral("isUp"))},
        {QStringLiteral("selected"),
         source.value(QStringLiteral("selected"))},
    };
    insertCatalogDisplayFields(&entry, source, metadataDeferred);
    insertSourceDescriptorFields(&entry, source);
    if (source.contains(QStringLiteral("directorySource")))
        entry.insert(QStringLiteral("directorySource"), source.value(QStringLiteral("directorySource")));
    const QString styleId = source.value(
        QStringLiteral("highlightStyleId")).toString();
    QVariantMap style = styleId.isEmpty()
        ? QVariantMap() : styles.value(styleId).toMap();
    // The path is supplied solely for the versioned native icon. Do not
    // publish it as resolved metadata or use it for media/preview access.
    const auto artwork = source.value(QStringLiteral("nativeIcon")).toMap();
    QVariantMap iconContext = entry;
    if (metadataDeferred && !artwork.isEmpty()) {
        const auto version = artwork.value(QStringLiteral("mtimeNanos")).toULongLong();
        const auto path = artwork.value(QStringLiteral("path")).toString();
        if (!path.isEmpty() && version) {
            iconContext.insert(QStringLiteral("localPath"), path);
            iconContext.insert(QStringLiteral("mtimeNs"), version);
            metadataDeferred = false;
        }
    }
    style = resolveFileIconStyle(iconSet, std::move(style), iconContext, metadataDeferred,
                                 devicePixelRatio, iconContext.value(QStringLiteral("mtimeNs")).toULongLong());
    entry.insert(QStringLiteral("highlightStyle"), style);
    return entry;
}

qreal availableDevicePixelRatio()
{
    return qGuiApp ? qGuiApp->devicePixelRatio() : qreal(1);
}
}
bool F4GalleryBridge::validSide(int side)
{
    return side == 0 || side == 1;
}

QVariantList F4GalleryBridge::panelsFromScene(const QVariantMap &scene)
{
    return shellFromScene(scene).value(QStringLiteral("panels")).toList();
}

QVariantList F4GalleryBridge::normalizedEntries(
    const QVariantMap &panel) const
{
    const QVariantList sourceEntries = panel.value(
        QStringLiteral("entries")).toList();
    const QVariantMap styles = panel.value(
        QStringLiteral("highlightStyles")).toMap();
    const bool metadataDeferred = panel.value(
        QStringLiteral("metadataDeferred")).toBool();
    const qreal devicePixelRatio = availableDevicePixelRatio();
    QVariantList entries;
    entries.reserve(sourceEntries.size());
    for (qsizetype row = 0; row < sourceEntries.size(); ++row) {
        entries.push_back(normalizedCatalogEntry(
            sourceEntries.at(row).toMap(), styles, metadataDeferred,
            row, m_iconSet, devicePixelRatio));
    }
    return entries;
}

QVariantList F4GalleryBridge::normalizedMetadataEntries(
    int side, int offset, const QVariantList &sourceEntries,
    const QVariantMap &highlightStyles) const
{
    QVariantList entries;
    if (!validSide(side)) {
        return entries;
    }
    const SideState &state = m_panelSessions.catalog(side);
    entries.reserve(sourceEntries.size());
    const qreal devicePixelRatio = availableDevicePixelRatio();
    for (qsizetype index = 0; index < sourceEntries.size(); ++index) {
        const QVariantMap source = sourceEntries.at(index).toMap();
        const QVariantMap base = catalogEntryAt(state, offset + index);
        QVariantMap entry = source;
        if (source.contains(QStringLiteral("mtimeNanos"))) {
            entry.insert(QStringLiteral("mtimeNs"),
                         source.value(QStringLiteral("mtimeNanos")));
        }
        if (source.contains(QStringLiteral("mtime"))) {
            entry.insert(QStringLiteral("mtimeText"),
                         source.value(QStringLiteral("mtime")));
        }
        if (source.contains(QStringLiteral("mode"))) {
            entry.insert(QStringLiteral("modeText"),
                         source.value(QStringLiteral("mode")));
        }

        const QString styleId = source.value(
            QStringLiteral("highlightStyleId")).toString();
        QVariantMap style = styleId.isEmpty()
            ? QVariantMap() : highlightStyles.value(styleId).toMap();
        QVariantMap iconContext = base;
        iconContext.insert(QStringLiteral("localPath"),
                           entry.value(QStringLiteral("localPath")));
        style = resolveFileIconStyle(
            m_iconSet, std::move(style), iconContext, false,
            devicePixelRatio,
            source.value(QStringLiteral("mtimeNanos")).toULongLong());
        entry.insert(QStringLiteral("highlightStyle"), style);
        entries.push_back(entry);
    }
    return entries;
}

void F4GalleryBridge::refreshDeferredIconAppearance(int side)
{
    if (!validSide(side) || !m_iconSet) {
        return;
    }
    const SideState &state = m_panelSessions.catalog(side);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        m_panelSessions.session(side));
    if (!session || !state.initialized || !state.metadataDeferred
        || !state.metadataComplete) {
        return;
    }

    const qreal devicePixelRatio = availableDevicePixelRatio();
    QVariantList appearance;
    appearance.reserve(state.entries.size());
    for (const QVariant &entryValue : state.entries) {
        const QVariantMap base = entryValue.toMap();
        bool rowOK = false;
        const int row = base.value(QStringLiteral("index")).toInt(&rowOK);
        if (!rowOK || !catalogRowLoaded(state, row)) {
            continue;
        }
        QVariantMap style = session->highlightStyleAt(row);
        QVariantMap iconContext = base;
        iconContext.insert(QStringLiteral("isDir"),
                           session->isDirectoryAt(row));
        iconContext.insert(QStringLiteral("name"),
                           session->entryNameAt(row));
        iconContext.insert(QStringLiteral("localPath"),
                           session->localPathAt(row));
        style = resolveFileIconStyle(
            m_iconSet, std::move(style), iconContext, false,
            devicePixelRatio, 0);
        appearance.push_back(QVariantMap{
            {QStringLiteral("entryId"), session->entryIdAt(row)},
            {QStringLiteral("highlightStyle"), style},
        });
    }
    session->applyExternalAppearance(appearance, state.highlightRevision);
}

QStringList F4GalleryBridge::selectedEntryIds(const QVariantList &entries)
{
    QStringList ids;
    for (const QVariant &entryValue : entries) {
        const QVariantMap entry = entryValue.toMap();
        if (entry.value(QStringLiteral("selected")).toBool()) {
            const QString id = entry.value(QStringLiteral("entryId")).toString();
            if (!id.isEmpty()) {
                ids.push_back(id);
            }
        }
    }
    return ids;
}

int F4GalleryBridge::sourceIndexForEntryId(const QVariantList &entries,
                                           const QString &entryId)
{
    for (qsizetype row = 0; row < entries.size(); ++row) {
        const QVariantMap entry = entries.at(row).toMap();
        if (entry.value(QStringLiteral("entryId")).toString() == entryId) {
            return entry.value(QStringLiteral("index"), row).toInt();
        }
    }
    return -1;
}

qulonglong F4GalleryBridge::revisionValue(const QVariantMap &map, const QString &key)
{
    bool ok = false;
    const qulonglong value = map.value(key).toULongLong(&ok);
    return ok ? value : 0;
}

bool F4GalleryBridge::activatePanelSession(int side,
                                           const QString &panelId)
{
    if (!validSide(side) || panelId.isEmpty()) {
        return false;
    }
    const size_t index = static_cast<size_t>(side);
    if (m_panelSessions.catalog(static_cast<int>(index)).initialized
        && m_panelSessions.catalog(static_cast<int>(index)).panelId == panelId) {
        return true;
    }
    m_panelSessions.activatePanel(side, panelId, [this, side, panelId]() {
        auto *runtime = qobject_cast<ZoinGallery::GalleryRuntime *>(m_runtime.data());
        if (!runtime)
            return static_cast<ZoinGallery::GallerySession *>(nullptr);
        auto *session = runtime->createExternalSession(
            QStringLiteral("f4-%1-%2").arg(side).arg(panelId), this);
        session->setThumbnailsEnabled(m_panelPreferences->thumbnailsEnabled(side));
        connect(session, &ZoinGallery::GallerySession::videoPlaybackAvailableChanged,
                this, &F4GalleryBridge::videoPlaybackAvailabilityChanged);
        return session;
    }, [](QObject *object) {
        auto *session = qobject_cast<ZoinGallery::GallerySession *>(object);
        if (session)
            session->shutdown();
        object->deleteLater();
    });
    connectSessionFileFieldUpdates();
    m_panelSnapshots[index].clear();
    return true;
}

bool F4GalleryBridge::canSkipUnchangedInactivePanel(
    int side, const QVariantMap &panel) const
{
    if (!validSide(side)) {
        return false;
    }

    const size_t sideIndex = static_cast<size_t>(side);
    const SideState &state = m_panelSessions.catalog(static_cast<int>(sideIndex));
    if (!state.initialized || state.active
        || panel.value(QStringLiteral("active")).toBool()
        || m_stateReconciliationPending[sideIndex]
        || m_selectionActionPending[sideIndex]
        || m_pendingCursors[sideIndex].active
        || m_pendingSelections[sideIndex].active
        || (m_pendingPanelOpen.active && m_pendingPanelOpen.side == side)
        || (m_viewerCoordinator->pendingIntent().active && m_viewerCoordinator->pendingIntent().side == side)) {
        return false;
    }

    const QString sourceKind = panel.value(
        QStringLiteral("sourceKind"), QStringLiteral("vfs")).toString();
    const bool previewCapable = panel.value(
        QStringLiteral("previewCapable")).toBool()
        && sourceKind == QStringLiteral("local");
    const bool metadataDeferred = panel.value(
        QStringLiteral("metadataDeferred")).toBool();
    const qulonglong iconRevision = m_iconSet ? m_iconSet->revision() : 0;
    return panel.value(QStringLiteral("id")).toString() == state.panelId
        && revisionValue(panel, QStringLiteral("catalogRevision"))
            == state.catalogRevision
        && revisionValue(panel, QStringLiteral("selectionRevision"))
            == state.selectionRevision
        && metadataDeferred == state.metadataDeferred
        && (!metadataDeferred
            ? revisionValue(panel, QStringLiteral("highlightRevision"))
                == state.highlightRevision
            : revisionValue(panel, QStringLiteral("metadataRevision"))
                == state.metadataRevision)
        && iconRevision == state.iconRevision
        && panel.value(QStringLiteral("path")).toString()
            == state.currentPath
        && sourceKind == state.sourceKind
        && previewCapable == state.previewCapable
        && panel.value(QStringLiteral("cursorEntryId")).toString()
            == state.cursorEntryId
        && panel.value(QStringLiteral("cursor"), -1).toInt()
            == state.cursorIndex
        && panel.value(QStringLiteral("loading")).toBool()
            == state.loading
        && panel.value(QStringLiteral("catalogProvisional")).toBool()
            == state.catalogProvisional
        && panel.value(QStringLiteral("catalogRowsDeferred")).toBool()
            == state.catalogRowsDeferred
        && panel.value(QStringLiteral("totalCount"),
                       panel.value(QStringLiteral("entries"))
                           .toList().size()).toInt()
            == state.totalCount
        && panel.value(QStringLiteral("galleryLayoutMode")).toString()
            == state.galleryLayoutMode;
}

void F4GalleryBridge::refreshIconAppearance()
{
    for (int side = 0; side < 2; ++side) {
        const QVariantMap panel =
            m_panelSnapshots[static_cast<size_t>(side)];
        if (!panel.isEmpty()) {
            synchronizePanel(side, panel);
        }
    }
}
