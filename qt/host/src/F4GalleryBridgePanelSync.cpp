#include "F4GalleryBridge.h"

#include "F4IconProvider.h"
#include "NavigationBenchmarkTrace.h"

#include <ZoinGallery/CatalogDelta.h>
#include <ZoinGallery/GallerySession.h>
#include <ZoinGallery/MediaTimingTrace.h>

#include <algorithm>
#include <utility>

namespace
{
constexpr int MaximumDeferredCatalogPageRows = 256;

bool sameSmbServer(const QString &from, const QString &to)
{
    if (!from.startsWith(QStringLiteral("network://"))
        && !from.startsWith(QStringLiteral("smb://"))) {
        return false;
    }
    const QString server = from.section(u'/', 0, 2);
    return !server.endsWith(u'/') && server == to.section(u'/', 0, 2);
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

bool samePanelPresentation(const QVariantMap &previous,
                           const QVariantMap &incoming)
{
    static const QStringList keys{
        QStringLiteral("galleryLayoutMode"),
        QStringLiteral("galleryColumnCount"),
        QStringLiteral("galleryDensity"),
        QStringLiteral("galleryDensities"),
        QStringLiteral("galleryColumns"),
        QStringLiteral("separateFileExtensions"),
    };
    return std::all_of(keys.cbegin(), keys.cend(),
                       [&](const QString &key) {
        return previous.value(key) == incoming.value(key);
    });
}
}

struct F4GalleryBridge::PanelSyncContext
{
    int side = -1;
    size_t sideIndex = 0;
    QVariantMap panel;
    SideState *state = nullptr;
    ZoinGallery::GallerySession *session = nullptr;
    QString panelId;
    QString currentPath;
    QString cursorEntryId;
    QString sourceKind;
    QString galleryLayoutMode;
    QString groupBy;
    qulonglong catalogRevision = 0;
    qulonglong selectionRevision = 0;
    qulonglong highlightRevision = 0;
    qulonglong metadataRevision = 0;
    qulonglong iconRevision = 0;
    int cursorIndex = -1;
    int incomingTotalCount = 0;
    int incomingGroupTotal = 0;
    bool metadataDeferred = false;
    bool previewCapable = false;
    bool active = false;
    bool loading = false;
    bool catalogProvisional = false;
    bool catalogRowsDeferred = false;
    bool groupsDeferred = false;
    bool groupReverse = false;
    bool groupFoldersSeparately = false;
    bool groupsProvided = false;
    bool usefulLocalPreview = false;
    bool catalogStreamStart = false;
    bool identityChanged = false;
    bool provisionalReplacementDeferred = false;
    bool catalogPayloadChanged = false;
    bool groupPayloadChanged = false;
    bool catalogChanged = false;
    bool metadataStreamChanged = false;
    bool selectionChanged = false;
    bool highlightChanged = false;
    bool iconChanged = false;
    bool metadataRestartNeeded = false;
    bool appearanceChanged = false;
    bool normalizeCatalog = false;
    bool catalogApplied = true;
    bool traceCatalogStages = false;
    QVariant catalogTraceId;
    QVariantList incomingEntries;
    QVariantList incomingGroups;
    QVariantList entries;
    QVariantMap catalogDelta;
    bool deltaKeepsPositions = false;
    QSet<int> retainedMetadata;
    QStringList selectedIds;
    QString appliedCursorEntryId;
    int appliedCursorIndex = -1;
    DeferredPanelOpenRepeat repeatToReplay;
    qint64 normalizeStartedNs = 0;
    qint64 normalizeCompletedNs = 0;
    qint64 catalogApplyStartedNs = 0;
    qint64 catalogApplyCompletedNs = 0;
    qint64 stateApplyStartedNs = 0;
    qint64 stateApplyCompletedNs = 0;

    void readDescriptor();
    bool prepareDelta(const F4GalleryBridge &bridge);
    QVariantMap externalCatalogOptions(const QVariant &benchmarkTraceId) const;
    QVariantMap mediaTraceFields() const;
};

void F4GalleryBridge::PanelSyncContext::readDescriptor()
{
    panelId = panel.value(QStringLiteral("id")).toString();
    catalogRevision = revisionValue(
        panel, QStringLiteral("catalogRevision"));
    selectionRevision = revisionValue(
        panel, QStringLiteral("selectionRevision"));
    highlightRevision = revisionValue(
        panel, QStringLiteral("highlightRevision"));
    metadataDeferred = panel.value(
        QStringLiteral("metadataDeferred")).toBool();
    metadataRevision = revisionValue(
        panel, QStringLiteral("metadataRevision"));
    currentPath = panel.value(QStringLiteral("path")).toString();
    cursorEntryId = panel.value(
        QStringLiteral("cursorEntryId")).toString();
    cursorIndex = panel.value(QStringLiteral("cursor"), -1).toInt();
    sourceKind = panel.value(
        QStringLiteral("sourceKind"), QStringLiteral("vfs")).toString();
    previewCapable = panel.value(
        QStringLiteral("previewCapable")).toBool();
    active = panel.value(QStringLiteral("active")).toBool();
    loading = panel.value(QStringLiteral("loading")).toBool();
    catalogProvisional = panel.value(
        QStringLiteral("catalogProvisional")).toBool();
    catalogRowsDeferred = panel.value(
        QStringLiteral("catalogRowsDeferred")).toBool();
    groupsDeferred = panel.value(
        QStringLiteral("groupsDeferred")).toBool();
    galleryLayoutMode = panel.value(
        QStringLiteral("galleryLayoutMode")).toString();
    groupBy = panel.value(QStringLiteral("groupBy")).toString();
    groupReverse = panel.value(QStringLiteral("groupReverse"))
                               .toBool();
    groupFoldersSeparately = panel.value(
        QStringLiteral("groupFoldersSeparately")).toBool();
    incomingEntries = panel.value(
        QStringLiteral("entries")).toList();
    incomingTotalCount = panel.value(
        QStringLiteral("totalCount"), incomingEntries.size()).toInt();
    incomingGroups = panel.value(QStringLiteral("groups")).toList();
    groupsProvided = panel.contains(QStringLiteral("groups"));
    incomingGroupTotal = panel.value(
        QStringLiteral("groupTotal"), incomingGroups.size()).toInt();
}

QVariantMap F4GalleryBridge::PanelSyncContext::externalCatalogOptions(
    const QVariant &benchmarkTraceId) const
{
    return {
        {QStringLiteral("benchmarkTraceId"), benchmarkTraceId},
        {QStringLiteral("currentPath"), currentPath},
        {QStringLiteral("sourceKind"), sourceKind},
        {QStringLiteral("previewCapable"), previewCapable},
        {QStringLiteral("sourceIdentityChanged"),
         identityChanged},
        {QStringLiteral("catalogProvisional"),
         catalogProvisional},
        {QStringLiteral("metadataDeferred"),
         metadataDeferred},
        {QStringLiteral("metadataRevision"),
         QVariant::fromValue<qulonglong>(metadataRevision)},
        {QStringLiteral("catalogRowsDeferred"),
         catalogRowsDeferred},
        {QStringLiteral("totalCount"), incomingTotalCount},
        {QStringLiteral("catalogDelta"), catalogDelta},
        {QStringLiteral("catalogStreaming"),
         catalogStreamStart},
        {QStringLiteral("cursorEntryId"),
         appliedCursorEntryId},
        {QStringLiteral("cursorIndex"),
         appliedCursorIndex},
        {QStringLiteral("deferCatalogReady"),
         catalogPayloadChanged
             && (identityChanged || currentPath != state->currentPath)
             && !catalogProvisional},
    };
}

QVariantMap F4GalleryBridge::PanelSyncContext::mediaTraceFields() const
{
    return {
        {QStringLiteral("side"), side},
        {QStringLiteral("panelId"), panelId},
        {QStringLiteral("path"), currentPath},
        {QStringLiteral("catalogRevision"),
         QVariant::fromValue<qulonglong>(catalogRevision)},
        {QStringLiteral("metadataDeferred"), metadataDeferred},
        {QStringLiteral("metadataRevision"),
         QVariant::fromValue<qulonglong>(metadataRevision)},
        {QStringLiteral("sourceKind"), sourceKind},
        {QStringLiteral("previewCapable"), previewCapable},
        {QStringLiteral("entries"), incomingEntries.size()},
        {QStringLiteral("loading"), loading},
        {QStringLiteral("catalogProvisional"),
         catalogProvisional},
        {QStringLiteral("layoutMode"), galleryLayoutMode},
    };
}

F4GalleryBridge::PanelSyncContext F4GalleryBridge::makePanelSyncContext(
    int side, const QVariantMap &panel)
{
    PanelSyncContext context;
    context.side = side;
    context.sideIndex = static_cast<size_t>(side);
    context.panel = panel;
    context.state = &m_panelSessions.catalog(side);
    context.readDescriptor();
    context.iconRevision = m_iconSet ? m_iconSet->revision() : 0;

    SideState &state = *context.state;
    if (state.initialized && context.panelId == state.panelId
        && context.currentPath == state.currentPath
        && context.catalogRevision != 0) {
        state.latestSemanticCatalogRevision = qMax(
            state.latestSemanticCatalogRevision, context.catalogRevision);
    }
    context.usefulLocalPreview = context.catalogProvisional
        && usefulLocalCatalogPreview(context.sourceKind,
                                     context.previewCapable,
                                     context.incomingEntries);
    context.catalogStreamStart = !context.catalogRowsDeferred
        && context.metadataDeferred && context.catalogProvisional
        && context.incomingTotalCount > context.incomingEntries.size();
    if (qEnvironmentVariableIsSet("F4_NAV_BENCHMARK_TRACE")
        && context.catalogRevision != state.catalogRevision)
        qInfo() << "[FIX:sort-refresh]" << context.catalogRevision
                << context.catalogProvisional << state.catalogProvisional
                << context.loading << context.catalogRowsDeferred
                << context.incomingEntries.size() << context.incomingTotalCount;
    context.identityChanged = state.initialized
        && context.panelId != state.panelId;
    if (context.catalogProvisional && !context.catalogStreamStart
        && state.initialized && context.panelId == state.panelId
        && context.sourceKind == state.sourceKind
        && context.currentPath != state.currentPath) {
        // Keep the last painted folder while SMB reads the next one. A real
        // preview, a server change or an authoritative empty folder must win.
        const bool smbPlaceholder = context.sourceKind == QStringLiteral("vfs")
            && context.loading && sameSmbServer(state.currentPath, context.currentPath)
            && (context.incomingEntries.isEmpty()
                || (context.incomingEntries.size() == 1
                    && context.incomingEntries.constFirst().toMap()
                           .value(QStringLiteral("name")).toString() == QStringLiteral("..")));
        context.provisionalReplacementDeferred = smbPlaceholder
            || (context.sourceKind == QStringLiteral("local") && !context.usefulLocalPreview);
    }
    // A same-folder reread (including sort changes) may publish only the
    // first preview page before its final catalog. Keep the complete model:
    // replacing it with placeholders destroys the cursor's geometry/anchor.
    const bool partialLoadingRefresh = context.loading
        && context.incomingEntries.size() < context.incomingTotalCount
        && !state.catalogRowsDeferred;
    if ((context.catalogProvisional || partialLoadingRefresh) && state.initialized
        && !state.catalogProvisional && context.panelId == state.panelId
        && context.currentPath == state.currentPath
        && context.sourceKind == state.sourceKind) {
        context.provisionalReplacementDeferred = true;
    }
    return context;
}

bool F4GalleryBridge::deferSupersededPanelCatalog(
    PanelSyncContext *context)
{
    SideState &state = *context->state;
    const bool superseded = m_inFlightPanelOpen.active
        && m_inFlightPanelOpen.expectsPathChange
        && m_inFlightPanelOpen.side == context->side
        && m_inFlightPanelOpen.panelId == context->panelId
        && m_inFlightPanelOpen.sourcePath == context->currentPath
        && state.initialized && state.panelId == context->panelId
        && state.currentPath == context->currentPath
        && !context->catalogProvisional
        && (state.catalogProvisional
            || context->catalogRevision != state.catalogRevision
            || context->catalogRowsDeferred != state.catalogRowsDeferred
            || context->incomingTotalCount != state.totalCount);
    if (!superseded
        || context->incomingEntries.size() > MaximumDeferredCatalogPageRows) {
        return false;
    }
    m_inFlightPanelOpen.deferredSourcePanel = context->panel;
    m_deferredCatalogFinalizations[context->sideIndex] = {};
    F4NavigationBenchmarkTrace::event(
        QStringLiteral("qt.gallery.bridge.catalog.superseded-by-open"),
        m_lastInputSceneTraceId, {
            {QStringLiteral("side"), context->side},
            {QStringLiteral("path"), context->currentPath},
            {QStringLiteral("entries"), context->incomingEntries.size()},
            {QStringLiteral("totalCount"), context->incomingTotalCount},
            {QStringLiteral("catalogRevision"),
             QVariant::fromValue<qulonglong>(context->catalogRevision)},
        });
    return true;
}

bool F4GalleryBridge::deferPanelCatalogFinalization(
    PanelSyncContext *context)
{
    SideState &state = *context->state;
    DeferredCatalogFinalization &deferred =
        m_deferredCatalogFinalizations[context->sideIndex];
    if (deferred.active
        && (context->panelId != state.panelId
            || context->currentPath != state.currentPath
            || context->catalogProvisional)) {
        deferred = {};
    }
    const bool canWait = state.initialized && state.catalogProvisional
        && !context->catalogProvisional
        && state.provisionalFrameRequiredRenderSyncSerial != 0
        && state.catalogRowsDeferred && context->catalogRowsDeferred
        && context->panelId == state.panelId
        && context->currentPath == state.currentPath
        && context->sourceKind == state.sourceKind
        && context->previewCapable == state.previewCapable
        && context->incomingEntries.size() <= MaximumDeferredCatalogPageRows
        && context->incomingTotalCount >= state.totalCount;
    if (canWait) {
        const QVariantList entries = normalizedEntries(context->panel);
        const bool prefixUnchanged = entries.size() >= state.entries.size()
            && std::equal(state.entries.cbegin(), state.entries.cend(),
                          entries.cbegin());
        if (prefixUnchanged) {
            deferred.active = true;
            deferred.scheduled = false;
            deferred.requiredRenderSyncSerial =
                state.provisionalFrameRequiredRenderSyncSerial;
            deferred.panel = context->panel;
            if (m_navigationBenchmark.enabled) {
                QVariantMap fields = navigationBenchmarkFields();
                fields.insert(QStringLiteral("syncSide"), context->side);
                fields.insert(QStringLiteral("syncPath"), context->currentPath);
                fields.insert(QStringLiteral("syncCatalogRevision"),
                              QVariant::fromValue<qulonglong>(
                                  context->catalogRevision));
                fields.insert(QStringLiteral("syncEntryCount"),
                              context->incomingEntries.size());
                queueNavigationBenchmarkTrace(
                    QStringLiteral(
                        "qt.gallery.bridge.catalog.finalization-deferred"),
                    m_navigationBenchmark.lastSceneTraceId, fields);
            }
            return true;
        }
    }
    if (deferred.active) {
        deferred = {};
    }
    return false;
}

bool F4GalleryBridge::destinationCursorReady(
    const PanelSyncContext &context) const
{
    if (!m_inFlightPanelOpen.expectsPathChange) {
        return true;
    }
    if (context.currentPath == m_inFlightPanelOpen.sourcePath) {
        return false;
    }

    QString cursorName;
    for (const QVariant &value : context.incomingEntries) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("entryId")).toString()
            == context.cursorEntryId) {
            cursorName = entry.value(QStringLiteral("name")).toString();
            break;
        }
    }
    if (cursorName == m_inFlightPanelOpen.expectedDestinationName) {
        return true;
    }

    // If the authoritative catalog is complete and the remembered row is
    // absent, there is no safer selection to wait for. Let Go handle the
    // resulting current cursor normally instead of leaving the open in flight
    // forever (for example when the folder was deleted while it was cached).
    return !context.loading && !context.catalogProvisional;
}

void F4GalleryBridge::acknowledgePanelOpen(PanelSyncContext *context)
{
    if (!m_inFlightPanelOpen.active
        || m_inFlightPanelOpen.side != context->side
        || (m_inFlightPanelOpen.panelId == context->panelId
            && (context->provisionalReplacementDeferred
                || m_inFlightPanelOpen.sourcePath == context->currentPath))) {
        return;
    }
    const bool pathAcknowledged =
        m_inFlightPanelOpen.panelId == context->panelId
        && !context->provisionalReplacementDeferred
        && m_inFlightPanelOpen.sourcePath != context->currentPath;
    if (!pathAcknowledged) {
        return;
    }
    if (m_inFlightPanelOpen.expectsPathChange
        && !destinationCursorReady(*context)) {
        qInfo() << "[FIX:cached-enter] waiting for cached destination cursor"
                << "side" << context->side
                << "path" << context->currentPath
                << "expected" << m_inFlightPanelOpen.expectedDestinationName
                << "actual" << context->cursorEntryId;
        return;
    }
    if (m_deferredPanelOpenRepeat.active
        && m_deferredPanelOpenRepeat.side == context->side
        && m_deferredPanelOpenRepeat.panelId == m_inFlightPanelOpen.panelId
        && m_deferredPanelOpenRepeat.sourcePath
            == m_inFlightPanelOpen.sourcePath
        && m_deferredPanelOpenRepeat.catalogRevision
            == m_inFlightPanelOpen.catalogRevision) {
        context->repeatToReplay = m_deferredPanelOpenRepeat;
        qInfo() << "[FIX:cached-enter] replaying queued Enter after cursor restore"
                << "side" << context->side
                << "path" << context->currentPath
                << "pendingCount" << context->repeatToReplay.pendingCount;
    }
    clearInFlightPanelOpen(context->repeatToReplay.active ? false : true);
}

void F4GalleryBridge::tracePanelSyncBegin(
    const PanelSyncContext &context)
{
    if (!m_navigationBenchmark.enabled
        || m_navigationBenchmark.phase == NavigationBenchmarkPhase::Finished
        || m_navigationBenchmark.phase == NavigationBenchmarkPhase::Failed) {
        return;
    }
    QVariantMap fields = navigationBenchmarkFields();
    fields.insert(QStringLiteral("syncSide"), context.side);
    fields.insert(QStringLiteral("syncPath"), context.currentPath);
    fields.insert(QStringLiteral("syncLoading"), context.loading);
    fields.insert(QStringLiteral("syncLayoutMode"),
                  context.galleryLayoutMode);
    fields.insert(QStringLiteral("syncCatalogRevision"),
                  QVariant::fromValue<qulonglong>(context.catalogRevision));
    fields.insert(QStringLiteral("syncEntryCount"),
                  context.incomingEntries.size());
    queueNavigationBenchmarkTrace(
        QStringLiteral("qt.gallery.bridge.panel.begin"),
        m_navigationBenchmark.lastSceneTraceId, fields);
}

void F4GalleryBridge::handlePanelIdentityChange(PanelSyncContext *context)
{
    if (!context->identityChanged) {
        return;
    }
    if (viewerMounted() && viewerSide() == context->side) {
        closeViewer();
    }
    if (m_pendingPanelOpen.active
        && m_pendingPanelOpen.side == context->side) {
        clearPendingPanelOpen();
    }
    clearPendingCursor(context->side);
    clearPendingSelection(context->side);
    m_selectionActionPending[context->sideIndex] = false;
    activatePanelSession(context->side, context->panelId);
}

bool F4GalleryBridge::applyProvisionalPanelUpdate(
    PanelSyncContext *context)
{
    if (!context->provisionalReplacementDeferred) {
        return false;
    }
    SideState &state = *context->state;
    state.active = context->active;
    state.loading = context->loading;
    state.galleryLayoutMode = context->galleryLayoutMode;
    if (m_navigationBenchmark.enabled
        && m_navigationBenchmark.phase != NavigationBenchmarkPhase::Finished
        && m_navigationBenchmark.phase != NavigationBenchmarkPhase::Failed) {
        QVariantMap fields = navigationBenchmarkFields();
        fields.insert(QStringLiteral("syncSide"), context->side);
        fields.insert(QStringLiteral("syncPath"), state.currentPath);
        fields.insert(QStringLiteral("syncLoading"), state.loading);
        fields.insert(QStringLiteral("syncLayoutMode"),
                      state.galleryLayoutMode);
        fields.insert(QStringLiteral("syncCatalogRevision"),
                      QVariant::fromValue<qulonglong>(
                          state.catalogRevision));
        fields.insert(QStringLiteral("syncEntryCount"), state.entries.size());
        fields.insert(QStringLiteral("provisionalReplacementDeferred"), true);
        queueNavigationBenchmarkTrace(
            QStringLiteral("qt.gallery.bridge.panel.end"),
            m_navigationBenchmark.lastSceneTraceId, fields);
    }
    return true;
}

void F4GalleryBridge::classifyPanelSyncChanges(PanelSyncContext *context)
{
    const SideState &state = *context->state;
    context->catalogPayloadChanged = !state.initialized
        || context->catalogRevision != state.catalogRevision
        || context->currentPath != state.currentPath
        || context->sourceKind != state.sourceKind
        || context->previewCapable != state.previewCapable
        || context->catalogRowsDeferred != state.catalogRowsDeferred
        || context->incomingTotalCount != state.totalCount;
    const bool groupSettingsChanged = !state.initialized
        || context->groupBy != state.groupBy
        || context->groupReverse != state.groupReverse
        || context->groupFoldersSeparately != state.groupFoldersSeparately;
    // Row-free state updates deliberately omit the group array. Once bounded
    // pages have been assembled, the producer continues to report
    // groupsDeferred for the same large catalog; that is not a new catalog
    // and must not restart paging or rebuild Gallery delegates.
    const bool groupCatalogRejectedForCurrentRevision =
        state.groupCatalogRejected
        && state.initialized
        && context->catalogRevision == state.catalogRevision
        && context->currentPath == state.currentPath
        && !groupSettingsChanged;
    const bool groupSnapshotChanged = groupCatalogRejectedForCurrentRevision
        ? false
        : context->groupsDeferred
            ? context->incomingGroupTotal != state.groupTotal
            : (context->groupsProvided
               && context->incomingGroups != state.groupDescriptors);
    context->groupPayloadChanged = groupSettingsChanged
        || groupSnapshotChanged;
    context->catalogPayloadChanged = context->catalogPayloadChanged
        || context->groupPayloadChanged;
    context->catalogChanged = context->catalogPayloadChanged
        || context->catalogProvisional != state.catalogProvisional;
    context->metadataStreamChanged = !state.initialized
        || context->metadataDeferred != state.metadataDeferred
        || context->catalogRevision != state.catalogRevision
        || context->currentPath != state.currentPath
        || (context->metadataDeferred
            && context->metadataRevision != state.metadataRevision);
    context->selectionChanged = !state.initialized
        || context->selectionRevision != state.selectionRevision;
    context->highlightChanged = !context->metadataDeferred
        && (!state.initialized
            || context->highlightRevision != state.highlightRevision);
    context->iconChanged = !state.initialized
        || context->iconRevision != state.iconRevision;
    context->metadataRestartNeeded = !context->catalogStreamStart
        && context->metadataDeferred
        && (context->metadataStreamChanged
            || (context->iconChanged && !state.metadataComplete));
    if (context->metadataDeferred && context->iconChanged
        && state.initialized && state.metadataComplete
        && !context->metadataStreamChanged) {
        refreshDeferredIconAppearance(context->side);
    }
    context->appearanceChanged = !context->metadataDeferred
        && (context->highlightChanged || context->iconChanged);
    context->normalizeCatalog = context->catalogPayloadChanged
        || context->appearanceChanged;
    context->traceCatalogStages = F4NavigationBenchmarkTrace::enabled();
    context->catalogTraceId = m_lastInputSceneTraceId;
}

bool F4GalleryBridge::PanelSyncContext::prepareDelta(const F4GalleryBridge &bridge)
{
    const QVariantMap delta = panel.value(QStringLiteral("catalogDelta")).toMap();
    ZoinGallery::CatalogDelta mapping;
    if (delta.isEmpty() || !state->initialized || identityChanged || iconChanged
        || !metadataDeferred || !state->metadataDeferred
        || catalogProvisional || state->catalogProvisional
        || panelId != state->panelId || currentPath != state->currentPath
        || sourceKind != state->sourceKind || catalogRevision <= state->catalogRevision
        || revisionValue(delta, QStringLiteral("baseCatalogRevision")) != state->catalogRevision
        || (delta.contains(QStringLiteral("baseMetadataRevision"))
            && revisionValue(delta, QStringLiteral("baseMetadataRevision")) != state->metadataRevision)
        || !mapping.read(delta, state->totalCount, incomingTotalCount))
        return false;

    // Keep only materialized survivors, including pages outside the new
    // cursor window. Never recreate their provisional (generic) file icons.
    QMap<int, QVariant> rows;
    QSet<int> resolved;
    // Growing the logical tail of a paged catalog leaves both the stored
    // offsets and the viewport intact if no new page was materialized.
    const bool growsTail = catalogRowsDeferred && incomingTotalCount > state->totalCount
        && mapping.preservesPrefix(state->totalCount);
    bool samePositions = catalogRowsDeferred == state->catalogRowsDeferred
        && (incomingTotalCount == state->totalCount || growsTail);
    for (const auto &value : std::as_const(state->entries)) {
        QVariantMap row = value.toMap();
        const int old = row.value(QStringLiteral("index")).toInt();
        const int next = mapping.newRow(old);
        if (next < 0)
            continue;
        if (state->metadataResolvedRows.contains(old))
            resolved.insert(next);
        if (next != old) {
            samePositions = false;
            row.insert(QStringLiteral("index"), next);
        }
        rows.insert(next, row);
    }

    QVariantList changed;
    QList<int> updatedRows;
    for (const auto &value : std::as_const(incomingEntries)) {
        const QVariantMap incoming = value.toMap();
        const int index = incoming.value(QStringLiteral("index")).toInt();
        auto it = rows.find(index);
        if (it == rows.end()) {
            samePositions = samePositions && state->sourceIndexByEntryId.value(
                incoming.value(QStringLiteral("entryId")).toString(), -1) == index;
            changed.append(value);
            continue;
        }
        QVariantMap previous = it->toMap();
        for (const auto &key : {QStringLiteral("entryId"), QStringLiteral("name"),
                                QStringLiteral("isDir"), QStringLiteral("isUp"),
                                QStringLiteral("thumbnailKind")}) {
            if (previous.value(key) != incoming.value(key))
                return false;
        }
        // A provider can renew preview access independently of the row.
        if (previous.value(QStringLiteral("directorySource")) != incoming.value(QStringLiteral("directorySource"))) {
            changed.append(value);
            resolved.remove(index);
            continue;
        }
        if (previous.value(QStringLiteral("selected")) != incoming.value(QStringLiteral("selected"))) {
            previous.insert(QStringLiteral("selected"), incoming.value(QStringLiteral("selected")));
            *it = previous;
            updatedRows.append(index);
        }
    }
    if (!changed.isEmpty()) {
        QVariantMap page = panel;
        page.insert(QStringLiteral("entries"), changed);
        const auto normalized = bridge.normalizedEntries(page);
        for (const auto &value : normalized) {
            const int row = value.toMap().value(QStringLiteral("index")).toInt();
            rows.insert(row, value);
            updatedRows.append(row);
        }
    }
    if (!catalogRowsDeferred && rows.size() != incomingTotalCount)
        return false;
    catalogDelta = delta;
    retainedMetadata = std::move(resolved);
    deltaKeepsPositions = samePositions && rows.size() == state->entries.size();
    if (deltaKeepsPositions) {
        // Sparse pages may have arrived in any order. Keep the existing
        // storage offsets so both directions of the lookup remain valid.
        entries = state->entries;
        for (const int row : std::as_const(updatedRows)) {
            const int offset = catalogRowsDeferred ? state->entryOffsetByRow.value(row, -1) : row;
            if (offset >= 0 && offset < entries.size())
                entries[offset] = rows.value(row);
        }
    } else {
        entries = rows.values();
    }
    return true;
}

void F4GalleryBridge::preparePanelCatalogData(PanelSyncContext *context)
{
    if (context->traceCatalogStages && context->normalizeCatalog) {
        context->normalizeStartedNs =
            F4NavigationBenchmarkTrace::monotonicNanoseconds();
    }
    if (context->normalizeCatalog) {
        ZoinGallery::MediaTimingTrace::Span span(
            QStringLiteral("qt.gallery.bridge.catalog_normalize"), {
                {QStringLiteral("side"), context->side},
                {QStringLiteral("path"), context->currentPath},
                {QStringLiteral("inputEntries"),
                 context->incomingEntries.size()},
            });
        if (!context->prepareDelta(*this))
            context->entries = normalizedEntries(context->panel);
        span.set(QStringLiteral("outputEntries"), context->entries.size());
    } else {
        context->entries = context->state->entries;
    }
    if (context->traceCatalogStages && context->normalizeCatalog) {
        context->normalizeCompletedNs =
            F4NavigationBenchmarkTrace::monotonicNanoseconds();
    }
    if (context->catalogPayloadChanged || context->selectionChanged) {
        context->selectedIds = selectedEntryIds(
            context->catalogPayloadChanged ? context->entries
                                           : context->incomingEntries);
    } else {
        context->selectedIds = context->state->selectedEntryIdList;
    }

    context->appliedCursorEntryId = context->cursorEntryId;
    context->appliedCursorIndex = context->cursorIndex;
    const PendingCursor &pending = m_pendingCursors[context->sideIndex];
    const int pendingSourceIndex = context->catalogChanged
        ? sourceIndexForEntryId(context->entries, pending.entryId)
        : context->state->sourceIndexByEntryId.value(pending.entryId, -1);
    if (pending.active && pending.panelId == context->panelId
        && (pending.catalogRevision == context->catalogRevision
            || pending.maskAcrossCatalog)
        && pending.entryId != context->cursorEntryId
        && pendingSourceIndex >= 0) {
        context->appliedCursorEntryId = pending.entryId;
        context->appliedCursorIndex = pendingSourceIndex;
    }
}

void F4GalleryBridge::applyPanelSessionData(PanelSyncContext *context)
{
    if (context->session
        && (context->catalogChanged || context->metadataRestartNeeded)) {
        if (context->traceCatalogStages) {
            context->catalogApplyStartedNs =
                F4NavigationBenchmarkTrace::monotonicNanoseconds();
        }
        ZoinGallery::MediaTimingTrace::Span span(
            QStringLiteral("qt.gallery.bridge.catalog_apply"), {
                {QStringLiteral("side"), context->side},
                {QStringLiteral("path"), context->currentPath},
                {QStringLiteral("entries"), context->entries.size()},
                {QStringLiteral("catalogRevision"),
                 QVariant::fromValue<qulonglong>(context->catalogRevision)},
                {QStringLiteral("catalogProvisional"),
                 context->catalogProvisional},
            });
        context->catalogApplied = context->session->applyExternalCatalog(
            context->entries, context->catalogRevision,
            context->externalCatalogOptions(m_navigationBenchmark.enabled
                ? QVariant(m_navigationBenchmark.benchmarkTraceId)
                : F4NavigationBenchmarkTrace::benchmarkTraceId(context->panel)));
        if (context->traceCatalogStages) {
            context->catalogApplyCompletedNs =
                F4NavigationBenchmarkTrace::monotonicNanoseconds();
        }
        span.set(QStringLiteral("applied"), context->catalogApplied);
    }
    if (context->session && !context->catalogChanged
        && context->appearanceChanged) {
        context->session->applyExternalAppearance(
            context->entries, context->highlightRevision);
    }
    const bool stateChanged = context->catalogChanged
        || context->selectionChanged
        || context->cursorEntryId != context->state->cursorEntryId
        || context->cursorIndex != context->state->cursorIndex
        || m_stateReconciliationPending[context->sideIndex];
    if (context->session && stateChanged) {
        if (context->traceCatalogStages) {
            context->stateApplyStartedNs =
                F4NavigationBenchmarkTrace::monotonicNanoseconds();
        }
        context->session->applyExternalState(
            context->appliedCursorEntryId, context->appliedCursorIndex,
            context->selectedIds, context->selectionRevision);
        if (context->traceCatalogStages) {
            context->stateApplyCompletedNs =
                F4NavigationBenchmarkTrace::monotonicNanoseconds();
        }
    }
    if (context->session && context->catalogChanged
        && context->catalogApplied) {
        context->session->setExternalCatalogReady(
            !context->catalogProvisional || context->usefulLocalPreview);
    }
}

void F4GalleryBridge::rebuildPanelCatalogIndex(PanelSyncContext *context)
{
    SideState &state = *context->state;
    state.entryOffsetByRow.clear();
    if (context->catalogRowsDeferred) {
        state.entries.clear();
        state.entries.reserve(context->entries.size());
        for (const QVariant &entryValue : context->entries) {
            const QVariantMap entry = entryValue.toMap();
            bool indexOK = false;
            const int row = entry.value(QStringLiteral("index"))
                                .toInt(&indexOK);
            if (indexOK && row >= 0 && row < state.totalCount) {
                state.entryOffsetByRow.insert(row, state.entries.size());
                state.entries.push_back(entryValue);
            }
        }
    } else {
        state.entries = context->entries;
    }
    state.entryIds.clear();
    state.sourceIndexByEntryId.clear();
    for (const QVariant &entryValue : state.entries) {
        const QVariantMap entry = entryValue.toMap();
        const QString entryId = entry.value(
            QStringLiteral("entryId")).toString();
        if (entryId.isEmpty()) {
            continue;
        }
        state.entryIds.insert(entryId);
        state.sourceIndexByEntryId.insert(
            entryId, entry.value(QStringLiteral("index")).toInt());
    }
    state.catalogRowsVisibleFirst = context->cursorIndex >= 0
        ? context->cursorIndex : 0;
    state.catalogRowsVisibleLast = state.catalogRowsVisibleFirst;
    if (state.hasMetadataViewport()) {
        state.catalogRowsVisibleFirst = state.metadataViewportFirst;
        state.catalogRowsVisibleLast = state.metadataViewportLast;
    }
    if (m_inFlightPanelOpen.active
        && m_inFlightPanelOpen.side == context->side
        && m_inFlightPanelOpen.sourcePath == context->currentPath
        && !state.entryIds.contains(m_inFlightPanelOpen.entryId)) {
        clearInFlightPanelOpen();
    }
}

void F4GalleryBridge::commitPanelSyncState(PanelSyncContext *context)
{
    SideState &state = *context->state;
    if (context->catalogApplied && !context->catalogDelta.isEmpty()
        && state.hasMetadataViewport() && context->incomingTotalCount > 0) {
        state.metadataViewportCatalogRevision = context->catalogRevision;
        state.metadataViewportLast = qMin(state.metadataViewportLast, context->incomingTotalCount - 1);
        state.metadataViewportFirst = qMin(state.metadataViewportFirst, state.metadataViewportLast);
    }
    state.initialized = true;
    state.panelId = context->panelId;
    state.catalogRevision = context->catalogRevision;
    state.latestSemanticCatalogRevision = context->catalogRevision;
    state.selectionRevision = context->selectionRevision;
    if (!context->metadataDeferred) {
        state.highlightRevision = context->highlightRevision;
    }
    state.iconRevision = context->iconRevision;
    state.currentPath = context->currentPath;
    state.sourceKind = context->sourceKind;
    state.dropAllowed = context->panel.value("dropAllowed", true).toBool();
    state.cursorEntryId = context->cursorEntryId;
    state.cursorIndex = context->cursorIndex;
    state.previewCapable = context->previewCapable;
    state.active = context->active;
    state.loading = context->loading;
    state.catalogProvisional = context->catalogProvisional;
    if (context->catalogApplied && context->catalogPayloadChanged
        && context->usefulLocalPreview && context->catalogRowsDeferred) {
        state.provisionalFrameRequiredRenderSyncSerial =
            m_renderSyncSerial.load(std::memory_order_acquire) + 1;
    } else if (!context->catalogProvisional) {
        state.provisionalFrameRequiredRenderSyncSerial = 0;
    }
    state.catalogRowsDeferred = context->catalogRowsDeferred;
    state.totalCount = context->catalogRowsDeferred
        ? qMax(0, context->incomingTotalCount) : context->entries.size();
    state.metadataDeferred = context->metadataDeferred;
    state.metadataRevision = context->metadataDeferred
        ? context->metadataRevision : 0;
    state.galleryLayoutMode = context->galleryLayoutMode;
    state.groupBy = context->groupBy;
    state.groupReverse = context->groupReverse;
    state.groupFoldersSeparately = context->groupFoldersSeparately;
    if (context->catalogPayloadChanged) {
        if (!context->deltaKeepsPositions)
            state.catalogRowsBackfillCursor = 0;
        resetPanelGroupPage(context->side);
        state.groupCatalogRejected = false;
        state.groupsDeferred = context->groupsDeferred;
        state.groupTotal = qMax(0, context->incomingGroupTotal);
        state.groupCatalogReady = !context->groupsDeferred;
        state.groupDescriptors.clear();
        if (!context->groupsDeferred) {
            commitPanelGroupCatalog(
                context->side, context->incomingGroups,
                context->catalogRevision);
        }
        // The old request still carries the preceding revision.
        state.catalogRowsRequestInFlight = false;
        state.catalogRowsRequestOffset = -1;
        state.catalogRowsRequestLimit = 0;
        if (context->deltaKeepsPositions) {
            state.entries = context->entries;
        } else {
            rebuildPanelCatalogIndex(context);
        }
    } else if (context->appearanceChanged) {
        state.entries = context->entries;
    }
}

void F4GalleryBridge::updatePanelMetadataPlan(PanelSyncContext *context)
{
    SideState &state = *context->state;
    if (context->catalogStreamStart) {
        ++state.metadataPacingGeneration;
        state.metadataRequestInFlight = false;
        state.metadataAwaitingFrame = false;
        state.metadataRequiredRenderSyncSerial = 0;
        state.metadataComplete = true;
        state.metadataRequestOffset = -1;
        state.metadataRequestLimit = 0;
        state.metadataFailureCount = 0;
        state.metadataPendingRanges.clear();
        state.metadataVisibleFirst = -1;
        state.metadataVisibleLast = -1;
    } else if (context->metadataRestartNeeded) {
        if (context->session && context->catalogApplied) {
            resetPanelCatalogMetadataPlan(
                context->side, context->catalogPayloadChanged,
                std::move(context->retainedMetadata));
        } else {
            state.metadataRequestInFlight = false;
            state.metadataAwaitingFrame = false;
            state.metadataRequiredRenderSyncSerial = 0;
            state.metadataComplete = true;
            state.metadataRequestOffset = -1;
            state.metadataRequestLimit = 0;
            state.metadataPendingRanges.clear();
        }
    } else if (!context->metadataDeferred) {
        state.metadataRequestInFlight = false;
        state.metadataAwaitingFrame = false;
        state.metadataRequiredRenderSyncSerial = 0;
        state.metadataComplete = true;
        state.metadataRequestOffset = -1;
        state.metadataRequestLimit = 0;
        state.metadataFailureCount = 0;
        state.metadataPendingRanges.clear();
        state.metadataVisibleFirst = -1;
        state.metadataVisibleLast = -1;
    }
}

void F4GalleryBridge::finalizePanelSync(PanelSyncContext *context)
{
    SideState &state = *context->state;
    if (context->catalogRowsDeferred) {
        schedulePanelCatalogRowsRequest(context->side);
    }
    if (context->groupsDeferred) {
        schedulePanelGroupPageRequest(context->side);
    }
    if (context->catalogChanged || context->selectionChanged) {
        state.selectedEntryIdList = context->selectedIds;
        state.selectedEntryIds = QSet<QString>(
            context->selectedIds.cbegin(), context->selectedIds.cend());
    }
    m_stateReconciliationPending[context->sideIndex] = false;
    reconcilePendingSelection(context->side);
    reconcilePendingCursor(context->side);
    reconcilePendingPanelOpen(context->side);
    reconcilePendingViewer(context->side);

    if (context->traceCatalogStages
        && (context->normalizeCatalog
            || context->catalogApplyStartedNs != 0
            || context->stateApplyStartedNs != 0)) {
        F4NavigationBenchmarkTrace::event(
            QStringLiteral("qt.gallery.bridge.catalog.applied"),
            context->catalogTraceId, {
                {QStringLiteral("side"), context->side},
                {QStringLiteral("rows"), context->entries.size()},
                {QStringLiteral("normalizeDurationNs"),
                 context->normalizeCatalog
                    ? context->normalizeCompletedNs
                        - context->normalizeStartedNs : 0},
                {QStringLiteral("catalogApplyDurationNs"),
                 context->catalogApplyStartedNs != 0
                    ? context->catalogApplyCompletedNs
                        - context->catalogApplyStartedNs : 0},
                {QStringLiteral("stateApplyDurationNs"),
                 context->stateApplyStartedNs != 0
                    ? context->stateApplyCompletedNs
                        - context->stateApplyStartedNs : 0},
                {QStringLiteral("catalogApplied"), context->catalogApplied},
            });
    }
    if (m_navigationBenchmark.enabled
        && m_navigationBenchmark.phase != NavigationBenchmarkPhase::Finished
        && m_navigationBenchmark.phase != NavigationBenchmarkPhase::Failed) {
        QVariantMap fields = navigationBenchmarkFields();
        fields.insert(QStringLiteral("syncSide"), context->side);
        fields.insert(QStringLiteral("syncPath"), state.currentPath);
        fields.insert(QStringLiteral("syncLoading"), state.loading);
        fields.insert(QStringLiteral("syncLayoutMode"),
                      state.galleryLayoutMode);
        fields.insert(QStringLiteral("syncCatalogRevision"),
                      QVariant::fromValue<qulonglong>(state.catalogRevision));
        fields.insert(QStringLiteral("syncEntryCount"),
                      catalogEntryCount(state));
        queueNavigationBenchmarkTrace(
            QStringLiteral("qt.gallery.bridge.panel.end"),
            m_navigationBenchmark.lastSceneTraceId, fields);
    }
}

void F4GalleryBridge::replayPanelOpenAfterSync(
    const PanelSyncContext &context)
{
    const SideState &state = *context.state;
    if (!context.repeatToReplay.active || !context.catalogApplied
        || !state.initialized || !state.active
        || (state.catalogProvisional && !context.usefulLocalPreview)
        || state.panelId != context.panelId
        || state.currentPath != context.currentPath) {
        return;
    }
    m_deferredPanelOpenRepeat = context.repeatToReplay;
    m_deferredPanelOpenRepeat.side = context.side;
    m_deferredPanelOpenRepeat.panelId = state.panelId;
    m_deferredPanelOpenRepeat.sourcePath = state.currentPath;
    m_deferredPanelOpenRepeat.catalogRevision = state.catalogRevision;
    replayDeferredPanelOpenRepeat(context.side, state.panelId,
                                  state.currentPath,
                                  state.catalogRevision);
}

void F4GalleryBridge::synchronizePanel(int side, const QVariantMap &panel)
{
    PanelSyncContext context = makePanelSyncContext(side, panel);
    if (deferSupersededPanelCatalog(&context)
        || deferPanelCatalogFinalization(&context)) {
        return;
    }
    const QVariantMap mediaFields = ZoinGallery::MediaTimingTrace::enabled()
        ? context.mediaTraceFields() : QVariantMap{};
    ZoinGallery::MediaTimingTrace::Span mediaSpan(
        QStringLiteral("qt.gallery.bridge.panel"), mediaFields);
    acknowledgePanelOpen(&context);
    tracePanelSyncBegin(context);
    const bool identityChanged = context.identityChanged;
    handlePanelIdentityChange(&context);
    // Compare revisions against the restored identity, never the previous tab.
    if (identityChanged)
        context = makePanelSyncContext(side, panel);
    activatePanelSession(side, context.panelId);
    const QVariantMap previousPanel = m_panelSnapshots[context.sideIndex];
    m_panelSnapshots[context.sideIndex] = panel;
    context.session = qobject_cast<ZoinGallery::GallerySession *>(
        m_panelSessions.session(side));
    if (applyProvisionalPanelUpdate(&context)) {
        mediaSpan.set(QStringLiteral("outcome"),
                      QStringLiteral("provisional-deferred"));
        return;
    }

    classifyPanelSyncChanges(&context);
    preparePanelCatalogData(&context);
    // Revision/metadata acknowledgements still reach the session, but do not
    // bracket unchanged rows in another synchronous layout transaction.
    const SideState &state = *context.state;
    const bool samePresentation = state.initialized
        && !identityChanged
        && context.currentPath == state.currentPath
        && context.sourceKind == state.sourceKind
        && context.previewCapable == state.previewCapable
        && context.catalogRowsDeferred == state.catalogRowsDeferred
        && context.incomingTotalCount == state.totalCount
        && !context.groupPayloadChanged
        && (context.deltaKeepsPositions || context.entries == state.entries)
        && samePanelPresentation(previousPanel, panel);
    const bool presentationTransaction = context.session
        && (context.catalogChanged || context.metadataRestartNeeded)
        && !samePresentation;
    if (presentationTransaction) {
        emit panelPresentationTransactionStarted(
            side, context.panelId, context.catalogRevision,
            context.galleryLayoutMode,
            panel.value(QStringLiteral("galleryColumnCount"), 2).toInt(),
            panel.value(QStringLiteral("galleryDensity"), 0).toInt(),
            panel.value(QStringLiteral("galleryDensities")).toMap(),
            panel.value(QStringLiteral("galleryColumns")).toList(),
            panel.value(QStringLiteral("separateFileExtensions")).toBool());
    }
    applyPanelSessionData(&context);
    commitPanelSyncState(&context);
    updatePanelMetadataPlan(&context);
    finalizePanelSync(&context);
    // The destination cursor is authoritative now. Let Go read the next
    // directory while QML commits this viewport. File opens can mount a
    // viewer and still require the completed presentation transaction.
    bool replayDirectory = false;
    if (presentationTransaction && context.repeatToReplay.active) {
        const auto cursor = state.entryAt(state.cursorIndex);
        replayDirectory = cursor.value(QStringLiteral("entryId")).toString() == state.cursorEntryId
            && (cursor.value(QStringLiteral("isDir")).toBool()
                || cursor.value(QStringLiteral("isUp")).toBool());
    }
    if (replayDirectory)
        replayPanelOpenAfterSync(context);
    if (presentationTransaction) {
        emit panelPresentationTransactionFinished(side);
    }
    mediaSpan.set(QStringLiteral("outcome"), QStringLiteral("applied"));
    mediaSpan.set(QStringLiteral("catalogChanged"), context.catalogChanged);
    mediaSpan.set(QStringLiteral("catalogPayloadChanged"),
                  context.catalogPayloadChanged);
    mediaSpan.set(QStringLiteral("catalogApplied"), context.catalogApplied);
    mediaSpan.set(QStringLiteral("normalizedEntries"),
                  context.entries.size());
    if (!replayDirectory)
        replayPanelOpenAfterSync(context);
}
