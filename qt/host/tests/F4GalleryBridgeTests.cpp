#include "F4GalleryBridge.h"
#include "F4PackageIconProvider.h"
#include "F4IconProvider.h"
#include "NavigationBenchmarkTrace.h"
#include "../../../third_party/ZoinGallery/GalleryEntryVisual.h"
#include "../../../third_party/ZoinGallery/DisplayColorSpace.h"
#include "../../../third_party/ZoinGallery/ThumbnailLoader.h"

#include <QBuffer>
#include <QDataStream>
#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QScreen>
#include <QSemaphore>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickView>
#include <QSGRendererInterface>
#include <QRectF>
#include <QScopedPointer>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QUrlQuery>
#include <QtTest>

#include <algorithm>

#include <ZoinGallery/GalleryRuntime.h>
#include <ZoinGallery/GalleryIconResolver.h>
#include <ZoinGallery/GallerySession.h>
#include <ZoinGallery/GalleryCatalogSource.h>
#include "../../../third_party/ZoinGallery/tests/DirectoryPreviewFixture.h"
#include "../../../third_party/ZoinGallery/GalleryDelegateItem.h"

class GalleryKeyRecorder final : public QObject
{
    Q_OBJECT

public:
    struct Event {
        int key = 0;
        QString text;
        bool down = false;
        int modifiers = 0;
        bool autoRepeat = false;
    };

    Q_INVOKABLE void sendQtKey(int key, const QString &text, bool down, int modifiers)
    {
        recordKey(key, text, down, modifiers, false);
    }

    Q_INVOKABLE void sendQtKeyEvent(int key, const QString &text, bool down,
                                    int modifiers, quint32, bool autoRepeat)
    {
        recordKey(key, text, down, modifiers, autoRepeat);
    }

    void recordKey(int key, const QString &text, bool down, int modifiers,
                   bool autoRepeat)
    {
        events.push_back({key, text, down, modifiers, autoRepeat});
        emit keyForwarded(key, down);
        if (down) {
            for (const QChar character : text) {
                if (character.isPrint()) {
                    emit commanderTextInputForwarded(text, modifiers);
                    break;
                }
            }
        }
    }

    Q_INVOKABLE void sendClipboardPaste()
    {
        ++pasteCount;
        emit commanderTextInputForwarded(QStringLiteral("pasted text"), 0);
    }

    int count(int key, bool down) const
    {
        return std::count_if(events.cbegin(), events.cend(),
                             [key, down](const Event &event) {
            return event.key == key && event.down == down;
        });
    }

    int count(int key, bool down, bool autoRepeat) const
    {
        return std::count_if(events.cbegin(), events.cend(),
                             [key, down, autoRepeat](const Event &event) {
            return event.key == key && event.down == down
                && event.autoRepeat == autoRepeat;
        });
    }

    void clear()
    {
        events.clear();
        pasteCount = 0;
    }

    QVector<Event> events;
    int pasteCount = 0;

signals:
    void keyForwarded(int key, bool down);
    void commanderTextInputForwarded(const QString &text, int modifiers);
};

class F4GalleryBridgeTests final : public QObject
{
    Q_OBJECT

private slots:
    void themeIconTintReachesDelegateVisual();
    void directoryAuthoritySurvivesBridgeAndOpenTargetsFolder();
    void initTestCase();
    void panelIconsKeepNativeRasterAtMixedDpi();
    void nativeFileIconsDoNotKeepFallbackUnderlay();
    void nativeFileIconsSurviveFailedThumbnail_data();
    void nativeFileIconsSurviveFailedThumbnail();
    void frameTraceUsesDirectSwapBoundaryAcrossQueuedDelivery();
    void documentWindowTraceWaitsForCommittedRenderSync();
    void stableActionsCarryRevisions();
    void quickViewPreservesSessionAndSourceFocus();
    void quickViewPreferencesPersist();
    void panelThumbnailsPreferencesPersistPerSideAndApplyAtStartup();
    void deferredCursorCommitsOnlyLatest();
    void staleCursorIntentRetriesAgainstNewCatalog();
    void activationSceneDoesNotSnapPendingCursorBackward();
    void nonImageOpenUsesCurrentStableCatalogImmediately();
    void repeatedOpenQueuesAndReplaysEachNavigation();
    void repeatedDirectoryOpenReplaysAfterDestinationCursorReady();
    void repeatedParentOpenWaitsForCachedCursorBeforeReplay();
    void repeatedOpenReplaysAgainstUsefulLocalPreview();
    void selectionIsAtomicAndRevisioned();
    void selectionTransactionCommitsCursorAtomicallyAndMasksStaleScene();
    void rapidSelectionActionsDoNotReuseStaleRevision();
    void staleSelectionIntentRetriesIdempotentlyAgainstNewCatalog();
    void galleryLayoutDensityAndSortActionsAreValidated();
    void galleryIconsFollowSharedIconSet();
    void deviceIconsSurviveIconSetChanges();
    void fileGroupIconPriority();
    void fileGroupSystemIcon();
    void deferredNativeIconMatchesMetadata();
    void packageLauncherIcons_data();
    void packageLauncherIcons();
    void apkCanceledRequest();
    void shortcutIconsFollowTarget();
    void iconAndCursorThumbnails();
    void icnsThumbnails();
    void deferredSystemCatalogSharesGenericFileAndFolderIcons();
    void hostRuntimeDefersBoundedDecodeWorkers();
    void initialCatalogAppliesAppearanceInsideReset();
    void deferredMetadataIsFrameGatedRevisionedAndChunked();
    void unchangedCatalogRequestsFrameBeforeMetadata();
    void deferredDirectorySizesPreserveAuthoritativeText();
    void detailsRefreshShowsKnownDatesBeforeMetadata();
    void refreshKeepsResolvedExecutable_data();
    void refreshKeepsResolvedExecutable();
    void branchGrowthPreservesScrolledViewport();
    void staleMetadataFrameFallbackCannotReleaseNewerChunk();
    void deferredMetadataPrioritizesCursorAndVisibleRange();
    void enteringDetailsReprioritizesDeferredVisibleMetadata();
    void metadataRefreshRetainsVisibleRowsBeyondCursorWindow_data();
    void metadataRefreshRetainsVisibleRowsBeyondCursorWindow();
    void rowPagingStatePatchKeepsLoadedRowsAndRefreshesAppearance();
    void malformedMetadataRetriesThenReleasesGlobalSlot();
    void metadataBackgroundWaitsForInputIdle();
    void firstRealViewportOverridesMatchingCursorEstimate();
    void deferredMetadataWaitsForLoadingFalseFullScene();
    void panelCatalogPatchLeavesOtherSessionUntouched();
    void sparsePanelSelectionPatchKeepsCatalogImmutable();
    void delayedSelectionPatchesKeepLatestDragCursor();
    void rapidSwipeKeepsCursorAcrossDelayedReplies_data();
    void rapidSwipeKeepsCursorAcrossDelayedReplies();
    void panelCatalogRowsRequestStartsAtFirstMissingRow();
    void distantViewportPrecedesOverscan();
    void scrollbarSeekKeepsPaintedRows_data();
    void scrollbarSeekKeepsPaintedRows();
    void heldPageKeysKeepPaintedRows_data();
    void heldPageKeysKeepPaintedRows();
    void masonryBackfillsBeyondTheViewportAfterItsFirstFrame();
    void rejectedPanelCatalogRowsRetryWhileSourceLoads();
    void groupedCatalogPagesInstallAtomically();
    void groupedCatalogPagesAllowParentEntry();
    void malformedGroupedCatalogPageIsRejectedSafely();
    void deferredCatalogApplyStaysWithinKeyboardFrame();
    void inactiveGalleryDoesNotStealFocus();
    void galleryRoutesOwnedAndCommanderKeys();
    void retainedCommandKeepsMasonryNavigationLocal();
    void galleryKeepsAuthoritativeCursorVisible();
    void galleryPageNavigationSurvivesCursorAcknowledgement();
    void viewerOwnsEscapeAndZoom();
    void heldEnterRendersThroughPanelHandoffs();
    void bridgeShutdownStopsRuntimeDuringDecode();
    void stableCatalogSkipsRebuildAndKeepsDynamicState();
    void coldProvisionalCatalogKeepsPreviousPanelVisible_data();
    void coldProvisionalCatalogKeepsPreviousPanelVisible();
    void localProvisionalPreviewReplacesSourceImmediately();
    void sparseFinalWaitsForProvisionalPreviewFrame();
    void inFlightDirectoryOpenDefersSupersededSourceFinal();
    void compactFinalStateCommitsDeferredProvisionalCatalog_data();
    void compactFinalStateCommitsDeferredProvisionalCatalog();
    void panelIdentityReplacementResetsSession();
    void rejectedCursorRestoresAuthoritativeState();
    void vfsUsesUnifiedSessionWithoutPreviews();
    void vfsResourceDescriptorsRemainOpaqueAndPreviewable();
    void fileFieldUpdatesAreBatchedAndDeduplicated();
    void viewerWaitsForAuthoritativeCursor();
    void inactivePanelImageOpenWaitsForActiveAndCursor();
    void viewerIgnoresSemanticPresentation();
    void galleryPresentationStateCommitsSynchronouslyInOneLayoutPass();
    void folderNavigationCommitsVisibleViewportSynchronously();
    void catalogPathChangeAppliesPresentationBeforeSessionSignals();
    void navigateParentReentryKeepsCursor();
    void equalGalleryColumnSchemaDoesNotResetLayout();
    void loadsTwoSessionsAndWindowlessQml();

private:
    void exercisePagedPanel(const QString &mode, bool pageKeys);
};

void F4GalleryBridgeTests::themeIconTintReachesDelegateVisual()
{
    GalleryEntryVisual visual;
    QSignalSpy changes(&visual, &GalleryEntryVisual::styleChanged);
    QVERIFY(!visual.tintIcon().isValid()); // Legacy clients retain their artwork defaults.
    for (bool tint : {true, false, true}) {
        visual.applySnapshot(QVariantMap{{"highlightStyle",QVariantMap{{"tintIcon",tint}}}});
        QVERIFY(visual.tintIcon().isValid());
        QCOMPARE(visual.tintIcon().toBool(),tint);
    }
    QCOMPARE(changes.count(),3);
    visual.applySnapshot({});
    QVERIFY(!visual.tintIcon().isValid());
    QCOMPARE(changes.count(),4);
}

namespace
{
QStringList *capturedBenchmarkMessages = nullptr;

void captureBenchmarkMessage(QtMsgType, const QMessageLogContext &,
                             const QString &message)
{
    if (capturedBenchmarkMessages
        && message.startsWith(
            QStringLiteral("F4_NAV_BENCHMARK_TRACE "))) {
        capturedBenchmarkMessages->append(message);
    }
}

class BenchmarkMessageCapture final
{
public:
    BenchmarkMessageCapture()
        : m_previousHandler(qInstallMessageHandler(captureBenchmarkMessage))
    {
        capturedBenchmarkMessages = &m_messages;
    }

    ~BenchmarkMessageCapture()
    {
        capturedBenchmarkMessages = nullptr;
        qInstallMessageHandler(m_previousHandler);
    }

    QList<QJsonObject> events() const
    {
        QList<QJsonObject> result;
        const QString prefix = QStringLiteral("F4_NAV_BENCHMARK_TRACE ");
        for (const QString &message : m_messages) {
            const QJsonDocument document = QJsonDocument::fromJson(
                message.mid(prefix.size()).toUtf8());
            if (document.isObject()) {
                result.append(document.object());
            }
        }
        return result;
    }

private:
    QStringList m_messages;
    QtMessageHandler m_previousHandler = nullptr;
};

QVariantMap testScene()
{
    const QVariantList entries = {
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("left:one")},
            {QStringLiteral("index"), 7},
            {QStringLiteral("name"), QStringLiteral("one.jpg")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/one.jpg")},
            {QStringLiteral("selected"), true},
        },
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("left:two")},
            {QStringLiteral("index"), 9},
            {QStringLiteral("name"), QStringLiteral("two.png")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/two.png")},
        },
    };
    return {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{
                  QVariantMap{
                      {QStringLiteral("id"), QStringLiteral("panel-left-a")},
                      {QStringLiteral("side"), 0},
                      {QStringLiteral("active"), true},
                      {QStringLiteral("path"), QStringLiteral("/tmp")},
                      {QStringLiteral("sourceKind"), QStringLiteral("local")},
                      {QStringLiteral("previewCapable"), true},
                      {QStringLiteral("catalogRevision"), qulonglong(42)},
                      {QStringLiteral("selectionRevision"), qulonglong(11)},
                      {QStringLiteral("cursor"), 7},
                      {QStringLiteral("cursorEntryId"), QStringLiteral("left:one")},
                      {QStringLiteral("entries"), entries},
                  },
             }},
         }},
    };
}

QVariantMap longCatalogScene(int count, int cursor)
{
    QVariantList entries;
    entries.reserve(count);
    for (int row = 0; row < count; ++row) {
        entries.push_back(QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("entry:%1").arg(row)},
            {QStringLiteral("index"), row},
            {QStringLiteral("name"), row == 0
                 ? QStringLiteral("..")
                 : QStringLiteral("image-%1.jpg").arg(row)},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/image-%1.jpg").arg(row)},
            {QStringLiteral("isDir"), row == 0},
            {QStringLiteral("isImage"), row != 0},
            {QStringLiteral("size"), 1024 + row},
        });
    }
    return {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{
                  QVariantMap{
                      {QStringLiteral("id"), QStringLiteral("panel-left-long")},
                      {QStringLiteral("side"), 0},
                      {QStringLiteral("active"), true},
                      {QStringLiteral("path"), QStringLiteral("/tmp")},
                      {QStringLiteral("sourceKind"), QStringLiteral("local")},
                      {QStringLiteral("previewCapable"), true},
                      {QStringLiteral("catalogRevision"), qulonglong(77)},
                      {QStringLiteral("selectionRevision"), qulonglong(4)},
                      {QStringLiteral("cursor"), cursor},
                      {QStringLiteral("cursorEntryId"), QStringLiteral("entry:%1").arg(cursor)},
                      {QStringLiteral("entries"), entries},
                  },
             }},
         }},
    };
}

QVariantMap deferredPanel(const QString &panelId, int side, bool active,
                          int count, qulonglong catalogRevision,
                          qulonglong metadataRevision)
{
    QVariantList entries;
    entries.reserve(count);
    for (int row = 0; row < count; ++row) {
        QVariantMap entry{
            {QStringLiteral("entryId"),
             QStringLiteral("%1:entry:%2").arg(panelId).arg(row)},
            {QStringLiteral("index"), row},
            {QStringLiteral("name"),
             QStringLiteral("item-%1.txt").arg(row)},
            {QStringLiteral("displayBaseName"),
             QStringLiteral("item-%1").arg(row)},
            {QStringLiteral("displayExtension"), QStringLiteral("txt")},
            {QStringLiteral("isDir"), false},
            {QStringLiteral("isUp"), false},
            {QStringLiteral("isImage"), false},
            {QStringLiteral("selected"), false},
        };
        if (row == 2) {
            entry.insert(QStringLiteral("isHidden"), true);
        }
        entries.push_back(entry);
    }
    return {
        {QStringLiteral("id"), panelId},
        {QStringLiteral("side"), side},
        {QStringLiteral("active"), active},
        {QStringLiteral("path"),
         QStringLiteral("D:/metadata/%1").arg(panelId)},
        {QStringLiteral("sourceKind"), QStringLiteral("local")},
        {QStringLiteral("previewCapable"), true},
        {QStringLiteral("catalogRevision"), catalogRevision},
        {QStringLiteral("selectionRevision"), qulonglong(1)},
        {QStringLiteral("metadataDeferred"), true},
        {QStringLiteral("metadataRevision"), metadataRevision},
        {QStringLiteral("cursor"), count > 0 ? 0 : -1},
        {QStringLiteral("cursorEntryId"), count > 0
             ? QStringLiteral("%1:entry:0").arg(panelId) : QString()},
        {QStringLiteral("entries"), entries},
    };
}

QVariantMap deferredMetadataResponse(const QVariantMap &request, int total,
                                     qulonglong highlightRevision)
{
    const int offset = request.value(QStringLiteral("offset")).toInt();
    const int limit = request.value(QStringLiteral("limit")).toInt();
    const int end = qMin(total, offset + limit);
    const QString panelId = request.value(
        QStringLiteral("panelId")).toString();
    QVariantList entries;
    entries.reserve(end - offset);
    for (int row = offset; row < end; ++row) {
        entries.push_back(QVariantMap{
            {QStringLiteral("entryId"),
             QStringLiteral("%1:entry:%2").arg(panelId).arg(row)},
            {QStringLiteral("index"), row},
            {QStringLiteral("localPath"),
             QStringLiteral("D:/resolved/%1/item-%2.txt")
                 .arg(panelId).arg(row)},
            {QStringLiteral("size"), qint64(4096 + row)},
            {QStringLiteral("sizeText"),
             QStringLiteral("%1 B").arg(4096 + row)},
            {QStringLiteral("sizeCalculated"), true},
            {QStringLiteral("mtime"),
             QStringLiteral("2026-08-17 12:00")},
            {QStringLiteral("mtimeNanos"), qint64(123000000 + row)},
            {QStringLiteral("mode"), QStringLiteral("-rw-r--r--")},
            {QStringLiteral("highlightStyleId"),
             QStringLiteral("accent")},
        });
    }
    const QVariantMap highlightStyles = {
        {QStringLiteral("accent"), QVariantMap{
             {QStringLiteral("marker"), QStringLiteral("*")},
             {QStringLiteral("normal"), QVariantMap{
                  {QStringLiteral("foreground"),
                   QStringLiteral("#123456")},
              }},
         }},
    };
    return {
        {QStringLiteral("type"),
         QStringLiteral("panel_catalog_metadata")},
        {QStringLiteral("panelId"), panelId},
        {QStringLiteral("path"), request.value(QStringLiteral("path"))},
        {QStringLiteral("catalogRevision"),
         request.value(QStringLiteral("catalogRevision"))},
        {QStringLiteral("metadataRevision"),
         request.value(QStringLiteral("metadataRevision"))},
        {QStringLiteral("highlightRevision"), highlightRevision},
        {QStringLiteral("offset"), offset},
        {QStringLiteral("limit"), limit},
        {QStringLiteral("total"), total},
        {QStringLiteral("totalSize"), qint64(total) * 8192},
        {QStringLiteral("final"), end == total},
        {QStringLiteral("entries"), entries},
        {QStringLiteral("highlightStyles"), highlightStyles},
    };
}
}

void F4GalleryBridgeTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    // NavigationBenchmarkTrace caches this process-launch gate on first use.
    // Enable it before constructing a bridge so frame-boundary tracing can be
    // verified deterministically.
    QVERIFY(qputenv("F4_NAV_BENCHMARK_TRACE", QByteArrayLiteral("1")));
}

void F4GalleryBridgeTests::panelIconsKeepNativeRasterAtMixedDpi()
{
    const auto previousRenderType = QQuickWindow::textRenderType();
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    const auto restoreRenderType = qScopeGuard([previousRenderType] {
        QQuickWindow::setTextRenderType(previousRenderType);
    });
    QQuickView view;
    view.setScreen(QGuiApplication::primaryScreen());
    view.setPosition(view.screen()->availableGeometry().topLeft() + QPoint(40, 40));
    view.setColor(QColor("#191d23"));
    view.resize(780, 530);
    const qreal dpr = view.devicePixelRatio();
    if (qAbs(dpr - 1.75) > .001 || qGuiApp->devicePixelRatio() <= dpr)
        QSKIP("Run with mixed-dpi-screens.json: window DPR 1.75, maximum DPR 2");

    F4IconSet icons;
    icons.setName(QStringLiteral("lucide")); // This test compares the Lucide raster, not the GUI default theme.
    auto *provider = new F4IconProvider;
    view.engine()->addImageProvider(icons.providerId(), provider);
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine(), nullptr, &icons);
    auto scene = longCatalogScene(80, 0);
    auto shell = scene.value("shell").toMap();
    auto panel = shell.value("panels").toList().first().toMap();
    QVariantList entries;
    for (int i = 0; i < 80; ++i) {
        entries.append(QVariantMap{{"entryId", QString("entry:%1").arg(i)},
            {"index", i}, {"name", QString("folder-%1").arg(i)},
            {"isDir", true}, {"isImage", false}});
    }
    panel.insert("entries", entries);
    panel.insert("galleryLayoutMode", "columns");
    panel.insert("galleryColumnCount", 3);
    panel.insert("galleryDensity", 25);
    shell.insert("panels", QVariantList{panel});
    scene.insert("shell", shell);
    bridge.synchronizeScene(scene);

    // The production Loader configures the populated host before attaching
    // it to the window. Detached image items see the maximum screen DPR (2),
    // not the target window's DPR (1.75).
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
        {"bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))},
        {"iconProvider", QVariant::fromValue(static_cast<QObject *>(&icons))},
        {"panel", panel}, {"devicePixelRatio", dpr},
        {"width", 750}, {"height", 480}}));
    QVERIFY2(host, qPrintable(component.errorString()));
    QTest::qWait(100);
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *gallery = host->findChild<QQuickItem *>("embeddedGalleryPanel");
    QVERIFY(gallery);
    gallery->setProperty("debugLayoutZones", false);

    for (int columns : {3, 2, 3}) {
        gallery->setProperty("columnCount", columns);
        host->setPosition(QPointF(columns == 3 ? 8.25 : 9, 83.03571428571428));
        host->setSize(QSizeF(columns == 3 ? 731.5 : 755, 419.25));
        view.update();
        QTest::qWait(150);
        const auto frame = view.grabWindow().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QVERIFY(!frame.isNull());
        QVERIFY(qAbs(frame.width() - view.width()*dpr) < 1);
        QVERIFY(qAbs(frame.height() - view.height()*dpr) < 1);
        int checked = 0;
        const auto visit = [&](auto &&self, QQuickItem *item) -> void {
            if (!item->isVisible()) return;
            const auto name = item->objectName();
            const bool icon = name.startsWith("galleryFallbackIcon-");
            if (icon || name.startsWith("galleryBaseName-")) {
                const auto origin = item->mapToScene(QPointF());
                const auto physical = origin * dpr;
                QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
                    && qAbs(physical.y() - qRound64(physical.y())) < .001,
                    qPrintable(QString("%1 origin %2,%3").arg(name).arg(physical.x()).arg(physical.y())));
                QCOMPARE(item->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
                QCOMPARE(item->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
                if (icon) {
                    const QUrl source = item->property("source").toUrl();
                    QCOMPARE(QUrlQuery(source).queryItemValue(
                                 QStringLiteral("strokeWidth")),
                             QStringLiteral("2"));
                    const QSize size(qRound(item->width()*dpr), qRound(item->height()*dpr));
                    const QRect rect(physical.toPoint(), size);
                    if (frame.rect().contains(rect)) {
                        const auto actual = frame.copy(rect);
                        QSize returned;
                        const auto raster = provider->requestImage(
                            F4IconProvider::routeId(source), &returned, size);
                        QVERIFY(!raster.isNull());
                        QImage expected(size, QImage::Format_ARGB32_Premultiplied);
                        expected.fill(actual.pixelColor(0, 0));
                        QPainter painter(&expected);
                        painter.drawImage(0, 0, raster);
                        painter.end();
                        if (qEnvironmentVariableIsSet("F4_PANEL_PIXEL_CAPTURE") && name == "galleryFallbackIcon-2") {
                            const auto prefix = qEnvironmentVariable("F4_PANEL_PIXEL_CAPTURE");
                            frame.save(prefix + "-frame.png");
                            actual.save(prefix + "-actual.png");
                            expected.save(prefix + "-expected.png");
                            qInfo() << "Pixel sample" << item->property("source") << size << raster.size() << frame.size();
                        }
                        int badPixels = 0;
                        for (int y = 0; y < size.height(); ++y) {
                            for (int x = 0; x < size.width(); ++x) {
                                const auto a = actual.pixelColor(x, y), b = expected.pixelColor(x, y);
                                if (qAbs(a.red()-b.red()) > 2 || qAbs(a.green()-b.green()) > 2
                                    || qAbs(a.blue()-b.blue()) > 2) ++badPixels;
                            }
                        }
                        QVERIFY2(badPixels == 0, qPrintable(QString(
                            "%1 at %2,%3: %4 pixels differ from its %5x%6 native raster")
                            .arg(name).arg(physical.x()).arg(physical.y()).arg(badPixels)
                            .arg(size.width()).arg(size.height())));
                        ++checked;
                    }
                }
            }
            for (auto *child : item->childItems()) self(self, child);
        };
        visit(visit, gallery);
        QVERIFY(checked >= 6);
    }
}

void F4GalleryBridgeTests::nativeFileIconsDoNotKeepFallbackUnderlay()
{
    ZoinGallery::GalleryIconResolver resolver;
    const QString nativeSource = QStringLiteral(
        "image://f4icons/file/D%3A%2Fmissing%2Ffolder?size=128&dpr=1&revision=1"
        "&name=folder&dir=1&fallback=folder");
    QVERIFY(!resolver.isMonochrome(QStringLiteral("folder"), nativeSource));
    QVERIFY(resolver.isSystemFileSource(nativeSource));

    QQuickView view;
    view.setColor(QColor("#191d23"));
    view.resize(640, 420);

    F4IconSet icons;
    icons.setIconSet(F4IconSet::System);
    view.engine()->addImageProvider(icons.providerId(),
                                    new F4IconProvider({}, true));
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine(), nullptr, &icons);

    auto scene = longCatalogScene(1, 0);
    auto shell = scene.value(QStringLiteral("shell")).toMap();
    auto panel = shell.value(QStringLiteral("panels")).toList().constFirst().toMap();
    panel.insert(QStringLiteral("entries"), QVariantList{QVariantMap{
        {QStringLiteral("entryId"), QStringLiteral("folder")},
        {QStringLiteral("index"), 0},
        {QStringLiteral("name"), QStringLiteral("folder")},
        {QStringLiteral("localPath"), QStringLiteral("D:/missing/folder")},
        {QStringLiteral("isDir"), true},
        {QStringLiteral("isImage"), false},
    }});
    panel.insert(QStringLiteral("galleryLayoutMode"), QStringLiteral("columns"));
    panel.insert(QStringLiteral("galleryColumnCount"), 1);
    panel.insert(QStringLiteral("galleryDensity"), 25);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);

    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
        {"bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))},
        {"iconProvider", QVariant::fromValue(static_cast<QObject *>(&icons))},
        {"panel", panel}, {"width", 620}, {"height", 380}}));
    QVERIFY2(host, qPrintable(component.errorString()));
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto *gallery = host->findChild<QQuickItem *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(gallery);
    // Both components are loaded asynchronously after the window is exposed.
    QPointer<QQuickItem> fallback, native;
    QTRY_VERIFY_WITH_TIMEOUT((fallback = gallery->findChild<QQuickItem *>(
        QStringLiteral("galleryFallbackIcon-0"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT((native = gallery->findChild<QQuickItem *>(
        QStringLiteral("gallerySourceColorIcon-0"))), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(native->property("status").toInt(), 1, 3000);
    QVERIFY(native->isVisible());
    QVERIFY2(!fallback->isVisible(), qPrintable(QStringLiteral(
        "native source=%1 fallback source=%2")
        .arg(native->property("source").toUrl().toString())
        .arg(fallback->property("source").toUrl().toString())));
}

void F4GalleryBridgeTests::nativeFileIconsSurviveFailedThumbnail_data()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<bool>("apk");
    QTest::newRow("masonry") << 0 << false;
    QTest::newRow("columns") << 1 << false;
    QTest::newRow("details") << 2 << false;
    QTest::newRow("grid") << 3 << false;
    QTest::newRow("icons") << 4 << false;
    QTest::newRow("apk-masonry") << 0 << true;
    QTest::newRow("apk-columns") << 1 << true;
}

void F4GalleryBridgeTests::nativeFileIconsSurviveFailedThumbnail()
{
    QFETCH(int, mode);
    QFETCH(bool, apk);
    QTemporaryDir directory;
    QQuickView view;
    view.resize(360, 260);
    view.setColor(QColor("#191d23"));
    F4IconSet icons;
    icons.setIconSet(F4IconSet::System);
    view.engine()->addImageProvider(icons.providerId(), new F4IconProvider({}, true));
    if (apk) {
        // The 36px body occupies 60% of the 60px shadow span, but only
        // 36% of the padded canvas. Even alpha=1 must count toward the fit.
        QImage canvas(100, 100, QImage::Format_ARGB32);
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        painter.fillRect(32, 38, 36, 24, Qt::white);
        painter.end();
        canvas.setPixel(20, 50, qRgba(0, 0, 0, 1));
        canvas.setPixel(79, 50, qRgba(0, 0, 0, 1));
        QBuffer buffer;
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(canvas.save(&buffer, "PNG"));
        view.engine()->addImageProvider("f4package", new F4PackageIconProvider(
            [png = buffer.data()](const QString &, const auto &) {
                QtMediaResult result;
                result.ok = true;
                result.entries.append(QVariantMap{{"format", "png"}, {"data", png}});
                return result;
            }));
    }
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(view.engine(), options);
    QVERIFY(runtime);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        import ZoinGallery
        Item {
            width: 360; height: 260
            property alias slot: slot
            property alias panel: panel
            // Details reserves icon space inside the measured Name column.
            GalleryPanel { id: panel; anchors.fill: parent; visible: false }
            GalleryEntryDelegateBase {
                id: slot; panelRoot: panel; viewIndex: 0; sourceIndex: 0
                x: 13.2; y: 17.3; width: 220; height: 180
                masonryGeometryReady: true
            }
        }
    )QML", QUrl(QStringLiteral("inline:FailedThumbnailNativeIcon.qml")));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *root = qobject_cast<QQuickItem *>(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *slot = qobject_cast<GalleryDelegateItem *>(
        root->property("slot").value<QObject *>());
    QVERIFY(slot);
    slot->setPresentationMode(mode);
    root->property("panel").value<QObject *>()->setProperty(
        "devicePixelRatio", view.devicePixelRatio());
    view.setContent(QUrl(QStringLiteral("inline:FailedThumbnailNativeIcon.qml")),
                    &component, root);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    const QUrl nativeSource = apk ? QUrl("image://f4package/file/apk/padded-launcher")
        : icons.fileIconSource(directory.filePath("sample.bat"), QStringLiteral("sample.bat"),
                               false, 128, view.devicePixelRatio());
    QVariantMap row{{"valid", true}, {"entryId", "failed-thumbnail"},
        {"text", apk ? "sample.apk" : "sample.bat"}, {"iconPath", nativeSource.toString()},
        {"highlightForeground", "#59bd32"}, {"isImage", false},
        {"imageIdUrl", QUrl::fromLocalFile(directory.filePath("missing.png")).toString()}};
    slot->setVisualRow(row);
    QQuickItem *thumbnail = nullptr;
    QTRY_VERIFY((thumbnail = slot->findChild<QQuickItem *>("galleryThumbnailImage-0")));
    QTRY_COMPARE(thumbnail->property("status").toInt(), 3); // Image.Error
    QQuickItem *native = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((native = slot->findChild<QQuickItem *>(
        "gallerySourceColorIcon-0")), 3000);
    QTRY_COMPARE(native->property("status").toInt(), 1); // Image.Ready
    auto *gate = slot->findChild<QQuickItem *>("galleryFallbackDrawingGate-0");
    QVERIFY(gate);
    QTRY_VERIFY(!gate->property("sceneVisible").toBool());
    QTest::qWait(100);
    view.update();
    const QImage frame = view.grabWindow();
    QVERIFY(!frame.isNull());
    const QPointF origin = native->mapToScene(QPointF());
    const qreal dpr = view.devicePixelRatio();
    QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .001);
    QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .001);
    QCOMPARE(native->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(native->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    const QPointF center = native->mapToScene(
        QPointF(native->width() / 2, native->height() / 2)) * dpr;
    QCOMPARE(frame.pixelColor(center.toPoint()), QColor(Qt::white));
    if (apk) {
        const auto pixel = [&](qreal x, qreal y) {
            const auto point = native->mapToScene({x * native->width(), y * native->height()}) * dpr;
            return frame.pixelColor(qFloor(point.x()), qFloor(point.y()));
        };
        QCOMPARE(pixel(.25, .5), QColor(Qt::white));
        QCOMPARE(pixel(.75, .5), QColor(Qt::white));
        QVERIFY(pixel(.1, .5) != QColor(Qt::white));
        QVERIFY(pixel(.9, .5) != QColor(Qt::white));
        QVERIFY(pixel(.5, .15) != QColor(Qt::white));
        QVERIFY(pixel(.5, .85) != QColor(Qt::white));
    }
    if (qEnvironmentVariableIsSet("F4_NATIVE_ICON_CAPTURE"))
        QVERIFY(frame.save(qEnvironmentVariable("F4_NATIVE_ICON_CAPTURE")
                           + (apk ? QStringLiteral("-apk-%1.png") : QStringLiteral("-%1.png")).arg(mode)));

    // A failed request must not be retried when the native icon becomes ready.
    QCOMPARE(thumbnail->property("status").toInt(), 3);
    QVERIFY(!gate->property("sceneVisible").toBool());
    QImage photo(80, 40, QImage::Format_ARGB32);
    photo.fill(Qt::red);
    const QString photoPath = directory.filePath("photo.png");
    QVERIFY(photo.save(photoPath));
    row["entryId"] = "valid-thumbnail";
    row["text"] = "photo.png";
    row["isImage"] = true;
    row["imageIdUrl"] = QUrl::fromLocalFile(photoPath).toString();
    slot->setVisualRow(row);
    QTRY_COMPARE(thumbnail->property("status").toInt(), 1);
    QTRY_VERIFY(!slot->findChild<QQuickItem *>("gallerySourceColorIcon-0"));
    if (mode == 1 || mode == 2) {
        // The visual row can precede the ImageFile facade on a warm return.
        QImage portrait(40, 80, QImage::Format_ARGB32);
        portrait.fill(Qt::blue);
        const auto path = directory.filePath("portrait.png");
        QVERIFY(portrait.save(path));
        row["imageIdUrl"] = QUrl::fromLocalFile(path).toString();
        row["entryId"] = "portrait";
        row["imageWidth"] = portrait.width();
        row["imageHeight"] = portrait.height();
        slot->setVisualRow(row);
        QTRY_COMPARE(thumbnail->property("status").toInt(), 1);
        const auto rendered = view.grabWindow();
        QVERIFY(!rendered.isNull());
        QCOMPARE(qRound(thumbnail->width() * dpr),
                 qRound(slot->property("effectivePreviewWidth").toReal() * dpr / 2));
        const auto point = thumbnail->mapToScene(QPointF());
        QVERIFY(qAbs(point.x() * dpr - qRound(point.x() * dpr)) < .001);
        QVERIFY(qAbs(point.y() * dpr - qRound(point.y() * dpr)) < .001);
        QCOMPARE(thumbnail->mapToScene(QPointF(1, 0)) - point, QPointF(1, 0));
        QCOMPARE(thumbnail->mapToScene(QPointF(0, 1)) - point, QPointF(0, 1));
        QCOMPARE(rendered.pixelColor((thumbnail->mapToScene(thumbnail->boundingRect().center()) * dpr).toPoint()),
                 QColor(Qt::blue));

        // A document has synthetic page dimensions even if decoding will
        // reject the contents. Its icon must not wait for that rejection.
        row["entryId"] = "pending-document";
        row["text"] = "pending.txt";
        row["thumbnailKind"] = "text";
        row["imageDimensionsKnown"] = true;
        row["imageIdUrl"] = "";
        slot->setVisualRow(row);
        auto *pending = slot->findChild<QQuickItem *>("gallerySourceColorIcon-0");
        QVERIFY(pending);
        QTRY_COMPARE(pending->property("status").toInt(), 1);
        const auto docFrame = view.grabWindow();
        const auto top = pending->mapToScene(QPointF());
        QVERIFY(qAbs(top.x() * dpr - qRound(top.x() * dpr)) < .001);
        QVERIFY(qAbs(top.y() * dpr - qRound(top.y() * dpr)) < .001);
        QCOMPARE(pending->mapToScene(QPointF(1, 0)) - top, QPointF(1, 0));
        QCOMPARE(pending->mapToScene(QPointF(0, 1)) - top, QPointF(0, 1));
        QCOMPARE(docFrame.pixelColor((pending->mapToScene(pending->boundingRect().center()) * dpr).toPoint()),
                 QColor(Qt::white));
    }
}

void F4GalleryBridgeTests::documentWindowTraceWaitsForCommittedRenderSync()
{
    F4GalleryBridge bridge(nullptr);
    BenchmarkMessageCapture capture;
    bridge.notifyRenderSynchronized();
    bridge.recordDocumentWindowCommit({{"documentKey", "doc-trace"},
        {"kind", "viewer"}, {"layoutRevision", 4}, {"windowGeneration", 7},
        {"windowStart", 23}, {"rowCount", 49}, {"prepareMs", 3},
        {"windowContentKey", "styled-publication-hash"},
        {"rowsAndPlacementMs", 8}, {"finishMs", 4}, {"text", "must not be logged"}});
    bridge.notifyFrameSwapped(1); // This frame predates the commit.
    auto events = capture.events();
    QCOMPARE(events.size(), 1);
    QCOMPARE(events.first().value("event").toString(), "qt.document.window.committed");
    QVERIFY(!events.first().contains("text"));
    bridge.notifyRenderSynchronized();
    const qint64 before = F4NavigationBenchmarkTrace::monotonicNanoseconds();
    bridge.captureFrameSwapped();
    const qint64 after = F4NavigationBenchmarkTrace::monotonicNanoseconds();
    QTest::qWait(10);
    events = capture.events();
    QCOMPARE(events.size(), 2);
    const auto frame = events.last();
    QCOMPARE(frame.value("event").toString(), "qt.document.window.frame.swapped");
    QCOMPARE(frame.value("documentKey").toString(), "doc-trace");
    QCOMPARE(frame.value("layoutRevision").toInt(), 4);
    QCOMPARE(frame.value("windowGeneration").toInt(), 7);
    QCOMPARE(frame.value("rowCount").toInt(), 49);
    QCOMPARE(frame.value("windowContentKey").toString(), QString("styled-publication-hash"));
    QCOMPARE(frame.value("prepareMs").toInt(), 3);
    QCOMPARE(frame.value("rowsAndPlacementMs").toInt(), 8);
    QCOMPARE(frame.value("finishMs").toInt(), 4);
    const qint64 boundary = frame.value("monotonicNs").toInteger();
    QVERIFY(boundary >= before && boundary <= after);
    bridge.notifyFrameSwapped(3);
    QCOMPARE(capture.events().size(), 2);
}

void F4GalleryBridgeTests::frameTraceUsesDirectSwapBoundaryAcrossQueuedDelivery()
{
    F4GalleryBridge bridge(nullptr);
    BenchmarkMessageCapture traceMessages;
    const QString traceId = QStringLiteral("frame-boundary-test");
    bridge.handleCompactProtocolMessage({
        {QStringLiteral("type"), QStringLiteral("panel_activation")},
        {QStringLiteral("benchmarkTraceId"), traceId},
    });
    bridge.notifyRenderSynchronized();

    const qint64 beforeCaptureNs =
        F4NavigationBenchmarkTrace::monotonicNanoseconds();
    bridge.captureFrameSwapped();
    const qint64 afterCaptureNs =
        F4NavigationBenchmarkTrace::monotonicNanoseconds();

    // Keep the queued GUI delivery pending long enough that sampling the clock
    // in notifyFrameSwappedAt() would be observably wrong.
    QThread::msleep(25);
    const qint64 beforeDeliveryNs =
        F4NavigationBenchmarkTrace::monotonicNanoseconds();
    QCoreApplication::processEvents();

    QJsonObject frameEvent;
    for (const QJsonObject &event : traceMessages.events()) {
        if (event.value(QStringLiteral("event")).toString()
                == QStringLiteral("qt.input.frame.swapped")
            && event.value(QStringLiteral("benchmarkTraceId")).toString()
                == traceId) {
            frameEvent = event;
            break;
        }
    }
    QVERIFY2(!frameEvent.isEmpty(), "missing qt.input.frame.swapped event");
    const qint64 reportedBoundaryNs = frameEvent.value(
        QStringLiteral("monotonicNs")).toInteger();
    QVERIFY(reportedBoundaryNs >= beforeCaptureNs);
    QVERIFY(reportedBoundaryNs <= afterCaptureNs);
    QVERIFY(beforeDeliveryNs - reportedBoundaryNs >= 20'000'000);
}

void F4GalleryBridgeTests::deferredCatalogApplyStaysWithinKeyboardFrame()
{
    constexpr int EntryCount = 447;
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4IconSet icons(QStringLiteral("bridge-performance-icons"));
    icons.setIconSet(F4IconSet::System);
    engine.addImageProvider(icons.providerId(), new F4IconProvider);
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    QVERIFY(bridge.available());

    QQmlComponent panelHost(&engine, bridge.panelComponentUrl());
    QTRY_VERIFY_WITH_TIMEOUT(panelHost.status() != QQmlComponent::Loading,
                             5000);
    QVERIFY2(panelHost.isReady(), qPrintable(panelHost.errorString()));
    QScopedPointer<QObject> host(panelHost.create());
    QVERIFY2(host, qPrintable(panelHost.errorString()));
    host->setProperty("width", 640);
    host->setProperty("height", 480);
    host->setProperty("side", 0);
    host->setProperty(
        "bridge", QVariant::fromValue(static_cast<QObject *>(&bridge)));

    // Both folders belong to the same Details panel. The catalog descriptor
    // participates in layout too; omitting its mode switches to Masonry.
    const auto folder = [](int generation, int rows) {
        QVariantMap data = deferredPanel(QStringLiteral("left-performance"),
                                        0, true, rows, generation, generation);
        data.insert("galleryLayoutMode", "details");
        data.insert("path", QString("D:/metadata/folder-%1").arg(generation));
        return data;
    };
    const QVariantMap panel = folder(2, EntryCount);
    QVariantMap presentationPanel = panel;
    presentationPanel.remove(QStringLiteral("entries"));
    presentationPanel.remove(QStringLiteral("highlightStyles"));
    QVariantMap warm = folder(1, 32);
    bridge.synchronizePanelCatalog(warm);
    warm.remove("entries");
    host->setProperty("panel", warm);
    QCoreApplication::processEvents();

    // Measure the steady-state directory transition exercised by held Enter,
    // not one-time QML delegate construction during the very first catalog.
    // A normal panel already owns a viewport-sized delegate pool before the
    // user can navigate.
    auto *gallery = host->findChild<QObject *>("embeddedGalleryPanel");
    auto *layout = host->findChild<QObject *>("galleryViewportItem");
    QVERIFY(gallery && layout);
    QCOMPARE(gallery->property("presentationMode").toString(), QStringLiteral("details"));
    QCOMPARE(layout->property("count").toInt(), 32);

    QElapsedTimer timer;
    timer.start();
    bridge.synchronizePanelCatalog(panel);
    host->setProperty("panel", presentationPanel);
    const qint64 elapsedNs = timer.nsecsElapsed();

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), EntryCount);
    QCOMPARE(gallery->property("presentationMode").toString(), QStringLiteral("details"));
    QCOMPARE(layout->property("count").toInt(), EntryCount);
    qInfo().nospace() << "deferred catalog GUI apply: "
                      << (elapsedNs / 1000000.0) << " ms";
    // Path replacement commits the authoritative model/geometry now and
    // stages visible QML row binding for the pre-render polish pass. Keep the
    // protocol apply itself comfortably inside the 30 Hz keyboard budget.
    QVERIFY2(elapsedNs < 20'000'000,
             qPrintable(QStringLiteral(
                 "447-row deferred catalog took %1 ms")
                 .arg(elapsedNs / 1000000.0, 0, 'f', 3)));
}

void F4GalleryBridgeTests::deviceIconsSurviveIconSetChanges()
{
    QVariantMap scene = testScene();
    QVariantMap shell = scene.value("shell").toMap();
    QVariantMap panel = shell.value("panels").toList().first().toMap();
    panel.insert("highlightStyles", QVariantMap{{"device", QVariantMap{{"iconKey", "smartphone"}}}});
    panel.insert("entries", QVariantList{QVariantMap{
        {"entryId", "phone"}, {"index", 0}, {"name", "Pixel 3"},
        {"isDir", true}, {"highlightStyleId", "device"}}});
    shell.insert("panels", QVariantList{panel});
    scene.insert("shell", shell);
    QQmlEngine engine;
    F4IconSet icons(QStringLiteral("device-test-icons"));
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    for (auto mode : {F4IconSet::Lucide, F4IconSet::System}) {
        icons.setIconSet(mode);
        const int role = session->model()->roleNames().key("imageFileRole", -1);
        QVERIFY(role >= 0);
        auto *item = session->model()->data(session->model()->index(0, 0), role).value<QObject *>();
        QVERIFY(item);
        QCOMPARE(item->property("highlightStyle").toMap().value("iconKey").toString(),
                 mode == F4IconSet::System ? QString() : QStringLiteral("smartphone"));
        QCOMPARE(item->property("iconPath").toString(),
                 icons.iconSource(QStringLiteral("smartphone"), 128,
                                  qGuiApp->devicePixelRatio()).toString());
    }
}

void F4GalleryBridgeTests::packageLauncherIcons_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("Android") << QStringLiteral("apk");
    QTest::newRow("IPK") << QStringLiteral("ipk");
}

void F4GalleryBridgeTests::packageLauncherIcons()
{
    QFETCH(QString, kind);
    const QVariantMap style{{"iconChoices", QVariantMap{
        {"*", QVariantMap{{"kind", kind}, {"value", "launcher"}, {"order", 1}}},
        {"zoin", QVariantMap{{"kind", "asset"}, {"value", "files"}, {"order", 2}}}}}};
    const QVariantMap context{{"name", "App." + kind.toUpper()}, {"resourceId", "test-version"}};
    const QString prefix = "/file/" + kind + "/";
    F4IconSet icons;
    QUrl url;
    for (auto mode : {F4IconSet::Lucide, F4IconSet::Zoin, F4IconSet::System}) {
        icons.setIconSet(mode);
        url = icons.resolveFileStyle(style, context, 32, 1.75, 0, true).value("icon").toUrl();
        QCOMPARE(url.host(), QStringLiteral("f4package"));
        QCOMPARE(url.path(), prefix + "test-version");
        const auto fallback = icons.catalogIconSource(icons.name(), kind + ":launcher", 32, 1.75);
        QVERIFY(QFile::exists(":" + fallback.path()));
        QCOMPARE(icons.resolveFileStyle(style, {}, 32, 1.75).value("icon").toUrl(), fallback);
        auto supplied = style;
        supplied.insert("icon", "plugin.svg");
        supplied.insert("iconSource", "plugin");
        QCOMPARE(icons.resolveFileStyle(supplied, context, 32, 1.75).value("icon").toString(),
                 QStringLiteral("plugin.svg"));
    }
    QImage raster(64, 64, QImage::Format_ARGB32);
    raster.fill(Qt::cyan);
    QBuffer buffer;
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(raster.save(&buffer, "PNG"));
    QSemaphore started, unblock;
    std::atomic_int calls{0};
    std::atomic_bool onGui{false};
    QQmlEngine engine;
    engine.addImageProvider("f4package", new F4PackageIconProvider(
        [&](const QString &id, const auto &canceled) {
            ++calls;
            onGui.store(QThread::currentThread() == qApp->thread());
            started.release();
            while (!unblock.tryAcquire(1, 5) && !canceled()) {}
            QtMediaResult result;
            result.ok = true;
            if (id == "test-version")
                result.entries.append(QVariantMap{{"format", "png"}, {"data", buffer.data()}});
            return result;
        }));
    QQmlComponent component(&engine);
    component.setData("import QtQuick; Image { cache: false; asynchronous: true }", {});
    QScopedPointer<QObject> first(component.create()), second(component.create());
    QVERIFY2(first && second, qPrintable(component.errorString()));
    first->setProperty("source", url);
    QTRY_VERIFY(started.available() == 1);
    QVERIFY(!onGui.load());
    QCOMPARE(first->property("status").toInt(), 2); // Loading
    second->setProperty("source", QUrl(url.toString() + "&other=1"));
    QTRY_COMPARE(second->property("status").toInt(), 2);
    unblock.release();
    QTRY_COMPARE(first->property("status").toInt(), 1);
    QTRY_COMPARE(second->property("status").toInt(), 1);
    QCOMPARE(first->property("implicitWidth").toInt(), 56);
    QScopedPointer<QObject> slowA(component.create()), slowB(component.create());
    slowA->setProperty("source", QUrl("image://f4package" + prefix + "slow-a?size=32&dpr=1.75"));
    slowB->setProperty("source", QUrl("image://f4package" + prefix + "slow-b?size=32&dpr=1.75"));
    QTRY_COMPARE(started.available(), 3);
    first->setProperty("source", QUrl("image://f4package" + prefix + "test-version?size=48&dpr=1.75"));
    QTRY_COMPARE(first->property("implicitWidth").toInt(), 84);
    QCOMPARE(calls.load(), 3);
    unblock.release(3);
    // New revisions must bypass the previous image, even for failed decodes.
    first->setProperty("source", QUrl("image://f4package" + prefix + "new-version?size=32&dpr=1.75"));
    QTRY_COMPARE(first->property("status").toInt(), 1);
    QCOMPARE(calls.load(), 4);
}

void F4GalleryBridgeTests::apkCanceledRequest()
{
    QSemaphore started;
    F4PackageIconProvider provider([&](const QString &, const auto &canceled) {
        started.release();
        while (!canceled())
            QThread::msleep(1);
        return QtMediaResult{};
    });
    auto *response = provider.requestImageResponse("file/apk/canceled?size=32&dpr=1.75", {});
    QSignalSpy finished(response, &QQuickImageResponse::finished);
    QTRY_VERIFY(started.available() == 1);
    response->cancel();
    QTRY_COMPARE(finished.size(), 1);
    delete response;
}

void F4GalleryBridgeTests::fileGroupSystemIcon()
{
    F4IconSet native;
    native.setIconSet(F4IconSet::System);
    const QString path = QCoreApplication::applicationFilePath();
    const QString file = QFileInfo(path).fileName();
    const QVariantMap context{{"name", file}, {"localPath", path}};
    QVariantMap style{{"iconChoices", QVariantMap{{"*", QVariantMap{
        {"kind", "system"}, {"value", "file"}, {"order", 0}}}, {"zoin", QVariantMap{
        {"kind", "asset"}, {"value", "files"}, {"order", 1}}}}}};
    for (auto mode : {F4IconSet::Lucide, F4IconSet::Zoin}) {
        F4IconSet icons;
        icons.setIconSet(mode);
        const auto resolved = icons.resolveFileStyle(style, context, 32, 1.75, 42);
        const QUrl url(resolved.value("icon").toString());
        QCOMPARE(url.path(), native.fileIconSource(path, file, false, 32, 1.75, 42).path());
        QVERIFY(url.query().contains("version=42"));
        QVERIFY(url.query().contains("dpr=1.75"));
        F4IconProvider provider;
        const auto image = provider.requestImage(F4IconProvider::routeId(url), nullptr, {});
        QCOMPARE(image.size(), QSize(56, 56));
        const auto deferred = icons.resolveFileStyle(style, context, 32, 1.75, 42, true);
        QCOMPARE(QUrl(deferred.value("icon").toString()).path(),
                 native.fileIconSource({}, {}, false, 32, 1.75).path());
        auto plugin = style;
        plugin.insert("iconSource", "plugin");
        plugin.insert("icon", "plugin.svg");
        QCOMPARE(icons.resolveFileStyle(plugin, context, 32, 1.75).value("icon").toString(),
                 QStringLiteral("plugin.svg"));
    }
}

void F4GalleryBridgeTests::deferredNativeIconMatchesMetadata()
{
    QQmlEngine engine;
    F4IconSet icons(QStringLiteral("native-icon-catalog"));
    icons.setIconSet(F4IconSet::Zoin);
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    auto panel = deferredPanel("native-icon", 0, true, 2, 1, 1);
    const QString path = QCoreApplication::applicationFilePath();
    const QString name = QFileInfo(path).fileName();
    const QVariantMap style{{"iconChoices", QVariantMap{{"*", QVariantMap{
        {"kind", "system"}, {"value", "file"}, {"order", 0}}}}}};
    panel.insert("highlightStyles", QVariantMap{{"sys", style}});
    auto rows = panel.value("entries").toList();
    auto first = rows.at(0).toMap();
    first.insert("name", name);
    first.insert("highlightStyleId", "sys");
    first.insert("nativeIcon", QVariantMap{{"path", path}, {"mtimeNanos", qulonglong(42)}});
    rows[0] = first;
    panel.insert("entries", rows);
    bridge.synchronizePanelCatalog(panel);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    const QUrl url(session->highlightStyleAt(0).value("icon").toString());
    const auto expected = icons.resolveFileStyle(style,
        QVariantMap{{"name", name}, {"localPath", path}}, 32, 1.75, 42);
    QCOMPARE(url.path(), QUrl(expected.value("icon").toString()).path());
    QCOMPARE(QUrlQuery(url).queryItemValue("version"), QStringLiteral("42"));
    QCOMPARE(QUrlQuery(url).queryItemValue("name"),
        QUrlQuery(QUrl(expected.value("icon").toString())).queryItemValue("name"));
    QVERIFY(session->localPathAt(0).isEmpty());
}

void F4GalleryBridgeTests::shortcutIconsFollowTarget()
{
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() != QStringLiteral("windows"))
        QSKIP("The offscreen platform has no Windows shell icon provider");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    F4IconSet icons;
    F4IconProvider provider;
    const QVariantMap style{{"iconChoices", QVariantMap{{"*", QVariantMap{
        {"kind", "system"}, {"value", "file"}}}}}};
    auto render = [&](const QString &path) {
        const QVariantMap context{{"name", QFileInfo(path).fileName()}, {"localPath", path}};
        const auto resolved = icons.resolveFileStyle(style, context, 32, 1.75);
        const QUrl url(resolved.value("icon").toString());
        return provider.requestImage(F4IconProvider::routeId(url), nullptr, {});
    };
    const QString app = qEnvironmentVariable("SystemRoot") + "/explorer.exe";
    const QString first = dir.filePath("first.lnk");
    const QString second = dir.filePath("second.lnk");
    QVERIFY(QFile::link(app, first));
    QVERIFY(QFile::link(QCoreApplication::applicationFilePath(), second));
    const QImage image = render(first);
    QCOMPARE(image.size(), QSize(56, 56));
    QVERIFY(image != render(second));
    QCOMPARE(image, render(app));
#else
    QSKIP("Windows shell shortcuts");
#endif
}

void F4GalleryBridgeTests::iconAndCursorThumbnails()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const auto &ext : {QStringLiteral("ico"), QStringLiteral("cur")}) {
        QVERIFY(ZoinGallery::GallerySession::supportedImageExtensions().contains(ext));
        const bool cursor = ext == "cur";
        QFile file(dir.filePath("sample." + ext));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream out(&file);
        out.setByteOrder(QDataStream::LittleEndian);
        out << quint16(0) << quint16(cursor ? 2 : 1) << quint16(2);
        QByteArray payload;
        for (int edge : {16, 64}) {
            QImage frame(edge, edge, QImage::Format_ARGB32);
            frame.fill(edge == 16 ? Qt::red : Qt::blue);
            QBuffer png;
            QVERIFY(png.open(QIODevice::WriteOnly));
            QVERIFY(frame.save(&png, "PNG"));
            out << quint8(edge) << quint8(edge) << quint16(0)
                << quint16(1) << quint16(cursor ? 1 : 32)
                << quint32(png.size()) << quint32(38 + payload.size());
            payload.append(png.data());
        }
        QCOMPARE(file.write(payload), payload.size());
        file.close();
        ImageDecodeRequest request;
        request.info.path = file.fileName();
        request.targetSize = QSize(56, 56);
        QVERIFY(ThumbnailLoader::readMetadata(request.info));
        QCOMPARE(request.info.imageSize, QSize(64, 64));
        ImageData data(request);
        QVERIFY(ThumbnailLoader::readImage(data));
        DecodedImageInfo info;
        const auto image = ThumbnailLoader::decode(data, info);
        QCOMPARE(image.size(), QSize(64, 64));
        QCOMPARE(image.pixelColor(32, 32), QColor(Qt::blue));
    }
}

void F4GalleryBridgeTests::icnsThumbnails()
{
    QVERIFY(ZoinGallery::GallerySession::supportedImageExtensions().contains("icns"));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto chunk = [](QByteArray type, const QByteArray &data) {
        QDataStream out(&type, QIODevice::Append);
        out << quint32(data.size() + 8);
        out.writeRawData(data.constData(), data.size());
        return type;
    };
    QByteArray frames = chunk("TOC ", QByteArray(24, '\0'));
    for (int edge : {16, 256, 32}) {
        QImage frame(edge, edge, QImage::Format_ARGB32);
        frame.fill(edge == 256 ? Qt::blue : Qt::red);
        QBuffer png;
        QVERIFY(png.open(QIODevice::WriteOnly));
        QVERIFY(frame.save(&png, "PNG"));
        frames += chunk(edge == 256 ? "ic13" : edge == 16 ? "icp4" : "ic11", png.data());
    }
    const auto check = [&](const QByteArray &payload, int edge, QColor expected) {
        QFile file(dir.filePath("sample.ICNS"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QByteArray icon = chunk("icns", payload);
        QCOMPARE(file.write(icon), icon.size());
        file.close();
        ImageDecodeRequest request;
        request.info.path = file.fileName();
        request.targetSize = QSize(56, 56);
        QVERIFY(ThumbnailLoader::readMetadata(request.info));
        QCOMPARE(request.info.imageSize, QSize(edge, edge));
        ImageData data(request);
        QVERIFY(ThumbnailLoader::readImage(data));
        DecodedImageInfo info;
        const auto image = ThumbnailLoader::decode(data, info);
        QCOMPARE(image.size(), QSize(edge, edge));
        QCOMPARE(image.pixelColor(edge / 2, edge / 2), expected);
    };
    check(frames, 256, Qt::blue);
    // Two runs of 128 samples per channel. A legacy mask can precede its image.
    const auto plane = [](char value) { return QByteArray(1, char(253)).append(value).repeated(2); };
    const auto rgb = plane(0) + plane(char(255)) + plane(0);
    check(chunk("s8mk", QByteArray(256, char(127))) + chunk("is32", rgb), 16, QColor(0, 255, 0, 127));
    check(chunk("ic04", "ARGB" + plane(char(255)) + rgb), 16, Qt::green);
    ImageDecodeRequest request;
    request.info.path = dir.filePath("invalid.icns");
    ImageData broken(request);
    broken.data = chunk("icns", QByteArray("ic13\xff\xff\xff\xff", 8));
    DecodedImageInfo info;
    QVERIFY(ThumbnailLoader::decode(broken, info).isNull());
}

void F4GalleryBridgeTests::fileGroupIconPriority()
{
    for (auto mode : {F4IconSet::Lucide, F4IconSet::Zoin, F4IconSet::System}) {
        for (bool supplied : {false, true}) {
            for (bool overrideNative : {false, true}) {
                QVariantMap scene = testScene();
                QVariantMap shell = scene.value("shell").toMap();
                QVariantMap panel = shell.value("panels").toList().first().toMap();
                QVariantMap style{{"iconChoices", QVariantMap{{"*", QVariantMap{
                    {"kind", "asset"}, {"value", "file-code"},
                    {"groupId", "user-code"}, {"order", 0},
                    {"overrideNative", overrideNative}}}}}};
                if (supplied) { style.insert("iconSource", "plugin"); style.insert("iconKey", "smartphone"); }
                panel.insert("highlightRevision", 1);
                panel.insert("highlightStyles", QVariantMap{{"style", style}});
                panel.insert("entries", QVariantList{QVariantMap{
                    {"entryId", "entry"}, {"index", 0}, {"name", "test.bin"},
                    {"localPath", "/tmp/test.bin"}, {"highlightStyleId", "style"}}});
                shell.insert("panels", QVariantList{panel}); scene.insert("shell",shell);
                QQmlEngine engine;
                F4IconSet icons; icons.setIconSet(mode);
                F4GalleryBridge bridge(&engine,nullptr,&icons); bridge.synchronizeScene(scene);
                auto *session=qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
                QVERIFY(session);
                const int role=session->model()->roleNames().key("imageFileRole",-1);
                auto *item=session->model()->data(session->model()->index(0,0),role).value<QObject *>();
                QVERIFY(item);
                const bool groupWins=overrideNative || (!supplied && mode!=F4IconSet::System);
                if (groupWins) QCOMPARE(item->property("highlightStyle").toMap().value("iconSource").toString(),QStringLiteral("group"));
                else if (supplied) QCOMPARE(item->property("iconPath").toString(),icons.iconSource("smartphone",128,qGuiApp->devicePixelRatio()).toString());
                else QVERIFY(QUrl(item->property("iconPath").toString()).path().startsWith("/file/"));
            }
        }
    }
}

void F4GalleryBridgeTests::galleryIconsFollowSharedIconSet()
{
    QVariantMap scene = testScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("cursor"), 0);
    panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("plain"));
    panel.insert(QStringLiteral("highlightRevision"), qulonglong(73));
    panel.insert(QStringLiteral("highlightStyles"), QVariantMap{
        {QStringLiteral("plain"), QVariantMap{
             {QStringLiteral("iconChoices"), QVariantMap{{"lucide",QVariantMap{{"kind","asset"},{"value","text-files"}}}}},
        }},
        {QStringLiteral("custom"), QVariantMap{
             {QStringLiteral("icon"),
              QStringLiteral("file:///tmp/user-highlight.svg")},
             {QStringLiteral("normal"), QVariantMap{
                  {QStringLiteral("foreground"),
                   QStringLiteral("#123456")}}},
        }},
        {QStringLiteral("marker"), QVariantMap{
             {QStringLiteral("marker"), QStringLiteral("*")},
             {QStringLiteral("iconChoices"), QVariantMap{{"lucide",QVariantMap{{"kind","asset"},{"value","executables"}}}}},
         }},
        {QStringLiteral("default"), QVariantMap{
             {QStringLiteral("iconChoices"), QVariantMap{{"lucide",QVariantMap{{"kind","asset"},{"value","archives"}}}}},
             {QStringLiteral("icon"), QStringLiteral(
                  "qrc:/ZoinGallery/resources/FileIcon.svg")},
         }},
        {QStringLiteral("bundled"), QVariantMap{
             {QStringLiteral("icon"), QStringLiteral(
                  "qrc:/F4QtHost/icons/lucide/archive.svg")},
             {QStringLiteral("marker"), QStringLiteral("B")},
         }},
    });
    panel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("plain")},
            {QStringLiteral("index"), 0},
            {QStringLiteral("name"), QStringLiteral("readme.txt")},
            {QStringLiteral("highlightStyleId"), QStringLiteral("plain")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/readme.txt")},
            {QStringLiteral("mtimeNanos"), qulonglong(101)},
        },
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("custom")},
            {QStringLiteral("index"), 1},
            {QStringLiteral("name"), QStringLiteral("custom.bin")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/custom.bin")},
            {QStringLiteral("isHidden"), true},
            {QStringLiteral("highlightStyleId"), QStringLiteral("custom")},
        },
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("marker")},
            {QStringLiteral("index"), 2},
            {QStringLiteral("name"), QStringLiteral("script.sh")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/script.sh")},
            {QStringLiteral("highlightStyleId"), QStringLiteral("marker")},
        },
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("default")},
            {QStringLiteral("index"), 3},
            {QStringLiteral("name"), QStringLiteral("backup.zip")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/backup.zip")},
            {QStringLiteral("highlightStyleId"), QStringLiteral("default")},
        },
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("up")},
            {QStringLiteral("index"), 4},
            {QStringLiteral("name"), QStringLiteral("parent")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp")},
            {QStringLiteral("isDir"), true},
            {QStringLiteral("isUp"), true},
        },
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("bundled")},
            {QStringLiteral("index"), 5},
            {QStringLiteral("name"), QStringLiteral("override.zip")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/override.zip")},
            {QStringLiteral("highlightStyleId"), QStringLiteral("bundled")},
        },
    });
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);

    QQmlEngine engine;
    F4IconSet icons(QStringLiteral("bridge-test-icons"));
    icons.setIconSet(F4IconSet::Lucide);
    const qulonglong initialIconRevision = icons.revision();
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(scene);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    const int imageFileRole = session->model()->roleNames().key(
        QByteArrayLiteral("imageFileRole"), -1);
    QVERIFY(imageFileRole >= 0);
    auto imageFileAt = [session, imageFileRole](int row) -> QObject * {
        return session->model()->data(session->model()->index(row, 0),
                                      imageFileRole).value<QObject *>();
    };

    QObject *plain = imageFileAt(0);
    QObject *custom = imageFileAt(1);
    QObject *marker = imageFileAt(2);
    QObject *defaulted = imageFileAt(3);
    QObject *up = imageFileAt(4);
    QObject *bundled = imageFileAt(5);
    QVERIFY(plain);
    QVERIFY(custom);
    QVERIFY(marker);
    QVERIFY(defaulted);
    QVERIFY(up);
    QVERIFY(bundled);
    const auto lucideRouteName = [](QObject *item) {
        const QUrl url(item->property("iconPath").toString());
        if (url.scheme() != QStringLiteral("image")
            || !url.path().startsWith(QStringLiteral("/lucide/"))) {
            return QString();
        }
        return F4IconProvider::decodeRouteValue(
            url.path().section(u'/', -1));
    };
    QCOMPARE(lucideRouteName(plain), QStringLiteral("file-text"));
    QCOMPARE(custom->property("iconPath").toString(),
             QStringLiteral("file:///tmp/user-highlight.svg"));
    QVERIFY(custom->property("displayFields").toMap().value(
                QStringLiteral("isHidden")).toBool());
    QVERIFY(!plain->property("displayFields").toMap().value(
                QStringLiteral("isHidden")).toBool());
    const QVariantMap markerStyle = marker->property("highlightStyle").toMap();
    QCOMPARE(markerStyle.value(QStringLiteral("marker")).toString(),
             QStringLiteral("*"));
    QCOMPARE(lucideRouteName(marker), QStringLiteral("file-terminal"));
    QCOMPARE(lucideRouteName(defaulted), QStringLiteral("file-archive"));
    QCOMPARE(lucideRouteName(up), QStringLiteral("folder-up"));
    QCOMPARE(bundled->property("iconPath").toString(), QStringLiteral(
        "qrc:/F4QtHost/icons/lucide/archive.svg"));
    QCOMPARE(bundled->property("highlightStyle").toMap().value(
                 QStringLiteral("marker")).toString(),
             QStringLiteral("B"));

    // revisionChanged must replay the cached panel even though neither the
    // catalog nor its highlight fingerprint changed.
    icons.setIconSet(F4IconSet::System);
    const QString systemSource = plain->property("iconPath").toString();
    const QUrl systemUrl(systemSource);
    QCOMPARE(systemUrl.scheme(), QStringLiteral("image"));
    QCOMPARE(systemUrl.host(), QStringLiteral("bridge-test-icons"));
    QVERIFY(systemUrl.path().startsWith(QStringLiteral("/file/")));
    const QUrlQuery query(systemUrl);
    QCOMPARE(query.queryItemValue(QStringLiteral("size")),
             QStringLiteral("128"));
    QCOMPARE(query.queryItemValue(QStringLiteral("revision")),
             QString::number(initialIconRevision + 1));
    QCOMPARE(query.queryItemValue(QStringLiteral("version")),
             QStringLiteral("101"));
    QCOMPARE(query.queryItemValue(QStringLiteral("fallback")),
             QStringLiteral("file")); // Resource fallback is not an inactive Lucide rule set.
    QCOMPARE(query.queryItemValue(QStringLiteral("dpr")).toDouble(),
             F4IconProvider::normalizedDevicePixelRatio(
                 qGuiApp->devicePixelRatio()));
    QCOMPARE(custom->property("iconPath").toString(),
             QStringLiteral("file:///tmp/user-highlight.svg"));
    // Inactive Lucide choices fall back to the native provider without
    // losing the marker. Explicit user artwork above remains unchanged.
    const auto checkNative = [&](QObject *item, const QString &fileName, const QString &badge) {
        const auto style = item->property("highlightStyle").toMap();
        QCOMPARE(style.value("marker").toString(), badge);
        const auto native = icons.fileIconSource(QStringLiteral("/tmp/") + fileName,
            fileName, false, 128, qGuiApp->devicePixelRatio()).toString();
        QCOMPARE(style.value("icon").toString(), native);
        QCOMPARE(item->property("iconPath").toString(), native);
    };
    checkNative(marker, QStringLiteral("script.sh"), QStringLiteral("*"));
    checkNative(bundled, QStringLiteral("override.zip"), QStringLiteral("B"));

    icons.refresh();
    const QString refreshedSource = plain->property("iconPath").toString();
    QVERIFY(refreshedSource != systemSource);
    QCOMPARE(QUrlQuery(QUrl(refreshedSource)).queryItemValue(
                 QStringLiteral("revision")),
             QString::number(initialIconRevision + 2));
}

void F4GalleryBridgeTests::hostRuntimeDefersBoundedDecodeWorkers()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    auto *runtime = engine.findChild<ZoinGallery::GalleryRuntime *>();
    QVERIFY(runtime);
    // Runtime counts both shared workers and the lazy Fit-only workers
    // (16 ranked images plus the read worker).
    const int ideal = qMax(1, QThread::idealThreadCount());
    const int shared = qMax(3, qMin(4, ideal));
    QCOMPARE(runtime->decodeWorkerCount(), qMax(shared, qMin(17, ideal)));
    const QList<QThread *> workers = runtime->findChildren<QThread *>();
    QCOMPARE(workers.size(), runtime->decodeWorkerCount());
    QVERIFY(std::none_of(
        workers.cbegin(), workers.cend(),
        [](const QThread *worker) { return worker->isRunning(); }));
}

void F4GalleryBridgeTests::initialCatalogAppliesAppearanceInsideReset()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy resetSpy(session->model(),
                        &QAbstractItemModel::modelReset);
    QSignalSpy changedSpy(session->model(),
                          &QAbstractItemModel::dataChanged);

    QVariantMap scene = longCatalogScene(64, 1);
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("highlightRevision"), qulonglong(8));
    panel.insert(QStringLiteral("highlightStyles"), QVariantMap{
        {QStringLiteral("accent"), QVariantMap{
             {QStringLiteral("icon"),
              QStringLiteral("qrc:/custom/accent.svg")},
             {QStringLiteral("marker"), QStringLiteral("*")},
         }},
    });
    QVariantList entries = panel.value(QStringLiteral("entries")).toList();
    for (QVariant &value : entries) {
        QVariantMap entry = value.toMap();
        entry.insert(QStringLiteral("highlightStyleId"),
                     QStringLiteral("accent"));
        value = entry;
    }
    panel.insert(QStringLiteral("entries"), entries);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);

    bridge.synchronizeScene(scene);

    QCOMPARE(resetSpy.size(), 1);
    QCOMPARE(changedSpy.size(), 0);
    QCOMPARE(session->model()->rowCount(), entries.size());
    QCOMPARE(session->highlightStyleAt(37).value(
                 QStringLiteral("icon")).toString(),
             QStringLiteral("qrc:/custom/accent.svg"));
}

void F4GalleryBridgeTests::inactiveGalleryDoesNotStealFocus()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    GalleryKeyRecorder keyRecorder;
    QVERIFY(bridge.available());
    QVariantMap focusScene = testScene();
    QVariantMap focusShell = focusScene.value(
        QStringLiteral("shell")).toMap();
    QVariantMap focusLeft = focusShell.value(
        QStringLiteral("panels")).toList().constFirst().toMap();
    QVariantMap focusRight = focusLeft;
    focusLeft.insert(QStringLiteral("id"), QStringLiteral("focus-left"));
    focusLeft.insert(QStringLiteral("side"), 0);
    focusLeft.insert(QStringLiteral("active"), true);
    focusLeft.insert(QStringLiteral("catalogRevision"), qulonglong(1));
    focusRight.insert(QStringLiteral("id"), QStringLiteral("focus-right"));
    focusRight.insert(QStringLiteral("side"), 1);
    focusRight.insert(QStringLiteral("active"), false);
    focusRight.insert(QStringLiteral("catalogRevision"), qulonglong(1));
    focusShell.insert(QStringLiteral("panels"),
                      QVariantList{focusLeft, focusRight});
    focusScene.insert(QStringLiteral("shell"), focusShell);
    bridge.synchronizeScene(focusScene);
    view.engine()->rootContext()->setContextProperty(QStringLiteral("focusBridge"), &bridge);
    view.engine()->rootContext()->setContextProperty(QStringLiteral("focusRecorder"),
                                                     &keyRecorder);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 800
            height: 500
            Loader {
                id: leftLoader
                objectName: "leftLoader"
                width: parent.width / 2
                height: parent.height
                source: focusBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = focusBridge
                    item.keySink = focusRecorder
                    item.panel = ({
                        "id": "focus-left",
                        "active": true,
                        "catalogRevision": 1
                    })
                    item.panelActive = true
                }
            }
            Loader {
                id: rightLoader
                objectName: "rightLoader"
                x: parent.width / 2
                width: parent.width / 2
                height: parent.height
                source: focusBridge.panelComponentUrl
                onLoaded: {
                    item.side = 1
                    item.bridge = focusBridge
                    item.keySink = focusRecorder
                    item.panel = ({
                        "id": "focus-right",
                        "active": false,
                        "catalogRevision": 1
                    })
                    item.panelActive = false
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryFocusTest.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryFocusTest.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *leftLoader = rootObject->findChild<QObject *>(QStringLiteral("leftLoader"));
    QObject *rightLoader = rootObject->findChild<QObject *>(QStringLiteral("rightLoader"));
    QVERIFY(leftLoader);
    QVERIFY(rightLoader);
    QTRY_VERIFY(leftLoader->property("item").value<QObject *>());
    QTRY_VERIFY(rightLoader->property("item").value<QObject *>());
    QObject *leftHost = leftLoader->property("item").value<QObject *>();
    QObject *rightHost = rightLoader->property("item").value<QObject *>();

    // A row click in the inactive panel must not first activate its previous
    // cursor and only then send the clicked cursor. The bridge emits one
    // semantic action which carries both changes atomically.
    QObject *rightGalleryPanel = rightHost->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(rightGalleryPanel);
    QObject *rightSession = rightGalleryPanel->property("session")
                                .value<QObject *>();
    QVERIFY(rightSession);
    QVERIFY(!rightHost->property("pendingPointerActivation").toBool());
    QVERIFY(!rightGalleryPanel->property("showCursor").toBool());
    QSignalSpy pointerActions(&bridge, &F4GalleryBridge::uiActionRequested);
    QSignalSpy activationPreview(
        rightHost, SIGNAL(pointerActivationPreviewRequested(int)));
    QVERIFY(QMetaObject::invokeMethod(
        rightGalleryPanel, "handlePointerPress",
        Q_ARG(QVariant, QVariant(1)),
        Q_ARG(QVariant, QVariant::fromValue(int(Qt::LeftButton))),
        Q_ARG(QVariant, QVariant::fromValue(int(Qt::NoModifier)))));
    // Pointer movement is optimistic for the duration of the physical
    // gesture. Mouse-down must paint the clicked row immediately without
    // serializing a scene; release commits the final stable row and activates
    // the inactive panel in that same action.
    QCOMPARE(rightSession->property("currentIndex").toInt(), 1);
    QVERIFY(rightHost->property("pendingPointerActivation").toBool());
    QVERIFY(rightGalleryPanel->property("showCursor").toBool());
    QCOMPARE(activationPreview.size(), 1);
    QCOMPARE(activationPreview.constFirst().constFirst().toInt(), 1);
    QCOMPARE(pointerActions.size(), 0);
    QVERIFY(QMetaObject::invokeMethod(
        rightGalleryPanel, "endPointerDrag"));
    QTRY_COMPARE_WITH_TIMEOUT(pointerActions.size(), 1, 1000);
    const QVariantMap pointerAction =
        pointerActions.constFirst().constFirst().toMap();
    QCOMPARE(pointerAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QCOMPARE(pointerAction.value(QStringLiteral("side")).toInt(), 1);
    QCOMPARE(pointerAction.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(pointerAction.value(QStringLiteral("index")).toInt(), 9);
    QVERIFY(pointerAction.value(QStringLiteral("activate")).toBool());
    // Mouse-up must not create a one-frame cursor hole while the semantic
    // acknowledgement is in flight. Once active state arrives, the latch is
    // cleared without changing the effective cursor visibility.
    QVERIFY(rightHost->property("pendingPointerActivation").toBool());
    QVERIFY(rightGalleryPanel->property("showCursor").toBool());
    rightHost->setProperty("panelActive", true);
    QTRY_VERIFY(!rightHost->property("pendingPointerActivation").toBool());
    QVERIFY(rightGalleryPanel->property("showCursor").toBool());
    rightHost->setProperty("panelActive", false);
    QTRY_VERIFY(!rightGalleryPanel->property("showCursor").toBool());

    QVERIFY(QMetaObject::invokeMethod(leftHost, "forceActiveFocus"));
    QTRY_VERIFY(leftHost->property("activeFocus").toBool());
    QVERIFY(!rightHost->property("activeFocus").toBool());

    // Both panel hosts listen to the same hidden grid. A text notification
    // must arm only the active panel's optimistic commander-input latch.
    keyRecorder.sendQtKey(Qt::Key_A, QStringLiteral("a"), true,
                          Qt::NoModifier);
    QVERIFY(leftHost->property("pendingCommanderInput").toBool());
    QVERIFY(!rightHost->property("pendingCommanderInput").toBool());

    leftHost->setProperty("panelActive", false);
    rightHost->setProperty("panelActive", true);
    // panelActive is presentation state, not a second focus manager. The
    // owning shell performs exactly one imperative transfer after activation.
    QVERIFY(leftHost->property("activeFocus").toBool());
    QVERIFY(!rightHost->property("activeFocus").toBool());
    QVERIFY(QMetaObject::invokeMethod(rightHost, "forceActiveFocus"));
    QTRY_VERIFY(rightHost->property("activeFocus").toBool());
    QVERIFY(!leftHost->property("activeFocus").toBool());
    QVERIFY(!leftHost->property("pendingCommanderInput").toBool());

    keyRecorder.sendQtKey(Qt::Key_B, QStringLiteral("b"), true,
                          Qt::NoModifier);
    QVERIFY(!leftHost->property("pendingCommanderInput").toBool());
    QVERIFY(rightHost->property("pendingCommanderInput").toBool());

    QObject *galleryPanel = leftHost->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(galleryPanel);
    leftHost->setProperty("devicePixelRatio", 2.0);
    QCOMPARE(galleryPanel->property("devicePixelRatio").toDouble(), 2.0);
    const QVariantMap panelCapabilities =
        galleryPanel->property("hostCapabilities").toMap();
    QVERIFY(panelCapabilities.value(QStringLiteral("cursor")).toBool());
    QVERIFY(panelCapabilities.value(QStringLiteral("open")).toBool());
    QVERIFY(panelCapabilities.value(QStringLiteral("selection")).toBool());
    QVERIFY(panelCapabilities.value(QStringLiteral("viewer")).toBool());

    delete rootObject;
}

void F4GalleryBridgeTests::retainedCommandKeepsMasonryNavigationLocal()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    GalleryKeyRecorder keyRecorder;
    QVERIFY(bridge.available());
    bridge.synchronizeScene(longCatalogScene(4, 1));
    view.engine()->rootContext()->setContextProperty(QStringLiteral("keyBridge"), &bridge);
    view.engine()->rootContext()->setContextProperty(QStringLiteral("keyRecorder"), &keyRecorder);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640
            height: 360
            Loader {
                objectName: "panelLoader"
                anchors.fill: parent
                source: keyBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = keyBridge
                    item.keySink = keyRecorder
                    item.panel = ({"id": "panel-left-long", "active": true,
                                   "catalogRevision": 77})
                    item.panelActive = true
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4RetainedCommandRoutingTest.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4RetainedCommandRoutingTest.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();
    QObject *loader = rootObject->findChild<QObject *>(QStringLiteral("panelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QObject *host = loader->property("item").value<QObject *>();
    QVERIFY(QMetaObject::invokeMethod(host, "forceActiveFocus"));
    QObject *panel = host->findChild<QObject *>(QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panel);
    QTRY_VERIFY(panel->property("activeFocus").toBool());
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    host->setProperty("commandLineHasText", true);
    host->setProperty("commandLineOwnsNavigation", false);
    const int initialIndex = session->currentIndex();
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, false), 0);
    QVERIFY(bridge.viewerVisible());
    bridge.closeViewer();
    QTRY_VERIFY(panel->property("activeFocus").toBool());
    QTest::keyClick(&view, Qt::Key_Right);
    QCOMPARE(keyRecorder.count(Qt::Key_Right, true), 0);
    QCOMPARE(session->currentIndex(), initialIndex + 1);
    delete rootObject;
}

void F4GalleryBridgeTests::galleryRoutesOwnedAndCommanderKeys()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    GalleryKeyRecorder keyRecorder;
    QVERIFY(bridge.available());
    bridge.synchronizeScene(longCatalogScene(4, 1));
    view.engine()->rootContext()->setContextProperty(QStringLiteral("keyBridge"), &bridge);
    view.engine()->rootContext()->setContextProperty(QStringLiteral("keyRecorder"), &keyRecorder);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640
            height: 360
            Loader {
                id: panelLoader
                objectName: "panelLoader"
                anchors.fill: parent
                source: keyBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = keyBridge
                    item.keySink = keyRecorder
                    item.panel = ({
                        "id": "panel-left-long",
                        "active": true,
                        "catalogRevision": 77
                    })
                    item.panelActive = true
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryKeyRoutingTest.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryKeyRoutingTest.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *loader = rootObject->findChild<QObject *>(QStringLiteral("panelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QObject *host = loader->property("item").value<QObject *>();
    // Production main.qml owns the single imperative transfer into a Gallery
    // host; mirror that contract instead of relying on panelActive bindings to
    // compete for focus inside this isolated test window.
    QVERIFY(QMetaObject::invokeMethod(host, "forceActiveFocus"));
    QObject *panel = host->findChild<QObject *>(QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panel);
    QTRY_VERIFY(panel->property("activeFocus").toBool());
    QObject *galleryLayout = panel->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(galleryLayout);
    QTRY_COMPARE(galleryLayout->property("count").toInt(), 4);
    QVERIFY2(galleryLayout->property("contentHeight").toReal()
                 <= galleryLayout->property("height").toReal(),
             "four-entry terminal paging fixture must not scroll");

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // F3 must open the native image surface, not forward into a Go-only
    // ImageView workspace which has no native semantic image projection.
    QTest::keyClick(&view, Qt::Key_F3);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_F3, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_F3, false), 0);
    QCOMPARE(actions.size(), 0);
    bridge.closeViewer();
    QTRY_VERIFY(panel->property("activeFocus").toBool());

    for (auto key : {Qt::Key_5, Qt::Key_Clear}) {
        QTest::keyClick(&view, key, Qt::KeypadModifier);
        QVERIFY(bridge.viewerVisible());
        QCOMPARE(keyRecorder.count(key, true), 0);
        QCOMPARE(keyRecorder.count(key, false), 0);
        bridge.closeViewer();
        QTRY_VERIFY(panel->property("activeFocus").toBool());
    }

    // The next repeat after the close handoff must reopen the media viewer.
    for (auto key : {Qt::Key_Return, Qt::Key_Enter}) {
        QKeyEvent repeat(QEvent::KeyPress, key, Qt::NoModifier, QString(), true);
        QCoreApplication::sendEvent(&view, &repeat);
        QVERIFY(bridge.viewerVisible());
        QCOMPARE(actions.size(), 0);
        bridge.closeViewer();
        QTRY_VERIFY(panel->property("activeFocus").toBool());
    }

    // Exercise Return through the real embedded QML key path while the
    // image cursor is already authoritative. No identical semantic scene is
    // guaranteed after a no-op cursor request, so the viewer must open now
    // and must not emit a redundant action. This is also the path taken by
    // the second click of a double-click after its first click is confirmed.
    QTest::keyClick(&view, Qt::Key_Return);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
    QCOMPARE(actions.size(), 0);
    bridge.closeViewer();
    QTRY_VERIFY(panel->property("activeFocus").toBool());

    // A held navigation key must stay entirely local between the first press
    // and release. This is the hot path for large image directories: repeat
    // events may move many masonry items, but they must not serialize a full
    // semantic catalog on every operating-system repeat tick.
    QKeyEvent firstPress(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier,
                         QString(), false, 1);
    QCoreApplication::sendEvent(&view, &firstPress);
    QKeyEvent firstRepeat(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier,
                          QString(), true, 1);
    QCoreApplication::sendEvent(&view, &firstRepeat);
    QKeyEvent secondRepeat(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier,
                           QString(), true, 1);
    QCoreApplication::sendEvent(&view, &secondRepeat);
    // Repeats at a masonry edge are still part of the same held key. They
    // refresh the lost-release watchdog without crossing the Go boundary.
    QKeyEvent boundaryRepeat(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier,
                             QString(), true, 1);
    QCoreApplication::sendEvent(&view, &boundaryRepeat);
    QCOMPARE(session->currentIndex(), 3);
    QCOMPARE(actions.size(), 0);
    QVERIFY(panel->property("cursorCommitPending").toBool());

    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Right, Qt::NoModifier,
                      QString(), false, 1);
    QCoreApplication::sendEvent(&view, &release);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry:3"));
    QVERIFY(!panel->property("cursorCommitPending").toBool());

    session->activateIndex(0);
    actions.clear();

    // The synthetic parent entry can be opened/navigated but never selected.
    QTest::keyClick(&view, Qt::Key_Space);
    QCOMPARE(session->currentIndex(), 0);
    QCOMPARE(actions.size(), 0);
    QTest::keyClick(&view, Qt::Key_Insert);
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.at(0).at(0).toMap().value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    session->activateIndex(0);
    actions.clear();

    // Unmodified spatial navigation is gallery-owned and never reaches the
    // compatibility cell grid.
    QTest::keyClick(&view, Qt::Key_Right);
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(panel->property("selectionAnchorIndex").toInt(), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Right, true), 0);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.at(0).at(0).toMap().value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QVERIFY(panel->property("activeFocus").toBool());

    // A command can follow a visual move before the cursor commit has run.
    actions.clear();
    keyRecorder.clear();
    QTest::keyPress(&view, Qt::Key_Right);
    QCOMPARE(session->currentIndex(), 2);
    QVERIFY(panel->property("cursorCommitPending").toBool());
    QVERIFY(actions.isEmpty());
    int actionsAtF4Press = -1;
    connect(&keyRecorder, &GalleryKeyRecorder::keyForwarded, &view, [&](int key, bool down) {
        if (down && key == Qt::Key_F4)
            actionsAtF4Press = actions.size();
    });
    QTest::keyClick(&view, Qt::Key_F4);
    QCOMPARE(keyRecorder.count(Qt::Key_F4, true), 1);
    QCOMPARE(actionsAtF4Press, 1);
    QCOMPARE(actions.size(), 1);
    const auto cursorBeforeEdit = actions.constFirst().constFirst().toMap();
    QCOMPARE(cursorBeforeEdit.value("action").toString(), QStringLiteral("panel.cursor"));
    QCOMPARE(cursorBeforeEdit.value("entryId").toString(), QStringLiteral("entry:2"));
    QTest::keyRelease(&view, Qt::Key_Right);
    QCOMPARE(actions.size(), 1);
    session->activateIndex(1);

    // The F-bar needs both Shift edges while Gallery owns range selection.
    actions.clear();
    keyRecorder.clear();
    QTest::keyPress(&view, Qt::Key_Shift);
    QVERIFY(panel->property("keyboardShiftSelectionActive").toBool());
    QCOMPARE(keyRecorder.count(Qt::Key_Shift, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Shift, false), 0);
    QTest::keyRelease(&view, Qt::Key_Shift);
    QVERIFY(!panel->property("keyboardShiftSelectionActive").toBool());
    QCOMPARE(keyRecorder.count(Qt::Key_Shift, false), 1);
    QVERIFY(actions.isEmpty());

    // Idle PageUp/PageDown (including Shift selection) belong to Gallery just
    // like the spatial arrows. Before this routing contract was explicit the
    // host consumed them and sent raw keys to Go, so the reusable panel's
    // original Masonry page geometry never ran at all.
    actions.clear();
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_PageUp);
    QCOMPARE(keyRecorder.count(Qt::Key_PageUp, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_PageUp, false), 0);
    QCOMPARE(session->currentIndex(), 0);
    QCOMPARE(galleryLayout->property("contentY").toReal(), 0.0);
    if (actions.isEmpty()) {
        QVERIFY(panel->property("cursorCommitPending").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel, "commitPendingCursor"));
    }
    QVERIFY(!actions.isEmpty());
    actions.clear();
    QTest::keyClick(&view, Qt::Key_PageDown);
    QCOMPARE(keyRecorder.count(Qt::Key_PageDown, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_PageDown, false), 0);
    QCOMPARE(session->currentIndex(), 3);
    QCOMPARE(galleryLayout->property("contentY").toReal(), 0.0);
    // The reusable-panel suite validates that this commit is naturally emitted
    // after the 150 ms reveal. Flush it explicitly here: this bridge test is
    // concerned with ownership and semantic translation, and must not depend on
    // the platform-specific Qt Quick render driver advancing an animation.
    if (actions.isEmpty()) {
        QVERIFY(panel->property("cursorCommitPending").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel, "commitPendingCursor"));
    }
    QVERIFY(!actions.isEmpty());
    actions.clear();
    QTest::keyClick(&view, Qt::Key_PageUp, Qt::ShiftModifier);
    QCOMPARE(keyRecorder.count(Qt::Key_PageUp, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_PageUp, false), 0);
    QCOMPARE(session->currentIndex(), 0);
    QVERIFY(!actions.isEmpty());
    if (QObject *animation = panel->findChild<QObject *>(
            QStringLiteral("galleryPanelScrollAnimation"))) {
        QVERIFY(QMetaObject::invokeMethod(animation, "stop"));
    }
    session->activateIndex(1);
    actions.clear();

    // Space toggles in place. Insert preserves f4/Far semantics by toggling
    // and advancing to the next masonry item.
    actions.clear();
    QTest::keyClick(&view, Qt::Key_Space);
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(actions.size(), 1);
    QVariantMap action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(action.value(QStringLiteral("mode")).toString(),
             QStringLiteral("set"));
    QVariantList changes = action.value(QStringLiteral("changes")).toList();
    QCOMPARE(changes.size(), 1);
    QCOMPARE(changes.constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry:1"));
    // The preceding Shift+PageUp preview selected entry:1; Space therefore
    // toggles that already-effective local state off even though Go has not
    // acknowledged the range yet.
    QVERIFY(!changes.constFirst().toMap()
                 .value(QStringLiteral("selected")).toBool());

    QTest::keyClick(&view, Qt::Key_Insert);
    QCOMPARE(session->currentIndex(), 2);
    QCOMPARE(panel->property("selectionAnchorIndex").toInt(), 2);
    QCOMPARE(actions.size(), 1);
    action = actions.constFirst().constFirst().toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(action.value(QStringLiteral("mode")).toString(),
             QStringLiteral("set"));
    changes = action.value(QStringLiteral("changes")).toList();
    QCOMPARE(changes.size(), 1);
    QCOMPARE(changes.constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry:1"));
    QVERIFY(changes.constFirst().toMap()
                .value(QStringLiteral("selected")).toBool());
    QCOMPARE(action.value(QStringLiteral("cursorEntryId")).toString(),
             QStringLiteral("entry:2"));
    QCOMPARE(action.value(QStringLiteral("cursorIndex")).toInt(), 2);
    actions.clear();

    // Shift+spatial navigation paints the anchor's inverse state and commits
    // when Shift is released. Entry 2 is selected by the preceding range, so
    // leaving that anchor deselects it and carries cursor 3 atomically.
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(session->currentIndex(), 3);
    QCOMPARE(panel->property("selectionAnchorIndex").toInt(), 2);
    QCOMPARE(keyRecorder.count(Qt::Key_Right, true), 0);
    QTRY_COMPARE_WITH_TIMEOUT(actions.size(), 1, 1000);
    action = actions.at(0).at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(action.value(QStringLiteral("mode")).toString(), QStringLiteral("set"));
    changes = action.value(QStringLiteral("changes")).toList();
    QCOMPARE(changes.size(), 1);
    QCOMPARE(changes.constFirst().toMap().value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry:2"));
    QVERIFY(!changes.constFirst().toMap().value(QStringLiteral("selected")).toBool());
    QCOMPARE(action.value(QStringLiteral("cursorEntryId")).toString(),
             QStringLiteral("entry:3"));
    QCOMPARE(action.value(QStringLiteral("cursorIndex")).toInt(), 3);
    actions.clear();

    // At the boundary, Shift still paints the current item even though the
    // cursor cannot advance. The selected final row is therefore deselected.
    QTest::keyClick(&view, Qt::Key_Down, Qt::ShiftModifier);
    QCOMPARE(session->currentIndex(), 3);
    QCOMPARE(panel->property("selectionAnchorIndex").toInt(), 2);
    QCOMPARE(actions.size(), 1);
    action = actions.constFirst().constFirst().toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    changes = action.value(QStringLiteral("changes")).toList();
    QCOMPARE(changes.size(), 1);
    QCOMPARE(changes.constFirst().toMap().value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry:3"));
    QVERIFY(!changes.constFirst().toMap().value(QStringLiteral("selected")).toBool());
    QVERIFY(!action.contains(QStringLiteral("cursorEntryId")));
    actions.clear();

    // Home/End use the same native range-preview contract. They previously
    // fell through the host router even though arrows and Page keys did not.
    session->activateIndex(2);
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Home, Qt::ShiftModifier);
    QCOMPARE(session->currentIndex(), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_Home, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_Home, false), 0);
    QVERIFY(!actions.isEmpty());
    action = actions.constFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    changes = action.value(QStringLiteral("changes")).toList();
    QCOMPARE(changes.size(), 1);
    QCOMPARE(changes.constFirst().toMap().value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry:2"));
    QVERIFY(changes.constFirst().toMap().value(QStringLiteral("selected")).toBool());
    QCOMPARE(action.value(QStringLiteral("cursorEntryId")).toString(),
             QStringLiteral("entry:0"));
    QCOMPARE(action.value(QStringLiteral("cursorIndex")).toInt(), 0);
    actions.clear();

    session->activateIndex(1);
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_End, Qt::ShiftModifier);
    QCOMPARE(session->currentIndex(), 3);
    QCOMPARE(keyRecorder.count(Qt::Key_End, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_End, false), 0);
    QVERIFY(!actions.isEmpty());
    actions.clear();

    // A plain keyboard move becomes the anchor for a later Shift-click,
    // while Shift+arrow navigation keeps that anchor stable.
    QTest::keyClick(&view, Qt::Key_Left);
    QTest::keyClick(&view, Qt::Key_Left);
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(panel->property("selectionAnchorIndex").toInt(), 1);
    QTest::keyClick(&view, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(session->currentIndex(), 2);
    QCOMPARE(panel->property("selectionAnchorIndex").toInt(), 1);
    actions.clear();
    QVERIFY(QMetaObject::invokeMethod(
        panel, "handlePointerPress",
        Q_ARG(QVariant, QVariant(3)),
        Q_ARG(QVariant, QVariant::fromValue(int(Qt::LeftButton))),
        Q_ARG(QVariant, QVariant::fromValue(int(Qt::ShiftModifier)))));
    QVERIFY(!actions.isEmpty());
    action = actions.constLast().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(action.value(QStringLiteral("mode")).toString(),
             QStringLiteral("replace"));
    QCOMPARE(action.value(QStringLiteral("entryIds")).toList(),
             QVariantList({QStringLiteral("entry:1"),
                           QStringLiteral("entry:2"),
                           QStringLiteral("entry:3")}));
    actions.clear();

    // Qt Control is Command on macOS. Require Command+Option (Ctrl+Alt
    // elsewhere), leaving Option-only selection shortcuts to the commander.
    const auto panelZoomModifiers = Qt::ControlModifier | Qt::AltModifier;
    keyRecorder.clear();
    QCOMPARE(panel->property("thumbnailHeight").toInt(), 150);
    QTest::keyClick(&view, Qt::Key_Equal, panelZoomModifiers);
    const int zoomedThumbnailHeight =
        panel->property("thumbnailHeight").toInt();
    QVERIFY(zoomedThumbnailHeight > 150);
    QCOMPARE(keyRecorder.count(Qt::Key_Equal, true), 0);
    QTest::keyClick(&view, Qt::Key_0, panelZoomModifiers);
    QCOMPARE(panel->property("thumbnailHeight").toInt(), 150);
    QCOMPARE(keyRecorder.count(Qt::Key_0, true), 0);
    QTest::keyClick(&view, Qt::Key_Equal,
                    panelZoomModifiers | Qt::ShiftModifier);
    QCOMPARE(panel->property("thumbnailHeight").toInt(),
             zoomedThumbnailHeight);
    QCOMPARE(keyRecorder.count(Qt::Key_Equal, true), 0);
    QTest::keyClick(&view, Qt::Key_0, panelZoomModifiers);
    QCOMPARE(panel->property("thumbnailHeight").toInt(), 150);

    for (auto modifiers : {panelZoomModifiers | Qt::ShiftModifier,
                           panelZoomModifiers | Qt::KeypadModifier}) {
        keyRecorder.clear();
        QTest::keyClick(&view, Qt::Key_Plus, modifiers);
        QVERIFY(panel->property("thumbnailHeight").toInt() > 150);
        const int beforeMinus = panel->property("thumbnailHeight").toInt();
        QTest::keyClick(&view, Qt::Key_Minus,
                        panelZoomModifiers | Qt::KeypadModifier);
        QVERIFY(panel->property("thumbnailHeight").toInt() < beforeMinus);
        QTest::keyClick(&view, Qt::Key_0, panelZoomModifiers);
        QCOMPARE(panel->property("thumbnailHeight").toInt(), 150);
        for (auto key : {Qt::Key_Plus, Qt::Key_Minus, Qt::Key_0}) {
            QCOMPARE(keyRecorder.count(key, true), 0);
            QCOMPARE(keyRecorder.count(key, false), 0);
        }
    }

    // Compact text layouts expose the same local hotkeys, use two-pixel row
    // steps, and persist the final value without leaking keys to f4.
    QVariantMap compactPanel = host->property("panel").toMap();
    compactPanel.insert(QStringLiteral("galleryLayoutMode"),
                        QStringLiteral("details"));
    compactPanel.insert(QStringLiteral("galleryDensity"), 61);
    host->setProperty("panel", compactPanel);
    QTRY_COMPARE(panel->property("presentationMode").toString(),
                 QStringLiteral("details"));
    QVERIFY(host->property("densityAdjustable").toBool());
    QVERIFY(panel->property("densityAdjustmentEnabled").toBool());
    QTRY_COMPARE(panel->property("density").toReal(), qreal(61.0));
    actions.clear();
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Equal, panelZoomModifiers);
    QTRY_COMPARE(panel->property("density").toReal(), qreal(63.0));
    QTRY_COMPARE_WITH_TIMEOUT(actions.size(), 1, 3000);
    QVariantMap compactDensityAction = actions.takeFirst().at(0).toMap();
    QCOMPARE(compactDensityAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setGalleryDensity"));
    QCOMPARE(compactDensityAction.value(QStringLiteral("layoutMode")).toString(),
             QStringLiteral("details"));
    QCOMPARE(compactDensityAction.value(QStringLiteral("density")).toInt(), 63);
    QTest::keyClick(&view, Qt::Key_Minus, panelZoomModifiers);
    QTRY_COMPARE(panel->property("density").toReal(), qreal(61.0));
    QTest::keyClick(&view, Qt::Key_0, panelZoomModifiers);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(panel->property("density").toReal() - 22.0) < 0.001, 3000);
    QCOMPARE(keyRecorder.count(Qt::Key_Equal, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_Minus, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_0, true), 0);
    QTRY_COMPARE_WITH_TIMEOUT(actions.size(), 1, 3000);
    compactDensityAction = actions.takeFirst().at(0).toMap();
    QCOMPARE(compactDensityAction.value(QStringLiteral("density")).toInt(), 22);

    compactPanel.insert(QStringLiteral("galleryLayoutMode"),
                        QStringLiteral("masonry"));
    compactPanel.insert(QStringLiteral("galleryDensity"), 150);
    host->setProperty("panel", compactPanel);
    QTRY_COMPARE(panel->property("presentationMode").toString(),
                 QStringLiteral("masonry"));
    QTRY_COMPARE(panel->property("thumbnailHeight").toInt(), 150);

    // Ctrl/Alt navigation, Tab, function keys, commander presentation keys,
    // Escape, and fast-find/text input all belong to Go.
    const auto verifyForwarded = [&](const char *label, Qt::Key key,
                                     Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        const int previousIndex = session->currentIndex();
        const int previousHeight = panel->property("thumbnailHeight").toInt();
        actions.clear();
        keyRecorder.clear();
        QTest::keyClick(&view, key, modifiers);
        const bool passed = keyRecorder.count(key, true) == 1
            && keyRecorder.count(key, false) == 1
            && session->currentIndex() == previousIndex
            && panel->property("thumbnailHeight").toInt() == previousHeight
            && actions.isEmpty()
            && panel->property("activeFocus").toBool();
        if (!passed) {
            qWarning() << label << key << modifiers
                       << "presses" << keyRecorder.count(key, true)
                       << "releases" << keyRecorder.count(key, false)
                       << "index" << session->currentIndex()
                       << "actions" << actions.size()
                       << "focus" << panel->property("activeFocus").toBool();
        }
        return passed;
    };
    QVERIFY(verifyForwarded("Ctrl+Left", Qt::Key_Left, Qt::ControlModifier));
    QVERIFY(verifyForwarded("Alt+Up", Qt::Key_Up, Qt::AltModifier));
    QVERIFY(verifyForwarded("Tab", Qt::Key_Tab));

    // GalleryPanelHost must retain Qt's native repeat bit. In particular, a
    // Windows-style synthetic release remains marked as repeat so the real
    // VtuiGridItem can suppress it without losing the final physical key-up.
    keyRecorder.clear();
    QKeyEvent tabPress(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier,
                       QStringLiteral("\t"), false, 1);
    QKeyEvent tabSyntheticRelease(QEvent::KeyRelease, Qt::Key_Tab,
                                  Qt::NoModifier, QString(), true, 1);
    QKeyEvent tabRepeatPress(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier,
                             QStringLiteral("\t"), true, 1);
    QKeyEvent tabPhysicalRelease(QEvent::KeyRelease, Qt::Key_Tab,
                                 Qt::NoModifier, QString(), false, 1);
    QVERIFY(QCoreApplication::sendEvent(&view, &tabPress));
    QVERIFY(QCoreApplication::sendEvent(&view, &tabSyntheticRelease));
    QVERIFY(QCoreApplication::sendEvent(&view, &tabRepeatPress));
    QVERIFY(QCoreApplication::sendEvent(&view, &tabPhysicalRelease));
    QCOMPARE(keyRecorder.count(Qt::Key_Tab, true, false), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Tab, false, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Tab, true, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Tab, false, false), 1);

    // Non-media F3 remains Go-owned; native image F3 is covered above.
    const int mediaCursor = session->currentIndex();
    session->activateIndex(0); // Synthetic parent row is not viewable media.
    QVERIFY(verifyForwarded("non-media F3", Qt::Key_F3));
    QVERIFY(verifyForwarded("non-media Num5", Qt::Key_5, Qt::KeypadModifier));
    session->activateIndex(mediaCursor);
    QVERIFY(verifyForwarded("F5", Qt::Key_F5));
    QVERIFY(verifyForwarded("F8", Qt::Key_F8));
    QVERIFY(verifyForwarded("Ctrl+1", Qt::Key_1, Qt::ControlModifier));
    QVERIFY(verifyForwarded("Ctrl+2", Qt::Key_2, Qt::ControlModifier));
    QVERIFY(verifyForwarded("Ctrl+3", Qt::Key_3, Qt::ControlModifier));
    QVERIFY(verifyForwarded("Ctrl+0", Qt::Key_0, Qt::ControlModifier));
    for (auto key : {Qt::Key_Plus, Qt::Key_Equal, Qt::Key_Minus,
                     Qt::Key_Asterisk}) {
        for (auto modifiers : {Qt::KeyboardModifiers(Qt::NoModifier),
                               Qt::KeyboardModifiers(Qt::ShiftModifier),
                               Qt::KeyboardModifiers(Qt::ControlModifier),
                               Qt::ControlModifier | Qt::ShiftModifier,
                               Qt::KeyboardModifiers(Qt::AltModifier),
                               Qt::AltModifier | Qt::ShiftModifier,
                               Qt::MetaModifier | Qt::AltModifier,
                               Qt::KeyboardModifiers(Qt::MetaModifier),
                               Qt::KeyboardModifiers(Qt::KeypadModifier),
                               Qt::ControlModifier | Qt::KeypadModifier}) {
            // Prior text input must not mask built-in Gallery key handling.
            host->setProperty("pendingCommanderInput", false);
            QVERIFY(verifyForwarded("Commander selection operators", key, modifiers));
        }
    }
    QVERIFY(verifyForwarded("Alt+Minus", Qt::Key_Minus, Qt::AltModifier));
    QVERIFY(verifyForwarded("Alt+0", Qt::Key_0, Qt::AltModifier));
    QVERIFY(verifyForwarded("Ctrl+Alt+Asterisk", Qt::Key_Asterisk,
                            Qt::ControlModifier | Qt::AltModifier));
    QVERIFY(verifyForwarded("Ctrl+Shift+Minus", Qt::Key_Minus,
                            Qt::ControlModifier | Qt::ShiftModifier));
    QCOMPARE(panel->property("thumbnailHeight").toInt(), 150);
    QVERIFY(verifyForwarded("Escape", Qt::Key_Escape));
    QVERIFY(!host->property("pendingCommanderInput").toBool());

    // Some native backends represent non-text control keys with a non-empty
    // event.text (for example "\b" or "\t"). They remain commander keys but
    // must not masquerade as the first command character and arm the latch.
    const auto verifyControlTextDoesNotLatch = [&](Qt::Key key,
                                                    const QString &text) {
        actions.clear();
        keyRecorder.clear();
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, text);
        const bool pressHandled = QCoreApplication::sendEvent(&view, &press);
        const bool releaseHandled = QCoreApplication::sendEvent(&view, &release);
        return pressHandled && releaseHandled
            && keyRecorder.count(key, true) == 1
            && keyRecorder.count(key, false) == 1
            && !host->property("pendingCommanderInput").toBool()
            && actions.isEmpty();
    };
    QVERIFY(verifyControlTextDoesNotLatch(Qt::Key_Backspace,
                                          QStringLiteral("\b")));
    QVERIFY(verifyControlTextDoesNotLatch(Qt::Key_Tab,
                                          QStringLiteral("\t")));

    // The next semantic scene can lag a rapid physical key sequence. As soon
    // as the first printable key has been forwarded, locally retain commander
    // ownership so Space/Insert/arrows cannot mutate Gallery in that gap.
    QVERIFY(verifyForwarded("A", Qt::Key_A));
    QVERIFY(host->property("pendingCommanderInput").toBool());
    QVERIFY(verifyForwarded("Pending command Space", Qt::Key_Space));
    QVERIFY(verifyForwarded("Pending command Left", Qt::Key_Left));
    QVERIFY(verifyForwarded("Pending command Insert", Qt::Key_Insert));

    // An authoritative non-empty command line acknowledges the optimistic
    // latch without surrendering commander ownership. Once it later clears,
    // Gallery owns its panel keys again.
    host->setProperty("commandLineHasText", true);
    QVERIFY(!host->property("pendingCommanderInput").toBool());
    host->setProperty("commandLineHasText", false);

    // Native/macOS automation can provide the physical printable key with an
    // empty text payload. Key-code detection must still close the scene-lag
    // window before a following Space reaches the Gallery child.
    actions.clear();
    keyRecorder.clear();
    QKeyEvent emptyTextPress(QEvent::KeyPress, Qt::Key_D,
                             Qt::NoModifier, QString());
    QKeyEvent emptyTextRelease(QEvent::KeyRelease, Qt::Key_D,
                               Qt::NoModifier, QString());
    QVERIFY(QCoreApplication::sendEvent(&view, &emptyTextPress));
    QVERIFY(QCoreApplication::sendEvent(&view, &emptyTextRelease));
    QCOMPARE(keyRecorder.count(Qt::Key_D, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_D, false), 1);
    QVERIFY(host->property("pendingCommanderInput").toBool());
    QVERIFY(verifyForwarded("Empty-text command Space", Qt::Key_Space));
    host->setProperty("commandLineHasText", true);
    host->setProperty("commandLineHasText", false);

    // Ctrl/Meta shortcuts that carry a text payload must not arm the latch.
    QVERIFY(verifyForwarded("Ctrl+A", Qt::Key_A, Qt::ControlModifier));
    QVERIFY(!host->property("pendingCommanderInput").toBool());

    // Alt+printable starts f4 fast-find. Protect its first follow-up key while
    // the fastFind scene field is still in flight as well.
    QVERIFY(verifyForwarded("Alt+A", Qt::Key_A, Qt::AltModifier));
    QVERIFY(host->property("pendingCommanderInput").toBool());
    QVERIFY(verifyForwarded("Pending fast-find Down", Qt::Key_Down));
    host->setProperty("fastFindActive", true);
    QVERIFY(!host->property("pendingCommanderInput").toBool());
    host->setProperty("fastFindActive", false);

    // Return/Escape end an unacknowledged optimistic edit locally. Pair the
    // release with its forwarded press, then immediately restore Gallery key
    // ownership even if no semantic scene was produced by the test sink.
    QVERIFY(verifyForwarded("Pending command B", Qt::Key_B));
    actions.clear();
    keyRecorder.clear();
    QTest::keyPress(&view, Qt::Key_Return);
    QVERIFY(!host->property("pendingCommanderInput").toBool());
    QTest::keyRelease(&view, Qt::Key_Return);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, false), 1);
    QCOMPARE(actions.size(), 0);

    keyRecorder.clear();
    actions.clear();
    QTest::keyClick(&view, Qt::Key_Space);
    QCOMPARE(keyRecorder.count(Qt::Key_Space, true), 0);
    QCOMPARE(actions.size(), 1);
    actions.clear();

    // A bounded fallback prevents rejected text/no-scene test sinks from
    // leaving Gallery permanently in commander mode.
    host->setProperty("pendingCommanderInputTimeoutMs", 30);
    QCoreApplication::processEvents();
    QVERIFY(verifyForwarded("Unacknowledged command C", Qt::Key_C));
    QVERIFY(host->property("pendingCommanderInput").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(
        !host->property("pendingCommanderInput").toBool(), 1000);
    host->setProperty("pendingCommanderInputTimeoutMs", 2000);

    // Explicit command focus survives an empty history buffer and the
    // optimistic typing latch expiring. Both arrow presses and releases
    // belong to f4, without moving the native panel cursor.
    host->setProperty("commandLineOwnsNavigation", true);
    const int historyCursor = session->currentIndex();
    QVERIFY(verifyForwarded("Empty focused history Up", Qt::Key_Up));
    QVERIFY(verifyForwarded("Empty focused history Down", Qt::Key_Down));
    host->setProperty("commandLineHasText", true);
    QVERIFY(verifyForwarded("History Up", Qt::Key_Up));
    host->setProperty("commandLineHasText", false);
    QVERIFY(verifyForwarded("History back to empty Down", Qt::Key_Down));
    QCOMPARE(session->currentIndex(), historyCursor);
    host->setProperty("commandLineOwnsNavigation", false);

    // Standard paste must use the controller's paste protocol. Sending the
    // literal shortcut would bypass bracketed/multiline paste handling that
    // VtuiGridItem normally performs while it owns focus.
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_V, Qt::ControlModifier);
    QCOMPARE(keyRecorder.pasteCount, 1);
    QCOMPARE(keyRecorder.count(Qt::Key_V, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_V, false), 0);
    QVERIFY(host->property("pendingCommanderInput").toBool());
    QVERIFY(panel->property("activeFocus").toBool());
    host->setProperty("commandLineHasText", true);
    host->setProperty("commandLineHasText", false);

    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Insert, Qt::ShiftModifier);
    QCOMPARE(keyRecorder.pasteCount, 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Insert, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_Insert, false), 0);
    QVERIFY(host->property("pendingCommanderInput").toBool());
    QVERIFY(panel->property("activeFocus").toBool());
    host->setProperty("commandLineHasText", true);
    host->setProperty("commandLineHasText", false);

    actions.clear();
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, true), 0);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.constFirst().constFirst().toMap()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QVERIFY(panel->property("activeFocus").toBool());

    const auto emptyReturnAction = actions.constFirst().constFirst().toMap();
    host->setProperty("commandLineFocused", true);
    host->setProperty("commandLineOwnsNavigation", true);
    host->setProperty("commandLineHasText", true);
    host->setProperty("commandLineFocused", false);
    host->setProperty("commandLineOwnsNavigation", false);

    // Returning focus to the panel keeps the draft and restores panel Enter.
    for (Qt::Key key : {Qt::Key_Return, Qt::Key_Enter}) {
        actions.clear();
        keyRecorder.clear();
        QTest::keyClick(&view, key);
        QCOMPARE(keyRecorder.count(key, true), 0);
        QCOMPARE(keyRecorder.count(key, false), 0);
        QCOMPARE(actions.size(), 1);
        const auto action = actions.constFirst().constFirst().toMap();
        QCOMPARE(action.value("action"), emptyReturnAction.value("action"));
        QCOMPARE(action.value("entryId"), emptyReturnAction.value("entryId"));
        QVERIFY(host->property("commandLineHasText").toBool());
    }

    const int panelCursor = session->currentIndex();
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Left);
    QCOMPARE(keyRecorder.count(Qt::Key_Left, true), 0);
    QCOMPARE(session->currentIndex(), panelCursor - 1);
    QTest::keyClick(&view, Qt::Key_Right);
    QCOMPARE(keyRecorder.count(Qt::Key_Right, true), 0);
    QCOMPARE(session->currentIndex(), panelCursor);
    host->setProperty("commandLineOwnsNavigation", true);

    // When command input explicitly owns navigation, these keys must not
    // move the masonry cursor or toggle file selection.
    const int commandCursor = session->currentIndex();
    const auto verifyCommandLineKey = [&](const char *label, Qt::Key key,
                                          Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        actions.clear();
        keyRecorder.clear();
        QTest::keyClick(&view, key, modifiers);
        const bool passed = keyRecorder.count(key, true) == 1
            && keyRecorder.count(key, false) == 1
            && session->currentIndex() == commandCursor
            && actions.isEmpty()
            && panel->property("activeFocus").toBool();
        if (!passed) {
            qWarning() << label << "presses" << keyRecorder.count(key, true)
                       << "releases" << keyRecorder.count(key, false)
                       << "index" << session->currentIndex()
                       << "actions" << actions.size();
        }
        return passed;
    };
    QVERIFY(verifyCommandLineKey("Command Space", Qt::Key_Space));
    QVERIFY(verifyCommandLineKey("Command Insert", Qt::Key_Insert));
    QVERIFY(verifyCommandLineKey("Command Left", Qt::Key_Left));
    QVERIFY(verifyCommandLineKey("Command Down", Qt::Key_Down));
    QVERIFY(verifyCommandLineKey("Command Shift+Right", Qt::Key_Right,
                                 Qt::ShiftModifier));
    QVERIFY(verifyCommandLineKey("Command PageDown", Qt::Key_PageDown));
    QVERIFY(verifyCommandLineKey("Command Shift+PageUp", Qt::Key_PageUp,
                                 Qt::ShiftModifier));

    // Once Go has acknowledged command input, subsequent characters must not
    // re-arm the optimistic first-key latch. Otherwise the final Backspace can
    // make commandLineHasText false while pendingCommanderInput remains true,
    // incorrectly forwarding the next idle Gallery Space for up to two seconds.
    QVERIFY(verifyCommandLineKey("Acknowledged command C", Qt::Key_C));
    QVERIFY(!host->property("pendingCommanderInput").toBool());
    QVERIFY(verifyCommandLineKey("Acknowledged command Backspace",
                                 Qt::Key_Backspace));
    QVERIFY(!host->property("pendingCommanderInput").toBool());
    host->setProperty("commandLineHasText", false);
    // Empty text and relinquishing command focus are separate acknowledgements.
    host->setProperty("commandLineOwnsNavigation", false);
    actions.clear();
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Space);
    QCOMPARE(keyRecorder.count(Qt::Key_Space, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_Space, false), 0);
    QCOMPARE(actions.size(), 1);
    host->setProperty("commandLineFocused", true);
    host->setProperty("commandLineHasText", true);

    actions.clear();
    keyRecorder.clear();
    QTest::keyPress(&view, Qt::Key_Return);
    host->setProperty("commandLineHasText", false);
    QTest::keyRelease(&view, Qt::Key_Return);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, false), 1);
    QCOMPARE(actions.size(), 0);
    QVERIFY(panel->property("activeFocus").toBool());

    // Pair ownership with the press for every forwarded key, not only Return.
    // This guards against any semantic scene update changing routing before
    // the physical key is released.
    host->setProperty("commandLineHasText", true);
    host->setProperty("commandLineOwnsNavigation", true);
    actions.clear();
    keyRecorder.clear();
    QTest::keyPress(&view, Qt::Key_Space);
    host->setProperty("commandLineHasText", false);
    host->setProperty("commandLineOwnsNavigation", false);
    QTest::keyRelease(&view, Qt::Key_Space);
    QCOMPARE(keyRecorder.count(Qt::Key_Space, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Space, false), 1);
    QCOMPARE(session->currentIndex(), commandCursor);
    QCOMPARE(actions.size(), 0);
    QVERIFY(panel->property("activeFocus").toBool());

    // Fast-find is also an authoritative f4 input mode. Space extends the
    // search, Up/Down cycle matches, Left/Right leave it and navigate, and
    // Return accepts/opens through the normal Go key path.
    host->setProperty("fastFindActive", true);
    QVERIFY(verifyCommandLineKey("Fast-find Space", Qt::Key_Space));
    QVERIFY(verifyCommandLineKey("Fast-find Left", Qt::Key_Left));
    QVERIFY(verifyCommandLineKey("Fast-find Up", Qt::Key_Up));
    QVERIFY(verifyCommandLineKey("Fast-find Return", Qt::Key_Return));
    host->setProperty("fastFindActive", false);

    delete rootObject;
}

void F4GalleryBridgeTests::galleryKeepsAuthoritativeCursorVisible()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(longCatalogScene(48, 47));
    view.engine()->rootContext()->setContextProperty(QStringLiteral("visibilityBridge"), &bridge);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 360
            height: 220
            Loader {
                id: panelLoader
                objectName: "panelLoader"
                anchors.fill: parent
                source: visibilityBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = visibilityBridge
                    item.panel = ({
                        "id": "panel-left-long",
                        "active": true,
                        "catalogRevision": 77
                    })
                    item.panelActive = true
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryCursorVisibilityTest.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryCursorVisibilityTest.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *layout = rootObject->findChild<QObject *>(QStringLiteral("galleryViewportItem"));
    QVERIFY(layout);
    QTRY_COMPARE(layout->property("count").toInt(), 48);
    QTRY_VERIFY(layout->property("contentHeight").toDouble()
                > layout->property("height").toDouble());
    QTRY_VERIFY(layout->property("contentY").toDouble() > 0.0);

    auto visible = [layout](int index) {
        QRectF geometry;
        const bool invoked = QMetaObject::invokeMethod(
            layout, "indexGeometry", Q_RETURN_ARG(QRectF, geometry),
            Q_ARG(int, index));
        if (!invoked || geometry.isEmpty()) {
            return false;
        }
        const qreal top = layout->property("contentY").toReal();
        const qreal bottom = top + layout->property("height").toReal();
        return geometry.top() >= top - 0.5 && geometry.bottom() <= bottom + 0.5;
    };
    QTRY_VERIFY(visible(47));

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    session->activateIndex(0);
    QTRY_COMPARE(layout->property("contentY").toDouble(), 0.0);
    QTRY_VERIFY(visible(0));

    session->activateIndex(47);
    QTRY_VERIFY(layout->property("contentY").toDouble() > 0.0);
    QTRY_VERIFY(visible(47));

    delete rootObject;
}

void F4GalleryBridgeTests::galleryPageNavigationSurvivesCursorAcknowledgement()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    GalleryKeyRecorder keyRecorder;
    auto scene = longCatalogScene(356, 0);
    auto shell = scene.value("shell").toMap();
    auto state = shell.value("panels").toList().first().toMap();
    state["galleryLayoutMode"] = "masonry";
    state["galleryDensity"] = 172;
    shell["panels"] = QVariantList{state};
    scene["shell"] = shell;
    bridge.synchronizeScene(scene);
    view.engine()->rootContext()->setContextProperty("pageBridge", &bridge);
    view.engine()->rootContext()->setContextProperty("pageRecorder", &keyRecorder);
    view.engine()->rootContext()->setContextProperty("pageState", state);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 1200; height: 900
            Loader {
                objectName: "pageHostLoader"
                anchors.fill: parent
                source: pageBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = pageBridge
                    item.keySink = pageRecorder
                    item.panel = pageState
                    item.panelActive = true
                }
            }
        }
    )QML", QUrl("inline:F4GalleryPaging.qml"));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *root = component.create();
    QVERIFY(root);
    view.setContent(QUrl("inline:F4GalleryPaging.qml"), &component, root);
    view.show();
    auto *loader = root->findChild<QObject *>("pageHostLoader");
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto *host = loader->property("item").value<QObject *>();
    host->setProperty("devicePixelRatio", view.devicePixelRatio());
    QVERIFY(QMetaObject::invokeMethod(host, "forceActiveFocus"));
    auto *panel = host->findChild<QObject *>("embeddedGalleryPanel");
    auto *layout = panel->findChild<QObject *>("galleryViewportItem");
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(panel && layout && session);
    // The trace flag also enables passive QML diagnostics, without starting
    // the automatic navigation benchmark runner.
    QVERIFY(!bridge.navigationBenchmarkEnabled());
    QVERIFY(panel->property("benchmarkTracingEnabled").toBool());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QTest::qWait(500);
    for (int cycle = 0; cycle < 4; ++cycle) {
        for (const auto key : {Qt::Key_PageDown, Qt::Key_PageUp}) {
            actions.clear();
            QTest::keyClick(&view, key);
            QTest::qWait(350);
            const qreal contentY = layout->property("contentY").toReal();
            if (key == Qt::Key_PageDown)
                QVERIFY2(contentY >= layout->property("height").toReal() * .65,
                    qPrintable(QStringLiteral("PageDown stopped at %1 in a %2-pixel viewport")
                        .arg(contentY).arg(layout->property("height").toReal())));
            else
                QVERIFY(qAbs(contentY) < 1);
            QVERIFY(!actions.isEmpty());
            const auto action = actions.last().first().toMap();
            QCOMPARE(action.value("action").toString(), QStringLiteral("panel.cursor"));
            state["cursor"] = action.value("index");
            state["cursorEntryId"] = action.value("entryId");
            shell["panels"] = QVariantList{state};
            scene["shell"] = shell;
            bridge.synchronizeScene(scene);
            host->setProperty("panel", state);
            QTest::qWait(100);
            QCOMPARE(layout->property("contentY").toReal(), contentY);
        }
    }
    delete root;
}

void F4GalleryBridgeTests::heldEnterRendersThroughPanelHandoffs()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("solid.png");
    QImage solid(1170, 2532, QImage::Format_ARGB32_Premultiplied);
    solid.fill(Qt::magenta);
    QVERIFY(solid.save(path));
    auto scene = testScene();
    auto shell = scene["shell"].toMap();
    auto panel = shell["panels"].toList().first().toMap();
    auto entry = panel["entries"].toList().first().toMap();
    entry["name"] = "solid.png";
    entry["localPath"] = path;
    entry["size"] = QFileInfo(path).size();
    entry["isImage"] = true;
    entry["selected"] = false;
    panel["entries"] = QVariantList{entry};
    panel["path"] = directory.path();
    panel["galleryLayoutMode"] = "masonry";
    panel["galleryDensity"] = 240;
    shell["panels"] = QVariantList{panel};
    scene["shell"] = shell;

    QQuickView view;
    view.engine()->addImportPath(":");
    F4GalleryBridge bridge(view.engine());
    GalleryKeyRecorder recorder;
    bridge.synchronizeScene(scene);
    view.rootContext()->setContextProperty("handoffBridge", &bridge);
    view.rootContext()->setContextProperty("handoffPanel", panel);
    view.rootContext()->setContextProperty("handoffRecorder", &recorder);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 900; height: 600
            Loader {
                id: panel
                objectName: "panelLoader"
                anchors.fill: parent
                opacity: viewer.item ? 1 - viewer.item.surfaceProgress : 1
                source: handoffBridge ? handoffBridge.panelComponentUrl : ""
                onLoaded: {
                    item.side = 0
                    item.bridge = handoffBridge
                    item.keySink = handoffRecorder
                    item.panel = handoffPanel
                    item.panelActive = Qt.binding(() => handoffBridge && !handoffBridge.viewerVisible)
                    item.devicePixelRatio = Qt.binding(() => Window.window ? Window.window.devicePixelRatio : 1)
                }
            }
            Loader {
                id: viewer
                objectName: "viewerLoader"
                anchors.fill: parent
                active: handoffBridge && handoffBridge.viewerMounted
                source: active ? handoffBridge.viewerComponentUrl : ""
                onLoaded: {
                    item.devicePixelRatio = Qt.binding(() => Window.window ? Window.window.devicePixelRatio : 1)
                    item.bridge = handoffBridge
                    item.session = Qt.binding(() => handoffBridge && handoffBridge.viewerSession)
                    item.sourcePanel = panel.item
                    item.forceActiveFocus()
                }
            }
            Connections {
                target: handoffBridge
                function onViewerChanged() {
                    if (!handoffBridge.viewerVisible) panel.item.forceActiveFocus()
                }
            }
        }
    )QML", QUrl("inline:Handoff.qml"));
    QTRY_VERIFY(!component.isLoading());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *root = component.create();
    QVERIFY(root);
    view.setContent(QUrl("inline:Handoff.qml"), &component, root);
    view.show();
    view.requestActivate();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *panelLoader = root->findChild<QObject *>("panelLoader");
    auto *loader = root->findChild<QObject *>("viewerLoader");
    QVERIFY(panelLoader);
    QVERIFY(loader);
    auto *panelHost = panelLoader->property("item").value<QQuickItem *>();
    QVERIFY(panelHost);
    panelHost->forceActiveFocus();
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QQuickItem *thumbnail = nullptr;
    QTRY_VERIFY((thumbnail = panelHost->findChild<QQuickItem *>("galleryThumbnail-0")));
    QTRY_VERIFY(!thumbnail->property("source").toUrl().isEmpty());

    QTest::keyPress(&view, Qt::Key_Return);
    QTRY_VERIFY(bridge.viewerVisible());
    QPointer<QQuickItem> host = loader->property("item").value<QQuickItem *>();
    QVERIFY(host);
    auto *viewer = host->findChild<QQuickItem *>("embeddedGalleryViewer");
    auto *shader = host->findChild<QQuickItem *>("galleryViewerImageShader");
    QVERIFY(viewer);
    QVERIFY(shader);
    QTRY_VERIFY(viewer->property("transitionHasGeometry").toBool());
    QSignalSpy sessions(session, &ZoinGallery::GallerySession::viewerOpenChanged);
    QSignalSpy endpoints(host, SIGNAL(fullyOpenChanged()));
    QVERIFY(endpoints.isValid());
    const QColor expected = DisplayColorSpace::convertImage(solid.copy(0, 0, 1, 1)).pixelColor(0, 0);
    const auto repeatEnter = [&] {
        QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, "\r", true);
        QCoreApplication::sendEvent(&view, &repeat);
    };
    // Keep one live image through two round trips, then release on the
    // third return. Check the moving image's center, not the window center.
    for (int tick = 0; tick < 100 && endpoints.count() < 6; ++tick) {
        repeatEnter();
        QTest::qWait(16);
        QCOMPARE(sessions.count(), 0);
        QVERIFY(host && host == loader->property("item").value<QQuickItem *>());
        QVERIFY(viewer->property("viewerContentVisible").toBool());
        if (view.rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
            const auto frame = view.grabWindow();
            const auto center = shader->mapToScene(shader->boundingRect().center());
            const QPoint point = (center * view.devicePixelRatio()).toPoint();
            QVERIFY(frame.valid(point));
            QCOMPARE(frame.pixelColor(point), expected);
        }
    }
    QCOMPARE(endpoints.count(), 6);
    QVERIFY(viewer->property("completingClose").toBool());
    repeatEnter();
    QTest::keyRelease(&view, Qt::Key_Return);
    QTRY_VERIFY(!bridge.viewerMounted());
    QCOMPARE(sessions.count(), 1);
    QVERIFY(!panelHost->property("viewerTransitionActive").toBool());
    QVERIFY(!session->viewerOpen());
    delete root;
}

void F4GalleryBridgeTests::viewerOwnsEscapeAndZoom()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString firstImagePath = directory.filePath(QStringLiteral("one.png"));
    const QString secondImagePath = directory.filePath(QStringLiteral("two.png"));
    QImage firstImage(1200, 800, QImage::Format_ARGB32_Premultiplied);
    firstImage.fill(QColor(QStringLiteral("#4c8bf5")));
    QVERIFY(firstImage.save(firstImagePath));
    QImage secondImage(900, 1200, QImage::Format_ARGB32_Premultiplied);
    secondImage.fill(QColor(QStringLiteral("#63b36d")));
    QVERIFY(secondImage.save(secondImagePath));

    QVariantMap scene = testScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    QVariantList entries = panel.value(QStringLiteral("entries")).toList();
    const QStringList imagePaths = {firstImagePath, secondImagePath};
    for (int index = 0; index < entries.size(); ++index) {
        QVariantMap entry = entries.at(index).toMap();
        const QFileInfo imageInfo(imagePaths.at(index));
        entry.insert(QStringLiteral("name"), imageInfo.fileName());
        entry.insert(QStringLiteral("localPath"), imageInfo.absoluteFilePath());
        entry.insert(QStringLiteral("isDir"), false);
        entry.insert(QStringLiteral("isImage"), true);
        entry.insert(QStringLiteral("mtimeNanos"),
                     imageInfo.lastModified().toMSecsSinceEpoch() * 1000000);
        entry.insert(QStringLiteral("size"), imageInfo.size());
        entries[index] = entry;
    }
    panel.insert(QStringLiteral("path"), directory.path());
    panel.insert(QStringLiteral("entries"), entries);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);

    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    GalleryKeyRecorder keyRecorder;
    QVERIFY(bridge.available());
    bridge.synchronizeScene(scene);
    QVERIFY(!bridge.viewerVisible());

    view.engine()->rootContext()->setContextProperty(QStringLiteral("viewerBridge"), &bridge);
    view.engine()->rootContext()->setContextProperty(QStringLiteral("viewerRecorder"), &keyRecorder);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640
            height: 420
            property bool overlayVisible: false
            property int overlayEscapeCount: 0
            Loader {
                id: panelLoader
                objectName: "panelLoader"
                anchors.fill: parent
                source: viewerBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = viewerBridge
                    item.keySink = viewerRecorder
                    item.panel = ({
                        "id": "panel-left-a",
                        "active": true,
                        "catalogRevision": 42
                    })
                    item.panelActive = true
                }
            }
            Loader {
                id: viewerLoader
                objectName: "viewerLoader"
                anchors.fill: parent
                active: viewerBridge.viewerVisible
                source: active ? viewerBridge.viewerComponentUrl : ""
                z: 2
                onLoaded: {
                    item.session = viewerBridge.viewerSession
                    item.sourcePanel = Qt.binding(() => panelLoader.item)
                    item.bridge = viewerBridge
                    item.keySink = viewerRecorder
                    item.forceActiveFocus()
                }
            }
            Connections {
                target: viewerBridge
                function onViewerChanged() {
                    if (!viewerBridge.viewerVisible && panelLoader.item)
                        panelLoader.item.forceActiveFocus()
                }
            }
            FocusScope {
                id: commanderOverlay
                objectName: "commanderOverlay"
                anchors.fill: parent
                visible: parent.overlayVisible
                enabled: visible
                z: 3
                onVisibleChanged: {
                    if (visible)
                        forceActiveFocus()
                }
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Escape)
                        parent.overlayEscapeCount++
                    else
                        viewerRecorder.sendQtKey(event.key, event.text,
                                                 true, event.modifiers)
                    event.accepted = true
                }
                Keys.onReleased: event => {
                    if (event.key !== Qt.Key_Escape)
                        viewerRecorder.sendQtKey(event.key, event.text,
                                                 false, event.modifiers)
                    event.accepted = true
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryViewerKeyTest.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryViewerKeyTest.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    // Enter through the physical F3 adapter, with actual PNGs and the real
    // viewer Loader. A changed workspace title alone cannot satisfy this.
    QObject *panelHost = rootObject->findChild<QObject *>(QStringLiteral("panelLoader"))
                             ->property("item").value<QObject *>();
    QVERIFY(panelHost);
    QVERIFY(QMetaObject::invokeMethod(panelHost, "forceActiveFocus"));
    QTest::keyClick(&view, Qt::Key_F3);
    QTRY_VERIFY(bridge.viewerVisible());
    QCOMPARE(keyRecorder.count(Qt::Key_F3, true), 0);
    QCOMPARE(keyRecorder.count(Qt::Key_F3, false), 0);
    QObject *viewer = nullptr;
    QTRY_VERIFY((viewer = rootObject->findChild<QObject *>(
        QStringLiteral("embeddedGalleryViewer"))));
    QObject *viewport = viewer->findChild<QObject *>(
        QStringLiteral("galleryViewerViewport"));
    QVERIFY(viewport);
    QObject *viewerLoader = rootObject->findChild<QObject *>(QStringLiteral("viewerLoader"));
    QVERIFY(viewerLoader);
    QObject *viewerHost = viewerLoader->property("item").value<QObject *>();
    QVERIFY(viewerHost);
    QTRY_COMPARE(viewerHost->property("sourcePanel").value<QObject *>(), panelHost);
    QTRY_COMPARE(viewer->property("sourcePanel").value<QObject *>(), panelHost);
    QVERIFY(QMetaObject::invokeMethod(viewerHost, "forceActiveFocus"));
    QTRY_VERIFY(viewer->property("activeFocus").toBool());
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.viewerSession());
    QVERIFY(session);
    QTRY_VERIFY_WITH_TIMEOUT(session->imageOriginalSizeAt(0).width() > 1
                                 && session->imageOriginalSizeAt(0).height() > 1,
                             5000);
    QTRY_VERIFY_WITH_TIMEOUT(session->imageOriginalSizeAt(1).width() > 1
                                 && session->imageOriginalSizeAt(1).height() > 1,
                             5000);
    QTRY_VERIFY_WITH_TIMEOUT(!viewer->property("transitioning").toBool(), 2000);
    const auto viewerCenterColor = [&]() {
        const QImage rendered = view.grabWindow();
        return rendered.isNull() ? QColor()
            : rendered.pixelColor(rendered.width() / 2, rendered.height() / 2);
    };
    // The full image must actually paint, not just mount a viewer/title while
    // the panels remain underneath. This opaque PNG has a known center color.
    if (view.rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
        const QColor expected = DisplayColorSpace::convertImage(firstImage.copy(0, 0, 1, 1)).pixelColor(0, 0);
        QTRY_COMPARE_WITH_TIMEOUT(viewerCenterColor(), expected, 5000);
    } else {
        // ViewerResample executes QSB shaders: software can validate mounting,
        // decoding and focus, but cannot validate that shader's framebuffer.
        QVERIFY(viewer->property("viewerContentVisible").toBool());
        QVERIFY(viewerLoader->property("item").value<QQuickItem *>()->isVisible());
    }
    const qreal initialZoom = viewer->property("zoomFactor").toReal();
    QVERIFY(initialZoom > 0);

    // Cocoa may deactivate a succession of short-lived QQuickView test
    // windows after the earlier activeFocus assertion. Reacquire the native
    // window and the modal viewer immediately before synthesizing physical
    // key events; otherwise QTest correctly sends the key to an inactive
    // window with no activeFocusItem and the test measures macOS activation
    // timing instead of Gallery's input boundary.
    const auto activateViewerForKeyInput = [&]() {
        view.requestActivate();
        if (!QTest::qWaitForWindowActive(&view, 5000)) {
            return false;
        }
        if (!viewerHost || !viewer
            || !QMetaObject::invokeMethod(viewerHost, "forceActiveFocus")) {
            return false;
        }
        QCoreApplication::processEvents();
        return viewer->property("activeFocus").toBool();
    };

    // The reusable viewer emits stable catalog identities; the host translates
    // them to the existing revision-guarded bridge action without an index-only
    // or panel.open fallback.
    QSignalSpy navigationActions(&bridge, &F4GalleryBridge::uiActionRequested);
    QVERIFY(QMetaObject::invokeMethod(
        viewer, "navigationRequested", Q_ARG(QString, QStringLiteral("left:one")),
        Q_ARG(int, 7)));
    QTRY_COMPARE(navigationActions.count(), 1);
    const QVariantMap navigationAction =
        navigationActions.constFirst().constFirst().toMap();
    QCOMPARE(navigationAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QCOMPARE(navigationAction.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:one"));
    QCOMPARE(navigationAction.value(QStringLiteral("index")).toInt(), 7);
    QCOMPARE(navigationAction.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(42));

    // Once the full-area viewer owns the surface, keyboard input is isolated
    // from f4's commander input. Image navigation is the sole exception at
    // the integration boundary: GalleryViewer handles the key locally and
    // asks the bridge to synchronize only the resulting stable cursor.
    keyRecorder.clear();
    const int actionsBeforeNavigation = navigationActions.count();
    if (!activateViewerForKeyInput()) {
        QSKIP("The native window manager refused test-window activation; "
              "run this key-routing case with the offscreen platform");
    }
    QTest::keyClick(&view, Qt::Key_Right);
    QTRY_COMPARE(navigationActions.count(), actionsBeforeNavigation + 1);
    QVERIFY(keyRecorder.events.isEmpty());
    QCOMPARE(keyRecorder.pasteCount, 0);
    const QVariantMap keyboardNavigationAction =
        navigationActions.constLast().constFirst().toMap();
    QCOMPARE(keyboardNavigationAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QCOMPARE(keyboardNavigationAction.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(keyboardNavigationAction.value(QStringLiteral("index")).toInt(), 9);

    QVariantMap secondScene = scene;
    QVariantMap secondShell = secondScene.value(QStringLiteral("shell")).toMap();
    QVariantMap secondPanel = secondShell.value(QStringLiteral("panels"))
                                  .toList().constFirst().toMap();
    secondPanel.insert(QStringLiteral("cursor"), 9);
    secondPanel.insert(QStringLiteral("cursorEntryId"),
                       QStringLiteral("left:two"));
    secondShell.insert(QStringLiteral("panels"), QVariantList{secondPanel});
    secondScene.insert(QStringLiteral("shell"), secondShell);
    bridge.synchronizeScene(secondScene);

    // ViewerMode's original zoom interaction is continuous: key-down starts
    // the frame animation and key-up stops it.  A synthetic keyClick can
    // release before the first rendered frame, so hold the physical '+' long
    // enough to verify the embedded host preserves that behavior.
    QVERIFY(activateViewerForKeyInput());
    QTest::keyPress(&view, Qt::Key_Plus, Qt::ShiftModifier);
    QTRY_VERIFY(viewport->property("zoomScrollingAnimationRunning").toBool());
    QTest::qWait(100);
    QTRY_VERIFY(viewer->property("zoomFactor").toReal() > initialZoom);
    QTest::keyRelease(&view, Qt::Key_Plus, Qt::ShiftModifier);
    QTRY_VERIFY(!viewport->property("zoomScrollingAnimationRunning").toBool());
    QCOMPARE(keyRecorder.count(Qt::Key_Plus, true), 0);

    const qreal zoomBeforeCommand = viewer->property("zoomFactor").toReal();
    // Ctrl+Shift+= is the physical Equal-key spelling of Ctrl+'+'. It has the
    // same held-motion contract as Plus above: press starts ViewerMode's frame
    // animation and release stops it. keyClick() can complete both events
    // before a frame is rendered and therefore cannot assert a zoom delta.
    const auto commandPlusModifiers =
        Qt::ControlModifier | Qt::ShiftModifier;
    // QtTest does not synthesize separate modifier key events from the
    // modifier mask. Model the held Control key explicitly so ViewerMode uses
    // its original fine-grained (0.06x) continuous speed and receives the
    // matching release before the next shortcut.
    QVERIFY(activateViewerForKeyInput());
    QTest::keyPress(&view, Qt::Key_Control, Qt::ControlModifier);
    QTRY_VERIFY(viewer->property("controlPressed").toBool());
    QTest::keyPress(&view, Qt::Key_Equal, commandPlusModifiers);
    QTRY_VERIFY(viewport->property("zoomScrollingAnimationRunning").toBool());
    QTest::qWait(100);
    QTRY_VERIFY(viewer->property("zoomFactor").toReal() > zoomBeforeCommand);
    QTest::keyRelease(&view, Qt::Key_Equal, commandPlusModifiers);
    QTRY_VERIFY(!viewport->property("zoomScrollingAnimationRunning").toBool());
    QTest::keyRelease(&view, Qt::Key_Control, Qt::NoModifier);
    QTRY_VERIFY(!viewer->property("controlPressed").toBool());
    QCOMPARE(keyRecorder.count(Qt::Key_Equal, true), 0);
    // ViewerMode owns the modified spellings too. Their exact local effect is
    // intentionally independent of f4; the boundary assertion is that neither
    // half of the key sequence reaches the commander sink.
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_0, Qt::AltModifier);
    QVERIFY(keyRecorder.events.isEmpty());
    QCOMPARE(keyRecorder.pasteCount, 0);
    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_Minus,
                    Qt::ControlModifier | Qt::AltModifier);
    QVERIFY(keyRecorder.events.isEmpty());
    QCOMPARE(keyRecorder.pasteCount, 0);

    // Local viewer commands, otherwise-unhandled printable keys, commander
    // shortcuts, function keys, focus-navigation keys, and paste shortcuts
    // must all stay out of Go while the viewer is the active surface.
    const auto verifyViewerCaptures = [&](Qt::Key key,
                                          Qt::KeyboardModifiers modifiers =
                                              Qt::NoModifier) {
        if (!activateViewerForKeyInput()) {
            return false;
        }
        keyRecorder.clear();
        const int actionsBeforeKey = navigationActions.count();
        QTest::keyClick(&view, key, modifiers);
        return keyRecorder.events.isEmpty()
            && keyRecorder.pasteCount == 0
            && navigationActions.count() == actionsBeforeKey
            && bridge.viewerVisible()
            && viewer->property("activeFocus").toBool();
    };
    QVERIFY(verifyViewerCaptures(Qt::Key_Z));
    QCOMPARE(view.visibility(), QWindow::Windowed);
    QVERIFY(verifyViewerCaptures(Qt::Key_F));
    QTRY_COMPARE(view.visibility(), QWindow::FullScreen);
    QVERIFY(verifyViewerCaptures(Qt::Key_Slash));
    QVERIFY(verifyViewerCaptures(Qt::Key_BracketLeft));
    QVERIFY(verifyViewerCaptures(Qt::Key_BracketRight));
    QVERIFY(verifyViewerCaptures(Qt::Key_Return, Qt::AltModifier));
    QTRY_COMPARE(view.visibility(), QWindow::Windowed);
    QVERIFY(verifyViewerCaptures(Qt::Key_X));
    QVERIFY(verifyViewerCaptures(Qt::Key_5));
    QVERIFY(verifyViewerCaptures(Qt::Key_F11));
    QTRY_COMPARE(view.visibility(), QWindow::FullScreen);
    QVERIFY(verifyViewerCaptures(Qt::Key_F12, Qt::ShiftModifier));
    QVERIFY(verifyViewerCaptures(Qt::Key_D, Qt::ControlModifier));
    QVERIFY(verifyViewerCaptures(Qt::Key_F, Qt::ControlModifier));
    QTRY_COMPARE(view.visibility(), QWindow::Windowed);
    QVERIFY(verifyViewerCaptures(Qt::Key_Tab));
    QVERIFY(verifyViewerCaptures(Qt::Key_V, Qt::ControlModifier));

    // Standalone ViewerMode's panorama aliases stay local in the embedded
    // viewer. They may create/destroy the reusable spherical surface, but no
    // raw key or semantic panel action may reach f4.
    QVERIFY(!viewer->property("sphericViewerMode").toBool());
    QVERIFY(verifyViewerCaptures(Qt::Key_S));
    QTRY_VERIFY(viewer->property("sphericViewerMode").toBool());
    QVERIFY(verifyViewerCaptures(Qt::Key_P));
    QTRY_VERIFY(!viewer->property("sphericViewerMode").toBool());

    // Middle-click is ViewerMode's local fullscreen gesture. ViewerWheelArea
    // ignores mouse events so the original FlickableZoomable handler receives
    // this real pointer sequence; neither half is translated into a Go action.
    QVERIFY(activateViewerForKeyInput());
    keyRecorder.clear();
    const int actionsBeforeMiddleClick = navigationActions.count();
    QCOMPARE(view.visibility(), QWindow::Windowed);
    const QPoint viewerCenter(view.width() / 2, view.height() / 2);
    QTest::mouseClick(&view, Qt::MiddleButton, Qt::NoModifier, viewerCenter);
    QTRY_COMPARE(view.visibility(), QWindow::FullScreen);
    QCOMPARE(navigationActions.count(), actionsBeforeMiddleClick);
    QVERIFY(keyRecorder.events.isEmpty());
    QCOMPARE(keyRecorder.pasteCount, 0);
    QVERIFY(activateViewerForKeyInput());
    QTest::mouseClick(&view, Qt::MiddleButton, Qt::NoModifier, viewerCenter);
    QTRY_COMPARE(view.visibility(), QWindow::Windowed);
    QCOMPARE(navigationActions.count(), actionsBeforeMiddleClick);
    QVERIFY(keyRecorder.events.isEmpty());

    // Tilde switches to Gallery's remembered previous stable identity. The
    // only host-side effect is one revisioned cursor intent; the raw key is
    // never forwarded to the terminal/Go sink.
    QVERIFY(activateViewerForKeyInput());
    keyRecorder.clear();
    const int actionsBeforeTilde = navigationActions.count();
    QTest::keyClick(&view, Qt::Key_QuoteLeft);
    QTRY_COMPARE(navigationActions.count(), actionsBeforeTilde + 1);
    QTest::qWait(50);
    QCOMPARE(navigationActions.count(), actionsBeforeTilde + 1);
    QVERIFY(keyRecorder.events.isEmpty());
    QCOMPARE(keyRecorder.pasteCount, 0);
    const QVariantMap tildeAction =
        navigationActions.constLast().constFirst().toMap();
    QCOMPARE(tildeAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QCOMPARE(tildeAction.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:one"));
    QCOMPARE(tildeAction.value(QStringLiteral("index")).toInt(), 7);
    QCOMPARE(tildeAction.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(42));
    bridge.synchronizeScene(scene);

    // Selection is the other intentional semantic boundary: ViewerMode owns
    // Insert locally and emits a stable-ID batch intent instead of forwarding
    // the raw shortcut to Go.
    QVERIFY(activateViewerForKeyInput());
    keyRecorder.clear();
    const int actionsBeforeSelection = navigationActions.count();
    QTest::keyClick(&view, Qt::Key_Insert, Qt::ShiftModifier);
    QTRY_COMPARE(navigationActions.count(), actionsBeforeSelection + 1);
    QVERIFY(keyRecorder.events.isEmpty());
    QCOMPARE(keyRecorder.pasteCount, 0);
    const QVariantMap selectionAction =
        navigationActions.constLast().constFirst().toMap();
    QCOMPARE(selectionAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(selectionAction.value(QStringLiteral("mode")).toString(),
             QStringLiteral("add"));

    keyRecorder.clear();
    QVERIFY(activateViewerForKeyInput());
    QTest::keyClick(&view, Qt::Key_V, Qt::ControlModifier);
    QCOMPARE(keyRecorder.pasteCount, 0);
    QCOMPARE(keyRecorder.count(Qt::Key_V, true), 0);
    QVERIFY(keyRecorder.events.isEmpty());
    QVERIFY(bridge.viewerVisible());

    // Enter belongs to the viewer exactly like Escape. It starts the reverse
    // image-to-tile transition, keeps the Loader/session alive during that
    // animation, and never reaches Go where it would launch the file's system
    // association.
    QTRY_VERIFY(!viewer->property("transitioning").toBool());
    QVERIFY(activateViewerForKeyInput());
    keyRecorder.clear();
    const int actionsBeforeEnter = navigationActions.count();
    QSignalSpy closeCompleted(viewer, SIGNAL(closeCompleted()));
    QTest::keyPress(&view, Qt::Key_Return);
    QVERIFY(bridge.viewerVisible());
    QVERIFY(viewerLoader->property("item").value<QObject *>());
    QVERIFY(viewer->property("transitioning").toBool());
    QCOMPARE(keyRecorder.count(Qt::Key_Return, true), 0);
    QTest::keyRelease(&view, Qt::Key_Return);
    QCOMPARE(keyRecorder.count(Qt::Key_Return, false), 0);
    QCOMPARE(navigationActions.count(), actionsBeforeEnter);
    QTest::qWait(60);
    QVERIFY(bridge.viewerVisible());
    QVERIFY(viewerLoader->property("item").value<QObject *>());
    // GalleryQmlInteractionTest drives the real animation to completion. This
    // host test uses a software-rendered Loader whose animation clock can pause
    // when the macOS test window is occluded; complete the already-proven
    // second phase explicitly and verify f4 tears down only at that point.
    QVERIFY(QMetaObject::invokeMethod(viewer, "finishClose"));
    QTRY_COMPARE_WITH_TIMEOUT(closeCompleted.count(), 1, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(!bridge.viewerVisible(), 6000);
    QCOMPARE(navigationActions.count(), actionsBeforeEnter);
    QVERIFY(!viewerLoader->property("item").value<QObject *>());
    QTRY_VERIFY(panelHost->findChild<QObject *>(
                    QStringLiteral("embeddedGalleryPanel"))
                    ->property("activeFocus").toBool());

    // The closing key must not reach the panel after the viewer unloads.
    for (auto key : {Qt::Key_F3, Qt::Key_5, Qt::Key_Clear}) {
        bridge.requestOpen(0, QStringLiteral("left:one"), 7, true, 42);
        bridge.synchronizeScene(scene);
        QTRY_VERIFY(viewerLoader->property("item").value<QObject *>());
        viewerHost = viewerLoader->property("item").value<QObject *>();
        viewer = viewerHost->findChild<QObject *>(QStringLiteral("embeddedGalleryViewer"));
        QVERIFY(viewer);
        QVERIFY(activateViewerForKeyInput());
        keyRecorder.clear();
        const auto mods = key == Qt::Key_F3 ? Qt::NoModifier : Qt::KeypadModifier;
        QTest::keyPress(&view, key, mods);
        QTRY_VERIFY_WITH_TIMEOUT(!bridge.viewerVisible(), 1000);
        QTest::keyRelease(&view, key, mods);
        QCOMPARE(view.visibility(), QWindow::Windowed);
        QVERIFY(keyRecorder.events.isEmpty());
    }

    // Reopen to retain the existing overlay/Escape focus regression below.
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, true, 42);
    bridge.synchronizeScene(scene);
    QTRY_VERIFY(bridge.viewerVisible());
    QTRY_VERIFY(viewerLoader->property("item").value<QObject *>());
    viewerHost = viewerLoader->property("item").value<QObject *>();
    QVERIFY(viewerHost);
    viewer = viewerHost->findChild<QObject *>(
        QStringLiteral("embeddedGalleryViewer"));
    QVERIFY(viewer);
    QTRY_COMPARE(viewerHost->property("sourcePanel").value<QObject *>(), panelHost);
    QVERIFY(QMetaObject::invokeMethod(viewerHost, "forceActiveFocus"));
    QTRY_VERIFY(viewer->property("activeFocus").toBool());

    // A commander dialog/menu over the full-area viewer must take focus.
    // Escape and other keys then belong to that overlay, not the viewer that
    // remains loaded underneath it.
    QObject *commanderOverlay = rootObject->findChild<QObject *>(
        QStringLiteral("commanderOverlay"));
    QVERIFY(commanderOverlay);
    rootObject->setProperty("overlayVisible", true);
    viewerHost->setProperty("surfaceActive", false);
    QTRY_VERIFY(commanderOverlay->property("activeFocus").toBool());
    QVERIFY(!viewer->property("activeFocus").toBool());

    keyRecorder.clear();
    QTest::keyClick(&view, Qt::Key_D, Qt::ControlModifier);
    QCOMPARE(keyRecorder.count(Qt::Key_D, true), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_D, false), 1);
    QVERIFY(bridge.viewerVisible());
    QTRY_VERIFY(commanderOverlay->property("activeFocus").toBool());
    QTest::keyClick(&view, Qt::Key_Escape);
    QCOMPARE(rootObject->property("overlayEscapeCount").toInt(), 1);
    QCOMPARE(keyRecorder.count(Qt::Key_Escape, true), 0);
    QVERIFY(bridge.viewerVisible());

    rootObject->setProperty("overlayVisible", false);
    viewerHost->setProperty("surfaceActive", true);
    QVERIFY(activateViewerForKeyInput());

    keyRecorder.clear();
    QTest::keyPress(&view, Qt::Key_Escape);
    // Escape is Gallery's modal escape hatch: unlike Enter it intentionally
    // skips the thumbnail return animation and tears down the bridge-owned
    // surface as soon as the completion signal is delivered.
    QTRY_VERIFY_WITH_TIMEOUT(!bridge.viewerVisible(), 1000);
    QCOMPARE(keyRecorder.count(Qt::Key_Escape, true), 0);
    QTest::keyRelease(&view, Qt::Key_Escape);
    QCOMPARE(keyRecorder.count(Qt::Key_Escape, false), 0);
    QTRY_VERIFY_WITH_TIMEOUT(!bridge.viewerVisible(), 1000);
    QVERIFY(!viewerLoader->property("item").value<QObject *>());
    QCOMPARE(keyRecorder.count(Qt::Key_Escape, true), 0);
    QTRY_VERIFY_WITH_TIMEOUT(!viewerLoader->property("item").value<QObject *>(),
                             1000);
    QObject *panelObject = panelHost->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panelObject);
    QTRY_VERIFY(panelObject->property("activeFocus").toBool());

    delete rootObject;
}

void F4GalleryBridgeTests::bridgeShutdownStopsRuntimeDuringDecode()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString imagePath = directory.filePath(QStringLiteral("pending.png"));
    QImage image(2048, 2048, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(QStringLiteral("#4c8bf5")));
    QVERIFY(image.save(imagePath));
    const QFileInfo imageInfo(imagePath);

    QQmlEngine engine;
    ZoinGallery::GalleryRuntime *runtime = nullptr;
    QPointer<ZoinGallery::GallerySession> session;
    {
        F4GalleryBridge bridge(&engine);
        QVERIFY(bridge.available());
        runtime = engine.findChild<ZoinGallery::GalleryRuntime *>();
        QVERIFY(runtime);
        QCOMPARE(runtime->storageNamespace(), QStringLiteral("f4-qt-host"));

        QVariantMap scene = testScene();
        QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
        QVariantMap panel = shell.value(QStringLiteral("panels"))
                                .toList().constFirst().toMap();
        panel.insert(QStringLiteral("cursor"), 0);
        panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("pending"));
        panel.insert(QStringLiteral("entries"), QVariantList{
            QVariantMap{
                {QStringLiteral("entryId"), QStringLiteral("pending")},
                {QStringLiteral("index"), 0},
                {QStringLiteral("name"), imageInfo.fileName()},
                {QStringLiteral("localPath"), imagePath},
                {QStringLiteral("isImage"), true},
                {QStringLiteral("mtimeNs"),
                 imageInfo.lastModified().toMSecsSinceEpoch() * 1000000},
                {QStringLiteral("size"), imageInfo.size()},
            },
        });
        shell.insert(QStringLiteral("panels"), QVariantList{panel});
        scene.insert(QStringLiteral("shell"), shell);
        bridge.synchronizeScene(scene);

        session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
        QVERIFY(session);
        session->activateIndex(0);
        session->setViewerOpen(true);
        session->requestViewer(1920, 1080);
        // Leaving this scope tears down the session and runtime immediately,
        // including work which may still be queued in the shared decode pool.
    }

    QVERIFY(session.isNull());
    QVERIFY(!runtime->createExternalSession(QStringLiteral("after-shutdown")));
}

void F4GalleryBridgeTests::panelIdentityReplacementResetsSession()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    QVariantMap firstScene = testScene();
    QVariantMap shell = firstScene.value(QStringLiteral("shell")).toMap();
    QVariantMap left = shell.value(QStringLiteral("panels")).toList().constFirst().toMap();
    QVariantMap right = left;
    right.insert(QStringLiteral("id"), QStringLiteral("panel-right-b"));
    right.insert(QStringLiteral("side"), 1);
    right.insert(QStringLiteral("catalogRevision"), qulonglong(7));
    right.insert(QStringLiteral("selectionRevision"), qulonglong(3));
    right.insert(QStringLiteral("cursorEntryId"), QStringLiteral("right:one"));
    right.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("right:one")},
            {QStringLiteral("index"), 0},
            {QStringLiteral("name"), QStringLiteral("right.png")},
            {QStringLiteral("localPath"), QStringLiteral("/tmp/right.png")},
        },
    });
    shell.insert(QStringLiteral("panels"), QVariantList{left, right});
    firstScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(firstScene);

    auto *leftSession = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    auto *rightSession = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(1));
    QVERIFY(leftSession);
    QVERIFY(rightSession);
    QCOMPARE(leftSession->entryIdAt(0), QStringLiteral("left:one"));
    QCOMPARE(rightSession->entryIdAt(0), QStringLiteral("right:one"));

    // Simulate swapping the two FileSystemPanel objects. The incoming right
    // panel has a lower catalog revision than the former left panel, so a
    // side-only revision check would leave the stale left catalog installed.
    left.insert(QStringLiteral("side"), 1);
    right.insert(QStringLiteral("side"), 0);
    shell.insert(QStringLiteral("panels"), QVariantList{right, left});
    firstScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(firstScene);

    auto *swappedLeft = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    auto *swappedRight = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(1));
    QVERIFY(swappedLeft != leftSession);
    QVERIFY(swappedRight != rightSession);
    QCOMPARE(swappedLeft->catalogRevision(), qulonglong(7));
    QCOMPARE(swappedLeft->entryIdAt(0), QStringLiteral("right:one"));
    QCOMPARE(swappedRight->catalogRevision(), qulonglong(42));
    QCOMPARE(swappedRight->entryIdAt(0), QStringLiteral("left:one"));
    QSignalSpy leftReset(leftSession->model(), &QAbstractItemModel::modelReset);
    QSignalSpy rightReset(rightSession->model(), &QAbstractItemModel::modelReset);
    left.insert(QStringLiteral("side"), 0);
    right.insert(QStringLiteral("side"), 1);
    shell.insert(QStringLiteral("panels"), QVariantList{left, right});
    firstScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(firstScene);
    QCOMPARE(bridge.sessionForSide(0), static_cast<QObject *>(leftSession));
    QCOMPARE(bridge.sessionForSide(1), static_cast<QObject *>(rightSession));
    QCOMPARE(leftReset.count(), 0);
    QCOMPARE(rightReset.count(), 0);
    // A newer catalog for a retained identity still updates its model.
    left.insert("catalogRevision", qulonglong(43));
    QVariantList newerEntries = left.value("entries").toList();
    QVariantMap newerEntry = newerEntries[0].toMap();
    newerEntry.insert("entryId", "left:new");
    newerEntries[0] = newerEntry;
    left.insert("entries", newerEntries);
    shell.insert("panels", QVariantList{left, right});
    firstScene.insert("shell", shell);
    bridge.synchronizeScene(firstScene);
    QCOMPARE(leftSession->catalogRevision(), qulonglong(43));
    QCOMPARE(leftSession->entryIdAt(0), QStringLiteral("left:new"));

}

void F4GalleryBridgeTests::stableCatalogSkipsRebuildAndKeepsDynamicState()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    QVariantMap firstScene = testScene();
    QVariantMap shell = firstScene.value(QStringLiteral("shell")).toMap();
    QVariantMap left = shell.value(QStringLiteral("panels"))
                           .toList().constFirst().toMap();
    left.insert(QStringLiteral("sourceKind"), QStringLiteral("vfs"));
    left.insert(QStringLiteral("previewCapable"), false);
    left.insert(QStringLiteral("loading"), true);
    left.insert(QStringLiteral("catalogProvisional"), true);
    left.insert(QStringLiteral("galleryLayoutMode"),
                QStringLiteral("masonry"));
    left.insert(QStringLiteral("highlightRevision"), qulonglong(5));

    QVariantMap right = left;
    right.insert(QStringLiteral("id"), QStringLiteral("panel-right-stable"));
    right.insert(QStringLiteral("side"), 1);
    right.insert(QStringLiteral("active"), false);
    shell.insert(QStringLiteral("panels"), QVariantList{left, right});
    firstScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(firstScene);

    auto *leftSession = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    auto *rightSession = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(1));
    QVERIFY(leftSession);
    QVERIFY(rightSession);
    QVERIFY(!leftSession->catalogReady());
    QSignalSpy leftCatalogChanged(
        leftSession, &ZoinGallery::GallerySession::catalogRevisionChanged);
    QSignalSpy leftModelReset(leftSession->model(),
                              &QAbstractItemModel::modelReset);
    QSignalSpy leftModelDataChanged(leftSession->model(),
                                    &QAbstractItemModel::dataChanged);
    QSignalSpy leftCursorChanged(
        leftSession, &ZoinGallery::GallerySession::currentIndexChanged);
    QSignalSpy leftCatalogReadyChanged(
        leftSession, &ZoinGallery::GallerySession::catalogReadyChanged);
    QSignalSpy rightCatalogChanged(
        rightSession, &ZoinGallery::GallerySession::catalogRevisionChanged);
    QSignalSpy rightModelReset(rightSession->model(),
                               &QAbstractItemModel::modelReset);
    QSignalSpy rightModelDataChanged(rightSession->model(),
                                     &QAbstractItemModel::dataChanged);

    // A fresh phase can change loading, cursor and layout while retaining the
    // cached phase's authoritative catalog/appearance revisions. The active
    // session must accept those lightweight fields without normalizing or
    // applying the full entries payload again. The unchanged inactive panel
    // can be skipped altogether.
    QVariantMap freshLeft = left;
    freshLeft.insert(QStringLiteral("loading"), false);
    freshLeft.insert(QStringLiteral("catalogProvisional"), false);
    freshLeft.insert(QStringLiteral("galleryLayoutMode"),
                     QStringLiteral("details"));
    freshLeft.insert(QStringLiteral("cursor"), 9);
    freshLeft.insert(QStringLiteral("cursorEntryId"),
                     QStringLiteral("left:two"));
    QVariantMap freshRight = right;
    shell.insert(QStringLiteral("panels"),
                 QVariantList{freshLeft, freshRight});
    firstScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(firstScene);

    QCOMPARE(leftSession->catalogRevision(), qulonglong(42));
    QCOMPARE(leftSession->cursorEntryId(), QStringLiteral("left:two"));
    QCOMPARE(leftSession->currentIndex(), 1);
    QCOMPARE(leftCatalogChanged.size(), 0);
    QCOMPARE(leftModelReset.size(), 0);
    QCOMPARE(leftModelDataChanged.size(), 0);
    QCOMPARE(leftCursorChanged.size(), 1);
    QVERIFY(leftSession->catalogReady());
    QCOMPARE(leftCatalogReadyChanged.size(), 1);
    QCOMPARE(rightCatalogChanged.size(), 0);
    QCOMPARE(rightModelReset.size(), 0);
    QCOMPARE(rightModelDataChanged.size(), 0);

    // The inactive shortcut must not hide real work. A cursor change at the
    // same catalog revision still reaches its persistent session.
    freshRight.insert(QStringLiteral("cursor"), 9);
    freshRight.insert(QStringLiteral("cursorEntryId"),
                      QStringLiteral("left:two"));
    shell.insert(QStringLiteral("panels"),
                 QVariantList{freshLeft, freshRight});
    firstScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(firstScene);
    QCOMPARE(rightSession->cursorEntryId(), QStringLiteral("left:two"));
    QCOMPARE(rightSession->currentIndex(), 1);
    QCOMPARE(rightCatalogChanged.size(), 0);
    QCOMPARE(rightModelReset.size(), 0);
}

void F4GalleryBridgeTests::coldProvisionalCatalogKeepsPreviousPanelVisible_data()
{
    QTest::addColumn<QString>("sourceKind");
    QTest::addColumn<QString>("sourcePath");
    QTest::addColumn<QString>("destinationPath");
    QTest::addColumn<bool>("defer");
    QTest::newRow("local") << QStringLiteral("local") << QStringLiteral("/tmp")
                            << QStringLiteral("/tmp/cold-child") << true;
    QTest::newRow("network") << QStringLiteral("vfs") << QStringLiteral("network://office/P$")
                              << QStringLiteral("network://office/P$/cold-child") << true;
    QTest::newRow("share") << QStringLiteral("vfs") << QStringLiteral("network://office")
                            << QStringLiteral("network://office/P$") << true;
    QTest::newRow("smb") << QStringLiteral("vfs") << QStringLiteral("smb://office/docs/sub")
                          << QStringLiteral("smb://office/docs") << true;
    QTest::newRow("different-server") << QStringLiteral("vfs") << QStringLiteral("network://office/docs")
                                      << QStringLiteral("network://office2/docs") << false;
}

void F4GalleryBridgeTests::coldProvisionalCatalogKeepsPreviousPanelVisible()
{
    QFETCH(QString, sourceKind);
    QFETCH(QString, sourcePath);
    QFETCH(QString, destinationPath);
    QFETCH(bool, defer);
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    QVariantMap provisionalScene = testScene();
    QVariantMap shell = provisionalScene.value(QStringLiteral("shell")).toMap();
    QVariantList panels = shell.value(QStringLiteral("panels")).toList();
    QVariantMap left = panels.constFirst().toMap();
    left.insert(QStringLiteral("sourceKind"), sourceKind);
    left.insert(QStringLiteral("path"), sourcePath);
    panels[0] = left;
    shell.insert(QStringLiteral("panels"), panels);
    provisionalScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(provisionalScene);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    const QString previousPath = session->currentPath();
    const qulonglong previousRevision = session->catalogRevision();
    const int previousCount = session->model()->rowCount();
    QVERIFY(previousCount > 1);

    left.insert(QStringLiteral("path"), destinationPath);
    left.insert(QStringLiteral("catalogRevision"), previousRevision + 1);
    left.insert(QStringLiteral("catalogProvisional"), true);
    left.insert(QStringLiteral("loading"), true);
    left.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{{QStringLiteral("entryId"), QStringLiteral("cold:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true}},
    });
    panels[0] = left;
    shell.insert(QStringLiteral("panels"), panels);
    provisionalScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(provisionalScene);

    // Retain the populated model during a cold read, but never carry the
    // previous server's contents across connections.
    QCOMPARE(session->currentPath(), defer ? previousPath : destinationPath);
    QCOMPARE(session->catalogRevision(), defer ? previousRevision : previousRevision + 1);
    QCOMPARE(session->model()->rowCount(), defer ? previousCount : 1);
    QCOMPARE(session->catalogReady(), defer);

    const qulonglong finalRevision = session->catalogRevision() + 1;
    left.insert(QStringLiteral("catalogRevision"), finalRevision);
    left.insert(QStringLiteral("catalogProvisional"), false);
    left.insert(QStringLiteral("loading"), false);
    left.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{{QStringLiteral("entryId"), QStringLiteral("cold:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true}},
        QVariantMap{{QStringLiteral("entryId"), QStringLiteral("cold:file")},
                    {QStringLiteral("index"), 1},
                    {QStringLiteral("name"), QStringLiteral("file.txt")}},
    });
    left.insert(QStringLiteral("cursor"), 1);
    left.insert(QStringLiteral("cursorEntryId"), QStringLiteral("cold:file"));
    panels[0] = left;
    shell.insert(QStringLiteral("panels"), panels);
    provisionalScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(provisionalScene);

    QCOMPARE(session->currentPath(), destinationPath);
    QCOMPARE(session->catalogRevision(), finalRevision);
    QCOMPARE(session->model()->rowCount(), 2);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("cold:file"));
    QVERIFY(session->catalogReady());
}

void F4GalleryBridgeTests::localProvisionalPreviewReplacesSourceImmediately()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);

    QVariantMap previewScene = testScene();
    QVariantMap shell = previewScene.value(QStringLiteral("shell")).toMap();
    QVariantList panels = shell.value(QStringLiteral("panels")).toList();
    QVariantMap left = panels.constFirst().toMap();
    left.insert(QStringLiteral("path"),
                QStringLiteral("C:/Windows/WinSxS"));
    left.insert(QStringLiteral("sourceKind"), QStringLiteral("local"));
    left.insert(QStringLiteral("previewCapable"), true);
    left.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    left.insert(QStringLiteral("catalogProvisional"), true);
    left.insert(QStringLiteral("loading"), true);
    left.insert(QStringLiteral("cursor"), 0);
    left.insert(QStringLiteral("cursorEntryId"),
                QStringLiteral("preview:up"));
    left.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("preview:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true}},
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("preview:first")},
                    {QStringLiteral("index"), 1},
                    {QStringLiteral("name"), QStringLiteral("amd64_first")},
                    {QStringLiteral("isDir"), true}},
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("preview:second")},
                    {QStringLiteral("index"), 2},
                    {QStringLiteral("name"), QStringLiteral("amd64_second")},
                    {QStringLiteral("isDir"), true}},
    });
    panels[0] = left;
    shell.insert(QStringLiteral("panels"), panels);
    previewScene.insert(QStringLiteral("shell"), shell);

    bridge.synchronizeScene(previewScene);

    QCOMPARE(session->currentPath(), QStringLiteral("C:/Windows/WinSxS"));
    QCOMPARE(session->catalogRevision(), qulonglong(43));
    QCOMPARE(session->model()->rowCount(), 3);
    QCOMPARE(session->entryIdAt(1), QStringLiteral("preview:first"));
    // Readiness means that viewport placement and input may use this paintable
    // window. catalogProvisional remains the independent finality signal.
    QVERIFY(session->catalogReady());
}

void F4GalleryBridgeTests::sparseFinalWaitsForProvisionalPreviewFrame()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);

    QVariantMap scene = testScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantList panels = shell.value(QStringLiteral("panels")).toList();
    QVariantMap preview = panels.constFirst().toMap();
    const QVariantList entries = {
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("winsxs:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true}},
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("winsxs:first")},
                    {QStringLiteral("index"), 1},
                    {QStringLiteral("name"), QStringLiteral("amd64_first")},
                    {QStringLiteral("isDir"), true}},
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("winsxs:second")},
                    {QStringLiteral("index"), 2},
                    {QStringLiteral("name"), QStringLiteral("amd64_second")},
                    {QStringLiteral("isDir"), true}},
    };
    preview.insert(QStringLiteral("path"),
                   QStringLiteral("C:/Windows/WinSxS"));
    preview.insert(QStringLiteral("sourceKind"), QStringLiteral("local"));
    preview.insert(QStringLiteral("previewCapable"), true);
    preview.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    preview.insert(QStringLiteral("catalogProvisional"), true);
    preview.insert(QStringLiteral("loading"), false);
    preview.insert(QStringLiteral("metadataDeferred"), true);
    preview.insert(QStringLiteral("metadataRevision"), qulonglong(43));
    preview.insert(QStringLiteral("catalogRowsDeferred"), true);
    preview.insert(QStringLiteral("totalCount"), entries.size());
    preview.insert(QStringLiteral("cursor"), 0);
    preview.insert(QStringLiteral("cursorEntryId"),
                   QStringLiteral("winsxs:up"));
    preview.insert(QStringLiteral("entries"), entries);
    panels[0] = preview;
    shell.insert(QStringLiteral("panels"), panels);
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);

    QCOMPARE(session->catalogRevision(), qulonglong(43));
    QCOMPARE(session->model()->rowCount(), entries.size());
    QVERIFY(session->catalogReady());
    const qulonglong requiredFrame =
        bridge.m_panelSessions.catalog(0)
            .provisionalFrameRequiredRenderSyncSerial;
    QVERIFY(requiredFrame > 0);

    QSignalSpy modelReset(session->model(), &QAbstractItemModel::modelReset);
    QSignalSpy inserted(session->model(), &QAbstractItemModel::rowsInserted);
    QVariantMap finalPanel = preview;
    QVariantList finalEntries = entries;
    finalEntries.push_back(QVariantMap{
        {QStringLiteral("entryId"), QStringLiteral("winsxs:third")},
        {QStringLiteral("index"), 3},
        {QStringLiteral("name"), QStringLiteral("amd64_third")},
        {QStringLiteral("isDir"), true},
    });
    finalPanel.insert(QStringLiteral("entries"), finalEntries);
    finalPanel.insert(QStringLiteral("catalogRevision"), qulonglong(44));
    finalPanel.insert(QStringLiteral("catalogProvisional"), false);
    finalPanel.insert(QStringLiteral("metadataRevision"), qulonglong(44));
    finalPanel.insert(QStringLiteral("totalCount"), 30'000);
    bridge.synchronizePanelCatalog(finalPanel);

    // The complete scan may win the CPU race, but it must not replace the
    // tiny paintable model before that model has produced one frame. Only the
    // bounded protocol page is retained during this handoff.
    QCOMPARE(session->catalogRevision(), qulonglong(43));
    QCOMPARE(session->model()->rowCount(), entries.size());
    QCOMPARE(modelReset.size(), 0);
    QCOMPARE(inserted.size(), 0);
    QVERIFY(bridge.m_deferredCatalogFinalizations[0].active);
    QCOMPARE(bridge.effectiveCatalogRevision(0, qulonglong(43)),
             qulonglong(44));

    bridge.notifyFrameSwapped(requiredFrame);
    QTRY_COMPARE(session->catalogRevision(), qulonglong(44));
    QTRY_COMPARE(session->model()->rowCount(), 30'000);
    // The gallery extends the painted prefix in place when paging begins.
    QCOMPARE(modelReset.size(), 0);
    QCOMPARE(inserted.size(), 1);
    QCOMPARE(inserted.first().at(1).toInt(), entries.size());
    QCOMPARE(inserted.first().at(2).toInt(), 29'999);
    QCOMPARE(session->entryIdAt(1), QStringLiteral("winsxs:first"));
    QVERIFY(!bridge.m_deferredCatalogFinalizations[0].active);
    QCOMPARE(bridge.m_panelSessions.catalog(0)
                 .provisionalFrameRequiredRenderSyncSerial,
             qulonglong(0));
}

void F4GalleryBridgeTests::inFlightDirectoryOpenDefersSupersededSourceFinal()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());

    QVariantMap preview = testScene().value(QStringLiteral("shell"))
                              .toMap().value(QStringLiteral("panels"))
                              .toList().constFirst().toMap();
    const QVariantList entries = {
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("winsxs:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true},
                    {QStringLiteral("isUp"), true}},
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("winsxs:first")},
                    {QStringLiteral("index"), 1},
                    {QStringLiteral("name"), QStringLiteral("amd64_first")},
                    {QStringLiteral("isDir"), true}},
    };
    preview.insert(QStringLiteral("path"),
                   QStringLiteral("C:/Windows/WinSxS"));
    preview.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    preview.insert(QStringLiteral("catalogProvisional"), true);
    preview.insert(QStringLiteral("loading"), false);
    preview.insert(QStringLiteral("metadataDeferred"), true);
    preview.insert(QStringLiteral("metadataRevision"), qulonglong(43));
    preview.insert(QStringLiteral("catalogRowsDeferred"), true);
    preview.insert(QStringLiteral("totalCount"), entries.size());
    preview.insert(QStringLiteral("cursor"), 0);
    preview.insert(QStringLiteral("cursorEntryId"),
                   QStringLiteral("winsxs:up"));
    preview.insert(QStringLiteral("entries"), entries);
    bridge.synchronizePanelCatalog(preview);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->catalogRevision(), qulonglong(43));
    QCOMPARE(session->model()->rowCount(), 2);

    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    bridge.requestOpen(0, QStringLiteral("winsxs:up"), 0, false,
                       qulonglong(43), false);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.constFirst().constFirst().toMap()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.open"));
    QVERIFY(bridge.m_inFlightPanelOpen.active);
    QVERIFY(bridge.m_inFlightPanelOpen.expectsPathChange);

    QVariantMap obsoleteFinal = preview;
    QVariantList finalEntries = entries;
    finalEntries.push_back(QVariantMap{
        {QStringLiteral("entryId"), QStringLiteral("winsxs:second")},
        {QStringLiteral("index"), 2},
        {QStringLiteral("name"), QStringLiteral("amd64_second")},
        {QStringLiteral("isDir"), true},
    });
    obsoleteFinal.insert(QStringLiteral("entries"), finalEntries);
    obsoleteFinal.insert(QStringLiteral("catalogRevision"), qulonglong(44));
    obsoleteFinal.insert(QStringLiteral("catalogProvisional"), false);
    obsoleteFinal.insert(QStringLiteral("metadataRevision"), qulonglong(44));
    obsoleteFinal.insert(QStringLiteral("totalCount"), 30'000);
    bridge.synchronizePanelCatalog(obsoleteFinal);

    QCOMPARE(session->currentPath(), QStringLiteral("C:/Windows/WinSxS"));
    QCOMPARE(session->catalogRevision(), qulonglong(43));
    QCOMPARE(session->model()->rowCount(), 2);
    QVERIFY(!bridge.m_inFlightPanelOpen.deferredSourcePanel.isEmpty());

    QVariantMap destination = testScene().value(QStringLiteral("shell"))
                                  .toMap().value(QStringLiteral("panels"))
                                  .toList().constFirst().toMap();
    destination.insert(QStringLiteral("path"), QStringLiteral("C:/Windows"));
    destination.insert(QStringLiteral("catalogRevision"), qulonglong(45));
    destination.insert(QStringLiteral("catalogProvisional"), false);
    destination.insert(QStringLiteral("loading"), false);
    destination.insert(QStringLiteral("metadataDeferred"), false);
    destination.insert(QStringLiteral("catalogRowsDeferred"), false);
    destination.remove(QStringLiteral("totalCount"));
    bridge.synchronizePanelCatalog(destination);

    QCOMPARE(session->currentPath(), QStringLiteral("C:/Windows"));
    QCOMPARE(session->catalogRevision(), qulonglong(45));
    QCOMPARE(session->model()->rowCount(), 2);
    QVERIFY(!bridge.m_inFlightPanelOpen.active);
}

void F4GalleryBridgeTests::compactFinalStateCommitsDeferredProvisionalCatalog_data()
{
    QTest::addColumn<QString>("sourcePath");
    QTest::addColumn<QString>("destinationPath");
    QTest::addColumn<bool>("defer");
    QTest::newRow("cold-local-deferred") << QStringLiteral("/tmp")
        << QStringLiteral("/tmp/cold-destination") << true;
    QTest::newRow("vfs-placeholder-immediate") << QStringLiteral("/tmp")
        << QStringLiteral("CloudFox:/$") << false;
    QTest::newRow("empty-network-directory") << QStringLiteral("network://office/docs")
        << QStringLiteral("network://office/docs/empty") << true;
}

void F4GalleryBridgeTests::compactFinalStateCommitsDeferredProvisionalCatalog()
{
    QFETCH(QString, sourcePath);
    QFETCH(QString, destinationPath);
    QFETCH(bool, defer);
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    QVariantMap provisional = testScene().value(QStringLiteral("shell"))
                                  .toMap().value(QStringLiteral("panels"))
                                  .toList().constFirst().toMap();
    provisional.insert(QStringLiteral("path"), sourcePath);
    provisional.insert(QStringLiteral("sourceKind"), sourcePath.startsWith(u'/')
                       ? QStringLiteral("local") : QStringLiteral("vfs"));
    bridge.synchronizePanelCatalog(provisional);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->currentPath(), sourcePath);
    QCOMPARE(session->catalogRevision(), qulonglong(42));
    QCOMPARE(session->model()->rowCount(), 2);

    provisional.insert(QStringLiteral("path"),
                       destinationPath);
    provisional.insert(QStringLiteral("sourceKind"), destinationPath.startsWith(u'/')
                       ? QStringLiteral("local") : QStringLiteral("vfs"));
    const QString entryId = defer ? QStringLiteral("destination:up") : QStringLiteral("cloudfox:add");
    provisional.insert(QStringLiteral("previewCapable"), false);
    provisional.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    provisional.insert(QStringLiteral("loading"), true);
    provisional.insert(QStringLiteral("catalogProvisional"), true);
    provisional.insert(QStringLiteral("cursor"), 0);
    provisional.insert(QStringLiteral("cursorEntryId"), entryId);
    provisional.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{
            {QStringLiteral("entryId"), entryId},
            {QStringLiteral("index"), 0},
            {QStringLiteral("name"), defer ? QStringLiteral("..") : QStringLiteral("<Add connection>")},
            {QStringLiteral("isDir"), defer},
            {QStringLiteral("isImage"), false},
            {QStringLiteral("selected"), false},
        },
    });
    bridge.synchronizePanelCatalog(provisional);

    if (!defer) {
        QCOMPARE(session->currentPath(), destinationPath);
        QCOMPARE(session->catalogRevision(), qulonglong(43));
        QCOMPARE(session->model()->rowCount(), 1);
    } else {
        QCOMPARE(session->currentPath(), sourcePath);
        QCOMPARE(session->catalogRevision(), qulonglong(42));
        QCOMPARE(session->model()->rowCount(), 2);
    }

    QVariantMap finalState = provisional;
    finalState.remove(QStringLiteral("entries"));
    finalState.remove(QStringLiteral("selectionRevision"));
    finalState.insert(QStringLiteral("loading"), false);
    finalState.insert(QStringLiteral("catalogProvisional"), false);
    bridge.synchronizePanelState(QVariantMap{
        {QStringLiteral("op"), QStringLiteral("state_update")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panelId"), QStringLiteral("panel-left-a")},
        {QStringLiteral("catalogRevision"), qulonglong(43)},
        {QStringLiteral("panel"), finalState},
    });

    QCOMPARE(session->currentPath(), destinationPath);
    QCOMPARE(session->catalogRevision(), qulonglong(43));
    QCOMPARE(session->model()->rowCount(), 1);
    QCOMPARE(session->entryIdAt(0), entryId);
    QVERIFY(session->catalogReady());
}

void F4GalleryBridgeTests::viewerWaitsForAuthoritativeCursor()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // If the stable cursor is already authoritative, opening must be
    // immediate. The Go renderer suppresses an identical follow-up scene, so
    // waiting for a redundant panel.cursor acknowledgement would leave Enter
    // and double-click pending forever.
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, true, 42);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
    QCOMPARE(actions.size(), 0);
    bridge.closeViewer();

    bridge.requestOpen(0, QStringLiteral("left:two"), 9, true, 42);

    QVERIFY(!bridge.viewerVisible());
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.constFirst().constFirst().toMap()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));

    // A newer catalog means Go rejected the revision against which the open
    // was requested. The bridge retries the same stable identity against the
    // authoritative revision without opening a speculative image.
    QVariantMap rejectedScene = testScene();
    QVariantMap shell = rejectedScene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    rejectedScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(rejectedScene);
    QVERIFY(!bridge.viewerVisible());
    QCOMPARE(actions.size(), 2);
    const QVariantMap retry = actions.constLast().constFirst().toMap();
    QCOMPARE(retry.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QCOMPARE(retry.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(retry.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(43));

    // The retried action opens only after Go confirms that exact stable ID.
    panel.insert(QStringLiteral("cursor"), 9);
    panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("left:two"));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    rejectedScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(rejectedScene);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
    QCOMPARE(bridge.viewerSession(), bridge.sessionForSide(0));
    // This panel was already active; opening the viewer must not emit a
    // redundant activation after cursor confirmation.
    QCOMPARE(actions.size(), 2);

    bridge.closeViewer();
    QVERIFY(!bridge.viewerVisible());
}

void F4GalleryBridgeTests::inactivePanelImageOpenWaitsForActiveAndCursor()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    QVariantMap scene = testScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("active"), false);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);

    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    bridge.requestOpen(0, QStringLiteral("left:two"), 9, true, 42);

    QVERIFY(!bridge.viewerVisible());
    QCOMPARE(actions.size(), 1);
    const QVariantMap cursorAction = actions.constFirst().constFirst().toMap();
    QCOMPARE(cursorAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QVERIFY(cursorAction.value(QStringLiteral("activate")).toBool());

    // Cursor acknowledgement can precede activation acknowledgement. Keep
    // the viewer intent, but do not expose a viewer owned by an inactive side.
    panel.insert(QStringLiteral("cursor"), 9);
    panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("left:two"));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);
    QVERIFY(!bridge.viewerVisible());
    QCOMPARE(actions.size(), 1);

    // The same stable cursor becomes viewable when Go's tiny revisioned
    // activation acknowledgement arrives; neither catalog is synchronized.
    bridge.synchronizePanelActivation(0, 1);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
    QCOMPARE(bridge.viewerSession(), bridge.sessionForSide(0));
    QCOMPARE(actions.size(), 1);

    // Duplicate/stale activation delivery cannot roll the bridge state back.
    bridge.synchronizePanelActivation(1, 1);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
}

void F4GalleryBridgeTests::deferredSystemCatalogSharesGenericFileAndFolderIcons()
{
    QVariantMap scene = testScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    QVariantList entries = panel.value(QStringLiteral("entries")).toList();
    for (QVariant &entryValue : entries) {
        QVariantMap entry = entryValue.toMap();
        entry.remove(QStringLiteral("localPath"));
        entryValue = entry;
    }
    entries.push_back(QVariantMap{
        {QStringLiteral("entryId"), QStringLiteral("left:folder")},
        {QStringLiteral("index"), 10},
        {QStringLiteral("name"), QStringLiteral("folder")},
        {QStringLiteral("isDir"), true},
    });
    panel.insert(QStringLiteral("entries"), entries);
    panel.insert(QStringLiteral("metadataDeferred"), true);
    panel.insert(QStringLiteral("metadataRevision"), qulonglong(1));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);

    QQmlEngine engine;
    F4IconSet icons(QStringLiteral("bridge-generic-icons"));
    icons.setIconSet(F4IconSet::System);
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    bridge.synchronizeScene(scene);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    const int imageFileRole = session->model()->roleNames().key(
        QByteArrayLiteral("imageFileRole"), -1);
    QVERIFY(imageFileRole >= 0);
    const auto iconUrlAt = [session, imageFileRole](int row) -> QUrl {
        QObject *item = session->model()->data(
            session->model()->index(row, 0), imageFileRole).value<QObject *>();
        return item ? QUrl(item->property("iconPath").toString()) : QUrl();
    };

    const QUrl firstFile = iconUrlAt(0);
    const QUrl secondFile = iconUrlAt(1);
    const QUrl folder = iconUrlAt(2);
    QVERIFY(firstFile.isValid());
    QVERIFY(secondFile.isValid());
    QVERIFY(folder.isValid());
    QCOMPARE(firstFile, secondFile);
    QCOMPARE(firstFile.scheme(), QStringLiteral("image"));
    QCOMPARE(firstFile.host(), QStringLiteral("bridge-generic-icons"));
    QVERIFY(firstFile.path().startsWith(QStringLiteral("/file/")));
    const QUrlQuery fileQuery(firstFile);
    QCOMPARE(fileQuery.queryItemValue(QStringLiteral("name")),
             QStringLiteral("-"));
    QCOMPARE(fileQuery.queryItemValue(QStringLiteral("dir")),
             QStringLiteral("0"));
    QVERIFY(!fileQuery.hasQueryItem(QStringLiteral("version")));

    const QUrlQuery folderQuery(folder);
    QCOMPARE(folder.scheme(), QStringLiteral("image"));
    QCOMPARE(folder.path(), firstFile.path());
    QCOMPARE(folderQuery.queryItemValue(QStringLiteral("name")),
             QStringLiteral("-"));
    QCOMPARE(folderQuery.queryItemValue(QStringLiteral("dir")),
             QStringLiteral("1"));
}

void F4GalleryBridgeTests::unchangedCatalogRequestsFrameBeforeMetadata()
{
    QQmlEngine engine;
    F4IconSet icons(QStringLiteral("unchanged-catalog-frame"));
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    QQuickWindow window;
    window.resize(320, 240);
    connect(&window, &QQuickWindow::afterSynchronizing,
            &bridge, &F4GalleryBridge::notifyRenderSynchronized, Qt::DirectConnection);
    connect(&window, &QQuickWindow::frameSwapped,
            &bridge, &F4GalleryBridge::captureFrameSwapped, Qt::DirectConnection);
    // The window's pixels stay identical while catalog revisions advance.
    // A frame gate must request its own frame instead of awaiting UI damage.
    connect(&bridge, &F4GalleryBridge::renderFrameRequested, &window, &QQuickWindow::update, Qt::QueuedConnection);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(30);
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    for (qulonglong revision = 1; revision <= 4; ++revision) {
        const QVariantMap panel = deferredPanel(
            QStringLiteral("unchanged"), 0, true, 32, revision, revision);
        bridge.synchronizePanelCatalog(panel);
        bridge.reportMetadataVisibleRange(0, 0, 31, revision);
        const int before = requests.size();
        QTRY_VERIFY_WITH_TIMEOUT(requests.size() > before, 500);
        const QVariantMap request = requests.constLast().at(0).toMap();
        QCOMPARE(request.value(QStringLiteral("catalogRevision")).toULongLong(), revision);
        QCOMPARE(request.value(QStringLiteral("limit")).toInt(), 32);
        // An old request may be rejected after this new catalog was committed.
        if (revision > 1) {
            QVariantMap stale = request;
            stale.insert(QStringLiteral("type"), QStringLiteral("panel_catalog_metadata_rejected"));
            stale.insert(QStringLiteral("catalogRevision"), revision - 1);
            bridge.handlePanelCatalogMetadataMessage(stale);
        }
        bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(request, 32, 111));
        auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
        QVERIFY(session);
        const int snapshotRole = session->model()->roleNames().key(QByteArrayLiteral("visualSnapshot"));
        QCOMPARE(session->model()->data(session->model()->index(31, 0), snapshotRole)
            .toMap().value("displayFields").toMap().value("sizeText").toString(), QString("4127 B"));
    }
}

void F4GalleryBridgeTests::deferredMetadataIsFrameGatedRevisionedAndChunked()
{
    constexpr int ActiveCount = 120;
    const QVariantMap inactivePanel = deferredPanel(
        QStringLiteral("panel-left-metadata"), 0, false, 1, 51, 71);
    const QVariantMap activePanel = deferredPanel(
        QStringLiteral("panel-right-metadata"), 1, true,
        ActiveCount, 52, 72);
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"),
              QVariantList{inactivePanel, activePanel}},
         }},
    };

    QQmlEngine engine;
    F4IconSet icons(QStringLiteral("metadata-test-icons"));
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    QVERIFY(bridge.available());
    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(scene);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(1));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), ActiveCount);
    // The instant catalog does no filesystem-path work; the authoritative
    // local path arrives only in the auxiliary metadata stream.
    QVERIFY(session->localPathAt(0).isEmpty());
    QSignalSpy resetSpy(session->model(), &QAbstractItemModel::modelReset);
    QCOMPARE(requests.size(), 0);

    // Repeated identical semantic scenes cannot bypass the first-frame gate.
    bridge.synchronizeScene(scene);
    QCOMPARE(requests.size(), 0);
    // A stale frame that was already synchronized before the base catalog
    // arrived must not start auxiliary metadata.
    bridge.notifyFrameSwapped(0);
    QCOMPARE(requests.size(), 0);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QCOMPARE(requests.size(), 1);
    QVariantMap request = requests.constFirst().constFirst().toMap();
    QCOMPARE(request.size(), 6);
    QCOMPARE(request.value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-right-metadata"));
    QCOMPARE(request.value(QStringLiteral("offset")).toInt(), 0);
    QCOMPARE(request.value(QStringLiteral("limit")).toInt(), 8);

    // A stale reply is an atomic no-op and does not release the in-flight
    // request slot; the exact response can still complete that transaction.
    QVariantMap stale = deferredMetadataResponse(
        request, ActiveCount, 91);
    stale.insert(QStringLiteral("metadataRevision"), qulonglong(999));
    bridge.handlePanelCatalogMetadataMessage(stale);
    QVERIFY(session->localPathAt(0).isEmpty());
    QCOMPARE(requests.size(), 1);

    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        request, ActiveCount, 91));
    QCOMPARE(resetSpy.size(), 0);
    QCOMPARE(session->localPathAt(0),
             QStringLiteral("D:/resolved/panel-right-metadata/item-0.txt"));
    QCOMPARE(session->highlightStyleAt(0).value(
                 QStringLiteral("marker")).toString(),
             QStringLiteral("*"));
    // A response cannot immediately chain another chunk ahead of input.
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), 1);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QTRY_COMPARE(requests.size(), 2);
    request = requests.constLast().constFirst().toMap();
    QCOMPARE(request.value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-right-metadata"));
    QCOMPARE(request.value(QStringLiteral("offset")).toInt(), 8);

    // The bridge may fill the bounded cursor/viewport window, but it must not
    // crawl the remaining catalog in the background.  The default cursor
    // window is four eight-row chunks.
    constexpr int InitialVisibleEnd = 32;
    qulonglong frameSerial = 2;
    while (request.value(QStringLiteral("offset")).toInt()
           + request.value(QStringLiteral("limit")).toInt()
           < InitialVisibleEnd) {
        const int requestCountBeforeResponse = requests.size();
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
            request, ActiveCount, 91));
        QCOMPARE(requests.size(), requestCountBeforeResponse);
        bridge.notifyRenderSynchronized();
        bridge.notifyFrameSwapped(++frameSerial);
        QTRY_COMPARE(requests.size(), requestCountBeforeResponse + 1);
        request = requests.constLast().constFirst().toMap();
    }
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        request, ActiveCount, 91));
    QCOMPARE(resetSpy.size(), 0);
    QCOMPARE(session->localPathAt(31), QStringLiteral(
        "D:/resolved/panel-right-metadata/item-31.txt"));
    QVERIFY(session->localPathAt(32).isEmpty());
    QVERIFY(session->localPathAt(119).isEmpty());

    // Once the active panel has no pending metadata in its visible window,
    // the inactive panel may consume the single global request slot.  This
    // does not make the active side's offscreen rows eligible.
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(++frameSerial);
    constexpr int ActiveVisibleRequestCount = InitialVisibleEnd / 8;
    QTRY_COMPARE(requests.size(), ActiveVisibleRequestCount + 1);
    const QVariantMap inactiveRequest = requests.constLast()
                                            .constFirst().toMap();
    QCOMPARE(inactiveRequest.value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-left-metadata"));
    QVariantMap rejected = inactiveRequest;
    rejected.insert(QStringLiteral("type"),
                    QStringLiteral("panel_catalog_metadata_rejected"));
    rejected.remove(QStringLiteral("limit"));
    bridge.handlePanelCatalogMetadataMessage(rejected);
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), ActiveVisibleRequestCount + 1);

    // Go continues to advertise metadataDeferred in identical full scenes.
    // Already-resolved visible ranges remain terminal, while unresolved
    // offscreen rows stay dormant; the base catalog is neither re-applied nor
    // reset.
    bridge.synchronizeScene(scene);
    bridge.notifyFrameSwapped(1);
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), ActiveVisibleRequestCount + 1);
    QCOMPARE(resetSpy.size(), 0);
}

void F4GalleryBridgeTests::deferredDirectorySizesPreserveAuthoritativeText()
{
    const QList<qint64> sizes{1234, 1000000000LL, 1000000000000LL,
                             1000000000000000LL};
    const QStringList exactText{QStringLiteral("1 234"),
                               QStringLiteral("976 562 K"),
                               QStringLiteral("953 674 M"),
                               QStringLiteral("931 322 G")};
    QVariantMap panel = deferredPanel(
        QStringLiteral("panel-directory-sizes"), 0, true, sizes.size(), 51, 71);
    QVariantList baseEntries = panel.value(QStringLiteral("entries")).toList();
    for (int row = 0; row < baseEntries.size(); ++row) {
        QVariantMap entry = baseEntries.at(row).toMap();
        entry.insert(QStringLiteral("isDir"), true);
        entry.insert(QStringLiteral("size"), sizes.at(row));
        entry.insert(QStringLiteral("sizeText"), QStringLiteral("~") + exactText.at(row));
        entry.insert(QStringLiteral("sizeCalculated"), true);
        baseEntries[row] = entry;
    }
    panel.insert(QStringLiteral("entries"), baseEntries);
    const auto sceneFor = [](const QVariantMap &value) {
        return QVariantMap{
            {QStringLiteral("schema"), QStringLiteral("app")},
            {QStringLiteral("shell"), QVariantMap{
                 {QStringLiteral("panels"), QVariantList{value}},
             }},
        };
    };
    const auto responseFor = [&](const QVariantMap &request, bool approximate) {
        QVariantMap response = deferredMetadataResponse(request, sizes.size(), 91);
        QVariantList entries = response.value(QStringLiteral("entries")).toList();
        for (int row = 0; row < entries.size(); ++row) {
            QVariantMap entry = entries.at(row).toMap();
            entry.insert(QStringLiteral("size"), sizes.at(row));
            entry.insert(QStringLiteral("sizeText"),
                         (approximate ? QStringLiteral("~") : QString())
                             + exactText.at(row));
            entries[row] = entry;
        }
        response.insert(QStringLiteral("entries"), entries);
        return response;
    };

    QQmlEngine engine;
    F4IconSet icons(QStringLiteral("directory-size-test-icons"));
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    QVERIFY(bridge.available());
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(sceneFor(panel));
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    const int snapshotRole = session->model()->roleNames().key(
        QByteArrayLiteral("visualSnapshot"), -1);
    QVERIFY(snapshotRole >= 0);
    const auto displayedSize = [&](int row) {
        return session->model()->data(session->model()->index(row, 0), snapshotRole)
            .toMap().value(QStringLiteral("displayFields")).toMap()
            .value(QStringLiteral("sizeText")).toString();
    };
    // The initial catalog must paint already-known sizes before any metadata
    // request or render-frame notification.
    QCOMPARE(requests.size(), 0);
    for (int row = 0; row < sizes.size(); ++row)
        QCOMPARE(displayedSize(row), QStringLiteral("~") + exactText.at(row));
    QSignalSpy resets(session->model(), &QAbstractItemModel::modelReset);

    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);
    const QVariantMap approximateRequest = requests.constLast().constFirst().toMap();
    bridge.handlePanelCatalogMetadataMessage(responseFor(approximateRequest, true));
    for (int row = 0; row < sizes.size(); ++row) {
        QCOMPARE(displayedSize(row), QStringLiteral("~") + exactText.at(row));
        QVERIFY(displayedSize(row).size() <= 11);
    }

    // F3 can confirm exactly the same byte count. Its new metadata revision
    // must replace the cached label without rebuilding the directory catalog.
    panel.insert(QStringLiteral("metadataRevision"), qulonglong(72));
    bridge.synchronizeScene(sceneFor(panel));
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QTRY_COMPARE(requests.size(), 2);
    const QVariantMap exactRequest = requests.constLast().constFirst().toMap();
    QCOMPARE(exactRequest.value(QStringLiteral("catalogRevision")),
             approximateRequest.value(QStringLiteral("catalogRevision")));
    QCOMPARE(exactRequest.value(QStringLiteral("metadataRevision")).toULongLong(),
             qulonglong(72));
    bridge.handlePanelCatalogMetadataMessage(responseFor(exactRequest, false));
    for (int row = 0; row < sizes.size(); ++row) {
        QCOMPARE(displayedSize(row), exactText.at(row));
        QVERIFY(displayedSize(row).size() <= 11);
    }
    QCOMPARE(resets.size(), 0);
}

void F4GalleryBridgeTests::detailsRefreshShowsKnownDatesBeforeMetadata()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    const auto refresh = [&](int revision, const QString &firstDate) {
        QVariantMap panel = deferredPanel("right", 1, false, 2, revision, revision);
        panel.insert("galleryLayoutMode", "details");
        panel.insert("sortMode", "time");
        QVariantList rows = panel.value("entries").toList();
        for (int i = 0; i < rows.size(); ++i) {
            QVariantMap row = rows.at(i).toMap();
            row.insert("isDir", i == 0);
            row.insert("mtime", i == 0 ? firstDate : QStringLiteral("2026-08-16 07:30"));
            row.insert("mode", i == 0 ? "D" : "A");
            if (i == 1) row.insert("sizeText", "123");
            rows[i] = row;
        }
        panel.insert("entries", rows);
        bridge.synchronizePanelCatalog(panel);
    };
    refresh(10, "2026-08-17 12:00");
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(1));
    QVERIFY(session);
    const int role = session->model()->roleNames().key(QByteArrayLiteral("visualSnapshot"), -1);
    QVERIFY(role >= 0);
    const auto fields = [&](int row) {
        return session->model()->data(session->model()->index(row, 0), role)
            .toMap().value("displayFields").toMap();
    };
    QCOMPARE(fields(0).value("mtimeText").toString(), QStringLiteral("2026-08-17 12:00"));
    // A watcher refresh changes one directory. Both rows must paint correctly
    // before the next frame can start the deferred metadata stream.
    refresh(11, "2026-08-17 12:01");
    QCOMPARE(requests.size(), 0);
    QCOMPARE(fields(0).value("mtimeText").toString(), QStringLiteral("2026-08-17 12:01"));
    QCOMPARE(fields(1).value("mtimeText").toString(), QStringLiteral("2026-08-16 07:30"));
    QCOMPARE(fields(1).value("modeText").toString(), QStringLiteral("A"));
    QCOMPARE(fields(1).value("sizeText").toString(), QStringLiteral("123"));
    QVERIFY(session->localPathAt(1).isEmpty());

    // Repeat after the previous stream resolved paths and file versions,
    // as happens when the user has left the panel idle between changes.
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);
    const QVariantMap request = requests.constFirst().constFirst().toMap();
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(request, 2, 91));
    QVERIFY(!session->localPathAt(1).isEmpty());
    refresh(12, "2026-08-17 12:02");
    QCOMPARE(requests.size(), 1);
    QCOMPARE(fields(0).value("mtimeText").toString(), QStringLiteral("2026-08-17 12:02"));
    QCOMPARE(fields(1).value("mtimeText").toString(), QStringLiteral("2026-08-16 07:30"));
}

void F4GalleryBridgeTests::refreshKeepsResolvedExecutable_data()
{
    QTest::addColumn<bool>("sparse");
    QTest::addColumn<bool>("insert");
    QTest::addColumn<bool>("append");
    QTest::newRow("edit-neighbour") << false << false << false;
    QTest::newRow("insert-before") << false << true << false;
    QTest::newRow("paged-edit") << true << false << false;
    QTest::newRow("paged-insert") << true << true << false;
    QTest::newRow("branch-append") << true << false << true;
}

void F4GalleryBridgeTests::refreshKeepsResolvedExecutable()
{
    QFETCH(bool, sparse);
    QFETCH(bool, insert);
    QFETCH(bool, append);
    // The offscreen Qt platform has no shell icon provider. Give the
    // resolved executable distinct pixels so a generic fallback cannot pass.
    class ExecutableIcons final : public F4IconProviderBackend {
    public:
        ExecutableIcons() {
            QPixmap pixels(32, 32);
            pixels.fill(QColor("#326de5"));
            executable = QIcon(pixels);
        }
        QIcon iconForName(const QString &) const override { return {}; }
        QIcon iconForFile(const QString &path, const QString &name, bool) const override {
            if (path.isEmpty() || name != "tool.exe") return {};
            ++requests;
            return executable;
        }
        QIcon executable;
        mutable std::atomic_int requests = 0;
    };
    QQuickView view;
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(640, 320);
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4IconSet icons;
    icons.setIconSet(F4IconSet::System);
    auto backend = std::make_unique<ExecutableIcons>();
    auto *shell = backend.get();
    view.engine()->addImageProvider(icons.providerId(), new F4IconProvider(std::move(backend)));
    F4GalleryBridge bridge(view.engine(), nullptr, &icons);
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    const int count = sparse ? 30000 : 3;
    QVariantMap panel = deferredPanel("right", 1, true, 3, 10, 20);
    panel.insert("totalCount", count);
    panel.insert("catalogRowsDeferred", sparse);
    panel.insert("galleryLayoutMode", "details");
    panel.insert("galleryDensity", 22);
    QVariantList rows = panel.value("entries").toList();
    QVariantMap executable = rows.at(1).toMap();
    executable.insert("name", "tool.exe");
    executable.insert("displayBaseName", "tool");
    executable.insert("displayExtension", "exe");
    executable.insert("selected", true);
    rows[1] = executable;
    panel.insert("entries", rows);
    bridge.synchronizePanelCatalog(panel);
    bridge.reportMetadataVisibleRange(1, 0, 2, 10);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);
    QVariantMap response = deferredMetadataResponse(requests.first().first().toMap(), count, 3);
    QVariantList metadata = response.value("entries").toList();
    QCOMPARE(metadata.size(), 3);
    QVariantMap resolved = metadata.at(1).toMap();
    const QString path = QCoreApplication::applicationFilePath();
    resolved.insert("localPath", path);
    metadata[1] = resolved;
    response.insert("entries", metadata);
    bridge.handlePanelCatalogMetadataMessage(response);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(1));
    QVERIFY(session);
    auto *model = session->model();
    const int role = model->roleNames().key("imageFileRole", -1);
    QVERIFY(role >= 0);
    QPersistentModelIndex index(model->index(1, 0));
    QObject *item = index.data(role).value<QObject *>();
    QVERIFY(item);
    const QString icon = item->property("iconPath").toString();
    QVERIFY(!icon.isEmpty());
    QCOMPARE(session->localPathAt(1), path);
    QQmlComponent component(view.engine());
    QQuickItem *host = nullptr;
    QPointer<QQuickItem> leaf;
    QRect iconRect;
    QImage before;
    std::unique_ptr<QSignalSpy> resetsView, selectionChanges;
    if (!sparse || append) {
        component.loadUrl(bridge.panelComponentUrl());
        QTRY_VERIFY(component.status() != QQmlComponent::Loading);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        host = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
            {"bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))},
            {"iconProvider", QVariant::fromValue(static_cast<QObject *>(&icons))},
            {"panel", panel}, {"devicePixelRatio", view.devicePixelRatio()},
            {"side", 1}, {"width", 640}, {"height", 320}}));
        QVERIFY2(host, qPrintable(component.errorString()));
        view.setContent(bridge.panelComponentUrl(), &component, host);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *gallery = host->findChild<QQuickItem *>("embeddedGalleryPanel");
        auto *viewport = host->findChild<QQuickItem *>("galleryViewportItem");
        QVERIFY(gallery && viewport);
        QTRY_VERIFY(!gallery->property("pathViewportPlacementPending").toBool());
        QTRY_VERIFY_WITH_TIMEOUT((leaf = gallery->findChild<QQuickItem *>("gallerySourceColorIcon-1")), 3000);
        QTRY_COMPARE_WITH_TIMEOUT(leaf->property("status").toInt(), 1, 3000);
        QVERIFY(leaf->isVisible());
        const qreal dpr = view.devicePixelRatio();
        const QPointF origin = leaf->mapToScene(QPointF());
        const QPointF physical = origin * dpr;
        QVERIFY(qAbs(physical.x() - qRound64(physical.x())) < .001
            && qAbs(physical.y() - qRound64(physical.y())) < .001);
        QCOMPARE(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
        iconRect = QRect(physical.toPoint(), (leaf->size() * dpr).toSize());
        const QImage frame = view.grabWindow();
        QVERIFY(frame.rect().contains(iconRect));
        before = frame.copy(iconRect);
        QCOMPARE(before.pixelColor(before.rect().center()), QColor("#326de5"));
        QCOMPARE(shell->requests.load(), 1);
        if (qEnvironmentVariableIsSet("F4_REFRESH_CAPTURE"))
            QVERIFY(frame.save(qEnvironmentVariable("F4_REFRESH_CAPTURE")));
        resetsView = std::make_unique<QSignalSpy>(viewport, SIGNAL(layoutReset()));
        auto *controller = gallery->property("controller").value<QObject *>();
        selectionChanges = std::make_unique<QSignalSpy>(controller, SIGNAL(selectionVisualRevisionChanged()));
        QVERIFY(resetsView->isValid() && selectionChanges->isValid());
    }
    QSignalSpy iconChanges(item, SIGNAL(iconPathChanged()));
    QVERIFY(iconChanges.isValid());
    QSignalSpy presentation(&bridge, &F4GalleryBridge::panelPresentationTransactionStarted);
    QSignalSpy resets(model, &QAbstractItemModel::modelReset);
    QSignalSpy layout(model, &QAbstractItemModel::layoutChanged);
    QSignalSpy changed(model, &QAbstractItemModel::dataChanged);
    if (append) {
        QSignalSpy inserted(model, &QAbstractItemModel::rowsInserted);
        // The cursor page can omit a previously materialized visible row.
        // Its icon and delegate must survive every branch scan batch.
        panel.insert("entries", QVariantList{rows.first()});
        for (int batch = 0; batch < 5; ++batch) {
            const int oldCount = count + batch * 500;
            panel.insert("catalogRevision", 11 + batch);
            panel.insert("totalCount", oldCount + 500);
            panel.insert("catalogDelta", QVariantMap{
                {"baseCatalogRevision", 10 + batch}, {"baseMetadataRevision", 20},
                {"oldTotalCount", oldCount}, {"ranges", QVariantList{QVariantMap{
                    {"oldIndex", 0}, {"index", 0}, {"count", oldCount}}}}});
            bridge.synchronizePanelCatalog(panel);
            host->setProperty("panel", panel);
            QCoreApplication::processEvents();
            QCOMPARE(model->rowCount(), oldCount + 500);
            QCOMPARE(inserted.size(), batch + 1);
            QCOMPARE(resets.size(), 0);
            QCOMPARE(resetsView->size(), 0);
            QVERIFY(index.isValid() && index.row() == 1);
            QCOMPARE(index.data(role).value<QObject *>(), item);
            QCOMPARE(iconChanges.size(), 0);
            QVERIFY(leaf && leaf->isVisible());
            QCOMPARE(view.grabWindow().copy(iconRect), before);
            QCOMPARE(shell->requests.load(), 1);
        }
        QCOMPARE(layout.size(), 0);
        QCOMPARE(selectionChanges->size(), 0);
        return;
    }
    if (insert) {
        QVariantMap added = rows.constFirst().toMap();
        panel.insert("cursor", 1);
        added.insert("entryId", "new");
        added.insert("name", "added.txt");
        rows.prepend(added);
        for (int i = 1; i < rows.size(); ++i) {
            auto row = rows.at(i).toMap();
            row.insert("index", i);
            rows[i] = row;
        }
    } else {
        auto row = rows.constFirst().toMap();
        row.insert("sizeText", "123");
        rows[0] = row;
    }
    panel.insert("entries", rows);
    panel.insert("totalCount", count + int(insert));
    panel.insert("catalogRevision", 11);
    panel.insert("metadataRevision", 21);
    panel.insert("catalogDelta", QVariantMap{{"baseCatalogRevision", 10},
        {"oldTotalCount", count}, {"ranges", QVariantList{QVariantMap{
            {"oldIndex", insert ? 0 : 1}, {"index", 1}, {"count", count - int(!insert)}}}}});
    bridge.synchronizePanelCatalog(panel);
    QVERIFY(index.isValid());
    QCOMPARE(index.row(), insert ? 2 : 1);
    QCOMPARE(index.data(role).value<QObject *>(), item);
    QCOMPARE(iconChanges.size(), 0);
    QCOMPARE(item->property("iconPath").toString(), icon);
    QCOMPARE(session->localPathAt(index.row()), path);
    if (host) {
        host->setProperty("panel", panel);
        if (insert) {
            auto *moved = host->findChild<QQuickItem *>("gallerySourceColorIcon-2");
            QVERIFY(moved && moved->isVisible());
            const auto position = moved->mapToScene(QPointF()) * view.devicePixelRatio();
            QVERIFY(position.y() > iconRect.y());
            iconRect.moveTopLeft(position.toPoint());
        }
        QCOMPARE(view.grabWindow().copy(iconRect), before);
    }
    QCOMPARE(resets.size(), 0);
    if (!insert) {
        QCOMPARE(presentation.size(), 0);
        QCOMPARE(layout.size(), 0);
        for (const auto &signal : changed)
            QCOMPARE(signal.at(1).value<QModelIndex>().row(), 0);
    }
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QTRY_COMPARE(requests.size(), 2);
    const auto request = requests.last().first().toMap();
    QCOMPARE(request.value("offset").toInt(), 0);
    QCOMPARE(request.value("limit").toInt(), 1);
    QVariantMap updated = deferredMetadataResponse(request, count + int(insert), 3);
    auto updatedRow = updated.value("entries").toList().first().toMap();
    updatedRow.insert("entryId", rows.first().toMap().value("entryId"));
    updated.insert("entries", QVariantList{updatedRow});
    bridge.handlePanelCatalogMetadataMessage(updated);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(3);
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), 2);
    QCOMPARE(iconChanges.size(), 0);
    if (host) {
        if (!insert) {
            QVERIFY(leaf && leaf->isVisible());
            QCOMPARE(resetsView->size(), 0);
            QCOMPARE(selectionChanges->size(), 0);
        }
        QCOMPARE(view.grabWindow().copy(iconRect), before);
        QCOMPARE(shell->requests.load(), 1);
    }
    if (insert)
        return;

    // Disjoint edits must not notify delegates in the gap.
    changed.clear();
    for (int i : {0, 2}) {
        auto row = rows.at(i).toMap();
        row.insert("sizeText", "456");
        rows[i] = row;
    }
    panel.insert("entries", rows);
    panel.insert("catalogRevision", 12);
    panel.insert("metadataRevision", 22);
    panel.insert("catalogDelta", QVariantMap{{"baseCatalogRevision", 11},
        {"oldTotalCount", count}, {"ranges", QVariantList{QVariantMap{
            {"oldIndex", 1}, {"index", 1}, {"count", 1}}}}});
    bridge.synchronizePanelCatalog(panel);
    QVERIFY(!changed.isEmpty());
    for (const auto &signal : changed)
        QVERIFY(signal.at(1).value<QModelIndex>().row() < 1
            || signal.at(0).value<QModelIndex>().row() > 1);
    QCOMPARE(index.data(role).value<QObject *>(), item);
    QCOMPARE(iconChanges.size(), 0);

    // The executable itself was replaced. Its old version must not survive.
    panel.insert("catalogRevision", 13);
    panel.insert("metadataRevision", 23);
    panel.insert("catalogDelta", QVariantMap{{"baseCatalogRevision", 12},
        {"oldTotalCount", count}, {"ranges", QVariantList{
            QVariantMap{{"oldIndex", 0}, {"index", 0}, {"count", 1}},
            QVariantMap{{"oldIndex", 2}, {"index", 2}, {"count", count - 2}}}}});
    requests.clear();
    bridge.synchronizePanelCatalog(panel);
    bridge.reportMetadataVisibleRange(1, 0, 2, 13);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(4);
    QTRY_COMPARE(requests.size(), 1);
    auto overwrite = deferredMetadataResponse(requests.first().first().toMap(), count, 3);
    auto entries = overwrite.value("entries").toList();
    QCOMPARE(entries.size(), 3);
    resolved.insert("mtimeNanos", qint64(987654321));
    entries[1] = resolved;
    overwrite.insert("entries", entries);
    bridge.handlePanelCatalogMetadataMessage(overwrite);
    auto *replacement = model->index(1, 0).data(role).value<QObject *>();
    QVERIFY(replacement);
    QCOMPARE(session->localPathAt(1), path);
    const auto newIcon = replacement->property("iconPath").toString();
    QVERIFY2(newIcon != icon && !newIcon.isEmpty(), qPrintable(newIcon));
}

void F4GalleryBridgeTests::branchGrowthPreservesScrolledViewport()
{
    QQuickView view;
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(640, 320);
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4IconSet icons;
    view.engine()->addImageProvider(icons.providerId(), new F4IconProvider);
    F4GalleryBridge bridge(view.engine(), nullptr, &icons);
    QVariantMap panel = deferredPanel("branch", 0, true, 48, 1, 1);
    const QVariantList rows = panel.value("entries").toList();
    panel.insert("galleryLayoutMode", "details");
    panel.insert("galleryDensity", 22);
    panel.insert("catalogRowsDeferred", true);
    panel.insert("totalCount", 3);
    panel.insert("entries", rows.mid(0, 3));
    bridge.synchronizePanelCatalog(panel);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    auto *model = session->model();
    QPersistentModelIndex first(model->index(0, 0));
    QSignalSpy resets(model, &QAbstractItemModel::modelReset);
    QSignalSpy inserted(model, &QAbstractItemModel::rowsInserted);
    const auto grow = [&](int count) {
        const int oldCount = panel.value("totalCount").toInt();
        const int revision = panel.value("catalogRevision").toInt();
        panel.insert("catalogRevision", revision + 1);
        panel.insert("totalCount", count);
        panel.insert("entries", rows.mid(0, count));
        panel.insert("catalogDelta", QVariantMap{
            {"baseCatalogRevision", revision}, {"baseMetadataRevision", 1},
            {"oldTotalCount", oldCount}, {"ranges", QVariantList{QVariantMap{
                {"oldIndex", 0}, {"index", 0}, {"count", oldCount}}}}});
        bridge.synchronizePanelCatalog(panel);
        QCOMPARE(model->rowCount(), count);
        QCOMPARE(inserted.size(), revision);
        QCOMPARE(resets.size(), 0);
        QVERIFY(first.isValid() && first.row() == 0);
    };
    // Both the first small batches and the transition to paging are appends.
    grow(36);
    grow(1500);
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
        {"bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))},
        {"iconProvider", QVariant::fromValue(static_cast<QObject *>(&icons))},
        {"panel", panel}, {"devicePixelRatio", view.devicePixelRatio()},
        {"width", 640}, {"height", 320}}));
    QVERIFY2(host, qPrintable(component.errorString()));
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *gallery = host->findChild<QQuickItem *>("embeddedGalleryPanel");
    auto *layout = host->findChild<QQuickItem *>("galleryViewportItem");
    QVERIFY(gallery && layout);
    QTRY_VERIFY(!gallery->property("pathViewportPlacementPending").toBool());
    // Scroll away from the cursor. A catalog update must not reveal it again.
    QVERIFY(layout->setProperty("contentY", 500.0));
    QTRY_VERIFY(layout->property("contentY").toReal() > 400);
    QPointer<QQuickItem> label;
    QTRY_VERIFY((label = gallery->findChild<QQuickItem *>("galleryBaseName-28")) && label->isVisible());
    const qreal offset = layout->property("contentY").toReal();
    const qreal dpr = view.devicePixelRatio();
    const QPointF origin = label->mapToScene(QPointF());
    const QPointF physical = origin * dpr;
    QVERIFY(qAbs(physical.x() - qRound64(physical.x())) < .001
        && qAbs(physical.y() - qRound64(physical.y())) < .001);
    QCOMPARE(label->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(label->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    const QRect textRect(physical.toPoint(), (label->size() * dpr).toSize());
    const QImage frame = view.grabWindow();
    QVERIFY(!textRect.isEmpty() && frame.rect().contains(textRect));
    const QImage before = frame.copy(textRect);
    QSignalSpy scroll(layout, SIGNAL(contentYChanged()));
    QVERIFY(scroll.isValid());
    for (int count : {2000, 4000, 16000, 64000}) {
        grow(count);
        host->setProperty("panel", panel);
        QVERIFY(!gallery->property("pathViewportPlacementPending").toBool());
        QCOMPARE(layout->opacity(), 1.0);
        QCoreApplication::processEvents();
        QCOMPARE(layout->property("contentY").toReal(), offset);
        QVERIFY(label && label->isVisible());
        QCOMPARE(label->mapToScene(QPointF()), origin);
        QCOMPARE(view.grabWindow().copy(textRect), before);
    }
    QCOMPARE(scroll.size(), 0);
}

void F4GalleryBridgeTests::staleMetadataFrameFallbackCannotReleaseNewerChunk()
{
    constexpr int EntryCount = 24;
    const QVariantMap panel = deferredPanel(
        QStringLiteral("panel-paced-metadata"), 0, true,
        EntryCount, 58, 78);
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{panel}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(scene);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        requests.constLast().constFirst().toMap(), EntryCount, 95));

    // Arm the second chunk while the first chunk's 17 ms fallback is still
    // live. Its older timer must not release the newer chunk's frame gate.
    QThread::msleep(12);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), 2);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        requests.constLast().constFirst().toMap(), EntryCount, 95));
    QTest::qWait(8);
    QCOMPARE(requests.size(), 2);

    // The second chunk's own fallback remains live for an offscreen panel.
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 3, 200);
}

void F4GalleryBridgeTests::deferredMetadataPrioritizesCursorAndVisibleRange()
{
    constexpr int EntryCount = 120;
    QVariantMap panel = deferredPanel(
        QStringLiteral("panel-priority-metadata"), 0, true,
        EntryCount, 54, 74);
    panel.insert(QStringLiteral("cursor"), EntryCount - 1);
    panel.insert(QStringLiteral("cursorEntryId"),
                 QStringLiteral("panel-priority-metadata:entry:119"));
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{panel}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(scene);
    bridge.reportMetadataVisibleRange(0, 96, 119, 54);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);

    const QVariantMap cursorRequest = requests.constFirst()
                                          .constFirst().toMap();
    QCOMPARE(cursorRequest.value(QStringLiteral("offset")).toInt(), 96);
    QCOMPARE(cursorRequest.value(QStringLiteral("limit")).toInt(), 24);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);

    // An exact stream tuple with an unexpected offset is an old/out-of-order
    // response. It cannot release or replace the current cursor transaction.
    QVariantMap outOfOrderRequest = cursorRequest;
    outOfOrderRequest.insert(QStringLiteral("offset"), 0);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        outOfOrderRequest, EntryCount, 92));
    QCOMPARE(requests.size(), 1);
    QVERIFY(session->localPathAt(119).isEmpty());

    // This page reaches the server's end and therefore carries final=true,
    // but earlier gaps remain. Client-plan completion, not page position,
    // decides when GallerySession's metadata stream becomes terminal.
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        cursorRequest, EntryCount, 92));
    QVERIFY(session->localPathAt(119).isEmpty());
    const int snapshotRole = session->model()->roleNames().key(QByteArrayLiteral("visualSnapshot"));
    QCOMPARE(session->model()->data(session->model()->index(119, 0), snapshotRole)
        .toMap().value("displayFields").toMap().value("sizeText").toString(), QStringLiteral("4215 B"));
    QVERIFY(session->localPathAt(96).isEmpty());
    QVERIFY(session->localPathAt(95).isEmpty());
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), 1);

    // A newly exposed viewport is urgent; untouched offscreen gaps remain sparse.
    bridge.reportMetadataVisibleRange(0, 0, 7, 54);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QTRY_COMPARE(requests.size(), 2);
    const QVariantMap visibleRequest = requests.constLast()
                                           .constFirst().toMap();
    QCOMPARE(visibleRequest.value(QStringLiteral("offset")).toInt(), 0);
    QCOMPARE(visibleRequest.value(QStringLiteral("limit")).toInt(), 8);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        visibleRequest, EntryCount, 92));
    QCOMPARE(session->localPathAt(0), QStringLiteral(
        "D:/resolved/panel-priority-metadata/item-0.txt"));
}

void F4GalleryBridgeTests::enteringDetailsReprioritizesDeferredVisibleMetadata()
{
    constexpr int EntryCount = 64;
    constexpr qulonglong CatalogRevision = 84;
    QVariantMap panel = deferredPanel(
        QStringLiteral("panel-details-metadata"), 0, true,
        EntryCount, CatalogRevision, 104);
    panel.insert(QStringLiteral("galleryLayoutMode"),
                 QStringLiteral("icons"));
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{panel}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(scene);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);

    const QVariantMap cursorRequest = requests.constFirst()
                                          .constFirst().toMap();
    QCOMPARE(cursorRequest.value(QStringLiteral("offset")).toInt(), 0);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        cursorRequest, EntryCount, 111));
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), 1);

    // While input is active, a normal bulk chunk is intentionally paused.
    // Details must nevertheless make the already-reported visible rows
    // urgent, even though their numeric range did not change with the mode.
    bridge.requestActivate(0);
    bridge.reportMetadataVisibleRange(
        0, 32, 39, CatalogRevision);

    bridge.synchronizePanelState({
        {QStringLiteral("op"), QStringLiteral("state_update")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panelId"),
         QStringLiteral("panel-details-metadata")},
        {QStringLiteral("catalogRevision"), CatalogRevision},
        {QStringLiteral("panel"), QVariantMap{
             {QStringLiteral("galleryLayoutMode"),
              QStringLiteral("details")},
             {QStringLiteral("metadataDeferred"), true},
             {QStringLiteral("metadataRevision"), qulonglong(104)},
         }},
    });
    bridge.reportMetadataVisibleRange(
        0, 32, 39, CatalogRevision);
    QCOMPARE(requests.size(), 1);

    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QTRY_COMPARE(requests.size(), 2);
    const QVariantMap detailsRequest = requests.constLast()
                                           .constFirst().toMap();
    QCOMPARE(detailsRequest.value(QStringLiteral("offset")).toInt(), 32);
    QCOMPARE(detailsRequest.value(QStringLiteral("limit")).toInt(), 8);
}

void F4GalleryBridgeTests::metadataRefreshRetainsVisibleRowsBeyondCursorWindow_data()
{
    QTest::addColumn<QString>("update");
    QTest::newRow("metadata-patch") << QStringLiteral("patch");
    QTest::newRow("metadata-scene") << QStringLiteral("scene");
    QTest::newRow("cursor-priority") << QStringLiteral("cursor");
    QTest::newRow("bounded-first-viewport") << QStringLiteral("capped");
}

void F4GalleryBridgeTests::metadataRefreshRetainsVisibleRowsBeyondCursorWindow()
{
    QFETCH(QString, update);
    constexpr int Count = 128;
    QVariantMap panel = deferredPanel(
        QStringLiteral("panel-viewport-refresh"), 0, true, Count, 84, 104);
    panel.insert(QStringLiteral("galleryLayoutMode"), QStringLiteral("details"));
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene({{"schema", "app"},
        {"shell", QVariantMap{{"panels", QVariantList{panel}}}}});
    // A tall Details viewport includes files past the fallback 32-row window.
    bridge.reportMetadataVisibleRange(0, 0, update == "capped" ? 95 : 47, 84);
    // Async filesystem enrichment changes metadata, without changing layout.
    // No visibleIndexesChanged signal is expected for this update.
    if (update == QStringLiteral("scene")) {
        panel.insert(QStringLiteral("metadataRevision"), qulonglong(105));
        bridge.synchronizeScene({{"schema", "app"},
            {"shell", QVariantMap{{"panels", QVariantList{panel}}}}});
    } else {
        bridge.synchronizePanelState({{"op", "state_update"}, {"side", 0},
            {"panelId", "panel-viewport-refresh"}, {"catalogRevision", qulonglong(84)},
            {"panel", QVariantMap{{"metadataDeferred", true},
                {"metadataRevision", qulonglong(update == "cursor" ? 104 : 105)},
                {"cursor", 0}, {"cursorEntryId", "panel-viewport-refresh:entry:0"}}}});
    }
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QTRY_COMPARE(requests.size(), 1);
    const QVariantMap request = requests.constFirst().constFirst().toMap();
    QCOMPARE(request.value("offset").toInt(), 0);
    QCOMPARE(request.value("limit").toInt(), update == "capped" ? 64 : 48);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(request, Count, 111));
    const int snapshotRole = session->model()->roleNames().key(QByteArrayLiteral("visualSnapshot"));
    const auto sizeLabel = [&](int row) {
        return session->model()->data(session->model()->index(row, 0), snapshotRole)
            .toMap().value("displayFields").toMap().value("sizeText").toString();
    };
    const int last = update == "capped" ? 63 : 47;
    QCOMPARE(sizeLabel(last), QString("%1 B").arg(4096 + last));
    QVERIFY(sizeLabel(last + 1).isEmpty());
    QVERIFY(session->localPathAt(last).isEmpty()); // Heavy fields still deferred.
    if (update == "capped") return;
    // Full metadata still uses small, frame-paced transactions.
    for (int chunk = 0; chunk < 6; ++chunk) {
        bridge.notifyRenderSynchronized();
        bridge.notifyFrameSwapped(chunk + 2);
        QTRY_COMPARE(requests.size(), chunk + 2);
        const auto next = requests.constLast().constFirst().toMap();
        QCOMPARE(next.value("offset").toInt(), chunk * 8);
        QCOMPARE(next.value("limit").toInt(), 8);
        bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(next, Count, 111));
    }
    QVERIFY(!session->localPathAt(47).isEmpty());
    QVERIFY(session->localPathAt(48).isEmpty());
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(8);
    QTest::qWait(40);
    QCOMPARE(requests.size(), 7); // Offscreen rows remain dormant.
}

void F4GalleryBridgeTests::malformedMetadataRetriesThenReleasesGlobalSlot()
{
    const QVariantMap activePanel = deferredPanel(
        QStringLiteral("panel-malformed-active"), 0, true, 16, 55, 75);
    const QVariantMap inactivePanel = deferredPanel(
        QStringLiteral("panel-malformed-inactive"), 1, false, 1, 56, 76);
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"),
              QVariantList{activePanel, inactivePanel}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(scene);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);
    const QVariantMap firstRequest = requests.constFirst()
                                         .constFirst().toMap();
    QCOMPARE(firstRequest.value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-malformed-active"));

    QVariantMap invalidLimit = deferredMetadataResponse(
        firstRequest, 16, 93);
    invalidLimit.insert(QStringLiteral("limit"), 7);
    bridge.handlePanelCatalogMetadataMessage(invalidLimit);
    QTRY_COMPARE(requests.size(), 2);
    const QVariantMap retryRequest = requests.constLast()
                                         .constFirst().toMap();
    QCOMPARE(retryRequest.value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-malformed-active"));
    QCOMPARE(retryRequest.value(QStringLiteral("offset")).toInt(),
             firstRequest.value(QStringLiteral("offset")).toInt());

    QVariantMap invalidIdentity = deferredMetadataResponse(
        retryRequest, 16, 93);
    QVariantList invalidEntries = invalidIdentity.value(
        QStringLiteral("entries")).toList();
    QVariantMap invalidEntry = invalidEntries.constFirst().toMap();
    invalidEntry.insert(QStringLiteral("entryId"),
                        QStringLiteral("wrong-entry"));
    invalidEntries[0] = invalidEntry;
    invalidIdentity.insert(QStringLiteral("entries"), invalidEntries);
    bridge.handlePanelCatalogMetadataMessage(invalidIdentity);

    // The bounded retry is now exhausted. The active stream terminates and
    // the inactive side can consume the one global transaction slot.
    QTRY_COMPARE(requests.size(), 3);
    const QVariantMap inactiveRequest = requests.constLast()
                                            .constFirst().toMap();
    QCOMPARE(inactiveRequest.value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-malformed-inactive"));
    auto *activeSession = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(activeSession);
    QVERIFY(activeSession->localPathAt(0).isEmpty());
}

void F4GalleryBridgeTests::firstRealViewportOverridesMatchingCursorEstimate()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    auto panel = deferredPanel(QStringLiteral("same-viewport"), 0, true, 64, 57, 77);
    panel.insert("galleryLayoutMode", "details");
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene({{"schema", "app"}, {"shell", QVariantMap{{"panels", QVariantList{panel}}}}});
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);
    auto first = requests.constFirst().constFirst().toMap();
    QCOMPARE(first.value("limit").toInt(), 8);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(first, 64, 111));
    bridge.requestActivate(0);
    bridge.reportMetadataVisibleRange(0, 0, 31, 57);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QTRY_COMPARE(requests.size(), 2);
    auto viewport = requests.constLast().constFirst().toMap();
    QCOMPARE(viewport.value("offset").toInt(), 8);
    QCOMPARE(viewport.value("limit").toInt(), 24);
}

void F4GalleryBridgeTests::metadataBackgroundWaitsForInputIdle()
{
    constexpr int EntryCount = 24;
    const QVariantMap panel = deferredPanel(
        QStringLiteral("panel-idle-metadata"), 0, true,
        EntryCount, 57, 77);
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{panel}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(scene);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(requests.size(), 1);
    const QVariantMap cursorRequest = requests.constFirst()
                                          .constFirst().toMap();
    QCOMPARE(cursorRequest.value(QStringLiteral("offset")).toInt(), 0);
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(
        cursorRequest, EntryCount, 94));

    // Once the cursor chunk is present, repeated activation/open activity
    // must restart the idle window instead of draining background chunks on
    // every rendered frame.
    bridge.requestActivate(0);
    bridge.requestOpen(0, QStringLiteral("panel-idle-metadata:entry:0"),
                       0, false, 57, true);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(2);
    QTest::qWait(60);
    QCOMPARE(requests.size(), 1);

    bridge.requestActivate(0);
    bridge.requestOpen(0, QStringLiteral("panel-idle-metadata:entry:0"),
                       0, false, 57, true);
    QTest::qWait(60);
    QCOMPARE(requests.size(), 1);

    // The restartable 100 ms gate is liveness-preserving: once activity
    // settles, the next visible/background gap resumes without another frame.
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 2, 500);
    const QVariantMap backgroundRequest = requests.constLast()
                                              .constFirst().toMap();
    QCOMPARE(backgroundRequest.value(QStringLiteral("offset")).toInt(), 8);
}

void F4GalleryBridgeTests::deferredMetadataWaitsForLoadingFalseFullScene()
{
    QVariantMap panel = deferredPanel(
        QStringLiteral("panel-loading-metadata"), 0, true, 1, 53, 73);
    panel.insert(QStringLiteral("loading"), true);
    QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{panel}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene(scene);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), 0);

    // An unrelated concurrent scene change can make Go fall back to a full
    // scene for loading=false. The exact catalog stream must become live
    // without requiring another catalog revision or frame.
    panel.insert(QStringLiteral("loading"), false);
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);
    QTRY_COMPARE(requests.size(), 1);
    QCOMPARE(requests.constFirst().constFirst().toMap()
                 .value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-loading-metadata"));
}

void F4GalleryBridgeTests::rowPagingStatePatchKeepsLoadedRowsAndRefreshesAppearance()
{
    constexpr int count = 8;
    const QString panelId = QStringLiteral("panel-paged-appearance");
    const QVariantMap panel = deferredPanel(panelId, 0, true, count, 61, 81);
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QSignalSpy rows(&bridge, &F4GalleryBridge::panelCatalogRowsRequested);
    QSignalSpy metadata(&bridge, &F4GalleryBridge::panelCatalogMetadataRequested);
    bridge.synchronizeScene({{"schema", "app"},
        {"shell", QVariantMap{{"panels", QVariantList{panel}}}}});
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy resets(session->model(), &QAbstractItemModel::modelReset);
    auto update = [&](qulonglong revision) {
        bridge.synchronizePanelState({{"op", "state_update"}, {"side", 0},
            {"panelId", panelId}, {"catalogRevision", qulonglong(61)},
            {"panel", QVariantMap{{"catalogRowsDeferred", true},
                {"totalCount", count}, {"metadataRevision", revision}}}});
    };
    update(81);
    const auto &state = bridge.m_panelSessions.catalog(0);
    QVERIFY(state.catalogRowsDeferred);
    bridge.requestPanelCatalogRows(0);
    QCOMPARE(rows.size(), 0);
    QCOMPARE(F4GalleryBridge::catalogEntryAt(state, 7).value("entryId").toString(),
             panelId + QStringLiteral(":entry:7"));

    update(82);
    bridge.notifyRenderSynchronized();
    bridge.notifyFrameSwapped(1);
    QTRY_COMPARE(metadata.size(), 1);
    const QVariantMap request = metadata.constFirst().constFirst().toMap();
    QCOMPARE(request.value("metadataRevision").toULongLong(), qulonglong(82));
    bridge.handlePanelCatalogMetadataMessage(deferredMetadataResponse(request, count, 111));
    QCOMPARE(session->highlightStyleAt(7).value("normal").toMap()
                 .value("foreground").toString(), QStringLiteral("#123456"));
    QCOMPARE(session->catalogRevision(), qulonglong(61));
    QCOMPARE(resets.size(), 0);
}

void F4GalleryBridgeTests::panelCatalogPatchLeavesOtherSessionUntouched()
{
    QVariantMap left = deferredPanel(
        QStringLiteral("panel-left-patch"), 0, true, 1, 61, 81);
    QVariantMap right = deferredPanel(
        QStringLiteral("panel-right-patch"), 1, false, 1, 62, 82);
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("activePanel"), 0},
             {QStringLiteral("panels"), QVariantList{left, right}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(scene);
    auto *leftSession = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    auto *rightSession = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(1));
    QVERIFY(leftSession);
    QVERIFY(rightSession);
    QAbstractItemModel *const rightModel = rightSession->model();
    const QString rightEntryId = rightSession->entryIdAt(0);
    const QString rightLocalPath = rightSession->localPathAt(0);
    const qulonglong rightRevision = rightSession->catalogRevision();
    QSignalSpy leftReset(leftSession->model(),
                         &QAbstractItemModel::modelReset);
    QSignalSpy leftInserted(leftSession->model(),
                           &QAbstractItemModel::rowsInserted);
    QSignalSpy rightReset(rightSession->model(),
                          &QAbstractItemModel::modelReset);
    QSignalSpy rightChanged(rightSession->model(),
                            &QAbstractItemModel::dataChanged);

    left = deferredPanel(QStringLiteral("panel-left-patch"), 0, true,
                         2, 63, 83);
    bridge.synchronizePanelCatalog(left);

    QCOMPARE(leftSession->catalogRevision(), qulonglong(63));
    QCOMPARE(leftSession->model()->rowCount(), 2);
    QCOMPARE(leftSession->entryIdAt(1),
             QStringLiteral("panel-left-patch:entry:1"));
    // A stable-prefix append must extend the target model without resetting
    // it, while preserving the other session and all its rows untouched.
    QCOMPARE(leftReset.size(), 0);
    QCOMPARE(leftInserted.size(), 1);
    QCOMPARE(leftInserted.constFirst().at(1).toInt(), 1);
    QCOMPARE(leftInserted.constFirst().at(2).toInt(), 1);
    QCOMPARE(rightSession->model(), rightModel);
    QCOMPARE(rightSession->catalogRevision(), rightRevision);
    QCOMPARE(rightSession->model()->rowCount(), 1);
    QCOMPARE(rightSession->entryIdAt(0), rightEntryId);
    QCOMPARE(rightSession->localPathAt(0), rightLocalPath);
    QCOMPARE(rightReset.size(), 0);
    QCOMPARE(rightChanged.size(), 0);
}

void F4GalleryBridgeTests::rapidSwipeKeepsCursorAcrossDelayedReplies_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<bool>("upward");
    for (const auto &mode : {QString("details"), QString("columns")})
        for (bool upward : {false, true})
            QTest::newRow(qPrintable(mode + (upward ? "-up" : "-down"))) << mode << upward;
}

void F4GalleryBridgeTests::rapidSwipeKeepsCursorAcrossDelayedReplies()
{
    QFETCH(QString, mode);
    QFETCH(bool, upward);
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    auto scene = longCatalogScene(30, 0);
    auto shell = scene.value("shell").toMap();
    auto panel = shell.value("panels").toList().first().toMap();
    panel["galleryLayoutMode"] = mode;
    panel["galleryDensity"] = 25;
    panel["galleryColumnCount"] = 2;
    shell["panels"] = QVariantList{panel};
    scene["shell"] = shell;
    bridge.synchronizeScene(scene);
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
        {"bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))},
        {"panel", panel}, {"panelActive", true}, {"devicePixelRatio", view.devicePixelRatio()},
        {"width", 700}, {"height", 600}}));
    QVERIFY2(host, qPrintable(component.errorString()));
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *gallery = host->findChild<QQuickItem *>("embeddedGalleryPanel");
    auto *layout = host->findChild<QQuickItem *>("galleryViewportItem");
    QVERIFY(gallery && layout);
    QTRY_COMPARE(layout->property("count").toInt(), 30);
    const auto point = [&](int row) {
        QRectF rect;
        const bool ok = QMetaObject::invokeMethod(layout, "indexGeometry",
            Q_RETURN_ARG(QRectF, rect), Q_ARG(int, row));
        Q_ASSERT(ok);
        return layout->mapToScene(QPointF(rect.center().x(),
            rect.center().y() - layout->property("contentY").toReal()));
    };
    const int first = upward ? 12 : 1;
    const int middle = upward ? 11 : 2;
    const int last = upward ? 1 : 12;
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QTest::mousePress(&view, Qt::RightButton, Qt::NoModifier, point(first).toPoint());
    QTest::mouseMove(&view, point(middle).toPoint());
    QTest::qWait(30); // Middle transaction is in flight to Go.
    QTest::mouseMove(&view, point(last).toPoint());
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QCOMPARE(session->currentIndex(), last);
    panel.remove("entries");
    panel.remove("highlightStyles");
    panel["cursor"] = middle;
    panel["cursorEntryId"] = QString("entry:%1").arg(middle);
    bridge.synchronizePanelState({{"op", "state_update"}, {"side", 0},
        {"panelId", panel.value("id")}, {"catalogRevision", 77}, {"panel", panel}});
    bridge.synchronizePanelState({{"op", "selection_delta"}, {"side", 0},
        {"panelId", panel.value("id")}, {"catalogRevision", 77}, {"panel", panel},
        {"baseSelectionRevision", 4}, {"selectionRevision", 5},
        {"changes", QVariantList{QVariantMap{{"index", middle},
            {"entryId", QString("entry:%1").arg(middle)}, {"selected", true}}}}});
    QCOMPARE(session->currentIndex(), last);
    QCOMPARE(gallery->property("visualCursorIndex").toInt(), last);
    QTest::mouseRelease(&view, Qt::RightButton, Qt::NoModifier, point(last).toPoint());
    QTest::qWait(50);
    QVariantMap finalSelection;
    for (const auto &event : actions) {
        const auto action = event.first().toMap();
        if (action.value("action") == "panel.setSelection" && action.value("mode") == "set")
            finalSelection = action;
    }
    QCOMPARE(finalSelection.value("cursorEntryId").toString(), QString("entry:%1").arg(last));
    bool finalRowSelected = false;
    for (const auto &value : finalSelection.value("changes").toList()) {
        const auto change = value.toMap();
        if (change.value("entryId").toString() == QString("entry:%1").arg(last))
            finalRowSelected = change.value("selected").toBool();
    }
    QVERIFY(finalRowSelected);
    QCOMPARE(session->currentIndex(), last);
    QCOMPARE(gallery->property("visualCursorIndex").toInt(), last);
    if (qEnvironmentVariableIsSet("F4_DRAG_CURSOR_CAPTURE")) {
        const auto path = qEnvironmentVariable("F4_DRAG_CURSOR_CAPTURE") + "-" + mode
            + (upward ? "-up.png" : "-down.png");
        QVERIFY(view.grabWindow().save(path));
    }
}

void F4GalleryBridgeTests::delayedSelectionPatchesKeepLatestDragCursor()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    const QVariantMap scene = testScene();
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy resets(session->model(), &QAbstractItemModel::modelReset);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    session->activateIndex(1);
    bridge.requestSelectionTransaction(0,
        {QVariantMap{{"entryId", "left:two"}, {"selected", true}}},
        "left:two", 9, 42);
    QVariantMap panel = scene.value("shell").toMap().value("panels").toList().first().toMap();
    panel.remove("entries");
    panel.remove("highlightStyles");
    const QString panelId = panel.value("id").toString();
    // A previous swipe position returns in two separately delivered patches.
    const auto statePatch = [&] {
        bridge.synchronizePanelState({{"op", "state_update"}, {"side", 0},
            {"panelId", panelId}, {"catalogRevision", 42}, {"panel", panel}});
    };
    statePatch();
    QCOMPARE(session->cursorEntryId(), QString("left:two"));
    bridge.synchronizePanelState({{"op", "selection_delta"}, {"side", 0},
        {"panelId", panelId}, {"catalogRevision", 42}, {"panel", panel},
        {"baseSelectionRevision", 11}, {"selectionRevision", 12},
        {"changes", QVariantList{QVariantMap{{"index", 9}, {"entryId", "left:two"}, {"selected", true}}}}});
    QVERIFY(session->isSelectedAt(1));
    QCOMPARE(session->cursorEntryId(), QString("left:two"));
    // More delayed scalar replies must not acknowledge our optimistic cursor.
    for (int i = 0; i < 5; ++i) {
        statePatch();
        QCOMPARE(session->cursorEntryId(), QString("left:two"));
    }
    // The real acknowledgement releases the guard for later Go navigation.
    panel["cursorEntryId"] = "left:two";
    panel["cursor"] = 9;
    statePatch();
    panel["cursorEntryId"] = "left:one";
    panel["cursor"] = 7;
    statePatch();
    QCOMPARE(session->cursorEntryId(), QString("left:one"));
    QCOMPARE(resets.size(), 0);
    QCOMPARE(actions.size(), 1);
}

void F4GalleryBridgeTests::sparsePanelSelectionPatchKeepsCatalogImmutable()
{
    QVariantMap left = deferredPanel(
        QStringLiteral("panel-left-sparse"), 0, true, 10'000, 71, 91);
    const QVariantMap right = deferredPanel(
        QStringLiteral("panel-right-sparse"), 1, false, 1, 72, 92);
    const QVariantMap scene = {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("activePanel"), 0},
             {QStringLiteral("panels"), QVariantList{left, right}},
         }},
    };

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), 10'000);
    QSignalSpy modelReset(session->model(), &QAbstractItemModel::modelReset);
    QSignalSpy dataChanged(session->model(),
                           &QAbstractItemModel::dataChanged);

    left.remove(QStringLiteral("entries"));
    left.insert(QStringLiteral("cursor"), 9998);
    left.insert(QStringLiteral("cursorEntryId"), QStringLiteral(
        "panel-left-sparse:entry:9998"));
    bridge.synchronizePanelState({
        {QStringLiteral("op"), QStringLiteral("state_update")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panelId"), QStringLiteral("panel-left-sparse")},
        {QStringLiteral("catalogRevision"), qulonglong(71)},
        {QStringLiteral("panel"), left},
    });
    QCOMPARE(session->currentIndex(), 9998);
    QCOMPARE(modelReset.size(), 0);
    QCOMPARE(dataChanged.size(), 0);

    left.insert(QStringLiteral("selectionRevision"), qulonglong(2));
    left.insert(QStringLiteral("selectedCount"), 1);
    const QString selectedId = QStringLiteral(
        "panel-left-sparse:entry:9999");
    bridge.synchronizePanelState({
        {QStringLiteral("op"), QStringLiteral("selection_delta")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panelId"), QStringLiteral("panel-left-sparse")},
        {QStringLiteral("catalogRevision"), qulonglong(71)},
        {QStringLiteral("baseSelectionRevision"), qulonglong(1)},
        {QStringLiteral("selectionRevision"), qulonglong(2)},
        {QStringLiteral("changes"), QVariantList{QVariantMap{
             {QStringLiteral("index"), 9999},
             {QStringLiteral("entryId"), selectedId},
             {QStringLiteral("selected"), true},
         }}},
        {QStringLiteral("panel"), left},
    });

    QCOMPARE(session->selectionRevision(), qulonglong(2));
    QVERIFY(session->isSelectedAt(9999));
    QCOMPARE(modelReset.size(), 0);
    QCOMPARE(dataChanged.size(), 1);
    QCOMPARE(dataChanged.constFirst().at(0).toModelIndex().row(), 9999);
    QCOMPARE(dataChanged.constFirst().at(1).toModelIndex().row(), 9999);

    bridge.synchronizePanelState({
        {QStringLiteral("op"), QStringLiteral("selection_delta")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panelId"), QStringLiteral("panel-left-sparse")},
        {QStringLiteral("catalogRevision"), qulonglong(71)},
        {QStringLiteral("baseSelectionRevision"), qulonglong(1)},
        {QStringLiteral("selectionRevision"), qulonglong(3)},
        {QStringLiteral("changes"), QVariantList{QVariantMap{
             {QStringLiteral("index"), 9999},
             {QStringLiteral("entryId"), selectedId},
             {QStringLiteral("selected"), false},
         }}},
        {QStringLiteral("panel"), left},
    });
    QCOMPARE(session->selectionRevision(), qulonglong(2));
    QVERIFY(session->isSelectedAt(9999));
    QCOMPARE(dataChanged.size(), 1);
}

void F4GalleryBridgeTests::viewerIgnoresSemanticPresentation()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVariantMap scene = testScene();
    bridge.synchronizeScene(scene);

    bridge.requestOpen(0, QStringLiteral("left:one"), 7, true, 42);
    bridge.synchronizeScene(scene);
    QVERIFY(bridge.viewerVisible());

    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("active"), false);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);
    QVERIFY(!bridge.viewerVisible());

    panel.insert(QStringLiteral("active"), true);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, true, 42);
    bridge.synchronizeScene(scene);
    QVERIFY(bridge.viewerVisible());

    panel.insert(QStringLiteral("presentation"), QStringLiteral("list"));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(scene);
    QVERIFY(bridge.viewerVisible());
}

void F4GalleryBridgeTests::rejectedCursorRestoresAuthoritativeState()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:one"));
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // GalleryPanel moves locally first. The catalog advances before Go can
    // apply the cursor action, so that action is rejected against revision 43.
    // The newer authoritative scene must restore its cursor immediately even
    // though the bridge also retries the same stable identity at revision 43.
    session->activateIndex(1);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));
    bridge.requestCursor(0, QStringLiteral("left:two"), 9, 42);

    QVariantMap advanced = testScene();
    QVariantMap shell = advanced.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advanced.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advanced);

    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:one"));
    QCOMPARE(session->currentIndex(), 0);
    QCOMPARE(actions.size(), 2);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(43));
}

void F4GalleryBridgeTests::vfsUsesUnifiedSessionWithoutPreviews()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), 2);

    QVariantMap vfsScene = testScene();
    QVariantMap shell = vfsScene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("sourceKind"), QStringLiteral("vfs"));
    panel.insert(QStringLiteral("previewCapable"), false);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    vfsScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(vfsScene);

    QCOMPARE(session->model()->rowCount(), 2);
    QCOMPARE(session->catalogRevision(), qulonglong(42));
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, true, 42);
    QVERIFY(!bridge.viewerVisible());

    // Returning to a previewable local source at the same revision refreshes
    // the source capabilities without reconstructing the renderer.
    bridge.synchronizeScene(testScene());
    QCOMPARE(session->model()->rowCount(), 2);
    QCOMPARE(session->entryIdAt(0), QStringLiteral("left:one"));
}

void F4GalleryBridgeTests::vfsResourceDescriptorsRemainOpaqueAndPreviewable()
{
    const QString version = QStringLiteral("strong:rev/α?etag=\"")
        + QChar(u'\0') + QStringLiteral("tail");
    QVariantMap sourceDescriptor{
        {QStringLiteral("resourceId"), QStringLiteral("opaque:panel/7/image")},
        {QStringLiteral("sourceKey"), QStringLiteral("s3:bucket/key.jpg")},
        {QStringLiteral("version"), version},
        {QStringLiteral("versionStrength"), QStringLiteral("strong")},
        {QStringLiteral("storageClass"), QStringLiteral("remote")},
        {QStringLiteral("accessProfile"), QStringLiteral("nativeRange")},
        {QStringLiteral("mimeType"), QStringLiteral("image/jpeg")},
        {QStringLiteral("size"), qlonglong(123456789)},
        {QStringLiteral("sizeKnown"), true},
    };
    QVariantMap panel{
        {QStringLiteral("entries"), QVariantList{QVariantMap{
             {QStringLiteral("entryId"), QStringLiteral("vfs:image")},
             {QStringLiteral("index"), 4},
             {QStringLiteral("name"), QStringLiteral("remote.jpg")},
             {QStringLiteral("isImage"), true},
             {QStringLiteral("source"), sourceDescriptor},
        }}},
    };

    F4GalleryBridge normalizationBridge(nullptr);
    const QVariantMap normalized = normalizationBridge.normalizedEntries(panel)
                                       .constFirst().toMap();
    QCOMPARE(normalized.value(QStringLiteral("resourceId")),
             sourceDescriptor.value(QStringLiteral("resourceId")));
    QCOMPARE(normalized.value(QStringLiteral("sourceKey")),
             sourceDescriptor.value(QStringLiteral("sourceKey")));
    QCOMPARE(normalized.value(QStringLiteral("contentVersion")).toString(),
             version);
    QCOMPARE(normalized.value(QStringLiteral("version")).toString(), version);
    QCOMPARE(normalized.value(QStringLiteral("versionStrength")),
             sourceDescriptor.value(QStringLiteral("versionStrength")));
    QCOMPARE(normalized.value(QStringLiteral("storageClass")),
             sourceDescriptor.value(QStringLiteral("storageClass")));
    QCOMPARE(normalized.value(QStringLiteral("accessProfile")),
             sourceDescriptor.value(QStringLiteral("accessProfile")));
    QCOMPARE(normalized.value(QStringLiteral("mimeType")),
             sourceDescriptor.value(QStringLiteral("mimeType")));
    QCOMPARE(normalized.value(QStringLiteral("size")).toLongLong(),
             qlonglong(123456789));

    QVariantMap scene = testScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    panel.insert(QStringLiteral("id"), QStringLiteral("vfs-panel"));
    panel.insert(QStringLiteral("side"), 0);
    panel.insert(QStringLiteral("active"), true);
    panel.insert(QStringLiteral("path"), QStringLiteral("s3:/bucket"));
    panel.insert(QStringLiteral("sourceKind"), QStringLiteral("vfs"));
    panel.insert(QStringLiteral("previewCapable"), true);
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(99));
    panel.insert(QStringLiteral("selectionRevision"), qulonglong(1));
    panel.insert(QStringLiteral("cursor"), 4);
    panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("vfs:image"));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);

    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), 1);
    const int versionRole = session->model()->roleNames().key(
        QByteArrayLiteral("versionToken"), -1);
    QVERIFY(versionRole >= 0);
    QCOMPARE(session->model()->data(session->model()->index(0, 0),
                                    versionRole).toString(),
             version);
    bridge.requestOpen(0, QStringLiteral("vfs:image"), 4, true, 99);
    QVERIFY(bridge.viewerVisible());
}

void F4GalleryBridgeTests::fileFieldUpdatesAreBatchedAndDeduplicated()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    const QVariantMap first{
        {QStringLiteral("sourceKey"), QStringLiteral("file:/tmp/one.jpg")},
        {QStringLiteral("sourceVersion"), QStringLiteral("mtime:1:size:10")},
        {QStringLiteral("generation"), qulonglong(7)},
        {QStringLiteral("complete"), true},
        {QStringLiteral("values"), QVariantMap{
             {QStringLiteral("exif.iso"), 200},
         }},
    };
    const QVariantMap second{
        {QStringLiteral("sourceKey"), QStringLiteral("file:/tmp/two.png")},
        {QStringLiteral("sourceVersion"), QStringLiteral("mtime:2:size:20")},
        {QStringLiteral("generation"), qulonglong(7)},
        {QStringLiteral("complete"), true},
        {QStringLiteral("values"), QVariantMap{
             {QStringLiteral("exif.iso"), 400},
         }},
    };
    emit session->fileFieldsRead(first);
    emit session->fileFieldsReadBatch(QVariantList{second, first});
    emit session->fileFieldsRead(second);

    QTRY_COMPARE(actions.size(), 1);
    const QVariantMap action = actions.constFirst().constFirst().toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.fileFields.updateBatch"));
    QCOMPARE(action.value(QStringLiteral("side")).toInt(), 0);
    QCOMPARE(action.value(QStringLiteral("panelId")).toString(),
             QStringLiteral("panel-left-a"));
    const QVariantList updates = action.value(QStringLiteral("updates")).toList();
    QCOMPARE(updates.size(), 2);
    QCOMPARE(updates.at(0).toMap().value(QStringLiteral("sourceKey")).toString(),
             QStringLiteral("file:/tmp/one.jpg"));
    QCOMPARE(updates.at(1).toMap().value(QStringLiteral("sourceKey")).toString(),
             QStringLiteral("file:/tmp/two.png"));
}

void F4GalleryBridgeTests::staleCursorIntentRetriesAgainstNewCatalog()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestCursor(0, QStringLiteral("left:two"), 9, 42);
    QCOMPARE(actions.size(), 1);

    QVariantMap advancedScene = testScene();
    QVariantMap shell = advancedScene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advancedScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advancedScene);

    QCOMPARE(actions.size(), 2);
    const QVariantMap retry = actions.constLast().constFirst().toMap();
    QCOMPARE(retry.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QCOMPARE(retry.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(retry.value(QStringLiteral("index")).toInt(), 9);
    QCOMPARE(retry.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(43));

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:one"));

    panel.insert(QStringLiteral("cursor"), 9);
    panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("left:two"));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advancedScene.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advancedScene);

    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(actions.size(), 2);
}

void F4GalleryBridgeTests::activationSceneDoesNotSnapPendingCursorBackward()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    const QVariantMap initial = testScene();
    bridge.synchronizeScene(initial);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);

    session->activateIndex(1);
    bridge.requestCursor(0, QStringLiteral("left:two"), 9, 42);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));

    // An activation-only scene can still race with a pending cursor intent
    // and carry the previous cursor. Keep the local target until the cursor
    // acknowledgement itself arrives.
    bridge.synchronizeScene(initial);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));
    QCOMPARE(session->currentIndex(), 1);

    QVariantMap acknowledged = initial;
    QVariantMap shell = acknowledged.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("cursor"), 9);
    panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("left:two"));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    acknowledged.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(acknowledged);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));

    // Once acknowledged, a later authoritative cursor change is applied;
    // the bridge is no longer masking it as a pending local intent.
    bridge.synchronizeScene(initial);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:one"));
}

void F4GalleryBridgeTests::nonImageOpenUsesCurrentStableCatalogImmediately()
{
    F4GalleryBridge bridge(nullptr);
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // The persistent bridge has already consumed revision 42, while a QML
    // Loader can finish an interaction with the preceding bound revision.
    // A non-image open is an unrevisioned stable-ID intent and must leave
    // immediately instead of waiting for a cursor scene which may never exist.
    bridge.requestOpen(0, QStringLiteral("left:two"), 9, false, 41);
    QCOMPARE(actions.size(), 1);
    const QVariantMap open = actions.constFirst().constFirst().toMap();
    QCOMPARE(open.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.open"));
    QCOMPARE(open.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(open.value(QStringLiteral("index")).toInt(), 9);
    QVERIFY(!open.contains(QStringLiteral("catalogRevision")));

    QVariantMap advanced = testScene();
    QVariantMap shell = advanced.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advanced.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advanced);

    QCOMPARE(actions.size(), 1);

    panel.insert(QStringLiteral("cursor"), 9);
    panel.insert(QStringLiteral("cursorEntryId"), QStringLiteral("left:two"));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advanced.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advanced);

    QCOMPARE(actions.size(), 1);

    // Repeated identical scenes do not duplicate a dispatched open.
    bridge.synchronizeScene(advanced);
    QCOMPARE(actions.size(), 1);

    // Once dispatched, later unrelated catalog revisions cannot relaunch an
    // external application. The open is an unrevisioned stable-ID operation
    // and its pending intent has already been cleared.
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(44));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advanced.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advanced);
    QCOMPARE(actions.size(), 1);
    bridge.synchronizeScene(advanced);
    QCOMPARE(actions.size(), 1);
}

void F4GalleryBridgeTests::repeatedOpenQueuesAndReplaysEachNavigation()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    QVariantMap source = testScene();
    QVariantMap sourceShell = source.value(QStringLiteral("shell")).toMap();
    QVariantMap sourcePanel = sourceShell.value(QStringLiteral("panels"))
                                  .toList().constFirst().toMap();
    QVariantList sourceEntries = sourcePanel.value(
        QStringLiteral("entries")).toList();
    QVariantMap sourceDirectory = sourceEntries.constFirst().toMap();
    sourceDirectory.insert(QStringLiteral("isDir"), true);
    sourceDirectory.insert(QStringLiteral("isImage"), false);
    sourceEntries[0] = sourceDirectory;
    sourcePanel.insert(QStringLiteral("entries"), sourceEntries);
    sourceShell.insert(QStringLiteral("panels"), QVariantList{sourcePanel});
    source.insert(QStringLiteral("shell"), sourceShell);
    bridge.synchronizeScene(source);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // The authoritative cursor lets the first open leave immediately.
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.constFirst().constFirst().toMap()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.open"));

    // A held Enter key keeps targeting the old delegate until the new base
    // catalog arrives. Every physical repeat is retained as a count; none is
    // dispatched against a transient destination cursor.
    for (int repeat = 0; repeat < 3; ++repeat) {
        bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42, true);
    }
    QCOMPARE(actions.size(), 1);

    // The first destination frame selects `..`. Replaying one queued event is
    // correct here: it opens the destination's actual cached cursor, while
    // the other two repeats remain queued for the following transitions.
    QVariantMap destination = source;
    QVariantMap shell = destination.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("path"), QStringLiteral("/tmp/child"));
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    panel.insert(QStringLiteral("loading"), true);
    panel.insert(QStringLiteral("cursor"), 0);
    panel.insert(QStringLiteral("cursorEntryId"),
                 QStringLiteral("child:up"));
    panel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("child:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true},
                    {QStringLiteral("isUp"), true}},
    });
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    destination.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(destination);

    QCOMPARE(session->currentPath(), QStringLiteral("/tmp/child"));
    QCOMPARE(actions.size(), 2);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.open"));
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("child:up"));

    // The replay above is now opening the parent. The second and third
    // queued physical repeats must survive that replacement in-flight action.
    panel.insert(QStringLiteral("path"), QStringLiteral("/tmp"));
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(44));
    panel.insert(QStringLiteral("loading"), true);
    panel.insert(QStringLiteral("cursor"), 1);
    panel.insert(QStringLiteral("cursorEntryId"),
                 QStringLiteral("parent:child"));
    panel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{{QStringLiteral("entryId"), QStringLiteral("parent:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true},
                    {QStringLiteral("isUp"), true}},
        QVariantMap{{QStringLiteral("entryId"), QStringLiteral("parent:child")},
                    {QStringLiteral("index"), 1},
                    {QStringLiteral("name"), QStringLiteral("child")},
                    {QStringLiteral("isDir"), true}},
    });
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    destination.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(destination);
    QCOMPARE(actions.size(), 3);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.open"));
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("parent:child"));

    panel.insert(QStringLiteral("path"), QStringLiteral("/tmp/child"));
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(45));
    panel.insert(QStringLiteral("cursor"), 0);
    panel.insert(QStringLiteral("cursorEntryId"),
                 QStringLiteral("child:up"));
    panel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{{QStringLiteral("entryId"), QStringLiteral("child:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true},
                    {QStringLiteral("isUp"), true}},
    });
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    destination.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(destination);

    QCOMPARE(actions.size(), 4);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("child:up"));
}

void F4GalleryBridgeTests::repeatedDirectoryOpenReplaysAfterDestinationCursorReady()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    // Model a real directory row. The bridge must know that the first open
    // changes the path; otherwise it treats the held Enter as a repeat that
    // may be replayed against the destination catalog.
    QVariantMap source = testScene();
    QVariantMap sourceShell = source.value(QStringLiteral("shell")).toMap();
    QVariantMap sourcePanel = sourceShell.value(QStringLiteral("panels"))
                                  .toList().constFirst().toMap();
    QVariantList sourceEntries = sourcePanel.value(
        QStringLiteral("entries")).toList();
    QVariantMap sourceDirectory = sourceEntries.constFirst().toMap();
    sourceDirectory.insert(QStringLiteral("isDir"), true);
    sourceDirectory.insert(QStringLiteral("isImage"), false);
    sourceEntries[0] = sourceDirectory;
    sourcePanel.insert(QStringLiteral("entries"), sourceEntries);
    sourceShell.insert(QStringLiteral("panels"), QVariantList{sourcePanel});
    source.insert(QStringLiteral("shell"), sourceShell);

    bridge.synchronizeScene(source);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42);
    QCOMPARE(actions.size(), 1);

    // A held Enter reaches QML as an auto-repeat while the directory-open
    // action is still in flight. It is retained and replayed against the
    // destination cursor once that cursor is ready.
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42, true);
    QCOMPARE(actions.size(), 1);

    QVariantMap destination = source;
    QVariantMap destinationShell = destination.value(
        QStringLiteral("shell")).toMap();
    QVariantMap destinationPanel = destinationShell.value(
        QStringLiteral("panels")).toList().constFirst().toMap();
    destinationPanel.insert(QStringLiteral("path"),
                            QStringLiteral("/tmp/child"));
    destinationPanel.insert(QStringLiteral("catalogRevision"),
                            qulonglong(43));
    destinationPanel.insert(QStringLiteral("loading"), true);
    destinationPanel.insert(QStringLiteral("catalogProvisional"), false);
    destinationPanel.insert(QStringLiteral("cursor"), 0);
    destinationPanel.insert(QStringLiteral("cursorEntryId"),
                            QStringLiteral("child:up"));
    destinationPanel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("child:up")},
            {QStringLiteral("index"), 0},
            {QStringLiteral("name"), QStringLiteral("..")},
            {QStringLiteral("isDir"), true},
            {QStringLiteral("isUp"), true},
        },
    });
    destinationShell.insert(QStringLiteral("panels"),
                            QVariantList{destinationPanel});
    destination.insert(QStringLiteral("shell"), destinationShell);

    // Start reading the next directory while QML commits the current one.
    // This still uses the reconciled destination cursor exactly once.
    int opensAtCommit = -1;
    connect(&bridge, &F4GalleryBridge::panelPresentationTransactionFinished,
            &bridge, [&](int side) {
                if (side == 0)
                    opensAtCommit = actions.size();
            });
    bridge.synchronizeScene(destination);
    QCOMPARE(opensAtCommit, 2);
    QCOMPARE(actions.size(), 2);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("child:up"));
}

void F4GalleryBridgeTests::repeatedParentOpenWaitsForCachedCursorBeforeReplay()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    // The source cursor is on the parent row. The first destination frame
    // contains only the provisional `..` row; the cached listing then restores
    // the just-left directory as the actual cursor target.
    QVariantMap source = testScene();
    QVariantMap sourceShell = source.value(QStringLiteral("shell")).toMap();
    QVariantMap sourcePanel = sourceShell.value(QStringLiteral("panels"))
                                  .toList().constFirst().toMap();
    QVariantList sourceEntries = sourcePanel.value(
        QStringLiteral("entries")).toList();
    QVariantMap parentRow = sourceEntries.constFirst().toMap();
    parentRow.insert(QStringLiteral("name"), QStringLiteral(".."));
    parentRow.insert(QStringLiteral("isDir"), true);
    parentRow.insert(QStringLiteral("isUp"), true);
    sourceEntries[0] = parentRow;
    sourcePanel.insert(QStringLiteral("path"),
                       QStringLiteral("/tmp/child"));
    sourcePanel.insert(QStringLiteral("entries"), sourceEntries);
    sourceShell.insert(QStringLiteral("panels"), QVariantList{sourcePanel});
    source.insert(QStringLiteral("shell"), sourceShell);

    bridge.synchronizeScene(source);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42);
    QCOMPARE(actions.size(), 1);

    bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42, true);
    QCOMPARE(actions.size(), 1);

    QVariantMap destination = source;
    QVariantMap destinationShell = destination.value(
        QStringLiteral("shell")).toMap();
    QVariantMap destinationPanel = destinationShell.value(
        QStringLiteral("panels")).toList().constFirst().toMap();
    destinationPanel.insert(QStringLiteral("path"), QStringLiteral("/tmp"));
    destinationPanel.insert(QStringLiteral("catalogRevision"),
                            qulonglong(43));
    destinationPanel.insert(QStringLiteral("loading"), true);
    destinationPanel.insert(QStringLiteral("cursor"), 0);
    destinationPanel.insert(QStringLiteral("cursorEntryId"),
                            QStringLiteral("parent:up"));
    destinationPanel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("parent:up")},
            {QStringLiteral("index"), 0},
            {QStringLiteral("name"), QStringLiteral("..")},
            {QStringLiteral("isDir"), true},
            {QStringLiteral("isUp"), true},
        },
    });
    destinationShell.insert(QStringLiteral("panels"),
                            QVariantList{destinationPanel});
    destination.insert(QStringLiteral("shell"), destinationShell);
    bridge.synchronizeScene(destination);
    QCOMPARE(actions.size(), 1);

    // Another physical repeat is queued too; it must not be applied to the
    // transient `..` row.
    bridge.requestOpen(0, QStringLiteral("parent:up"), 0, false, 43, true);
    QCOMPARE(actions.size(), 1);

    destinationPanel.insert(QStringLiteral("catalogRevision"),
                            qulonglong(44));
    destinationPanel.insert(QStringLiteral("cursor"), 1);
    destinationPanel.insert(QStringLiteral("cursorEntryId"),
                            QStringLiteral("parent:child"));
    destinationPanel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("parent:up")},
            {QStringLiteral("index"), 0},
            {QStringLiteral("name"), QStringLiteral("..")},
            {QStringLiteral("isDir"), true},
            {QStringLiteral("isUp"), true},
        },
        QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("parent:child")},
            {QStringLiteral("index"), 1},
            {QStringLiteral("name"), QStringLiteral("child")},
            {QStringLiteral("isDir"), true},
        },
    });
    destinationShell.insert(QStringLiteral("panels"),
                            QVariantList{destinationPanel});
    destination.insert(QStringLiteral("shell"), destinationShell);
    bridge.synchronizeScene(destination);

    QCOMPARE(actions.size(), 2);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("parent:child"));
}

void F4GalleryBridgeTests::repeatedOpenReplaysAgainstUsefulLocalPreview()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    QVariantMap source = testScene();
    QVariantMap sourceShell = source.value(QStringLiteral("shell")).toMap();
    QVariantMap sourcePanel = sourceShell.value(QStringLiteral("panels"))
                                  .toList().constFirst().toMap();
    QVariantList sourceEntries = sourcePanel.value(QStringLiteral("entries")).toList();
    QVariantMap sourceDirectory = sourceEntries.constFirst().toMap();
    sourceDirectory.insert(QStringLiteral("isDir"), true);
    sourceDirectory.insert(QStringLiteral("isImage"), false);
    sourceEntries[0] = sourceDirectory;
    sourcePanel.insert(QStringLiteral("entries"), sourceEntries);
    sourceShell.insert(QStringLiteral("panels"), QVariantList{sourcePanel});
    source.insert(QStringLiteral("shell"), sourceShell);
    bridge.synchronizeScene(source);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42);
    QCOMPARE(actions.size(), 1);
    bridge.requestOpen(0, QStringLiteral("left:one"), 7, false, 42, true);
    QCOMPARE(actions.size(), 1);

    QVariantMap destination = testScene();
    QVariantMap shell = destination.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("path"),
                 QStringLiteral("C:/Windows/WinSxS"));
    panel.insert(QStringLiteral("sourceKind"), QStringLiteral("local"));
    panel.insert(QStringLiteral("previewCapable"), true);
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    panel.insert(QStringLiteral("catalogProvisional"), true);
    panel.insert(QStringLiteral("loading"), false);
    panel.insert(QStringLiteral("cursor"), 0);
    panel.insert(QStringLiteral("cursorEntryId"),
                 QStringLiteral("preview:up"));
    panel.insert(QStringLiteral("entries"), QVariantList{
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("preview:up")},
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("name"), QStringLiteral("..")},
                    {QStringLiteral("isDir"), true}},
        QVariantMap{{QStringLiteral("entryId"),
                     QStringLiteral("preview:first")},
                    {QStringLiteral("index"), 1},
                    {QStringLiteral("name"), QStringLiteral("amd64_first")},
                    {QStringLiteral("isDir"), true}},
    });
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    destination.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(destination);

    QCOMPARE(session->currentPath(), QStringLiteral("C:/Windows/WinSxS"));
    QVERIFY(session->catalogReady());
    // The preview row has a stable destination identity, so the one latched
    // Enter repeat can open it immediately instead of waiting for all 30k
    // names to finish enumerating.
    QCOMPARE(actions.size(), 2);
    const QVariantMap replay = actions.constLast().constFirst().toMap();
    QCOMPARE(replay.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.open"));
    QCOMPARE(replay.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("preview:up"));
}

void F4GalleryBridgeTests::panelCatalogRowsRequestStartsAtFirstMissingRow()
{
    F4GalleryBridge bridge(nullptr);
    F4GalleryBridge::SideState &state = bridge.m_panelSessions.catalog(0);
    state.initialized = true;
    state.panelId = QStringLiteral("paged-preview");
    state.currentPath = QStringLiteral("C:\\Windows\\WinSxS");
    state.catalogRevision = 17;
    state.catalogRowsDeferred = true;
    state.totalCount = 29'291;
    state.cursorIndex = 0;
    state.catalogRowsVisibleFirst = 0;
    state.catalogRowsVisibleLast = 39;
    for (int row = 0; row < 48; ++row) {
        QVERIFY(F4GalleryBridge::setCatalogEntry(
            state, row, QVariantMap{
                {QStringLiteral("entryId"),
                 QStringLiteral("preview-%1").arg(row)},
                {QStringLiteral("index"), row},
            }));
    }

    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogRowsRequested);
    bridge.requestPanelCatalogRows(0);
    QCOMPARE(requests.size(), 1);
    const QVariantMap request = requests.constFirst().at(0).toMap();
    QCOMPARE(request.value(QStringLiteral("offset")).toInt(), 48);
    QCOMPARE(request.value(QStringLiteral("limit")).toInt(), 64);
    QCOMPARE(state.catalogRowsRequestOffset, 48);
    QCOMPARE(state.catalogRowsRequestLimit, 64);
}

void F4GalleryBridgeTests::distantViewportPrecedesOverscan()
{
    F4GalleryBridge bridge(nullptr);
    auto &state = bridge.m_panelSessions.catalog(0);
    state.initialized = state.catalogRowsDeferred = true;
    state.panelId = "large-folder";
    state.totalCount = 1000000;
    state.catalogRowsVisibleFirst = 600000;
    state.catalogRowsVisibleLast = 600143;
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogRowsRequested);
    bridge.requestPanelCatalogRows(0);
    QCOMPARE(requests.size(), 1);
    const auto request = requests.first().first().toMap();
    QCOMPARE(request.value("offset").toInt(), 600000);
    QVERIFY(request.value("limit").toInt() >= 144);
    QVERIFY(request.value("limit").toInt() <= 256);
    QVERIFY(request.value("visible").toBool());
}

void F4GalleryBridgeTests::scrollbarSeekKeepsPaintedRows_data()
{
    QTest::addColumn<QString>("mode");
    QTest::newRow("vertical") << QStringLiteral("details");
    QTest::newRow("horizontal") << QStringLiteral("columns");
}

void F4GalleryBridgeTests::scrollbarSeekKeepsPaintedRows()
{
    QFETCH(QString, mode);
    exercisePagedPanel(mode, false);
}

void F4GalleryBridgeTests::heldPageKeysKeepPaintedRows_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<bool>("replyWhileHeld");
    QTest::newRow("details-delayed") << QStringLiteral("details") << false;
    QTest::newRow("columns-delayed") << QStringLiteral("columns") << false;
    QTest::newRow("details-streaming") << QStringLiteral("details") << true;
    QTest::newRow("columns-streaming") << QStringLiteral("columns") << true;
}

void F4GalleryBridgeTests::heldPageKeysKeepPaintedRows()
{
    QFETCH(QString, mode);
    exercisePagedPanel(mode, true);
}

void F4GalleryBridgeTests::exercisePagedPanel(const QString &mode, bool pageKeys)
{
    const bool horizontal = mode == "columns";
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4IconSet icons;
    engine.addImageProvider(icons.providerId(), new F4IconProvider);
    F4GalleryBridge bridge(&engine, nullptr, &icons);
    QQuickView view(&engine, nullptr);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(740, 410);
    constexpr int total = 30000;
    QVariantMap panel = deferredPanel("seek", 0, true, 192, 7, 11);
    // Branch rows arrive with the parent folder already available to the
    // local cursor, including while it waits for a new page of filenames.
    const auto parentFor = [](int row) { return QString("reports/sub-%1").arg(row); };
    if (pageKeys) {
        panel["path"] = "branch:";
        auto entries = panel.value("entries").toList();
        for (int i = 0; i < entries.size(); ++i) {
            auto row = entries[i].toMap();
            row["displayFields"] = QVariantMap{{"branchParent", parentFor(i)}};
            entries[i] = row;
        }
        panel["entries"] = entries;
    }
    panel.insert("galleryLayoutMode", mode);
    panel.insert("galleryColumnCount", 3);
    panel.insert("galleryDensity", 22);
    panel.insert("catalogRowsDeferred", true);
    panel.insert("totalCount", total);
    bridge.synchronizePanelCatalog(panel);
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
        {"bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))},
        {"iconProvider", QVariant::fromValue(static_cast<QObject *>(&icons))},
        {"panel", panel}, {"devicePixelRatio", view.devicePixelRatio()},
        {"width", 740}, {"height", 410}}));
    QVERIFY2(host, qPrintable(component.errorString()));
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *layout = host->findChild<QQuickItem *>("galleryViewportItem");
    auto *bar = host->findChild<QQuickItem *>(horizontal
        ? "galleryPanelColumnsScrollBar" : "galleryPanelScrollBar");
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(layout && bar && session);
    QTRY_VERIFY(bar->isVisible());
    auto *thumb = bar->findChild<QQuickItem *>("galleryScrollBarHandle");
    QVERIFY(thumb);
    const auto thumbPoint = [&] { return thumb->mapToScene(thumb->boundingRect().center()).toPoint(); };
    const auto point = [&](qreal fraction) {
        return bar->mapToScene(QPointF(bar->width() * (horizontal ? fraction : .5),
                                     bar->height() * (horizontal ? .5 : fraction))).toPoint();
    };
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogRowsRequested);
    const auto deliver = [&](QVariantMap request) {
        const int offset = request.value("offset").toInt();
        QVariantList rows;
        for (int i = 0; i < request.value("limit").toInt(); ++i) {
            const int row = offset + i;
            rows.append(QVariantMap{{"index", row}, {"entryId", QString("seek:entry:%1").arg(row)},
                {"name", QString("item-%1.txt").arg(row)},
                {"displayFields", QVariantMap{{"branchParent", parentFor(row)}}},
                {"displayBaseName", QString("item-%1").arg(row)}, {"displayExtension", "txt"}});
        }
        request.insert("entries", rows);
        request.insert("type", "panel_catalog_rows");
        request.insert("total", total);
        bridge.handlePanelCatalogRowsMessage(request);
    };
    const qreal dpr = view.devicePixelRatio();
    const auto verifyAlignment = [&](QQuickItem *label) {
        const QPointF origin = label->mapToScene(QPointF());
        const QPointF physical = origin * dpr;
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
            && qAbs(physical.y() - qRound64(physical.y())) < .001,
            qPrintable(QString("%1 physical origin %2,%3 at offset %4")
                .arg(label->objectName()).arg(physical.x(), 0, 'f', 6)
                .arg(physical.y(), 0, 'f', 6).arg(layout->property("contentY").toReal())));
        QCOMPARE(label->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(label->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    };
    const auto verifyRows = [&] {
        const auto visible = layout->property("visibleIndexes").toList();
        QVERIFY(visible.size() > 3);
        for (const auto &index : visible) {
            const int row = index.toInt();
            QVERIFY2(!session->entryIdAt(row).isEmpty(),
                     qPrintable(QString("Unloaded row %1 visible at cursor %2")
                         .arg(row).arg(session->currentIndex())));
            auto *name = host->findChild<QQuickItem *>(QString("galleryBaseName-%1").arg(row));
            QVERIFY2(name && name->isVisible(), qPrintable(QString("Missing filename at row %1").arg(row)));
            QVERIFY(name->property("text").toString().contains(QString::number(row)));
            verifyAlignment(name);
            for (const auto *prefix : {"galleryExtension-", "gallerySize-",
                                      "galleryFallbackIcon-", "gallerySourceColorIcon-"}) {
                auto *item = host->findChild<QQuickItem *>(prefix + QString::number(row));
                if (item && item->isVisible())
                    verifyAlignment(item);
            }
        }
    };
    QTRY_VERIFY(host->findChild<QQuickItem *>("galleryBaseName-1"));
    // Measure the filenames independently of asynchronous icon resolution.
    const QRect content(qRound(34 * dpr), qRound(40 * dpr), qRound(120 * dpr), qRound(200 * dpr));
    const auto capture = [&](const QString &stage) {
        const QImage frame = view.grabWindow();
        if (qEnvironmentVariableIsSet("F4_SEEK_CAPTURE"))
            frame.save(qEnvironmentVariable("F4_SEEK_CAPTURE") + mode + "-" + stage + ".png");
        return frame.copy(content);
    };
    const QImage original = capture("start");
    QVERIFY(!original.isNull());
    verifyRows();
    if (pageKeys) {
        QFETCH(bool, replyWhileHeld);
        host->setProperty("panelActive", true);
        host->forceActiveFocus();
        auto *gallery = host->findChild<QQuickItem *>("embeddedGalleryPanel");
        QVERIFY(gallery);
        QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
        constexpr int count = 20;
        int step = 0;
        for (auto key : {Qt::Key_PageDown, Qt::Key_PageUp}) {
            const bool down = key == Qt::Key_PageDown;
            int previousIndex = session->currentIndex();
            QImage previousNames = view.grabWindow().copy(content);
            actions.clear();
            for (int i = 0; i < count; ++i) {
                QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, QString(), i != 0);
                QCoreApplication::sendEvent(&view, &press);
                QCoreApplication::processEvents();
                if (down && !i) {
                    step = session->currentIndex();
                    QVERIFY(step > 1);
                }
                // Check the actual filenames between key presses. A pending
                // page must not hide either the previous rows or their cursor.
                const int current = session->currentIndex();
                const auto names = view.grabWindow().copy(content);
                QVERIFY(!names.isNull());
                if (previousIndex == current)
                    QCOMPARE(names, previousNames);
                QCOMPARE(gallery->property("visualCursorIndex").toInt(), current);
                QCOMPARE(host->property("branchParentPath").toString(), parentFor(current));
                previousNames = names;
                previousIndex = current;
                verifyRows();
                if (QTest::currentTestFailed())
                    return;
                if (replyWhileHeld) {
                    if (!requests.isEmpty())
                        deliver(requests.takeFirst().first().toMap());
                    QTest::qWait(12);
                    verifyRows();
                }
            }
            const int target = down ? count * step : 0;
            if (down && replyWhileHeld)
                QVERIFY(session->currentIndex() > 192);
            if (down && !replyWhileHeld)
                QVERIFY(session->currentIndex() < 192);
            QVERIFY(actions.isEmpty());
            QTest::keyRelease(&view, key);
            for (int i = 0; i < count && session->currentIndex() != target; ++i) {
                QTRY_VERIFY_WITH_TIMEOUT(!requests.isEmpty(), 500);
                deliver(requests.takeFirst().first().toMap());
                QCoreApplication::processEvents();
                verifyRows();
            }
            QTRY_COMPARE(session->currentIndex(), target);
            QCOMPARE(gallery->property("visualCursorIndex").toInt(), target);
            QCOMPARE(host->property("branchParentPath").toString(), parentFor(target));
            QVERIFY(!session->entryIdAt(target).isEmpty());
            QTRY_COMPARE(actions.size(), 1);
            const auto action = actions.first().first().toMap();
            QCOMPARE(action.value("action").toString(), "panel.cursor");
            QCOMPARE(action.value("entryId").toString(), session->entryIdAt(target));
            QCOMPARE(action.value("index").toInt(), target);
            QVERIFY(!capture(down ? "page-down" : "page-up").isNull());
            verifyRows();
        }
        if (!replyWhileHeld) {
            // Return to the top while the earlier page is still in flight.
            // A late reply must not apply the abandoned destination.
            if (!requests.isEmpty()) {
                deliver(requests.takeFirst().first().toMap());
                QCoreApplication::processEvents();
                QCOMPARE(session->currentIndex(), 0);
                QCOMPARE(layout->property("contentY").toReal(), 0.0);
            }
            auto *controller = gallery->property("viewportController").value<QObject *>();
            QVERIFY(controller);
            const auto waiting = [&] { return controller->property("pendingScrollOffset").toReal() >= 0; };
            for (int i = 0; i < count * 2 && !waiting(); ++i) {
                QKeyEvent press(QEvent::KeyPress, Qt::Key_PageDown, Qt::NoModifier, QString(), i != 0);
                QCoreApplication::sendEvent(&view, &press);
            }
            QVERIFY(waiting());
            QTest::keyRelease(&view, Qt::Key_PageDown);
            QTRY_VERIFY(!requests.isEmpty());
            const int lastDisplayed = session->currentIndex();
            QQuickItem other(view.contentItem());
            other.forceActiveFocus();
            QVERIFY(!gallery->hasActiveFocus());
            QVERIFY(!waiting());
            deliver(requests.takeFirst().first().toMap());
            QCoreApplication::processEvents();
            QCOMPARE(session->currentIndex(), lastDisplayed);
        }
        return;
    }
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, thumbPoint());
    QTest::mouseMove(&view, point(.35));
    QTRY_VERIFY(!requests.isEmpty());
    const auto first = requests.takeFirst().first().toMap();
    QVERIFY(first.value("offset").toInt() > 5000);
    // Keep the last complete viewport through two jumps with a slow reply.
    QCOMPARE(layout->property("contentY").toReal(), 0.0);
    QCOMPARE(capture("waiting"), original);
    QTest::mouseMove(&view, point(.80));
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, point(.80));
    deliver(first);
    QTRY_VERIFY(!requests.isEmpty());
    const auto target = requests.takeFirst().first().toMap();
    QVERIFY(target.value("offset").toInt() > 20000);
    QCOMPARE(layout->property("contentY").toReal(), 0.0);
    QCOMPARE(capture("stale"), original);
    deliver(target);
    const qreal extent = layout->property("contentHeight").toReal();
    QTRY_VERIFY(layout->property("contentY").toReal() > extent * .7);
    QVERIFY(capture("ready") != original);
    verifyRows();
    // Seeking to rows already in the model must commit synchronously.
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, thumbPoint());
    QTest::mouseMove(&view, point(.005));
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, point(.005));
    QCOMPARE(layout->property("contentY").toReal(), 0.0);
    QVERIFY(!view.grabWindow().isNull());
    verifyRows();

    // Moving the cursor or opening a folder supersedes a pending seek.
    auto *gallery = host->findChild<QQuickItem *>("embeddedGalleryPanel");
    QVERIFY(gallery);
    auto *controller = gallery->property("viewportController").value<QObject *>();
    QVERIFY(controller);
    const auto jump = [&] {
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, thumbPoint());
        QTest::mouseMove(&view, point(.55));
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, point(.55));
        QVERIFY(controller->property("pendingScrollOffset").toReal() > extent * .4);
    };
    jump();
    session->activateIndex(1);
    QCOMPARE(controller->property("pendingScrollOffset").toReal(), -1.0);
    QCOMPARE(bar->property("position").toReal(), 0.0);
    jump();
    panel.insert("path", "D:/metadata/other");
    panel.insert("catalogRevision", 8);
    bridge.synchronizePanelCatalog(panel);
    QCOMPARE(controller->property("pendingScrollOffset").toReal(), -1.0);
    QCOMPARE(bar->property("position").toReal(), 0.0);
    QCOMPARE(layout->property("contentY").toReal(), 0.0);
}

void F4GalleryBridgeTests::masonryBackfillsBeyondTheViewportAfterItsFirstFrame()
{
    F4GalleryBridge bridge(nullptr);
    auto &state = bridge.m_panelSessions.catalog(0);
    state.initialized = state.active = state.previewCapable = true;
    state.catalogRowsDeferred = state.metadataDeferred = true;
    state.panelId = QStringLiteral("photos");
    state.galleryLayoutMode = QStringLiteral("masonry");
    state.totalCount = 802;
    state.catalogRowsVisibleFirst = 0;
    state.catalogRowsVisibleLast = 35;
    for (int row = 0; row < 128; ++row) {
        QVERIFY(F4GalleryBridge::setCatalogEntry(state, row, QVariantMap{
            {QStringLiteral("entryId"), QString::number(row)},
            {QStringLiteral("index"), row},
        }));
    }
    QSignalSpy requests(&bridge, &F4GalleryBridge::panelCatalogRowsRequested);
    state.metadataAwaitingFrame = true;
    bridge.requestPanelCatalogRows(0);
    QCOMPARE(requests.size(), 0);
    state.metadataAwaitingFrame = false;
    state.galleryLayoutMode = QStringLiteral("details");
    bridge.requestPanelCatalogRows(0);
    QCOMPARE(requests.size(), 0);
    state.galleryLayoutMode = QStringLiteral("masonry");
    bridge.requestPanelCatalogRows(0);
    QCOMPARE(requests.size(), 1);
    QCOMPARE(state.catalogRowsRequestOffset, 128);
    QCOMPARE(state.catalogRowsRequestLimit, 64);

    state.metadataVisibleFirst = 0;
    state.metadataVisibleLast = 35;
    state.metadataPendingRanges = {{128, 192}};
    int offset = -1, limit = -1;
    bool urgent = true;
    QVERIFY(bridge.choosePanelCatalogMetadataRange(0, &offset, &limit, &urgent));
    QCOMPARE(offset, 128);
    QVERIFY(limit > 0);
    QVERIFY(!urgent);
}

void F4GalleryBridgeTests::rejectedPanelCatalogRowsRetryWhileSourceLoads()
{
    F4GalleryBridge bridge(nullptr);
    F4GalleryBridge::SideState &state = bridge.m_panelSessions.catalog(0);
    state.initialized = true;
    state.panelId = QStringLiteral("paged-loading");
    state.currentPath = QStringLiteral("/Users/zoin/Photos");
    state.catalogRevision = 23;
    state.catalogRowsDeferred = true;
    state.totalCount = 297;
    state.cursorIndex = 0;
    state.catalogRowsVisibleFirst = 0;
    state.catalogRowsVisibleLast = 39;
    for (int row = 0; row < 48; ++row) {
        QVERIFY(F4GalleryBridge::setCatalogEntry(
            state, row, QVariantMap{
                {QStringLiteral("entryId"),
                 QStringLiteral("preview-%1").arg(row)},
                {QStringLiteral("index"), row},
            }));
    }

    QSignalSpy requests(
        &bridge, &F4GalleryBridge::panelCatalogRowsRequested);
    bridge.requestPanelCatalogRows(0);
    QCOMPARE(requests.size(), 1);
    QCOMPARE(state.catalogRowsRequestOffset, 48);

    bridge.handlePanelCatalogRowsMessage({
        {QStringLiteral("type"),
         QStringLiteral("panel_catalog_rows_rejected")},
        {QStringLiteral("panelId"), state.panelId},
        {QStringLiteral("path"), state.currentPath},
        {QStringLiteral("catalogRevision"),
         QVariant::fromValue<qulonglong>(state.catalogRevision)},
        {QStringLiteral("offset"), 48},
        {QStringLiteral("retry"), true},
    });
    QVERIFY(!state.catalogRowsRequestInFlight);

    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 2, 1000);
    QCOMPARE(state.catalogRowsRequestOffset, 48);
    QCOMPARE(state.catalogRowsRequestLimit, 64);
}

void F4GalleryBridgeTests::groupedCatalogPagesInstallAtomically()
{
    F4GalleryBridge bridge(nullptr);
    F4GalleryBridge::SideState &state = bridge.m_panelSessions.catalog(0);
    state.initialized = true;
    state.panelId = QStringLiteral("grouped-panel");
    state.currentPath = QStringLiteral("C:/groups");
    state.catalogRevision = 91;
    state.totalCount = 513;
    state.groupsDeferred = true;
    state.groupCatalogReady = false;
    state.groupTotal = 513;

    QSignalSpy requests(&bridge, &F4GalleryBridge::panelGroupPageRequested);
    QSignalSpy installed(&bridge, &F4GalleryBridge::panelGroupCatalogChanged);
    auto page = [](int offset, int count) {
        QVariantList groups;
        groups.reserve(count);
        for (int index = 0; index < count; ++index) {
            const int group = offset + index;
            groups.push_back(QVariantMap{
                {QStringLiteral("key"), QStringLiteral("group-%1").arg(group)},
                {QStringLiteral("title"), QStringLiteral("Group %1").arg(group)},
                {QStringLiteral("startIndex"), group},
                {QStringLiteral("count"), 1},
            });
        }
        return groups;
    };

    bridge.requestPanelGroupPage(0);
    QCOMPARE(requests.size(), 1);
    QCOMPARE(state.groupPageRequestOffset, 0);
    QCOMPARE(state.groupPageRequestLimit, 512);
    bridge.handlePanelGroupPageMessage({
        {QStringLiteral("type"), QStringLiteral("panel_group_page")},
        {QStringLiteral("panelId"), state.panelId},
        {QStringLiteral("path"), state.currentPath},
        {QStringLiteral("catalogRevision"),
         QVariant::fromValue<qulonglong>(state.catalogRevision)},
        {QStringLiteral("offset"), 0},
        {QStringLiteral("limit"), 512},
        {QStringLiteral("total"), 513},
        {QStringLiteral("groups"), page(0, 512)},
    });
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 2, 1000);
    QCOMPARE(state.groupPageRequestOffset, 512);
    QCOMPARE(state.groupPageRequestLimit, 1);

    bridge.handlePanelGroupPageMessage({
        {QStringLiteral("type"), QStringLiteral("panel_group_page")},
        {QStringLiteral("panelId"), state.panelId},
        {QStringLiteral("path"), state.currentPath},
        {QStringLiteral("catalogRevision"),
         QVariant::fromValue<qulonglong>(state.catalogRevision)},
        {QStringLiteral("offset"), 512},
        {QStringLiteral("limit"), 1},
        {QStringLiteral("total"), 513},
        {QStringLiteral("groups"), page(512, 1)},
    });

    QVERIFY(state.groupCatalogReady);
    QVERIFY(!state.groupsDeferred);
    QCOMPARE(state.groupTotal, 513);
    QCOMPARE(state.groupDescriptors.size(), 513);
    QCOMPARE(state.groupDescriptors.first().toMap().value("key").toString(),
             QStringLiteral("group-0"));
    QCOMPARE(state.groupDescriptors.last().toMap().value("key").toString(),
             QStringLiteral("group-512"));
    QCOMPARE(installed.size(), 1);
}

void F4GalleryBridgeTests::groupedCatalogPagesAllowParentEntry()
{
    F4GalleryBridge bridge(nullptr);
    F4GalleryBridge::SideState &state = bridge.m_panelSessions.catalog(1);
    state.initialized = true;
    state.panelId = QStringLiteral("grouped-parent-panel");
    state.currentPath = QStringLiteral("C:/groups-parent");
    state.catalogRevision = 93;
    state.totalCount = 3;
    state.groupsDeferred = true;
    state.groupCatalogReady = false;
    state.groupTotal = 2;

    QSignalSpy requests(&bridge, &F4GalleryBridge::panelGroupPageRequested);
    bridge.requestPanelGroupPage(1);
    QCOMPARE(requests.size(), 1);
    QCOMPARE(state.groupPageRequestLimit, 2);
    bridge.handlePanelGroupPageMessage({
        {QStringLiteral("type"), QStringLiteral("panel_group_page")},
        {QStringLiteral("panelId"), state.panelId},
        {QStringLiteral("path"), state.currentPath},
        {QStringLiteral("catalogRevision"),
         QVariant::fromValue<qulonglong>(state.catalogRevision)},
        {QStringLiteral("offset"), 0},
        {QStringLiteral("limit"), 2},
        {QStringLiteral("total"), 2},
        {QStringLiteral("groups"), QVariantList{
            QVariantMap{{QStringLiteral("key"), QStringLiteral("first")},
                        {QStringLiteral("title"), QStringLiteral("First")},
                        {QStringLiteral("startIndex"), 1},
                        {QStringLiteral("count"), 1}},
            QVariantMap{{QStringLiteral("key"), QStringLiteral("second")},
                        {QStringLiteral("title"), QStringLiteral("Second")},
                        {QStringLiteral("startIndex"), 2},
                        {QStringLiteral("count"), 1}},
        }},
    });

    QVERIFY(state.groupCatalogReady);
    QVERIFY(!state.groupsDeferred);
    QCOMPARE(state.groupDescriptors.size(), 2);
    QCOMPARE(state.groupDescriptors.first().toMap().value("startIndex").toInt(),
             1);
}

void F4GalleryBridgeTests::malformedGroupedCatalogPageIsRejectedSafely()
{
    F4GalleryBridge bridge(nullptr);
    F4GalleryBridge::SideState &state = bridge.m_panelSessions.catalog(0);
    state.initialized = true;
    state.panelId = QStringLiteral("malformed-groups");
    state.currentPath = QStringLiteral("C:/groups");
    state.catalogRevision = 92;
    state.totalCount = 513;
    state.groupsDeferred = true;
    state.groupCatalogReady = false;
    state.groupTotal = 513;

    bridge.requestPanelGroupPage(0);
    QVariantList malformed;
    malformed.reserve(512);
    for (int index = 0; index < 512; ++index) {
        malformed.push_back(QVariantMap{
            {QStringLiteral("key"), index == 1
                ? QStringLiteral("group-0")
                : QStringLiteral("group-%1").arg(index)},
            {QStringLiteral("title"), QStringLiteral("Group")},
            {QStringLiteral("startIndex"), index},
            {QStringLiteral("count"), 1},
        });
    }
    bridge.handlePanelGroupPageMessage({
        {QStringLiteral("type"), QStringLiteral("panel_group_page")},
        {QStringLiteral("panelId"), state.panelId},
        {QStringLiteral("path"), state.currentPath},
        {QStringLiteral("catalogRevision"),
         QVariant::fromValue<qulonglong>(state.catalogRevision)},
        {QStringLiteral("offset"), 0},
        {QStringLiteral("limit"), 512},
        {QStringLiteral("total"), 513},
        {QStringLiteral("groups"), malformed},
    });

    QVERIFY(state.groupCatalogReady);
    QVERIFY(!state.groupsDeferred);
    QVERIFY(state.groupCatalogRejected);
    QVERIFY(!state.groupPageRequestInFlight);
    QVERIFY(state.groupDescriptors.isEmpty());
    QCOMPARE(state.groupTotal, 513);
}

void F4GalleryBridgeTests::quickViewPreferencesPersist()
{
    const auto previousOrganization = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName("f4-quickview-tests");
    const auto restoreOrganization = qScopeGuard([&] { QCoreApplication::setOrganizationName(previousOrganization); });
    QSettings settings;
    const auto oldBuiltin = settings.value("QuickView/useBuiltinF4Viewer");
    const auto oldHover = settings.value("QuickView/previewOnHover");
    const auto restore = qScopeGuard([&] {
        for (auto pair : {qMakePair(QString("QuickView/useBuiltinF4Viewer"), oldBuiltin), qMakePair(QString("QuickView/previewOnHover"), oldHover)}) {
            if (pair.second.isValid()) settings.setValue(pair.first, pair.second);
            else settings.remove(pair.first);
        }
    });
    settings.remove("QuickView");
    F4QuickViewPreferences defaults;
    QVERIFY(!defaults.builtin());
    QVERIFY(defaults.hover());
    QVERIFY(defaults.apply({{"useBuiltinF4Viewer", true}, {"previewOnHover", false}}));
    F4QuickViewPreferences restored;
    QVERIFY(restored.builtin());
    QVERIFY(!restored.hover());
}

void F4GalleryBridgeTests::panelThumbnailsPreferencesPersistPerSideAndApplyAtStartup()
{
    const auto previousOrganization = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName("f4-panel-preferences-tests");
    QSettings settings;
    const auto oldLeft = settings.value("Panels/leftThumbnailsEnabled");
    const auto oldRight = settings.value("Panels/rightThumbnailsEnabled");
    const auto restore = qScopeGuard([&] {
        if (oldLeft.isValid())
            settings.setValue("Panels/leftThumbnailsEnabled", oldLeft);
        else
            settings.remove("Panels/leftThumbnailsEnabled");
        if (oldRight.isValid())
            settings.setValue("Panels/rightThumbnailsEnabled", oldRight);
        else
            settings.remove("Panels/rightThumbnailsEnabled");
        settings.sync();
        QCoreApplication::setOrganizationName(previousOrganization);
    });

    settings.remove("Panels");
    F4PanelPreferences defaults;
    QVERIFY(defaults.thumbnailsEnabled(0));
    QVERIFY(defaults.thumbnailsEnabled(1));

    QVERIFY(defaults.setThumbnailsEnabled(0, false));
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    auto *preferences = qobject_cast<F4PanelPreferences *>(
        bridge.panelPreferences());
    QVERIFY(preferences);
    QVERIFY(!preferences->thumbnailsEnabled(0));
    QVERIFY(preferences->thumbnailsEnabled(1));
    auto *left = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    auto *right = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(1));
    QVERIFY(left && right);
    QVERIFY(!left->thumbnailsEnabled());
    QVERIFY(right->thumbnailsEnabled());

    QVERIFY(bridge.setPanelThumbnailsEnabled(1, false));
    QVERIFY(!right->thumbnailsEnabled());
    QVERIFY(!settings.value("Panels/rightThumbnailsEnabled", true).toBool());
    QVERIFY(bridge.setPanelThumbnailsEnabled(1, true));
    QVERIFY(right->thumbnailsEnabled());
    QVERIFY(settings.value("Panels/rightThumbnailsEnabled", false).toBool());
}

void F4GalleryBridgeTests::quickViewPreservesSessionAndSourceFocus()
{
    const auto previousOrganization = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName("f4-quickview-tests");
    const auto restoreOrganization = qScopeGuard([&] { QCoreApplication::setOrganizationName(previousOrganization); });
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    auto *preferences = qobject_cast<F4QuickViewPreferences *>(bridge.quickViewPreferences());
    QVERIFY(preferences);
    const auto oldValues = preferences->values();
    const auto restore = qScopeGuard([&] { preferences->apply(oldValues); });
    QVERIFY(preferences->apply({{"useBuiltinF4Viewer", false}, {"previewOnHover", true}}));
    auto scene = testScene();
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QVariantMap view{{"id", "quick-right"}, {"side", 1}, {"sourceSide", 0},
        {"sourcePanelId", "panel-left-a"}, {"catalogRevision", 42},
        {"entryId", "left:two"}, {"previewKind", "image"}, {"imageRenderer", "gallery"}};
    bridge.synchronizeQuickView(view);
    QVERIFY(bridge.viewerMounted());
    QVERIFY(!bridge.viewerVisible());
    QVERIFY(session->viewerOpen());
    QCOMPARE(bridge.viewerSession(), session);
    QCOMPARE(session->cursorEntryId(), QString("left:one"));
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QSignalSpy presentationChanges(&bridge, &F4GalleryBridge::viewerChanged);
    // The panel cursor moves before key release commits it to Go. Quick View
    // must present that image immediately, even while the shell still names
    // the previously hovered image.
    bridge.requestCursor(0, "left:one", 7, 42, true);
    QCOMPARE(actions.count(), 0);
    QCOMPARE(bridge.quickView().value("entryId").toString(), QString("left:one"));
    QVERIFY(!presentationChanges.isEmpty());
    bridge.synchronizeQuickView(view); // an old shell frame cannot undo it
    QCOMPARE(bridge.quickView().value("entryId").toString(), QString("left:one"));
    bridge.requestCursor(0, "left:two", 9, 42, true);
    QCOMPARE(bridge.quickView().value("entryId").toString(), QString("left:two"));
    bridge.requestViewerCursor("left:two", 9);
    QVERIFY(!actions.isEmpty());
    const auto action = actions.last().first().toMap();
    QVERIFY(!action.value("activate").toBool());
    bridge.requestOpen(0, "left:one", 7, true, 42);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSession(), session);
    bridge.settleViewer();
    QVERIFY(preferences->apply({{"useBuiltinF4Viewer", true}, {"previewOnHover", true}}));
    bridge.synchronizeQuickView(view);
    QCOMPARE(bridge.quickViewSide(), -1);
    QVERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSession(), session);
    QVERIFY(preferences->apply({{"useBuiltinF4Viewer", false}, {"previewOnHover", true}}));
    bridge.synchronizeQuickView(view);
    QCOMPARE(bridge.quickViewSide(), 1);
    bridge.collapseQuickView();
    bridge.settleViewer();
    QVERIFY(!bridge.viewerVisible());
    QVERIFY(bridge.viewerMounted());
    QVERIFY(session->viewerOpen());
    auto stale = view;
    stale["catalogRevision"] = 41;
    bridge.synchronizeQuickView(stale);
    QVERIFY(!bridge.viewerMounted());
    QVERIFY(!session->viewerOpen());
    bridge.synchronizeQuickView(view);
    QVERIFY(bridge.viewerMounted());
    bridge.synchronizeQuickView({});
    QVERIFY(!bridge.viewerMounted());
    QVERIFY(!session->viewerOpen());
}

void F4GalleryBridgeTests::stableActionsCarryRevisions()
{
    F4GalleryBridge bridge(nullptr);
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestCursor(0, QStringLiteral("left:two"), 9);

    QCOMPARE(actions.size(), 1);
    const QVariantMap action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(), QStringLiteral("panel.cursor"));
    QCOMPARE(action.value(QStringLiteral("side")).toInt(), 0);
    QCOMPARE(action.value(QStringLiteral("entryId")).toString(), QStringLiteral("left:two"));
    QCOMPARE(action.value(QStringLiteral("index")).toInt(), 9);
    QCOMPARE(action.value(QStringLiteral("catalogRevision")).toULongLong(), qulonglong(42));
}

void F4GalleryBridgeTests::directoryAuthoritySurvivesBridgeAndOpenTargetsFolder()
{
    QQmlEngine engine;
    auto provider = QSharedPointer<DirectoryPreviewFixture>::create();
    provider->names = {"one.jpg"};
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    options.directoryPreviewProvider = provider;
    options.storageNamespace = QStringLiteral("f4-qt-host");
    QVERIFY(ZoinGallery::GalleryRuntime::install(&engine, options));
    F4GalleryBridge bridge(&engine);
    QVariantMap panel = testScene().value("shell").toMap().value("panels").toList().first().toMap();
    panel["entries"] = QVariantList{previewFolder(0)};
    panel["totalCount"] = 1;
    panel["cursor"] = 0;
    panel["cursorEntryId"] = "folder-0";
    bridge.synchronizePanelCatalog(panel);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), 1);
    auto *source = dynamic_cast<ZoinGallery::GalleryCatalogSource *>(session->model());
    QVERIFY(source);
    QCOMPARE(provider->enumerations.load(), 0);
    source->requestDirectoryPreviews({0});
    QTRY_VERIFY(session->directoryPreviewModel(0));
    QTRY_COMPARE(session->directoryPreviewModel(0)->rowCount(), 1);
    QPointer<QAbstractItemModel> preview = session->directoryPreviewModel(0);
    const int enumerations = provider->enumerations.load();
    // Grouping replaces the catalog even when every folder has the same
    // extension. Stable directory authority must keep the live preview.
    panel["catalogRevision"] = panel.value("catalogRevision").toULongLong() + 1;
    panel["groupBy"] = "Extension";
    panel["groupTotal"] = 1;
    panel["groups"] = QVariantList{QVariantMap{
        {"key", "NoExtension"}, {"title", "No extension"},
        {"startIndex", 0}, {"count", 1}}};
    bridge.synchronizePanelCatalog(panel);
    source->requestDirectoryPreviews({0});
    QTest::qWait(30);
    QVERIFY(preview);
    QCOMPARE(session->directoryPreviewModel(0), preview.data());
    QCOMPARE(session->directoryPreviewModel(0)->rowCount(), 1);
    QCOMPARE(provider->enumerations.load(), enumerations);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    bridge.requestOpen(0, "folder-0", 0, false, 42);
    QTRY_VERIFY(!actions.isEmpty());
    QCOMPARE(actions.last().at(0).toMap().value("entryId").toString(), QStringLiteral("folder-0"));
    QVERIFY(!bridge.viewerVisible());
}

void F4GalleryBridgeTests::deferredCursorCommitsOnlyLatest()
{
    F4GalleryBridge bridge(nullptr);
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // Native key-repeat updates the optimistic cursor immediately, but only
    // the settled position crosses the MessagePack boundary to Go.
    bridge.requestCursor(0, QStringLiteral("left:two"), 9, 42, true);
    bridge.requestCursor(0, QStringLiteral("left:one"), 7, 42, true);
    bridge.requestCursor(0, QStringLiteral("left:two"), 9, 42, true);
    QCOMPARE(actions.size(), 0);

    bridge.requestCursor(0, QStringLiteral("left:two"), 9, 42, false);
    QCOMPARE(actions.size(), 1);
    const QVariantMap action = actions.constFirst().constFirst().toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.cursor"));
    QCOMPARE(action.value(QStringLiteral("side")).toInt(), 0);
    QCOMPARE(action.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(action.value(QStringLiteral("index")).toInt(), 9);
    QCOMPARE(action.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(42));

}

void F4GalleryBridgeTests::selectionIsAtomicAndRevisioned()
{
    F4GalleryBridge bridge(nullptr);
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestSelection(0,
                            QStringLiteral("add"),
                            {QStringLiteral("left:one"), QStringLiteral("left:two")});

    QCOMPARE(actions.size(), 1);
    const QVariantMap action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(), QStringLiteral("panel.setSelection"));
    QCOMPARE(action.value(QStringLiteral("mode")).toString(), QStringLiteral("add"));
    QCOMPARE(action.value(QStringLiteral("entryIds")).toList().size(), 2);
    QCOMPARE(action.value(QStringLiteral("catalogRevision")).toULongLong(), qulonglong(42));
    QCOMPARE(action.value(QStringLiteral("selectionRevision")).toULongLong(), qulonglong(11));

    bridge.requestSelection(0, QStringLiteral("toggle"), {});
    QCOMPARE(actions.size(), 0);
}

void F4GalleryBridgeTests::selectionTransactionCommitsCursorAtomicallyAndMasksStaleScene()
{
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    const QVariantMap original = testScene();
    bridge.synchronizeScene(original);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // Mirror the local QML preview: cursor movement is visible immediately,
    // while the bridge only remembers its final stable identity.
    session->activateIndex(1);
    bridge.requestCursor(0, QStringLiteral("left:two"), 9, 42, true);
    QCOMPARE(actions.size(), 0);
    bridge.requestSelectionTransaction(
        0,
        QVariantList{
            QVariantMap{{QStringLiteral("entryId"),
                         QStringLiteral("left:one")},
                        {QStringLiteral("selected"), false}},
            QVariantMap{{QStringLiteral("entryId"),
                         QStringLiteral("left:two")},
                        {QStringLiteral("selected"), true}},
        },
        QStringLiteral("left:two"), 9, 42);

    QCOMPARE(actions.size(), 1);
    const QVariantMap action = actions.constFirst().constFirst().toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(action.value(QStringLiteral("mode")).toString(),
             QStringLiteral("set"));
    QCOMPARE(action.value(QStringLiteral("changes")).toList().size(), 2);
    QCOMPARE(action.value(QStringLiteral("cursorEntryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(action.value(QStringLiteral("cursorIndex")).toInt(), 9);
    QCOMPARE(action.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(42));
    QCOMPARE(action.value(QStringLiteral("selectionRevision")).toULongLong(),
             qulonglong(11));

    // A selection-only scene from before the atomic acknowledgement may still
    // be queued. The pending stable cursor must mask it instead of snapping
    // the local cursor back to the first entry.
    bridge.synchronizeScene(original);
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));
    QCOMPARE(actions.size(), 1);

    // If the catalog advances before Go accepts the transaction, retry the
    // whole gesture once. A standalone cursor retry followed by selection
    // would recreate the release-time cursor flash this API is designed to
    // prevent.
    QVariantMap advanced = original;
    QVariantMap advancedShell = advanced.value(QStringLiteral("shell")).toMap();
    QVariantMap advancedPanel = advancedShell.value(QStringLiteral("panels"))
                                    .toList().constFirst().toMap();
    advancedPanel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    advancedShell.insert(QStringLiteral("panels"),
                         QVariantList{advancedPanel});
    advanced.insert(QStringLiteral("shell"), advancedShell);
    bridge.synchronizeScene(advanced);
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));
    QCOMPARE(actions.size(), 2);
    const QVariantMap retry = actions.constLast().constFirst().toMap();
    QCOMPARE(retry.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(retry.value(QStringLiteral("mode")).toString(),
             QStringLiteral("set"));
    QCOMPARE(retry.value(QStringLiteral("cursorEntryId")).toString(),
             QStringLiteral("left:two"));
    QCOMPARE(retry.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(43));

    QVariantMap acknowledged = advanced;
    QVariantMap shell = acknowledged.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("cursorEntryId"),
                 QStringLiteral("left:two"));
    panel.insert(QStringLiteral("cursor"), 9);
    panel.insert(QStringLiteral("selectionRevision"), qulonglong(12));
    QVariantList entries = panel.value(QStringLiteral("entries")).toList();
    QVariantMap first = entries.at(0).toMap();
    QVariantMap second = entries.at(1).toMap();
    first.insert(QStringLiteral("selected"), false);
    second.insert(QStringLiteral("selected"), true);
    entries[0] = first;
    entries[1] = second;
    panel.insert(QStringLiteral("entries"), entries);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    acknowledged.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(acknowledged);
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:two"));
    QVERIFY(session->isSelectedAt(1));
    QVERIFY(!session->isSelectedAt(0));
    QCOMPARE(actions.size(), 2);

    bridge.requestSelectionTransaction(
        0,
        QVariantList{QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("missing")},
            {QStringLiteral("selected"), true}}},
        QStringLiteral("left:one"), 7, 43);
    QCOMPARE(actions.size(), 2);
}

void F4GalleryBridgeTests::rapidSelectionActionsDoNotReuseStaleRevision()
{
    F4GalleryBridge bridge(nullptr);
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestSelection(0, QStringLiteral("toggle"),
                            {QStringLiteral("left:one")});
    bridge.requestSelection(0, QStringLiteral("toggle"),
                            {QStringLiteral("left:two")});

    QCOMPARE(actions.size(), 2);
    const QVariantMap first = actions.at(0).at(0).toMap();
    const QVariantMap second = actions.at(1).at(0).toMap();
    QCOMPARE(first.value(QStringLiteral("selectionRevision")).toULongLong(),
             qulonglong(11));
    QVERIFY(!second.contains(QStringLiteral("selectionRevision")));
    QCOMPARE(second.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(42));

    // An authoritative scene ends the in-flight batch, so the next gesture
    // regains optimistic-concurrency protection at the updated revision.
    QVariantMap updated = testScene();
    QVariantMap shell = updated.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("selectionRevision"), qulonglong(13));
    QVariantList acknowledgedEntries = panel.value(QStringLiteral("entries")).toList();
    QVariantMap firstEntry = acknowledgedEntries.at(0).toMap();
    QVariantMap secondEntry = acknowledgedEntries.at(1).toMap();
    firstEntry.insert(QStringLiteral("selected"), false);
    secondEntry.insert(QStringLiteral("selected"), true);
    acknowledgedEntries[0] = firstEntry;
    acknowledgedEntries[1] = secondEntry;
    panel.insert(QStringLiteral("entries"), acknowledgedEntries);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    updated.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(updated);

    bridge.requestSelection(0, QStringLiteral("toggle"),
                            {QStringLiteral("left:one")});
    QCOMPARE(actions.size(), 3);
    QCOMPARE(actions.constLast().constFirst().toMap()
                 .value(QStringLiteral("selectionRevision")).toULongLong(),
             qulonglong(13));
}

void F4GalleryBridgeTests::staleSelectionIntentRetriesIdempotentlyAgainstNewCatalog()
{
    F4GalleryBridge bridge(nullptr);
    bridge.synchronizeScene(testScene());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestSelection(0, QStringLiteral("toggle"),
                            {QStringLiteral("left:two")}, 42);
    QCOMPARE(actions.size(), 1);

    QVariantMap advanced = testScene();
    QVariantMap shell = advanced.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    panel.insert(QStringLiteral("catalogRevision"), qulonglong(43));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advanced.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advanced);

    QCOMPARE(actions.size(), 2);
    const QVariantMap retry = actions.constLast().constFirst().toMap();
    QCOMPARE(retry.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setSelection"));
    QCOMPARE(retry.value(QStringLiteral("mode")).toString(),
             QStringLiteral("add"));
    QCOMPARE(retry.value(QStringLiteral("entryIds")).toList(),
             QVariantList{QStringLiteral("left:two")});
    QCOMPARE(retry.value(QStringLiteral("catalogRevision")).toULongLong(),
             qulonglong(43));
    QCOMPARE(retry.value(QStringLiteral("selectionRevision")).toULongLong(),
             qulonglong(11));

    QVariantList entries = panel.value(QStringLiteral("entries")).toList();
    QVariantMap second = entries.at(1).toMap();
    second.insert(QStringLiteral("selected"), true);
    entries[1] = second;
    panel.insert(QStringLiteral("entries"), entries);
    panel.insert(QStringLiteral("selectionRevision"), qulonglong(12));
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    advanced.insert(QStringLiteral("shell"), shell);
    bridge.synchronizeScene(advanced);
    QCOMPARE(actions.size(), 2);

    // Replace with an empty stable-ID set is the supported clear-selection
    // operation and must not be discarded as an empty no-op.
    bridge.requestSelection(0, QStringLiteral("replace"), {}, 43);
    QCOMPARE(actions.size(), 3);
    const QVariantMap clear = actions.constLast().constFirst().toMap();
    QCOMPARE(clear.value(QStringLiteral("mode")).toString(),
             QStringLiteral("replace"));
    QVERIFY(clear.value(QStringLiteral("entryIds")).toList().isEmpty());
}

void F4GalleryBridgeTests::galleryLayoutDensityAndSortActionsAreValidated()
{
    F4GalleryBridge bridge(nullptr);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    bridge.requestGalleryLayout(0, QStringLiteral("invalid"), 2);
    bridge.requestGalleryDensity(0, QStringLiteral("invalid"), 100);
    bridge.requestSort(0, QStringLiteral("invalid"));
    bridge.requestGalleryColumnWidths(0, QVariantList{});
    QCOMPARE(actions.size(), 0);

    bridge.requestGalleryLayout(1, QStringLiteral(" Columns "), 3);
    QCOMPARE(actions.size(), 1);
    QVariantMap action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setGalleryLayout"));
    QCOMPARE(action.value(QStringLiteral("side")).toInt(), 1);
    QCOMPARE(action.value(QStringLiteral("layoutMode")).toString(),
             QStringLiteral("columns"));
    QCOMPARE(action.value(QStringLiteral("columnCount")).toInt(), 3);

    const QVariantList resizedColumns{
        QVariantMap{{QStringLiteral("id"), QStringLiteral("name")},
                    {QStringLiteral("width"), 44}},
        QVariantMap{{QStringLiteral("id"), QStringLiteral("exif.iso")},
                    {QStringLiteral("width"), 18}},
    };
    bridge.requestGalleryColumnWidths(1, resizedColumns);
    QCOMPARE(actions.size(), 1);
    action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setGalleryColumnWidths"));
    QCOMPARE(action.value(QStringLiteral("side")).toInt(), 1);
    QCOMPARE(action.value(QStringLiteral("columns")).toList(),
             resizedColumns);

    for (const QString &mode : {QStringLiteral("columns"),
                                QStringLiteral("details")}) {
        bridge.requestGalleryDensity(1, mode, 34);
        QCOMPARE(actions.size(), 1);
        action = actions.takeFirst().at(0).toMap();
        QCOMPARE(action.value(QStringLiteral("action")).toString(),
                 QStringLiteral("panel.setGalleryDensity"));
        QCOMPARE(action.value(QStringLiteral("layoutMode")).toString(), mode);
        QCOMPARE(action.value(QStringLiteral("density")).toInt(), 34);
    }

    bridge.requestGalleryDensity(1, QStringLiteral("grid"), 173);
    QCOMPARE(actions.size(), 1);
    action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setGalleryDensity"));
    QCOMPARE(action.value(QStringLiteral("layoutMode")).toString(),
             QStringLiteral("grid"));
    QCOMPARE(action.value(QStringLiteral("density")).toInt(), 173);

    bridge.requestSort(1, QStringLiteral("size"));
    QCOMPARE(actions.size(), 1);
    action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.sort"));
    QCOMPARE(action.value(QStringLiteral("mode")).toString(),
             QStringLiteral("size"));

    bridge.requestSort(1, QStringLiteral("size"), true);
    QCOMPARE(actions.size(), 1);
    action = actions.takeFirst().at(0).toMap();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.sortMenu"));
}

void F4GalleryBridgeTests::folderNavigationCommitsVisibleViewportSynchronously()
{
    QQuickView view;
    // Keep the window on the screen used to initialize the host's DPR.
    view.setPosition(view.screen()->availableGeometry().topLeft() + QPoint(40, 40));
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    // Keep a partial row at the bottom to exercise the host's edge reveal.
    view.resize(640, 492);
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4IconSet icons(QStringLiteral("navigation-visible-icons"));
    view.engine()->addImageProvider(icons.providerId(), new F4IconProvider);
    F4GalleryBridge bridge(view.engine(), nullptr, &icons);
    const auto panelFor = [](int generation) {
        QVariantMap panel = deferredPanel(QStringLiteral("navigation-visible"),
            0, true, 80, generation, generation);
        panel.insert("path", QString("/tmp/navigation-%1").arg(generation % 2));
        panel.insert("galleryLayoutMode", "details");
        panel.insert("galleryDensity", 22);
        // The same child can land in a different row after sorting.
        // Start in the middle of the parent. No live delegate has loaded
        // the ".." artwork before the first trip into the child.
        int cursor = generation > 1 && generation % 2 ? 0 : 45;
        if (generation == 4)
            cursor = 63;
        else if (generation % 4 == 0)
            cursor = 78;
        panel.insert("cursor", cursor);
        panel.insert("cursorEntryId", QString("generation-%1:%2").arg(generation).arg(cursor));
        QVariantList entries = panel.value("entries").toList();
        for (int row = 0; row < entries.size(); ++row) {
            QVariantMap entry = entries.at(row).toMap();
            entry.insert("entryId", QString("generation-%1:%2").arg(generation).arg(row));
            entry.insert("name", QString("folder-%1-item-%2.txt").arg(generation).arg(row));
            entry.insert("displayBaseName", QString("folder-%1-item-%2").arg(generation).arg(row));
            if (row == cursor) {
                const bool up = row == 0;
                entry.insert("isUp", up);
                entry.insert("isDir", true);
                entry.insert("displayExtension", QString());
                if (up) {
                    entry.insert("name", "..");
                    entry.insert("displayBaseName", "..");
                }
            }
            entries[row] = entry;
        }
        panel.insert("entries", entries);
        return panel;
    };
    QVariantMap panel = panelFor(1);
    bridge.synchronizePanelCatalog(panel);
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
        {"bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))},
        {"iconProvider", QVariant::fromValue(static_cast<QObject *>(&icons))},
        {"panel", panel}, {"devicePixelRatio", view.devicePixelRatio()},
        {"width", 640}, {"height", 492}}));
    QVERIFY2(host, qPrintable(component.errorString()));
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *gallery = host->findChild<QQuickItem *>("embeddedGalleryPanel");
    auto *layout = host->findChild<QQuickItem *>("galleryViewportItem");
    QVERIFY(gallery);
    QVERIFY(layout);
    QTRY_VERIFY(!gallery->property("pathViewportPlacementPending").toBool());
    const auto checkAlignment = [&view](QQuickItem *item) {
        const QPointF origin = item->mapToScene(QPointF());
        const QPointF physical = origin * view.devicePixelRatio();
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
            && qAbs(physical.y() - qRound64(physical.y())) < .001,
            qPrintable(QString("%1 physical origin %2,%3").arg(item->objectName()).arg(physical.x()).arg(physical.y())));
        QCOMPARE(item->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(item->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    };
    QQuickItem *cachedParent = nullptr;
    int cached = 0;
    for (auto *child : host->childItems()) {
        if (!child->objectName().startsWith("galleryFolderIconCache-")) continue;
        if (child->objectName().endsWith("-parent-folder"))
            cachedParent = child;
        checkAlignment(child);
        QTRY_COMPARE(child->property("status").toInt(), 1);
        ++cached;
    }
    QCOMPARE(cached, 3);
    QVERIFY(cachedParent);
    QList<qint64> applyTimes;
    for (int generation = 2; generation <= 9; ++generation) {
        panel = panelFor(generation);
        QElapsedTimer timer;
        timer.start();
        bridge.synchronizePanelCatalog(panel);
        applyTimes.append(timer.nsecsElapsed());
        // No timer/event-loop turn may expose a fully transparent new list.
        QVERIFY(!gallery->property("pathViewportPlacementPending").toBool());
        QVERIFY(layout->isVisible());
        QCOMPARE(layout->opacity(), 1.0);
        auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
        QVERIFY(session);
        QCOMPARE(session->currentPath(), panel.value("path").toString());
        QCOMPARE(session->model()->rowCount(), 80);
        QRectF cursorGeometry;
        QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry", Q_RETURN_ARG(QRectF, cursorGeometry),
            Q_ARG(int, panel.value("cursor").toInt())));
        const qreal offset = layout->property("contentY").toReal();
        QVERIFY(cursorGeometry.top() >= offset - .5);
        QVERIFY(cursorGeometry.bottom() <= offset + layout->height() + .5);
        // A remembered position can put the cursor just below the viewport.
        // The host's final reveal must leave the first visible row whole.
        const qreal pitch = cursorGeometry.height();
        const qreal clipped = (offset - qRound(offset / pitch) * pitch) * view.devicePixelRatio();
        QVERIFY2(qAbs(clipped) < .01,
            qPrintable(QString("generation %1 top offset %2 physical px").arg(generation).arg(clipped)));
        // The real host descriptor follows the compact catalog signal.
        host->setProperty("panel", panel);
        const QImage frame = view.grabWindow();
        QVERIFY(!frame.isNull());
        if (qEnvironmentVariableIsSet("F4_NAVIGATION_VISIBLE_CAPTURE"))
            QVERIFY(frame.save(qEnvironmentVariable("F4_NAVIGATION_VISIBLE_CAPTURE") + QString("-%1.png").arg(generation)));
        int checked = 0;
        bool parentReady = false;
        QSet<int> namedRows;
        const auto expectedEntries = panel.value("entries").toList();
        QPointer<QQuickItem> firstFile;
        const auto visit = [&](auto &&self, QQuickItem *item) -> void {
            if (!item->isVisible()) return;
            // With native scene culling the pool retains QQuickItems whose
            // rendering branch is disconnected from the current viewport.
            const auto sceneVisible = item->property("sceneVisible");
            if (sceneVisible.isValid() && !sceneVisible.toBool()) return;
            const auto name = item->objectName();
            if (name.startsWith("galleryBaseName-") || name.startsWith("galleryExtension-")
                || name.startsWith("gallerySize-") || name.startsWith("galleryFallbackIcon-")
                || name.startsWith("gallerySourceColorIcon-")) {
                checkAlignment(item);
                if (name == "gallerySourceColorIcon-0" && generation % 2) {
                    QCOMPARE(item->property("source"), cachedParent->property("source"));
                    QCOMPARE(item->property("sourceSize"), cachedParent->property("sourceSize"));
                    QCOMPARE(item->property("fillMode"), cachedParent->property("fillMode"));
                    parentReady = item->property("status").toInt() == 1;
                }
                if (name == "galleryBaseName-1")
                    firstFile = item;
                if (name.startsWith("galleryBaseName-")) {
                    const int row = name.section('-', -1).toInt();
                    const auto text = item->property("text").toString();
                    const auto entry = expectedEntries.value(row).toMap();
                    QCOMPARE(text, entry.value(entry.value("isDir").toBool()
                        ? "displayBaseName" : "name").toString());
                    namedRows.insert(row);
                }
                ++checked;
            }
            for (auto *child : item->childItems()) self(self, child);
        };
        visit(visit, layout);
        QVERIFY(checked > 0);
        for (int row = 0; row < 80; ++row) {
            if ((row + 1) * pitch > offset + .01 && row * pitch < offset + layout->height() - .01)
                QVERIFY2(namedRows.contains(row), qPrintable(QString("missing row %1 in generation %2").arg(row).arg(generation)));
        }
        if (generation % 2)
            QVERIFY2(parentReady, "the parent icon must be ready in the first displayed frame");
        if (generation == 9) {
            QVERIFY(firstFile);
            const auto plainName = firstFile->property("text").toString();
            panel.insert("fastFind", true);
            panel.insert("fastFindMatches", QVariantMap{
                {"generation-9:1", QVariantMap{{"start", 0}, {"length", 6}}}});
            host->setProperty("panel", panel);
            QVERIFY(firstFile->property("text").toString().contains(">folder</font>"));
            panel.insert("fastFind", false);
            host->setProperty("panel", panel);
            QCOMPARE(firstFile->property("text").toString(), plainName);
        }
    }
    // A viewport saved in a different renderer or sorting order must not
    // require a second frame to reveal the directory that was just closed.
    int revision = 10;
    for (const QString &mode : {"columns", "icons", "grid", "masonry", "details"}) {
        for (const int cursor : {2, 0, 77, 0}) {
            panel = panelFor(revision++);
            panel.insert("galleryLayoutMode", mode);
            panel.insert("galleryColumnCount", 2);
            panel.insert("galleryDensity", mode == "columns" || mode == "details" ? 22 : 110);
            panel.insert("cursor", cursor);
            panel.insert("cursorEntryId", panel.value("entries").toList().at(cursor).toMap().value("entryId"));
            bridge.synchronizePanelCatalog(panel);
            host->setProperty("panel", panel);
            QRectF geometry;
            QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry",
                Q_RETURN_ARG(QRectF, geometry), Q_ARG(int, cursor)));
            QVERIFY(geometry.isValid());
            const qreal offset = layout->property("contentY").toReal();
            const bool horizontal = mode == "columns";
            const qreal start = horizontal ? geometry.left() : geometry.top();
            const qreal end = horizontal ? geometry.right() : geometry.bottom();
            const qreal extent = horizontal ? layout->width() : layout->height();
            QVERIFY2(start >= offset - .6 && end <= offset + extent + .6,
                     qPrintable(QString("%1 row %2 at %3..%4 outside %5..%6").arg(mode)
                         .arg(cursor).arg(start).arg(end).arg(offset).arg(offset + extent)));
            if (cursor == 0)
                QCOMPARE(offset, 0.);
            QVERIFY(!view.grabWindow().isNull());
            QCoreApplication::processEvents();
            QCOMPARE(layout->property("contentY").toReal(), offset);
        }
    }
    // A genuinely empty destination commits immediately too; keeping an old
    // frame until some future metadata/readiness event would strand it here.
    QVariantMap empty = deferredPanel(QStringLiteral("navigation-visible"), 0, true, 0, revision, revision);
    empty.insert("path", "/tmp/navigation-empty");
    empty.insert("galleryLayoutMode", "details");
    empty.insert("galleryDensity", 22);
    bridge.synchronizePanelCatalog(empty);
    QCOMPARE(layout->property("count").toInt(), 0);
    QCOMPARE(layout->opacity(), 1.0);
    QVERIFY(!gallery->property("pathViewportPlacementPending").toBool());
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QCOMPARE(session->currentPath(), QString("/tmp/navigation-empty"));
    std::sort(applyTimes.begin(), applyTimes.end());
    qInfo() << "folder navigation apply ms: median" << applyTimes.at(applyTimes.size()/2)/1e6
            << "max" << applyTimes.constLast()/1e6;
}

void F4GalleryBridgeTests::galleryPresentationStateCommitsSynchronouslyInOneLayoutPass()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    const QVariantMap scene = longCatalogScene(140, 37);
    bridge.synchronizeScene(scene);
    QVariantMap panel = scene.value(QStringLiteral("shell")).toMap()
                            .value(QStringLiteral("panels")).toList()
                            .constFirst().toMap();
    const QVariantList columns = {
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("name")},
            {QStringLiteral("role"), QStringLiteral("name")},
            {QStringLiteral("title"), QStringLiteral("Name")},
            {QStringLiteral("width"), 50},
            {QStringLiteral("sortMode"), QStringLiteral("name")},
            {QStringLiteral("sortable"), true},
        },
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("size")},
            {QStringLiteral("role"), QStringLiteral("size")},
            {QStringLiteral("title"), QStringLiteral("Size")},
            {QStringLiteral("width"), 14},
            {QStringLiteral("sortMode"), QStringLiteral("size")},
            {QStringLiteral("sortable"), true},
        },
    };
    panel.insert(QStringLiteral("galleryLayoutMode"),
                 QStringLiteral("icons"));
    panel.insert(QStringLiteral("galleryColumnCount"), 2);
    panel.insert(QStringLiteral("galleryDensity"), 64);
    panel.insert(QStringLiteral("galleryColumns"), columns);
    panel.insert(QStringLiteral("separateFileExtensions"), true);

    QQmlComponent panelHost(&engine, bridge.panelComponentUrl());
    QTRY_VERIFY_WITH_TIMEOUT(panelHost.status() != QQmlComponent::Loading,
                             5000);
    QVERIFY2(panelHost.isReady(), qPrintable(panelHost.errorString()));
    QScopedPointer<QObject> host(panelHost.create());
    QVERIFY2(host, qPrintable(panelHost.errorString()));
    host->setProperty("width", 640);
    host->setProperty("height", 480);
    host->setProperty("side", 0);
    host->setProperty(
        "bridge", QVariant::fromValue(static_cast<QObject *>(&bridge)));
    host->setProperty("panel", panel);

    QObject *embeddedPanel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QObject *layout = host->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(embeddedPanel);
    QVERIFY(layout);
    QTRY_COMPARE_WITH_TIMEOUT(
        embeddedPanel->property("presentationMode").toString(),
        QStringLiteral("icons"), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 140, 3000);

    QSignalSpy rendererTransactions(host.data(),
                                    SIGNAL(applyingRendererStateChanged()));
    QVERIFY(rendererTransactions.isValid());
    const QVariantMap equivalentOverlay = {
        {QStringLiteral("id"), panel.value(QStringLiteral("id"))},
        {QStringLiteral("catalogRevision"),
         panel.value(QStringLiteral("catalogRevision"))},
        {QStringLiteral("galleryLayoutRevision"), 1},
    };
    QVERIFY(host->setProperty("layoutState", equivalentOverlay));
    QVERIFY(host->setProperty("layoutState", QVariant{}));
    QCOMPARE(rendererTransactions.size(), 0);

    const auto switchLayoutOverlay = [&](const QString &mode,
                                         int columnCount,
                                         int density,
                                         qulonglong layoutRevision) {
        const qulonglong delegateCommitBefore =
            layout->property("delegateCommitRevision").toULongLong();
        const QVariantMap layoutState = {
            {QStringLiteral("id"), panel.value(QStringLiteral("id"))},
            {QStringLiteral("kind"), QStringLiteral("filePanel")},
            {QStringLiteral("side"), 0},
            {QStringLiteral("catalogRevision"),
             panel.value(QStringLiteral("catalogRevision"))},
            {QStringLiteral("metadataDeferred"), true},
            {QStringLiteral("metadataRevision"), qulonglong(1)},
            {QStringLiteral("galleryLayoutMode"), mode},
            {QStringLiteral("galleryColumnCount"), columnCount},
            {QStringLiteral("galleryDensity"), density},
            {QStringLiteral("galleryLayoutRevision"), layoutRevision},
            {QStringLiteral("galleryColumns"), columns},
            {QStringLiteral("separateFileExtensions"), true},
        };
        QVERIFY(host->setProperty("layoutState", layoutState));

        // setProperty() models the compact-patch signal stack exactly. The
        // new overlay must be consumed now, not after requestedRendererState's
        // dependent binding is reevaluated on a later event.
        QCOMPARE(host->property("appliedPresentationMode").toString(), mode);
        QCOMPARE(embeddedPanel->property("presentationMode").toString(),
                 mode);
        QCOMPARE(embeddedPanel->property("columnCount").toInt(),
                 columnCount);
        QCOMPARE(layout->property("delegateCommitRevision").toULongLong(),
                 delegateCommitBefore + 1);
        QVERIFY(layout->property("visible").toBool());
        QCOMPARE(host->property("panel").toMap()
                     .value(QStringLiteral("galleryLayoutMode")).toString(),
                 QStringLiteral("icons"));
    };

    switchLayoutOverlay(QStringLiteral("details"), 2, 30, 1);
    switchLayoutOverlay(QStringLiteral("icons"), 3, 64, 2);
    QVERIFY(host->setProperty("layoutState", QVariant{}));
    QCOMPARE(host->property("appliedPresentationMode").toString(),
             QStringLiteral("icons"));

    const auto switchPresentation = [&](const QString &mode,
                                        int columnCount,
                                        int density) {
        const qulonglong revisionBefore =
            layout->property("layoutRevision").toULongLong();
        const qulonglong delegateCommitBefore =
            layout->property("delegateCommitRevision").toULongLong();
        panel.insert(QStringLiteral("galleryLayoutMode"), mode);
        panel.insert(QStringLiteral("galleryColumnCount"), columnCount);
        panel.insert(QStringLiteral("galleryDensity"), density);
        QVERIFY(host->setProperty("panel", panel));

        // No queued turn is permitted between the semantic state and the
        // renderer/header-facing committed state.
        QCOMPARE(host->property("appliedPresentationMode").toString(), mode);
        QCOMPARE(embeddedPanel->property("presentationMode").toString(),
                 mode);
        QCOMPARE(embeddedPanel->property("columnCount").toInt(),
                 columnCount);
        const double appliedDensity =
            embeddedPanel->property("density").toDouble();
        const double requestedDensity =
            host->property("requestedDensity").toDouble();
        QVERIFY2(qAbs(appliedDensity - requestedDensity) < 0.0001,
                 qPrintable(QStringLiteral(
                     "%1 applied density %2, requested %3, semantic %4")
                     .arg(mode)
                     .arg(appliedDensity, 0, 'g', 17)
                     .arg(requestedDensity, 0, 'g', 17)
                     .arg(density)));
        QCOMPARE(embeddedPanel->property("columnSchema").toList(), columns);
        QCOMPARE(layout->property("layoutRevision").toULongLong(),
                 revisionBefore + 1);
        QCOMPARE(layout->property("delegateCommitRevision").toULongLong(),
                 delegateCommitBefore + 1);
    };

    switchPresentation(QStringLiteral("details"), 2, 30);
    const QVariantList visibleRows =
        layout->property("visibleIndexes").toList();
    QVERIFY(!visibleRows.isEmpty());
    const int firstVisible = visibleRows.constFirst().toInt();
    QObject *sizeLabel = embeddedPanel->findChild<QObject *>(
        QStringLiteral("gallerySize-%1").arg(firstVisible));
    QVERIFY(sizeLabel);
    QVERIFY2(!sizeLabel->property("text").toString().isEmpty(),
             "Details must hydrate its size cell on the first committed layout");

    switchPresentation(QStringLiteral("columns"), 3, 30);
    switchPresentation(QStringLiteral("details"), 3, 30);
    switchPresentation(QStringLiteral("icons"), 3, 64);
}

void F4GalleryBridgeTests::catalogPathChangeAppliesPresentationBeforeSessionSignals()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());

    const QVariantMap scene = longCatalogScene(140, 37);
    bridge.synchronizeScene(scene);
    QVariantMap initialPanel = scene.value(QStringLiteral("shell")).toMap()
                                   .value(QStringLiteral("panels")).toList()
                                   .constFirst().toMap();
    initialPanel.insert(QStringLiteral("galleryLayoutMode"),
                        QStringLiteral("masonry"));

    QQmlComponent panelHost(&engine, bridge.panelComponentUrl());
    QTRY_VERIFY_WITH_TIMEOUT(panelHost.status() != QQmlComponent::Loading,
                             5000);
    QVERIFY2(panelHost.isReady(), qPrintable(panelHost.errorString()));
    QScopedPointer<QObject> host(panelHost.create());
    QVERIFY2(host, qPrintable(panelHost.errorString()));
    host->setProperty("width", 640);
    host->setProperty("height", 480);
    host->setProperty("side", 0);
    host->setProperty(
        "bridge", QVariant::fromValue(static_cast<QObject *>(&bridge)));
    host->setProperty("panel", initialPanel);

    QObject *embeddedPanel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QObject *layout = host->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(embeddedPanel);
    QVERIFY(layout);
    QVERIFY(session);
    QTRY_COMPARE(embeddedPanel->property("presentationMode").toString(),
                 QStringLiteral("masonry"));
    QTRY_COMPARE(layout->property("count").toInt(), 140);

    QVariantMap destination = initialPanel;
    destination.insert(QStringLiteral("path"), QStringLiteral("/tmp/next"));
    destination.insert(QStringLiteral("catalogRevision"), qulonglong(78));
    destination.insert(QStringLiteral("galleryLayoutMode"),
                       QStringLiteral("details"));
    destination.insert(QStringLiteral("galleryDensity"), 30);

    QString modeObservedByPathSignal;
    bool transactionObservedByPathSignal = false;
    connect(session, &ZoinGallery::GallerySession::currentPathChanged,
            this, [&]() {
        modeObservedByPathSignal = embeddedPanel->property(
            "presentationMode").toString();
        transactionObservedByPathSignal = host->property(
            "applyingRendererState").toBool();
    });
    QSignalSpy transactionStarted(
        &bridge, &F4GalleryBridge::panelPresentationTransactionStarted);
    QSignalSpy transactionFinished(
        &bridge, &F4GalleryBridge::panelPresentationTransactionFinished);
    QVERIFY(transactionStarted.isValid());
    QVERIFY(transactionFinished.isValid());

    const qulonglong delegateCommitBefore =
        layout->property("delegateCommitRevision").toULongLong();
    bridge.synchronizePanelCatalog(destination);

    QCOMPARE(transactionStarted.size(), 1);
    QCOMPARE(transactionFinished.size(), 1);
    QCOMPARE(modeObservedByPathSignal, QStringLiteral("details"));
    QVERIFY(transactionObservedByPathSignal);
    QCOMPARE(embeddedPanel->property("presentationMode").toString(),
             QStringLiteral("details"));
    QVERIFY(!host->property("applyingRendererState").toBool());
    QCOMPARE(layout->property("delegateCommitRevision").toULongLong(),
             delegateCommitBefore + 1);
    // The semantic panel projection intentionally trails the direct catalog
    // stream here. The renderer must nevertheless already be coherent.
    QCOMPARE(host->property("panel").toMap()
                 .value(QStringLiteral("galleryLayoutMode")).toString(),
             QStringLiteral("masonry"));

    QSignalSpy echoTransactions(host.data(), SIGNAL(applyingRendererStateChanged()));
    QVERIFY(echoTransactions.isValid());
    QVERIFY(host->setProperty("panel", destination));
    QTest::qWait(20);
    // Decode completions may commit delegates independently. The semantic
    // echo itself must not start a second presentation transaction.
    QCOMPARE(echoTransactions.size(), 0);
}

void F4GalleryBridgeTests::navigateParentReentryKeepsCursor()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString parentPath = directory.path();
    const QString childPath = directory.filePath(QStringLiteral("Photos"));
    const auto catalog = [&](const QString &path, int count, int cursor,
                             qulonglong revision) {
        QVariantMap panel = longCatalogScene(count, cursor)
                                .value(QStringLiteral("shell")).toMap()
                                .value(QStringLiteral("panels")).toList()
                                .constFirst().toMap();
        QVariantList entries = panel.value(QStringLiteral("entries")).toList();
        for (int row = 0; row < entries.size(); ++row) {
            QVariantMap entry = entries.at(row).toMap();
            const bool isDirectory = path == parentPath || row == 0;
            const QString name = row == 0 ? QStringLiteral("..")
                : path == parentPath
                    ? (row == 46 ? QStringLiteral("Photos")
                                 : QStringLiteral("folder-%1").arg(row))
                    : QStringLiteral("image-%1.jpg").arg(row);
            entry.insert(QStringLiteral("name"), name);
            entry.insert(QStringLiteral("entryId"), path + QLatin1Char('/') + name);
            entry.insert(QStringLiteral("isDir"), isDirectory);
            entry.insert(QStringLiteral("isUp"), row == 0);
            entry.insert(QStringLiteral("isImage"), !isDirectory);
            entry.insert(QStringLiteral("size"), (count - row) * 1024);
            // Identity-only catalogs must not depend on real image files.
            entry.remove(QStringLiteral("localPath"));
            entries[row] = entry;
        }
        panel.insert(QStringLiteral("path"), path);
        panel.insert(QStringLiteral("entries"), entries);
        panel.insert(QStringLiteral("totalCount"), count);
        panel.insert(QStringLiteral("cursorEntryId"),
                     entries.at(cursor).toMap().value(QStringLiteral("entryId")));
        panel.insert(QStringLiteral("catalogRevision"), revision);
        panel.insert(QStringLiteral("metadataDeferred"), true);
        panel.insert(QStringLiteral("metadataRevision"), revision);
        panel.insert(QStringLiteral("galleryLayoutMode"), QStringLiteral("masonry"));
        panel.insert(QStringLiteral("galleryDensity"), 150);
        panel.insert(QStringLiteral("sortMode"), QStringLiteral("size"));
        panel.insert(QStringLiteral("sortReverse"), true);
        return panel;
    };
    const auto sceneFor = [](const QVariantMap &panel) {
        return QVariantMap{
            {QStringLiteral("schema"), QStringLiteral("app")},
            {QStringLiteral("shell"), QVariantMap{
                 {QStringLiteral("panels"), QVariantList{panel}},
             }},
        };
    };
    const QVariantMap initialChild = catalog(childPath, 299, 0, 77);
    const QVariantMap parent = catalog(parentPath, 60, 46, 78);
    QVariantMap preview = catalog(childPath, 299, 0, 79);
    preview.insert(QStringLiteral("entries"),
                   preview.value(QStringLiteral("entries")).toList().mid(0, 48));
    preview.insert(QStringLiteral("totalCount"), 48);
    preview.insert(QStringLiteral("catalogRowsDeferred"), true);
    preview.insert(QStringLiteral("catalogProvisional"), true);
    preview.insert(QStringLiteral("loading"), true);
    const QVariantMap fullChild = catalog(childPath, 299, 0, 80);

    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":"));
    view.engine()->addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(view.engine());
    // Destroy the QML tree while its bridge/session are still alive, including
    // early returns from failed assertions. The view owns the heap component.
    const auto clearView = qScopeGuard([&view] { view.setSource(QUrl()); });
    QVERIFY(bridge.available());
    bridge.synchronizeScene(sceneFor(initialChild));

    auto *component = new QQmlComponent(
        view.engine(), bridge.panelComponentUrl(), &view);
    QTRY_VERIFY_WITH_TIMEOUT(component->status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component->isReady(), qPrintable(component->errorString()));
    QObject *host = component->create();
    QVERIFY2(host, qPrintable(component->errorString()));
    view.setContent(bridge.panelComponentUrl(), component, host);
    QVERIFY(host->setProperty("width", 640));
    QVERIFY(host->setProperty("height", 480));
    QVERIFY(host->setProperty("side", 0));
    QVERIFY(host->setProperty(
        "bridge", QVariant::fromValue(static_cast<QObject *>(&bridge))));
    QVERIFY(host->setProperty("panel", initialChild));
    QVERIFY(host->setProperty("panelActive", true));
    view.show();
    QVERIFY(host->setProperty("devicePixelRatio", view.devicePixelRatio()));
    view.requestActivate();
    QVERIFY(QMetaObject::invokeMethod(host, "forceActiveFocus"));

    QObject *panel = host->findChild<QObject *>(QStringLiteral("embeddedGalleryPanel"));
    QObject *layout = host->findChild<QObject *>(QStringLiteral("galleryViewportItem"));
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(panel);
    QVERIFY(layout);
    QVERIFY(session);
    QObject *controller = panel->property("controller").value<QObject *>();
    QVERIFY(controller);
    QVERIFY(controller->property("currentIndex").isValid());
    QVERIFY(controller->property("visualCursorIndex").isValid());
    QVERIFY(panel->property("visualCursorIndex").isValid());
    QVERIFY(layout->property("currentIndex").isValid());
    QTRY_VERIFY(panel->property("activeFocus").toBool());
    QTRY_COMPARE(layout->property("count").toInt(), 299);
    QTRY_VERIFY(layout->property("contentHeight").toReal()
                > layout->property("height").toReal());
    QTRY_COMPARE(layout->property("contentY").toReal(), 0.0);
    QRectF initialGeometry;
    QVERIFY(QMetaObject::invokeMethod(
        layout, "indexGeometry", Q_RETURN_ARG(QRectF, initialGeometry), Q_ARG(int, 0)));
    QVERIFY(!initialGeometry.isEmpty());
    QVERIFY(session->isDirectoryAt(0));
    const qreal dpr = view.devicePixelRatio();
    QCOMPARE(layout->property("paddingTop").toReal(), qRound(6.0 * dpr) / dpr);
    QCOMPARE(initialGeometry.top(), 0.0);

    const auto childPlacementFailure = [&]() -> QString {
        QRectF geometry;
        const bool geometryAvailable = QMetaObject::invokeMethod(
            layout, "indexGeometry", Q_RETURN_ARG(QRectF, geometry), Q_ARG(int, 0));
        const int current = controller->property("currentIndex").toInt();
        const int controllerVisual = controller->property("visualCursorIndex").toInt();
        const int panelVisual = panel->property("visualCursorIndex").toInt();
        const int nativeCurrent = layout->property("currentIndex").toInt();
        const qreal offset = layout->property("contentY").toReal();
        if (session->currentIndex() == 0 && current == 0
            && controllerVisual == 0 && panelVisual == 0 && nativeCurrent == 0
            && offset == 0.0 && geometryAvailable && !geometry.isEmpty()
            && geometry.top() == initialGeometry.top()
            && geometry.bottom() <= layout->property("height").toReal()) {
            return {};
        }
        return QStringLiteral(
            "session=%1 controller=%2 controllerVisual=%3 panelVisual=%4 "
            "layoutCurrent=%5 offset=%6 geometry0=(%7,%8 %9x%10) initialTop=%11")
            .arg(session->currentIndex()).arg(current).arg(controllerVisual)
            .arg(panelVisual).arg(nativeCurrent).arg(offset, 0, 'g', 17)
            .arg(geometry.x()).arg(geometry.y()).arg(geometry.width())
            .arg(geometry.height()).arg(initialGeometry.top());
    };
    QString failure = childPlacementFailure();
    QVERIFY2(failure.isEmpty(), qPrintable(QStringLiteral("initial child: ") + failure));

    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QSignalSpy transactionsStarted(
        &bridge, &F4GalleryBridge::panelPresentationTransactionStarted);
    QSignalSpy transactionsFinished(
        &bridge, &F4GalleryBridge::panelPresentationTransactionFinished);
    QVERIFY(actions.isValid());
    QVERIFY(transactionsStarted.isValid());
    QVERIFY(transactionsFinished.isValid());

    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.constLast().constFirst().toMap().value(QStringLiteral("action")),
             QVariant(QStringLiteral("panel.open")));
    QCOMPARE(actions.constLast().constFirst().toMap().value(QStringLiteral("entryId")),
             initialChild.value(QStringLiteral("cursorEntryId")));
    bridge.synchronizePanelCatalog(parent);
    QCOMPARE(session->currentPath(), parentPath);
    QCOMPARE(session->currentIndex(), 46);
    QTRY_COMPARE(layout->property("count").toInt(), 60);
    QTRY_COMPARE(layout->property("currentIndex").toInt(), 46);
    QTRY_COMPARE(panel->property("visualCursorIndex").toInt(), 46);
    QTRY_VERIFY(layout->property("contentY").toReal() > 0.0);
    QCOMPARE(host->property("panel").toMap().value(QStringLiteral("path")).toString(),
             childPath);

    // The root projection catches up only after the direct path transaction.
    bridge.synchronizeScene(sceneFor(parent));
    QVERIFY(host->setProperty("panel", parent));
    QTRY_VERIFY(panel->property("activeFocus").toBool());
    actions.clear();
    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.constLast().constFirst().toMap().value(QStringLiteral("action")),
             QVariant(QStringLiteral("panel.open")));
    QCOMPARE(actions.constLast().constFirst().toMap().value(QStringLiteral("entryId")),
             parent.value(QStringLiteral("cursorEntryId")));
    actions.clear();
    transactionsStarted.clear();
    transactionsFinished.clear();

    // Size-sort delivery first publishes a 48-row provisional catalog, then
    // inserts the remaining rows. Keep the root on parent/cursor 46 throughout
    // both direct catalog transactions, as it may be in the live application.
    bridge.synchronizePanelCatalog(preview);
    QCOMPARE(session->currentPath(), childPath);
    QCOMPARE(session->catalogRevision(), qulonglong(79));
    QCOMPARE(session->model()->rowCount(), 48);
    QCOMPARE(layout->property("count").toInt(), 48);
    QVERIFY(!host->property("applyingRendererState").toBool());
    failure = childPlacementFailure();
    QVERIFY2(failure.isEmpty(), qPrintable(QStringLiteral("partial child: ") + failure));
    QTest::qWait(250);
    failure = childPlacementFailure();
    QVERIFY2(failure.isEmpty(), qPrintable(QStringLiteral("settled partial child: ") + failure));

    bridge.synchronizePanelCatalog(fullChild);
    QCOMPARE(session->catalogRevision(), qulonglong(80));
    QCOMPARE(session->model()->rowCount(), 299);
    QCOMPARE(layout->property("count").toInt(), 299);
    QVERIFY(!host->property("applyingRendererState").toBool());
    failure = childPlacementFailure();
    QVERIFY2(failure.isEmpty(), qPrintable(QStringLiteral("full child: ") + failure));
    QTest::qWait(250);
    failure = childPlacementFailure();
    QVERIFY2(failure.isEmpty(), qPrintable(QStringLiteral("settled full child: ") + failure));
    QCOMPARE(transactionsStarted.size(), 2);
    QCOMPARE(transactionsFinished.size(), 2);
    QCOMPARE(host->property("panel").toMap().value(QStringLiteral("path")).toString(),
             parentPath);

    // A delayed preview projection must not restore the parent's viewport or
    // select a photo after the complete catalog already reached the session.
    QVERIFY(host->setProperty("panel", preview));
    QTest::qWait(250);
    QCOMPARE(session->catalogRevision(), qulonglong(80));
    failure = childPlacementFailure();
    QVERIFY2(failure.isEmpty(), qPrintable(QStringLiteral("lagging root preview: ") + failure));
    bridge.synchronizeScene(sceneFor(fullChild));
    QVERIFY(host->setProperty("panel", fullChild));
    QTest::qWait(250);
    failure = childPlacementFailure();
    QVERIFY2(failure.isEmpty(), qPrintable(QStringLiteral("root caught up: ") + failure));
    QCOMPARE(actions.size(), 0);
}

void F4GalleryBridgeTests::equalGalleryColumnSchemaDoesNotResetLayout()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":/"));
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(&engine);
    QVERIFY(bridge.available());
    bridge.synchronizeScene(testScene());

    QQmlComponent panelHost(&engine, bridge.panelComponentUrl());
    QTRY_VERIFY_WITH_TIMEOUT(panelHost.status() != QQmlComponent::Loading,
                             5000);
    QVERIFY2(panelHost.isReady(), qPrintable(panelHost.errorString()));
    QScopedPointer<QObject> host(panelHost.create());
    QVERIFY2(host, qPrintable(panelHost.errorString()));
    host->setProperty("width", 640);
    host->setProperty("height", 480);
    host->setProperty("side", 0);
    host->setProperty(
        "bridge", QVariant::fromValue(static_cast<QObject *>(&bridge)));

    const QVariantList columns = {
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("name")},
            {QStringLiteral("role"), QStringLiteral("name")},
            {QStringLiteral("title"), QStringLiteral("Name")},
            {QStringLiteral("sortMode"), QStringLiteral("name")},
        },
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("size")},
            {QStringLiteral("role"), QStringLiteral("size")},
            {QStringLiteral("title"), QStringLiteral("Size")},
            {QStringLiteral("sortMode"), QStringLiteral("size")},
        },
    };
    QVariantMap panel = {
        {QStringLiteral("id"), QStringLiteral("panel-left-a")},
        {QStringLiteral("active"), true},
        {QStringLiteral("galleryLayoutMode"), QStringLiteral("details")},
        {QStringLiteral("galleryColumnCount"), 2},
        {QStringLiteral("galleryDensity"), 30},
        {QStringLiteral("galleryColumns"), columns},
        {QStringLiteral("loading"), true},
    };
    host->setProperty("panel", panel);

    QObject *embeddedPanel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QObject *layout = host->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(embeddedPanel);
    QVERIFY(layout);
    QTRY_COMPARE(embeddedPanel->property("presentationMode").toString(),
                 QStringLiteral("details"));
    QTRY_COMPARE(embeddedPanel->property("columnSchema").toList(), columns);

    QSignalSpy rendererStateChanged(
        host.data(), SIGNAL(applyingRendererStateChanged()));
    QSignalSpy columnSchemaChanged(
        embeddedPanel, SIGNAL(columnSchemaChanged()));
    QSignalSpy layoutReset(layout, SIGNAL(layoutReset()));
    QVERIFY(rendererStateChanged.isValid());
    QVERIFY(columnSchemaChanged.isValid());
    QVERIFY(layoutReset.isValid());
    // Native geometry completion can trail the observable QML properties by
    // one event turn. Establish a settled baseline before measuring the next
    // semantic renderer update.
    QTest::qWait(20);
    rendererStateChanged.clear();
    columnSchemaChanged.clear();
    layoutReset.clear();

    // A fresh semantic map carries new QVariant/JavaScript wrappers even
    // though its schema value is unchanged. Loading still changes, proving a
    // new panel map reached onPanelChanged and applyRendererState.
    QVariantList equalColumns;
    for (const QVariant &columnValue : columns) {
        const QVariantMap column = columnValue.toMap();
        equalColumns.push_back(QVariantMap{
            {QStringLiteral("sortMode"),
             column.value(QStringLiteral("sortMode"))},
            {QStringLiteral("title"),
             column.value(QStringLiteral("title"))},
            {QStringLiteral("role"),
             column.value(QStringLiteral("role"))},
            {QStringLiteral("id"), column.value(QStringLiteral("id"))},
        });
    }
    panel.insert(QStringLiteral("galleryColumns"), equalColumns);
    panel.insert(QStringLiteral("loading"), false);
    host->setProperty("panel", panel);
    // Loading is not renderer state. An equal schema must therefore perform
    // no renderer transaction at all.
    QTest::qWait(20);
    QCOMPARE(rendererStateChanged.size(), 0);
    QCOMPARE(columnSchemaChanged.size(), 0);
    QCOMPARE(layoutReset.size(), 0);

    rendererStateChanged.clear();
    QVariantList changedColumns = equalColumns;
    QVariantMap changedSize = changedColumns.at(1).toMap();
    changedSize.insert(QStringLiteral("title"), QStringLiteral("Bytes"));
    changedColumns[1] = changedSize;
    panel.insert(QStringLiteral("galleryColumns"), changedColumns);
    host->setProperty("panel", panel);
    // One atomic renderer transaction toggles applyingRendererState once on
    // entry and once on exit.
    QTRY_COMPARE_WITH_TIMEOUT(rendererStateChanged.size(), 2, 3000);
    QTRY_COMPARE(columnSchemaChanged.size(), 1);
    // A title-only schema update changes the header, not row geometry.
    QCOMPARE(layoutReset.size(), 0);
    QCOMPARE(embeddedPanel->property("columnSchema").toList(),
             changedColumns);
}

void F4GalleryBridgeTests::loadsTwoSessionsAndWindowlessQml()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":/"));
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    F4GalleryBridge bridge(&engine);

    QVERIFY(bridge.available());
    QVERIFY(bridge.sessionForSide(0));
    QVERIFY(bridge.sessionForSide(1));
    QVERIFY(bridge.sessionForSide(0) != bridge.sessionForSide(1));

    bridge.synchronizeScene(testScene());
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->entryIdAt(0), QStringLiteral("left:one"));
    QCOMPARE(session->entryIdAt(1), QStringLiteral("left:two"));
    QCOMPARE(session->sourceIndexAt(0), 7);
    QCOMPARE(session->sourceIndexAt(1), 9);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("left:one"));

    const QVariantMap localGallery = testScene().value(QStringLiteral("shell"))
                                         .toMap().value(QStringLiteral("panels"))
                                         .toList().constFirst().toMap();
    engine.rootContext()->setContextProperty(QStringLiteral("testGallerySession"), session);

    QQmlComponent panel(&engine);
    panel.setData(R"QML(
        import QtQuick
        import ZoinGallery 1.0
        GalleryPanel {
            width: 640
            height: 480
            session: testGallerySession
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryPanelTest.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(panel.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(panel.isReady(), qPrintable(panel.errorString()));
    QScopedPointer<QObject> panelObject(panel.create());
    QVERIFY2(panelObject, qPrintable(panel.errorString()));
    panelObject.reset();
    panelObject.reset(panel.create());
    QVERIFY2(panelObject, qPrintable(panel.errorString()));
    QCOMPARE(session->entryIdAt(0), QStringLiteral("left:one"));

    // The persistent f4 panel host is the viewer's transition source. Its
    // public state must reach the reusable GalleryPanel so the current tile is
    // hidden for the whole expand/collapse animation.
    QQmlComponent panelHost(&engine, bridge.panelComponentUrl());
    QTRY_VERIFY_WITH_TIMEOUT(panelHost.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(panelHost.isReady(), qPrintable(panelHost.errorString()));
    QScopedPointer<QObject> panelHostObject(panelHost.create());
    QVERIFY2(panelHostObject, qPrintable(panelHost.errorString()));
    panelHostObject->setProperty("width", 640);
    panelHostObject->setProperty("height", 480);
    panelHostObject->setProperty("side", 0);
    panelHostObject->setProperty("defaultListDensity", 24.2);
    panelHostObject->setProperty(
        "bridge", QVariant::fromValue(static_cast<QObject *>(&bridge)));
    QVariantMap configuredGallery = localGallery;
    configuredGallery.insert(QStringLiteral("galleryLayoutMode"),
                             QStringLiteral("details"));
    configuredGallery.insert(QStringLiteral("galleryColumnCount"), 3);
    // An untouched zero semantic value means "derive from the host font",
    // and that value is deliberately fractional (22px ch * 1.1 = 24.2).
    // Do not quantize it at the f4 -> reusable renderer boundary.
    configuredGallery.insert(QStringLiteral("galleryDensity"), 0);
    configuredGallery.insert(QStringLiteral("galleryLayoutRevision"),
                             qulonglong(8));
    configuredGallery.insert(QStringLiteral("galleryColumns"), QVariantList{
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("name")},
            {QStringLiteral("role"), QStringLiteral("name")},
            {QStringLiteral("title"), QStringLiteral("Name")},
            {QStringLiteral("sortMode"), QStringLiteral("name")},
        },
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("size")},
            {QStringLiteral("role"), QStringLiteral("size")},
            {QStringLiteral("title"), QStringLiteral("Size")},
            {QStringLiteral("sortMode"), QStringLiteral("size")},
        },
    });
    panelHostObject->setProperty("panel", configuredGallery);
    panelHostObject->setProperty("viewerTransitionActive", true);
    panelHostObject->setProperty("viewerTransitionEntryId",
                                 QStringLiteral("left:one"));
    QObject *embeddedPanel = panelHostObject->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(embeddedPanel);
    QCOMPARE(embeddedPanel->property("animateLayoutChanges").toBool(),
             false);
    QTRY_COMPARE(embeddedPanel->property("presentationMode").toString(),
                 QStringLiteral("details"));
    QCOMPARE(embeddedPanel->property("columnCount").toInt(), 3);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(embeddedPanel->property("density").toDouble() - 24.2)
            < 0.0001,
        3000);
    QCOMPARE(embeddedPanel->property("columnSchema").toList().size(), 2);
    QTRY_VERIFY(embeddedPanel->property("viewerTransitionActive").toBool());
    QCOMPARE(embeddedPanel->property("viewerTransitionEntryId").toString(),
             QStringLiteral("left:one"));

    // An explicit compact zoom overrides the fractional font-derived default.
    configuredGallery.insert(QStringLiteral("galleryDensity"), 30);
    panelHostObject->setProperty("panel", configuredGallery);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(embeddedPanel->property("density").toDouble() - 30.0)
            < 0.0001,
        3000);
    QVERIFY(panelHostObject->property("densityAdjustable").toBool());
    QVERIFY(embeddedPanel->property("densityAdjustmentEnabled").toBool());

    // Icons starts at half of the former 128px cell scale. An untouched
    // semantic density must select that 64px default, while persisted
    // explicit zoom values continue to win above.
    configuredGallery.insert(QStringLiteral("galleryLayoutMode"),
                             QStringLiteral("icons"));
    configuredGallery.insert(QStringLiteral("galleryDensity"), 0);
    panelHostObject->setProperty("panel", configuredGallery);
    QTRY_COMPARE_WITH_TIMEOUT(
        embeddedPanel->property("presentationMode").toString(),
        QStringLiteral("icons"), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(embeddedPanel->property("density").toDouble() - 64.0)
            < 0.0001,
        3000);
    QVERIFY(panelHostObject->property("densityAdjustable").toBool());
    QVERIFY(embeddedPanel->property("densityAdjustmentEnabled").toBool());

    configuredGallery.insert(QStringLiteral("galleryDensity"), 96);
    panelHostObject->setProperty("panel", configuredGallery);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(embeddedPanel->property("density").toDouble() - 96.0)
            < 0.0001,
        3000);

    configuredGallery.insert(QStringLiteral("galleryLayoutMode"),
                             QStringLiteral("details"));
    configuredGallery.insert(QStringLiteral("galleryDensity"), 30);
    panelHostObject->setProperty("panel", configuredGallery);
    QTRY_COMPARE_WITH_TIMEOUT(
        embeddedPanel->property("presentationMode").toString(),
        QStringLiteral("details"), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(embeddedPanel->property("density").toDouble() - 30.0)
            < 0.0001,
        3000);

    // Every mode ignores preview requests and commits only the final density
    // across the semantic bridge. Details header clicks preserve left/right
    // mouse semantics through panel.sort and panel.sortMenu respectively.
    QSignalSpy rendererActions(&bridge, &F4GalleryBridge::uiActionRequested);
    QVERIFY(QMetaObject::invokeMethod(
        embeddedPanel, "densityChangeRequested", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("details")), Q_ARG(double, 44.0),
        Q_ARG(bool, false)));
    QCOMPARE(rendererActions.size(), 0);
    QVERIFY(QMetaObject::invokeMethod(
        embeddedPanel, "densityChangeRequested", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("details")), Q_ARG(double, 44.0),
        Q_ARG(bool, true)));
    QCOMPARE(rendererActions.size(), 1);
    QVariantMap rendererAction = rendererActions.takeFirst().at(0).toMap();
    QCOMPARE(rendererAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setGalleryDensity"));
    QCOMPARE(rendererAction.value(QStringLiteral("layoutMode")).toString(),
             QStringLiteral("details"));
    QCOMPARE(rendererAction.value(QStringLiteral("density")).toInt(), 44);

    configuredGallery.insert(QStringLiteral("galleryLayoutMode"),
                             QStringLiteral("icons"));
    configuredGallery.insert(QStringLiteral("galleryDensity"), 64);
    panelHostObject->setProperty("panel", configuredGallery);
    QTRY_COMPARE_WITH_TIMEOUT(
        embeddedPanel->property("presentationMode").toString(),
        QStringLiteral("icons"), 3000);
    QVERIFY(QMetaObject::invokeMethod(
        embeddedPanel, "densityChangeRequested", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("icons")), Q_ARG(double, 96.0),
        Q_ARG(bool, true)));
    QCOMPARE(rendererActions.size(), 1);
    rendererAction = rendererActions.takeFirst().at(0).toMap();
    QCOMPARE(rendererAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.setGalleryDensity"));
    QCOMPARE(rendererAction.value(QStringLiteral("layoutMode")).toString(),
             QStringLiteral("icons"));
    QCOMPARE(rendererAction.value(QStringLiteral("density")).toInt(), 96);

    QVERIFY(QMetaObject::invokeMethod(
        embeddedPanel, "sortRequested", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("size")), Q_ARG(bool, false)));
    QCOMPARE(rendererActions.size(), 1);
    rendererAction = rendererActions.takeFirst().at(0).toMap();
    QCOMPARE(rendererAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.sort"));
    QCOMPARE(rendererAction.value(QStringLiteral("mode")).toString(),
             QStringLiteral("size"));
    QVERIFY(QMetaObject::invokeMethod(
        embeddedPanel, "sortRequested", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("size")), Q_ARG(bool, true)));
    QCOMPARE(rendererActions.size(), 1);
    rendererAction = rendererActions.takeFirst().at(0).toMap();
    QCOMPARE(rendererAction.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.sortMenu"));

    QQmlComponent viewer(&engine);
    viewer.setData(R"QML(
        import QtQuick
        import ZoinGallery 1.0
        GalleryViewer {
            width: 640
            height: 480
            session: testGallerySession
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryViewerTest.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(viewer.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(viewer.isReady(), qPrintable(viewer.errorString()));
    QScopedPointer<QObject> viewerObject(viewer.create());
    QVERIFY2(viewerObject, qPrintable(viewer.errorString()));

    QQmlComponent viewerHost(&engine, bridge.viewerComponentUrl());
    QTRY_VERIFY_WITH_TIMEOUT(viewerHost.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(viewerHost.isReady(), qPrintable(viewerHost.errorString()));
    QScopedPointer<QObject> viewerHostObject(viewerHost.create());
    QVERIFY2(viewerHostObject, qPrintable(viewerHost.errorString()));
    viewerHostObject->setProperty(
        "session", QVariant::fromValue(static_cast<QObject *>(session)));
    viewerHostObject->setProperty(
        "bridge", QVariant::fromValue(static_cast<QObject *>(&bridge)));
    viewerHostObject->setProperty("devicePixelRatio", 2.5);
    QObject *embeddedViewer = viewerHostObject->findChild<QObject *>(
        QStringLiteral("embeddedGalleryViewer"));
    QVERIFY(embeddedViewer);
    QCOMPARE(embeddedViewer->property("devicePixelRatio").toDouble(), 2.5);
    const QVariantMap viewerCapabilities =
        embeddedViewer->property("hostCapabilities").toMap();
    QVERIFY(viewerCapabilities.value(QStringLiteral("viewer")).toBool());

    // A side owns one sparse GallerySession for its entire lifetime. Visiting
    // another directory replaces the bounded rows in that same model; no
    // complete per-directory session is retained for a revisit.
    const auto sceneForCatalog = [](const QString &path,
                                    const QString &entryPrefix,
                                    qulonglong catalogRevision) {
        QVariantMap scene = testScene();
        QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
        QVariantList panels = shell.value(QStringLiteral("panels")).toList();
        QVariantMap panel = panels.constFirst().toMap();
        panel.insert(QStringLiteral("path"), path);
        panel.insert(QStringLiteral("catalogRevision"), catalogRevision);
        panel.insert(QStringLiteral("metadataRevision"), catalogRevision);
        QVariantList entries = panel.value(QStringLiteral("entries")).toList();
        for (qsizetype row = 0; row < entries.size(); ++row) {
            QVariantMap entry = entries.at(row).toMap();
            entry.insert(QStringLiteral("entryId"),
                         QStringLiteral("%1:%2").arg(entryPrefix).arg(row));
            entries[row] = entry;
        }
        panel.insert(QStringLiteral("entries"), entries);
        panel.insert(QStringLiteral("cursor"), 0);
        panel.insert(QStringLiteral("cursorEntryId"),
                     entries.constFirst().toMap().value(
                         QStringLiteral("entryId")));
        panels[0] = panel;
        shell.insert(QStringLiteral("panels"), panels);
        scene.insert(QStringLiteral("shell"), shell);
        return scene;
    };
    const auto presentationForScene = [](const QVariantMap &scene) {
        QVariantMap panel = scene.value(QStringLiteral("shell")).toMap()
                                .value(QStringLiteral("panels"))
                                .toList().constFirst().toMap();
        panel.remove(QStringLiteral("entries"));
        panel.remove(QStringLiteral("highlightStyles"));
        return panel;
    };

    QObject *sideSession = bridge.sessionForSide(0);
    QVERIFY(sideSession);
    const QVariantMap catalogAScene = sceneForCatalog(
        QStringLiteral("/catalog-a"), QStringLiteral("catalog-a"), 100);
    bridge.synchronizeScene(catalogAScene);
    panelHostObject->setProperty("panel",
                                 presentationForScene(catalogAScene));
    QTRY_VERIFY(panelHostObject->property("galleryPanel").value<QObject *>());
    QObject *singleViewport = panelHostObject->property(
        "galleryPanel").value<QObject *>();
    QCOMPARE(singleViewport->property("session").value<QObject *>(),
             sideSession);
    QCOMPARE(qobject_cast<ZoinGallery::GallerySession *>(sideSession)
                 ->entryIdAt(0),
             QStringLiteral("catalog-a:0"));

    const QVariantMap catalogBScene = sceneForCatalog(
        QStringLiteral("/catalog-b"), QStringLiteral("catalog-b"), 101);
    bridge.synchronizeScene(catalogBScene);
    QCOMPARE(bridge.sessionForSide(0), sideSession);
    panelHostObject->setProperty("panel",
                                 presentationForScene(catalogBScene));
    QTRY_COMPARE(panelHostObject->property("galleryPanel").value<QObject *>(),
                 singleViewport);
    QTRY_COMPARE(singleViewport->property("session").value<QObject *>(),
                 sideSession);
    QCOMPARE(qobject_cast<ZoinGallery::GallerySession *>(sideSession)
                 ->entryIdAt(0),
             QStringLiteral("catalog-b:0"));
    QCOMPARE(panelHostObject->findChildren<QObject *>(
                 QStringLiteral("embeddedGalleryPanel")).size(), 1);

    const QVariantMap catalogARevisit = sceneForCatalog(
        QStringLiteral("/catalog-a"), QStringLiteral("catalog-a"), 102);
    bridge.synchronizeScene(catalogARevisit);
    QCOMPARE(bridge.sessionForSide(0), sideSession);
    panelHostObject->setProperty("panel",
                                 presentationForScene(catalogARevisit));
    QTRY_COMPARE(panelHostObject->property("galleryPanel").value<QObject *>(),
                 singleViewport);
    QTRY_COMPARE(singleViewport->property("session").value<QObject *>(),
                 sideSession);
    QCOMPARE(qobject_cast<ZoinGallery::GallerySession *>(sideSession)
                 ->entryIdAt(0),
             QStringLiteral("catalog-a:0"));
    QCOMPARE(panelHostObject->findChildren<QObject *>(
                 QStringLiteral("embeddedGalleryPanel")).size(), 1);
}
QTEST_MAIN(F4GalleryBridgeTests)

#include "F4GalleryBridgeTests.moc"
