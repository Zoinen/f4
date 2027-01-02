#pragma once
#include "F4QuickViewPreferences.h"
#include "F4PanelPreferences.h"

#include "PanelCatalogModel.h"
#include "PanelIntentController.h"
#include "PanelSessionRegistry.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPixmap>
#include <QQuickItem>
#include <QPointer>
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <array>
#include <atomic>

class QQmlEngine;
class QTimer;
class F4IconSet;
class QtMediaClient;
class ViewerCoordinator;
class F4GalleryRowsResponseReducer;
class F4GalleryMetadataResponseReducer;
class QQuickItem;
class QMimeData;

class F4GalleryBridge final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QObject *settings READ settings CONSTANT)
    Q_PROPERTY(QObject *panelIconProvider READ panelIconProvider CONSTANT)
    Q_PROPERTY(QObject *quickViewPreferences READ quickViewPreferences CONSTANT)
    Q_PROPERTY(QObject *panelPreferences READ panelPreferences CONSTANT)
    Q_PROPERTY(bool viewerMounted READ viewerMounted NOTIFY viewerChanged)
    Q_PROPERTY(int viewerState READ viewerState NOTIFY viewerChanged)
    Q_PROPERTY(int quickViewSide READ quickViewSide NOTIFY viewerChanged)
    Q_PROPERTY(QVariantMap quickView READ quickView NOTIFY quickViewChanged)
    Q_PROPERTY(QObject *viewerSession READ viewerSession NOTIFY viewerChanged)
    Q_PROPERTY(bool videoPlaybackAvailable READ videoPlaybackAvailable
               NOTIFY videoPlaybackAvailabilityChanged)
    Q_PROPERTY(bool viewerVisible READ viewerVisible NOTIFY viewerChanged)
    Q_PROPERTY(int viewerSide READ viewerSide NOTIFY viewerChanged)
    Q_PROPERTY(QUrl panelComponentUrl READ panelComponentUrl CONSTANT)
    Q_PROPERTY(QUrl viewerComponentUrl READ viewerComponentUrl CONSTANT)
    Q_PROPERTY(bool navigationBenchmarkEnabled READ navigationBenchmarkEnabled CONSTANT)
    Q_PROPERTY(bool benchmarkTraceEnabled READ benchmarkTraceEnabled CONSTANT)
    Q_PROPERTY(qulonglong groupCatalogEpoch READ groupCatalogEpoch
               NOTIFY groupCatalogEpochChanged)

public:
    Q_INVOKABLE void registerDragPanel(int side, QQuickItem *item);
    Q_INVOKABLE void registerDragWorkspaceBar(QQuickItem *item);
    Q_INVOKABLE void registerDragCommandLine(QQuickItem *item);
    bool eventFilter(QObject *object, QEvent *event) override;
    explicit F4GalleryBridge(QQmlEngine *engine, QObject *parent = nullptr,
                             F4IconSet *iconSet = nullptr,
                             QtMediaClient *mediaClient = nullptr);
    ~F4GalleryBridge() override;

    bool available() const;
    QObject *settings() const;
    QObject *panelIconProvider() const;
    QObject *quickViewPreferences() const { return m_quickViewPreferences; }
    QObject *panelPreferences() const { return m_panelPreferences; }
    Q_INVOKABLE bool setPanelThumbnailsEnabled(int side, bool enabled);
    bool viewerMounted() const;
    int viewerState() const;
    int quickViewSide() const;
    QVariantMap quickView() const;
    Q_INVOKABLE void synchronizeQuickView(const QVariantMap &view);
    Q_INVOKABLE bool setQuickViewVideoHover(QObject *source, int row);
    Q_INVOKABLE void expandQuickView();
    Q_INVOKABLE void collapseQuickView();
    Q_INVOKABLE void settleViewer();
    Q_INVOKABLE void requestViewerCursor(const QString &entryId, int index);
    QObject *viewerSession() const;
    bool videoPlaybackAvailable() const;
    bool viewerVisible() const;
    int viewerSide() const;
    QUrl panelComponentUrl() const;
    QUrl viewerComponentUrl() const;
    bool navigationBenchmarkEnabled() const;
    bool benchmarkTraceEnabled() const;
    qulonglong groupCatalogEpoch() const { return m_groupCatalogEpoch; }
    Q_INVOKABLE QVariantList groupCatalogForSide(int side) const;

    // Reuse the panel's native SVG middle-scroll cursor for document surfaces
    // without making those surfaces depend on a MasonryLayout instance.
    Q_INVOKABLE void setScrollingMouseCursor(bool scrollingMode,
                                              int direction = 0,
                                              qreal devicePixelRatio = 0);
    // An immediate viewer close can complete before the matching native key
    // release is delivered. Keep that release on the modal side of the
    // bridge instead of letting it leak into the newly focused panel.
    Q_INVOKABLE void suppressKeyRelease(int key);
    Q_INVOKABLE bool consumeSuppressedKeyRelease(int key);
    Q_INVOKABLE QObject *sessionForSide(int side) const;
    Q_INVOKABLE void recordDocumentWindowCommit(const QVariantMap &window);
    Q_INVOKABLE QObject *sessionForPanel(const QString &panelId,
                                         int side) const;
    Q_INVOKABLE void requestActivate(int side);
    Q_INVOKABLE void requestCursor(int side,
                                   const QString &entryId,
                                   int index,
                                   qulonglong catalogRevision = 0,
                                   bool deferCommit = false,
                                   bool selectionGesture = false);
    Q_INVOKABLE void requestOpen(int side,
                                 const QString &entryId,
                                 int index,
                                 bool isImage,
                                 qulonglong catalogRevision = 0,
                                 bool autoRepeat = false);
    Q_INVOKABLE void requestSelection(int side,
                                      const QString &mode,
                                      const QVariantList &entryIds,
                                      qulonglong catalogRevision = 0);
    Q_INVOKABLE void requestSelectionTransaction(
        int side, const QVariantList &changes,
        const QString &cursorEntryId = QString(), int cursorIndex = -1,
        qulonglong catalogRevision = 0);
    Q_INVOKABLE void requestGalleryLayout(int side, const QString &layoutMode,
                                          int columnCount = 0);
    Q_INVOKABLE void requestGalleryDensity(int side, const QString &layoutMode,
                                           int density);
    Q_INVOKABLE void requestGalleryColumnWidths(
        int side, const QVariantList &columns);
    Q_INVOKABLE void requestSort(int side, const QString &sortMode,
                                 bool contextMenu = false);
    Q_INVOKABLE void recordBenchmarkStage(int side, const QString &stage,
                                          const QVariantMap &metadata = {});
    Q_INVOKABLE void reportMetadataVisibleRange(
        int side, int firstRow, int lastRow,
        qulonglong catalogRevision = 0);
    Q_INVOKABLE void closeViewer();

public slots:
    void handleDragPrepared(const QVariantMap &message);
    void synchronizeScene(const QVariantMap &scene);
    void synchronizePanelCatalog(const QVariantMap &panel);
    void synchronizePanelCatalogAppend(const QVariantMap &append);
    void synchronizePanelState(const QVariantMap &patch);
    void synchronizePanelActivation(int activePanel, qulonglong revision);
    void beginCompactProtocolMessage(const QVariantMap &message);
    void handleCompactProtocolMessage(const QVariantMap &message);
    void handlePanelCatalogRowsMessage(const QVariantMap &message);
    void handlePanelGroupPageMessage(const QVariantMap &message);
    void handlePanelCatalogMetadataMessage(const QVariantMap &message);
    // main.cpp connects QQuickWindow::frameSwapped to this slot. Keeping the
    // window dependency out of the bridge makes the runner testable with a
    // synthetic frame boundary.
    void notifyRenderSynchronized();
    void captureFrameSwapped();
    void notifyFrameSwapped(qulonglong synchronizedSerial);

signals:
    void fileMenuProgress(int side, QPointF scenePosition, qreal progress);
    void dragExportReply(const QVariantMap &message);
    void renderFrameRequested();
    void uiActionRequested(const QVariantMap &action);
    void panelCatalogMetadataRequested(const QVariantMap &request);
    void panelCatalogRowsRequested(const QVariantMap &request);
    void panelGroupPageRequested(const QVariantMap &request);
    void panelGroupCatalogChanged(int side, qulonglong catalogRevision);
    void groupCatalogEpochChanged();
    // Bracket catalog replacement with the bounded presentation descriptor
    // that belongs to the same semantic revision. QML applies this descriptor
    // before GallerySession emits path/model changes, so a path never reflows
    // through a stale presentation mode. No catalog rows are carried here.
    void panelPresentationTransactionStarted(
        int side, const QString &panelId, qulonglong catalogRevision,
        const QString &layoutMode, int columnCount, int density,
        const QVariantMap &presentationDensities,
        const QVariantList &columns, bool separateFileExtensions);
    void panelPresentationTransactionFinished(int side);
    void viewerChanged();
    void quickViewChanged();
    void videoPlaybackAvailabilityChanged();
    void benchmarkFrameSwapped(qulonglong serial);

private:
    // Both drag and right-button hold use the selection at pointer down.
    static bool pointerTargetsSingleItem(bool selected, Qt::KeyboardModifiers modifiers)
    {
#ifdef Q_OS_MACOS
        return !selected || modifiers.testFlag(Qt::MetaModifier);
#else
        return !selected || modifiers.testFlag(Qt::AltModifier);
#endif
    }

    void observeFileMenuHold(QObject *window, QEvent *event);
    void advanceFileMenuHold();
    void cancelFileMenuHold();
    QTimer *m_fileMenuTimer = nullptr;
    QElapsedTimer m_fileMenuElapsed;
    QPointer<QQuickItem> m_fileMenuPanel;
    QVariantMap m_fileMenuTarget;
    QPointF m_fileMenuPress;
    qulonglong m_fileMenuSelectionRevision = 0;
    bool m_fileMenuWasSelected = false;
    bool m_fileMenuSingleItem = false;

    void startPreparedDrag();
    bool finishInternalDrop(QObject *window, const QPointF &position, Qt::KeyboardModifiers modifiers);
    QString m_dragRequestId;
    QList<QUrl> m_preparedDragUrls;
    bool m_dragPrepared = false;
    bool m_dragExportable = false;
    QStringList m_dragFileNames;
    bool m_dragThresholdPassed = false;
    QVariantMap dragEndpoint(int side, int sourceIndex = -1) const;
    QVariantMap dragHit(QObject *window, const QPointF &position, int *side) const;
    QVariantMap dragWorkspaceHit(QObject *window, const QPointF &position) const;
    QPointer<QQuickItem> m_dragWorkspaceBar;
    QPointer<QQuickItem> m_dragCommandLine;
    bool dragCommandLineHit(QObject *window, const QPointF &position) const;
    QString m_dragHoveredWorkspace;
    QTimer *m_workspaceDropTimer = nullptr;
    bool m_workspaceDropInternal = false;
    bool dropTargetAllowed(const QVariantMap &target, bool internal) const;
    void refreshWorkspaceDropHighlight();
    QPixmap m_dragPreviewPixmap;
    QPoint m_dragPreviewHotSpot;
    void prepareDragPreview(QQuickItem *host);
    Qt::DropAction acceptNativeDrop(const QMimeData *mime, Qt::DropActions actions,
                                   Qt::KeyboardModifiers modifiers) const;
    void clearDropHighlight();
    std::array<QPointer<QQuickItem>, 2> m_dragPanels;
    QVariantMap m_dragSource;
    QString m_dragToken;
    QPointF m_dragPress;
    int m_dragArmedSide = -1;
    bool m_nativeDragActive = false;
    bool m_nativeDragEntered = false;
    bool m_nativeDragReleased = false;
    bool m_nativeDragCancelled = false;
    bool m_nativeDragStartupPending = false;
    bool nativeDragStartupWasReleased() const {
        return m_nativeDragReleased && !m_nativeDragEntered && !m_nativeDragCancelled;
    }
    friend class F4GalleryBridgeTests;
    friend class F4GalleryPointerTests;
    friend class F4GalleryRowsResponseReducer;
    friend class F4GalleryMetadataResponseReducer;
    friend class F4GalleryGroupPageResponseReducer;
    using MetadataRange = PanelCatalogModel::MetadataRange;
    using SideState = PanelCatalogModel;

    struct PendingCursor {
        bool active = false;
        QString panelId;
        QString entryId;
        int index = -1;
        qulonglong catalogRevision = 0;
        // A selection gesture owns cursor and selection as one transaction.
        // If the catalog advances while it is in flight, keep that stable
        // cursor visible until the atomic retry is acknowledged.
        bool maskAcrossCatalog = false;
    };

    struct DeferredCatalogFinalization {
        bool active = false;
        bool scheduled = false;
        qulonglong requiredRenderSyncSerial = 0;
        QVariantMap panel;
    };

    struct PendingPanelOpen {
        bool active = false;
        int side = -1;
        QString panelId;
        QString entryId;
    };

    struct InFlightPanelOpen {
        bool active = false;
        int side = -1;
        QString panelId;
        QString entryId;
        QString sourcePath;
        qulonglong catalogRevision = 0;
        bool expectsPathChange = false;
        QString expectedDestinationName;
        // If the source scan completes after a directory-open intent, retain
        // only its bounded wire page so a rejected navigation can recover.
        // A successful path acknowledgement discards it immediately.
        QVariantMap deferredSourcePanel;
    };

    // Held-key repeats which arrived while panel.open was still in flight.
    // They are retained as an epoch marker rather than stale entry requests:
    // once the cached destination cursor is ready, replay resolves the
    // destination's current stable ID from SideState.
    struct DeferredPanelOpenRepeat {
        bool active = false;
        int pendingCount = 0;
        int side = -1;
        QString panelId;
        QString sourcePath;
        qulonglong catalogRevision = 0;
    };

    struct PendingSelection {
        bool active = false;
        QString panelId;
        qulonglong catalogRevision = 0;
        qulonglong selectionRevision = 0;
        QHash<QString, bool> desiredByEntryId;
    };

    enum class NavigationBenchmarkPhase {
        Disabled,
        WaitingForPanel,
        SettingDetails,
        NavigatingToTargetForSetup,
        ReturningToParentForSetup,
        WaitingForSetupReadiness,
        WaitingForSetupFrame,
        ReadyToDispatch,
        WaitingForTransitionReadiness,
        WaitingForTransitionFrame,
        Finished,
        Failed,
    };

    struct NavigationBenchmarkState {
        bool enabled = false;
        bool exitWhenFinished = false;
        NavigationBenchmarkPhase phase = NavigationBenchmarkPhase::Disabled;
        QString runId;
        QString targetPath;
        QString parentPath;
        QString targetName;
        QString layoutMode = QStringLiteral("details");
        int settleMs = 0;
        qint64 nextDispatchNs = 0;
        int side = -1;
        int cycles = 50;
        int warmup = 10;
        int completedCycles = 0;
        int completedTransitions = 0;
        bool nextTransitionEnters = true;
        quint64 phaseSequence = 0;
        quint64 actionSequence = 0;
        quint64 frameSerial = 0;
        quint64 requiredFrameSerial = 0;
        QString benchmarkTraceId;
        QString actionPhase;
        QString direction;
        QString fromPath;
        QString expectedPath;
        bool actionSent = false;
        bool sceneMatched = false;
        bool placementReady = false;
        QString placementPath;
        qulonglong placementCatalogRevision = 0;
        QVariantMap lastPlacement;
        QVariant lastSceneTraceId;
        QVariantMap lastSceneBenchmark;
    };

    struct PendingNavigationBenchmarkTrace {
        QString name;
        qint64 monotonicNs = 0;
        QVariant benchmarkTraceId;
        QVariantMap fields;
    };

    struct PanelSyncContext;
    struct SceneSyncContext;
    struct CatalogAppendContext;
    struct PanelStatePatchContext;

    static bool validSide(int side);
    static QVariantList panelsFromScene(const QVariantMap &scene);
    QVariantList normalizedEntries(const QVariantMap &panel) const;
    QVariantList normalizedMetadataEntries(
        int side, int offset, const QVariantList &entries,
        const QVariantMap &highlightStyles) const;
    static QStringList selectedEntryIds(const QVariantList &entries);
    static int sourceIndexForEntryId(const QVariantList &entries,
                                     const QString &entryId);
    static qulonglong revisionValue(const QVariantMap &map, const QString &key);

    bool canSkipUnchangedInactivePanel(int side,
                                       const QVariantMap &panel) const;
    void synchronizePanel(int side, const QVariantMap &panel);
    PanelSyncContext makePanelSyncContext(int side,
                                          const QVariantMap &panel);
    bool deferSupersededPanelCatalog(PanelSyncContext *context);
    bool deferPanelCatalogFinalization(PanelSyncContext *context);
    void acknowledgePanelOpen(PanelSyncContext *context);
    bool destinationCursorReady(const PanelSyncContext &context) const;
    void tracePanelSyncBegin(const PanelSyncContext &context);
    void handlePanelIdentityChange(PanelSyncContext *context);
    bool applyProvisionalPanelUpdate(PanelSyncContext *context);
    void classifyPanelSyncChanges(PanelSyncContext *context);
    void preparePanelCatalogData(PanelSyncContext *context);
    void applyPanelSessionData(PanelSyncContext *context);
    void commitPanelSyncState(PanelSyncContext *context);
    void rebuildPanelCatalogIndex(PanelSyncContext *context);
    void updatePanelMetadataPlan(PanelSyncContext *context);
    void finalizePanelSync(PanelSyncContext *context);
    void replayPanelOpenAfterSync(const PanelSyncContext &context);
    SceneSyncContext makeSceneSyncContext(const QVariantMap &scene);
    void beginSceneSyncTrace(SceneSyncContext *context);
    void synchronizeScenePanels(SceneSyncContext *context);
    void synchronizeScenePanel(SceneSyncContext *context,
                               int side, const QVariantMap &panel);
    void traceSkippedScenePanel(const SceneSyncContext &context,
                                int side, const QVariantMap &panel);
    void reconcileSceneOwnedState(const SceneSyncContext &context);
    void finishBenchmarkSceneTrace(const SceneSyncContext &context);
    void finishGenericSceneTrace(SceneSyncContext *context);
    bool parseCatalogAppend(const QVariantMap &append,
                            CatalogAppendContext *context);
    bool prepareCatalogAppendIdentityIndex(CatalogAppendContext *context);
    bool validateCatalogAppendRows(CatalogAppendContext *context) const;
    bool applyCatalogAppendRows(CatalogAppendContext *context);
    void commitCatalogAppendRows(CatalogAppendContext *context);
    void finalizeCatalogAppend(CatalogAppendContext *context);
    void traceCatalogAppend(const CatalogAppendContext &context) const;
    bool parsePanelStatePatch(const QVariantMap &patch,
                              PanelStatePatchContext *context);
    bool resolvePanelStateRevision(PanelStatePatchContext *context);
    void derivePanelStateValues(PanelStatePatchContext *context);
    bool applyProvisionalPanelStatePatch(PanelStatePatchContext *context);
    bool applyPanelStateOperation(PanelStatePatchContext *context);
    bool applyPanelSelectionDelta(PanelStatePatchContext *context);
    bool applyPanelSelectionReplacement(PanelStatePatchContext *context);
    bool applyPanelStateCatalogOptions(PanelStatePatchContext *context);
    void commitPanelStatePatch(PanelStatePatchContext *context);
    void updatePanelStateMetadataPlan(PanelStatePatchContext *context);
    void finalizePanelStatePatch(PanelStatePatchContext *context);
    bool activatePanelSession(int side, const QString &panelId);
    bool requestPanelCatalogMetadata(int side);
    void requestNextPanelCatalogMetadata();
    void schedulePanelCatalogMetadataRequest();
    void resetPanelCatalogMetadataPlan(int side, bool awaitFirstFrame,
                                       QSet<int> resolvedRows = {});
    bool choosePanelCatalogMetadataRange(int side, int *offset,
                                         int *limit, bool *urgent) const;
    bool consumePanelCatalogMetadataRange(int side, int offset, int end);
    void failPanelCatalogMetadataRequest(int side, bool retry);
    void noteMetadataInputActivity();
    void prioritizePanelCatalogMetadataRow(int side, int row);
    int matchingMetadataSide(const QVariantMap &message) const;
    void requestPanelCatalogRows(int side);
    int firstMissingVisibleRow(const SideState &state) const;
    void schedulePanelCatalogRowsRequest(int side);
    void schedulePanelCatalogRowsRetry(int side);
    int matchingCatalogRowsSide(const QVariantMap &message) const;
    void requestPanelGroupPage(int side);
    void schedulePanelGroupPageRequest(int side);
    int matchingGroupPageSide(const QVariantMap &message) const;
    void resetPanelGroupPage(int side);
    void commitPanelGroupCatalog(int side, const QVariantList &groups,
                                 qulonglong catalogRevision);
    bool catalogRowLoaded(const SideState &state, int row) const;
    static int catalogEntryCount(const SideState &state);
    static QVariantMap catalogEntryAt(const SideState &state, int row);
    static bool setCatalogEntry(SideState &state, int row,
                                const QVariant &entry);
    void addPanelCatalogMetadataRange(int side, int begin, int end);
    void refreshDeferredIconAppearance(int side);
    void sendPanelAction(int side,
                         const QString &action,
                         const QString &entryId = QString(),
                         int index = -1,
                         qulonglong catalogRevision = 0,
                         bool includeCatalogRevision = true,
                         bool activate = false);
    qulonglong effectiveCatalogRevision(int side, qulonglong supplied) const;
    void commitPendingCursor(int side);
    void reconcilePendingCursor(int side);
    void clearPendingCursor(int side);
    void reconcilePendingPanelOpen(int side);
    void clearPendingPanelOpen();
    void markPanelOpenInFlight(int side, const QString &entryId);
    void clearInFlightPanelOpen(bool clearDeferredRepeats = true);
    void handlePanelOpenWatchdog();
    void replayDeferredPanelOpenRepeat(int side,
                                       const QString &panelId,
                                       const QString &sourcePath,
                                       qulonglong catalogRevision);
    void reconcilePendingSelection(int side);
    void clearPendingSelection(int side);
    bool normalizeSelectionChanges(
        const SideState &state, const QVariantList &changes,
        QVariantList &normalizedChanges) const;
    bool normalizeSelectionCursor(
        const SideState &state, const QString &cursorEntryId,
        QString &normalizedEntryId, int &normalizedIndex) const;
    void stageSelectionCursor(
        int side, const SideState &state, const QString &entryId,
        int index, qulonglong catalogRevision);
    void stageSelectionChanges(
        int side, const SideState &state,
        const QVariantList &normalizedChanges,
        qulonglong catalogRevision);
    void dispatchSelectionTransaction(
        int side, const SideState &state,
        const QVariantList &normalizedChanges,
        const QString &cursorEntryId, int cursorIndex,
        qulonglong catalogRevision);
    void emitSelectionAction(int side, const QString &mode,
                             const QVariantList &entryIds,
                             qulonglong catalogRevision);
    void reconcilePendingViewer(int side);
    void clearPendingViewer();
    void setViewer(int side, bool visible);
    void refreshIconAppearance();
    void connectSessionFileFieldUpdates();
    void queueSessionFileFieldUpdates(int side,
                                      const QVariantList &updates);
    void flushSessionFileFieldUpdates(int side);
    void configureNavigationBenchmark();
    void scheduleNavigationBenchmarkAdvance();
    void notifyFrameSwappedAt(qulonglong synchronizedSerial,
                              qint64 frameBoundaryNs);
    void finishPendingInputFrameTrace(qulonglong synchronizedSerial,
                                      qint64 frameBoundaryNs);
    void releaseFrameBoundMetadata(qulonglong synchronizedSerial);
    void scheduleDeferredCatalogFinalizations(
        qulonglong synchronizedSerial);
    void recordMediaFrameSwap();
    void advanceNavigationBenchmarkFrame(qint64 frameBoundaryNs);
    void advanceNavigationBenchmark();
    bool selectNavigationBenchmarkSide();
    bool recordPassiveBenchmarkStage(
        int side, const QString &stage, const QVariantMap &metadata);
    void queueActiveBenchmarkStage(
        int side, const QString &stage, const QVariantMap &metadata,
        const QVariant &traceId);
    void updateNavigationBenchmarkPlacement(
        int side, const QString &stage, const QVariantMap &metadata,
        const QVariant &traceId);
    void advanceBenchmarkWaitingForPanel(const SideState &state);
    void advanceBenchmarkSettingDetails(const SideState &state);
    void advanceBenchmarkTargetSetup(const SideState &state);
    void advanceBenchmarkParentSetup(const SideState &state);
    void advanceBenchmarkSetupReadiness(const SideState &state);
    bool materializeBenchmarkSetupTarget(const SideState &state,
                                         QVariantMap &targetEntry);
    bool selectBenchmarkSetupTarget(const SideState &state,
                                    const QVariantMap &targetEntry);
    void advanceBenchmarkReadyToDispatch(const SideState &state);
    void advanceBenchmarkTransitionReadiness(const SideState &state);
    void sendNavigationBenchmarkAction(QVariantMap action,
                                       const QString &phase,
                                       const QString &direction,
                                       const QString &fromPath,
                                       const QString &toPath);
    void armNavigationBenchmarkFrame(bool setup);
    void completeNavigationBenchmarkFrame();
    void finishNavigationBenchmark();
    void failNavigationBenchmark(const QString &reason,
                                 const QVariantMap &fields = {});
    void restartNavigationBenchmarkWatchdog();
    void queueNavigationBenchmarkTrace(const QString &name,
                                       const QVariant &benchmarkTraceId,
                                       const QVariantMap &fields = {});
    void flushNavigationBenchmarkTrace();
    QVariantMap navigationBenchmarkFields() const;
    QVariantMap navigationBenchmarkEntryForPath(int side,
                                                const QString &path) const;
    QVariantMap navigationBenchmarkUpEntry(int side) const;

    QPointer<F4IconSet> m_iconSet;
    PanelIntentController *m_panelIntentController = nullptr;
    ViewerCoordinator *m_viewerCoordinator = nullptr;
    F4QuickViewPreferences *m_quickViewPreferences = nullptr;
    F4PanelPreferences *m_panelPreferences = nullptr;
    void updateQuickViewPresentation();
    QVariantMap m_quickView;
    QString m_quickViewVideoHover;
    QPointer<QObject> m_runtime;
    PanelSessionRegistry m_panelSessions;
    std::array<QList<QVariantMap>, 2> m_pendingFileFieldUpdates;
    std::array<QSet<QString>, 2> m_pendingFileFieldUpdateKeys;
    std::array<QString, 2> m_pendingFileFieldPanelIds;
    std::array<bool, 2> m_fileFieldUpdateFlushScheduled = {false, false};
    std::array<DeferredCatalogFinalization, 2>
        m_deferredCatalogFinalizations;
    std::array<QVariantMap, 2> m_panelSnapshots;
    std::array<bool, 2> m_stateReconciliationPending = {false, false};
    std::array<bool, 2> m_selectionActionPending = {false, false};
    std::array<PendingCursor, 2> m_pendingCursors;
    std::array<QTimer *, 2> m_cursorCommitTimers = {nullptr, nullptr};
    std::array<PendingSelection, 2> m_pendingSelections;
    PendingPanelOpen m_pendingPanelOpen;
    InFlightPanelOpen m_inFlightPanelOpen;
    DeferredPanelOpenRepeat m_deferredPanelOpenRepeat;
    QTimer *m_panelOpenWatchdog = nullptr;
    qulonglong m_panelActivationRevision = 0;
    qulonglong m_mediaFrameSerial = 0;
    NavigationBenchmarkState m_navigationBenchmark;
    QTimer *m_navigationBenchmarkWatchdog = nullptr;
    QList<PendingNavigationBenchmarkTrace> m_pendingNavigationBenchmarkTrace;
    QVariant m_lastInputSceneTraceId;
    QVariant m_pendingInputFrameTraceId;
    QVariantMap m_pendingDocumentWindow;
    qint64 m_pendingDocumentWindowCommitNs = 0;
    qulonglong m_pendingDocumentWindowRenderSync = 0;
    qint64 m_pendingInputFrameSceneEndNs = 0;
    qulonglong m_pendingInputFrameRequiredRenderSyncSerial = 0;
    qulonglong m_inputScenesSupersededBeforeFrame = 0;
    std::atomic<qulonglong> m_renderSyncSerial{0};
    bool m_metadataRequestScheduled = false;
    std::array<bool, 2> m_catalogRowsRequestScheduled = {false, false};
    std::array<bool, 2> m_groupPageRequestScheduled = {false, false};
    bool m_metadataInputBusy = false;
    QTimer *m_metadataIdleTimer = nullptr;
    QTimer *m_suppressedKeyReleaseTimer = nullptr;
    int m_suppressedKeyRelease = -1;
    qulonglong m_groupCatalogEpoch = 0;
};
