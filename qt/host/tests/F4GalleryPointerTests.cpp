#include "F4GalleryBridge.h"
#include "F4NativeDragVisuals.h"
#include <QScreen>
#include "QtShellController.h"
#include "VtuiGridItem.h"

#include <QDir>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMutex>
#include <QMetaProperty>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QImage>
#include <QHostAddress>
#include <QHoverEvent>
#include <QInputMethodEvent>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickView>
#include <QSGRendererInterface>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QWheelEvent>
#include <QtTest>

#include <ZoinGallery/GallerySession.h>
#include <ZoinGallery/GalleryRuntime.h>

#include <msgpack.hpp>

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <string>

#include "F4GalleryIconResizeFixture.h"

namespace
{
QVariantMap galleryScene(int entryCount, int cursorRow = 0,
                         bool panelActive = true,
                         qulonglong catalogRevision = 5)
{
    QVariantList entries;
    entries.reserve(entryCount);
    for (int row = 0; row < entryCount; ++row) {
        const QString name = row == 0
            ? QStringLiteral("..")
            : QStringLiteral("folder-%1").arg(row, 2, 10, QLatin1Char('0'));
        entries.append(QVariantMap{
            {QStringLiteral("entryId"), QStringLiteral("entry-%1").arg(row)},
            {QStringLiteral("index"), 100 + row},
            {QStringLiteral("name"), name},
            {QStringLiteral("localPath"),
             QDir(QStringLiteral("/tmp/f4-gallery-pointer-test")).filePath(name)},
            {QStringLiteral("isDir"), true},
            {QStringLiteral("isImage"), false},
            {QStringLiteral("selected"), row == 1},
        });
    }

    return {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{
                  QVariantMap{
                      {QStringLiteral("id"), QStringLiteral("pointer-left")},
                      {QStringLiteral("side"), 0},
                      {QStringLiteral("active"), panelActive},
                      {QStringLiteral("path"), QStringLiteral("/tmp/f4-gallery-pointer-test")},
                      {QStringLiteral("presentation"), QStringLiteral("gallery")},
                      {QStringLiteral("sourceKind"), QStringLiteral("local")},
                      {QStringLiteral("previewCapable"), true},
                      {QStringLiteral("catalogRevision"), catalogRevision},
                      {QStringLiteral("selectionRevision"), qulonglong(7)},
                      {QStringLiteral("cursor"), 100 + cursorRow},
                      {QStringLiteral("cursorEntryId"),
                       QStringLiteral("entry-%1").arg(cursorRow)},
                      {QStringLiteral("entries"), entries},
                  },
             }},
         }},
    };
}

QVariantMap groupedGalleryScene(int entryCount, int cursorRow = 0,
                                bool panelActive = true,
                                qulonglong catalogRevision = 5)
{
    QVariantMap scene = galleryScene(entryCount, cursorRow, panelActive,
                                     catalogRevision);
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantList panels = shell.value(QStringLiteral("panels")).toList();
    QVariantMap panel = panels.constFirst().toMap();
    panel.insert(QStringLiteral("groupBy"), QStringLiteral("Name"));
    panel.insert(QStringLiteral("groupReverse"), false);
    panel.insert(QStringLiteral("groupFoldersSeparately"), false);
    panel.insert(QStringLiteral("groupTotal"), 1);
    panel.insert(QStringLiteral("groups"), QVariantList{
        QVariantMap{
            {QStringLiteral("key"), QStringLiteral("no-data")},
            {QStringLiteral("title"), QStringLiteral("No data")},
            {QStringLiteral("startIndex"), 1},
            {QStringLiteral("count"), qMax(0, entryCount - 1)},
        },
    });
    panels[0] = panel;
    shell.insert(QStringLiteral("panels"), panels);
    scene.insert(QStringLiteral("shell"), shell);
    return scene;
}

QVariantMap galleryImageScene(const QStringList &paths, int cursorRow = 0,
                              qulonglong catalogRevision = 5)
{
    QVariantMap scene = galleryScene(1);
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap panel = shell.value(QStringLiteral("panels"))
                            .toList().constFirst().toMap();
    const int boundedCursor = qBound(0, cursorRow, paths.size() - 1);
    QVariantList entries;
    entries.reserve(paths.size());
    for (int row = 0; row < paths.size(); ++row) {
        const QFileInfo info(paths.at(row));
        entries.append(QVariantMap{
            {QStringLiteral("entryId"),
             QStringLiteral("image-entry-%1").arg(row)},
            {QStringLiteral("index"), 100 + row},
            {QStringLiteral("name"), info.fileName()},
            {QStringLiteral("localPath"), info.absoluteFilePath()},
            {QStringLiteral("isDir"), false},
            {QStringLiteral("isImage"), true},
            {QStringLiteral("selected"), false},
            {QStringLiteral("mtimeNanos"),
             info.lastModified().toMSecsSinceEpoch() * 1000000},
            {QStringLiteral("size"), info.size()},
        });
    }
    panel.insert(QStringLiteral("catalogRevision"), catalogRevision);
    panel.insert(QStringLiteral("cursor"), 100 + boundedCursor);
    panel.insert(QStringLiteral("cursorEntryId"),
                 QStringLiteral("image-entry-%1").arg(boundedCursor));
    panel.insert(QStringLiteral("entries"), entries);
    shell.insert(QStringLiteral("panels"), QVariantList{panel});
    scene.insert(QStringLiteral("shell"), shell);
    return scene;
}

QVariantMap actionAt(const QSignalSpy &spy, int index)
{
    return spy.at(index).constFirst().toMap();
}

QVariantMap firstActionSince(const QSignalSpy &spy, int first,
                             const QString &name)
{
    for (int index = first; index < spy.size(); ++index) {
        const QVariantMap action = actionAt(spy, index);
        if (action.value(QStringLiteral("action")).toString() == name) {
            return action;
        }
    }
    return {};
}

QPoint itemCenter(QQuickItem *item)
{
    const QPointF scenePoint = item->mapToScene(
        QPointF(item->width() / 2, item->height() / 2));
    return scenePoint.toPoint();
}

void sendWheel(QQuickView &view, const QPoint &position,
               const QPoint &pixelDelta, const QPoint &angleDelta,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier,
               Qt::ScrollPhase phase = Qt::NoScrollPhase)
{
    QWheelEvent event(position,
                      view.mapToGlobal(position),
                      pixelDelta,
                      angleDelta,
                      Qt::NoButton,
                      modifiers,
                      phase,
                      false);
    QCoreApplication::sendEvent(&view, &event);
}

bool takeProtocolPayload(QTcpSocket *socket, QByteArray &buffer,
                         QByteArray &payload, int timeoutMs = 3000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        buffer.append(socket->readAll());
        if (buffer.size() >= 4) {
            const auto byte = [&buffer](int index) {
                return static_cast<quint32>(
                    static_cast<unsigned char>(buffer.at(index)));
            };
            const quint32 size = (byte(0) << 24) | (byte(1) << 16)
                | (byte(2) << 8) | byte(3);
            if (size > 0 && buffer.size() >= static_cast<int>(size + 4)) {
                payload = buffer.mid(4, static_cast<qsizetype>(size));
                buffer.remove(0, static_cast<qsizetype>(size + 4));
                return true;
            }
        }
        socket->waitForReadyRead(10);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return false;
}

QVariantMap protocolStringFields(const QByteArray &payload)
{
    QVariantMap fields;
    const msgpack::object_handle handle = msgpack::unpack(
        payload.constData(), static_cast<std::size_t>(payload.size()));
    const msgpack::object &object = handle.get();
    if (object.type != msgpack::type::MAP)
        return fields;
    for (quint32 index = 0; index < object.via.map.size; ++index) {
        const msgpack::object_kv &pair = object.via.map.ptr[index];
        if (pair.key.type != msgpack::type::STR
            || pair.val.type != msgpack::type::STR) {
            continue;
        }
        const QString key = QString::fromUtf8(
            pair.key.via.str.ptr, static_cast<qsizetype>(pair.key.via.str.size));
        const QString value = QString::fromUtf8(
            pair.val.via.str.ptr, static_cast<qsizetype>(pair.val.via.str.size));
        fields.insert(key, value);
    }
    return fields;
}

QVariantMap terminalFrame(qulonglong character)
{
    QVariantList cell;
    cell.append(0);
    cell.append(QVariant::fromValue(character));
    cell.append(QVariant::fromValue<qulonglong>(0));
    QVariantList cells;
    cells.append(QVariant::fromValue(cell));
    return {
        {QStringLiteral("type"), QStringLiteral("frame")},
        {QStringLiteral("width"), 4},
        {QStringLiteral("height"), 2},
        {QStringLiteral("full"), true},
        {QStringLiteral("cells"), cells},
    };
}

class CountingGridItem final : public VtuiGridItem
{
public:
    using VtuiGridItem::VtuiGridItem;

    int paintNodeCallCount() const
    {
        return m_paintNodeCallCount.load(std::memory_order_acquire);
    }

    qulonglong frameRevision() const { return retainedFrameRevision(); }
    quint64 cellCharacter(int index) const
    {
        return retainedCellCharacter(index);
    }

protected:
    QSGNode *updatePaintNode(QSGNode *oldNode,
                             UpdatePaintNodeData *data) override
    {
        m_paintNodeCallCount.fetch_add(1, std::memory_order_release);
        return VtuiGridItem::updatePaintNode(oldNode, data);
    }

private:
    std::atomic_int m_paintNodeCallCount{0};
};
}

class F4GalleryPointerTests final : public QObject
{
    Q_OBJECT

private slots:
    void linkNameColorOverridesNeutralFileText();
    void folderIconsFollowGroupColorInEveryView();
    void zoinIconsPreserveNativeAspectInEveryView_data();
    void iconsArtworkFillsSlotAfterLargeRasterArrives_data();
    void iconsArtworkFillsSlotAfterLargeRasterArrives();
    void zoinIconsPreserveNativeAspectInEveryView();
    void galleryEntryPreviewRetainsOnlySameEntryDuringAsyncResize_data();
    void galleryEntryPreviewRetainsOnlySameEntryDuringAsyncResize();
    void compactThumbnailRetainsSameEntryDuringAsyncResize_data();
    void compactThumbnailRetainsSameEntryDuringAsyncResize();
    void fullNameTooltipUsesCompleteCatalogNameAndPhysicalPixels();
    void transitionCaptionFindsGridIconsAndMasonryLabels();
    void viewerTransitionDurationDefaultsToNormalWithDebugOptIn();
    void macCommandAndControlRemainDistinct()
    {
        QCOMPARE(VtuiGridItem::protocolModifiers(Qt::ControlModifier, true), 8);
        QCOMPARE(VtuiGridItem::protocolModifiers(Qt::MetaModifier, true), 4);
        QCOMPARE(VtuiGridItem::protocolModifiers(Qt::ControlModifier | Qt::MetaModifier, true), 12);
        QCOMPARE(VtuiGridItem::protocolModifiers(Qt::ControlModifier, false), 8);
        QCOMPARE(VtuiGridItem::protocolModifiers(Qt::MetaModifier, false), 0);
    }
    void nativeDragListsSurviveWireEncoding();
    void sameFolderRefreshKeepsGalleryObjects();
    void androidDriveSwitchClearsPreviousCatalogImmediately();
    void revisionOnlyRefreshDoesNotStartPresentationTransaction();
    void sparseRefreshReachesGalleryAndCrossesPagingThreshold();
    void sameRevisionCompletionPatchExpandsSparseCatalog();
    void nativeDropUsesIdentityAndSnappedOutline();
    void nativeDropFollowsMovedPanelAncestor();
    void nativePanelHeaderDrop();
    void masonryCtrlWheelReversesFromMaximum();
    void columnsLabelsStaySnappedDuringPanelResize();
    void nativeWorkspaceHoverAndDrop();
    void commandLineAcceptsPathDrops();
    void dropTargetsRejectSourceAndOutlineActiveTab();
    void upstreamDragArtwork();
    void initTestCase();
    void quickViewHoverDoesNotMoveCursorOrFocus();
    void quickViewHoverDoesNotMoveCursorOrFocus_data();
    void semanticGridPointerGatePreservesKeyboardFocus();
    void hiddenSemanticGridDefersRenderingUntilFallbackEnabled();
    void semanticImeCommitUsesTextProtocol();
    void imageClipboardPasteUsesShortcutProtocol();
    void semanticKeyRepeatSuppressesSyntheticRelease();
    void semanticKeyForwardingPreservesControlSide();
    void semanticKeypadShortcuts();
    void semanticGridForwardsConsolePointerEvents();
    void consoleGridForwardsButtonlessHover();
    void viewerCaptureSurvivesHiddenGridFocusSlip();
    void quickSearchMatchMarkupTracksPanelStateAndPalette();
    void masonryIconCaptionsStayClear();
    void alternatingDetailsRows();
    void menuFocusKeepsNonzeroCursorWithoutIntents();
    void fileContextMenuHold();
    void panelCapturesPointerAndAppliesSelectionModifiers();
    void panelBoundarySelection_data();
    void panelBoundarySelection();
    void groupedPanelCapturesPointerForGroupedEntries();
    void folderDoubleClickSurvivesAcknowledgementTiming();
    void folderDoubleClickSurvivesStaleLoaderRevisionAndFocusStress();
    void doubleClickNonCurrentImageOpensViewer_data();
    void doubleClickNonCurrentImageOpensViewer();
    void galleryModeSwitchPositionsCursorImmediately();
    void panelVisibilityKeepsLiveGalleryViewport();
    void pixelWheelAndLoaderRecreationPreserveScroll();
    void wheelBurstAcrossModes_data();
    void wheelBurstAcrossModes();
    void viewerRestoresOriginalPointerAndTrackpadSemantics();
};

void F4GalleryPointerTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void F4GalleryPointerTests::linkNameColorOverridesNeutralFileText()
{
    GalleryIconResizeFixture fixture;
    QTRY_VERIFY(fixture.component.isReady());
    QObject *root = fixture.component.create();
    QVERIFY(root);
    auto *entry = root->findChild<QObject *>("resizeEntry");
    QVERIFY(entry);
    fixture.view.setContent(QUrl("inline:GalleryIconResize.qml"), &fixture.component, root);
    fixture.view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.view));
    QVERIFY(root->property("neutralFileTextColors").toBool());
    const QColor tint("#A6C8F5");
    const QVariantMap normal{{"foreground", tint.name()}, {"fileNameForeground", tint.name()}};
    QVariantMap row{{"valid", true}, {"entryId", "link"}, {"text", "clip.mp4"},
                    {"highlightStyle", QVariantMap{{"normal", normal}}}};
    entry->setProperty("visualRow", row);
    QCOMPARE(entry->property("itemTextColor").value<QColor>(), tint);
    QCOMPARE(entry->property("itemMetadataColor"), root->property("mutedColor"));
    row.insert("isSelected", true);
    entry->setProperty("visualRow", row);
    QCOMPARE(entry->property("itemTextColor"), root->property("markedTextColor"));

    // Reusing a delegate for an icon-only rule must clear the filename tint.
    row.insert("entryId", "plain");
    row.insert("isSelected", false);
    row.insert("highlightStyle", QVariantMap{{"normal", QVariantMap{{"foreground", tint.name()}}}});
    entry->setProperty("visualRow", row);
    QCOMPARE(entry->property("itemTextColor"), root->property("fileTextColor"));
}

void F4GalleryPointerTests::folderIconsFollowGroupColorInEveryView()
{
    for (int mode : {0, 1, 2, 3, 4, 5}) {
        GalleryIconResizeFixture fixture;
        QTRY_VERIFY(fixture.component.isReady());
        QObject *root = fixture.component.create();
        QVERIFY(root);
        auto *entry = root->findChild<QObject *>("resizeEntry");
        QVERIFY(entry);
        entry->setProperty("presentationMode", mode);
        // A details row needs room for the icon inside the Name column.
        if (entry->property("compactPreview").toBool())
            fixture.view.resize(480, 32);
        fixture.view.setContent(QUrl("inline:GalleryIconResize.qml"), &fixture.component, root);
        fixture.view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.view));
        for (const QString &key : {QStringLiteral("folder"), QStringLiteral("folder-up")}) {
            for (const QString &color : {QStringLiteral("#5ab2f1"), QStringLiteral("#f79f57"),
                                         QStringLiteral("#a040b0")}) {
                entry->setProperty("visualRow", QVariantMap{
                    {"valid", true}, {"entryId", "folder-A"}, {"text", ""},
                    {"isFolder", true}, {"iconKey", key},
                    {"highlightStyle", QVariantMap{{"normal", QVariantMap{{"foreground", color}}}}}});
                QCOMPARE(entry->property("fallbackIconColor").value<QColor>(), QColor(color));
                QTRY_VERIFY(fixture.icon());
                QTRY_COMPARE(fixture.icon()->property("status").toInt(), 1);
                QVERIFY(fixture.icon()->property("source").toUrl().toString()
                            .contains(color.mid(1), Qt::CaseInsensitive));
            }
            root->setProperty("showCursor", true);
            root->setProperty("visualCursorIndex", 0);
            entry->setProperty("visualRow", QVariantMap{
                {"valid", true}, {"entryId", "folder-A"}, {"text", ""},
                {"isFolder", true}, {"iconKey", key},
                {"highlightStyle", QVariantMap{
                    {"normal", QVariantMap{{"foreground", "#5ab2f1"}}},
                    {"cursor", QVariantMap{{"foreground", "#e0c040"}}}}}});
            // Cursor text colours do not recolour the group's icon.
            QCOMPARE(entry->property("fallbackIconColor").value<QColor>(), QColor("#5ab2f1"));
            for (bool cursor : {false, true}) {
                root->setProperty("showCursor", cursor);
                entry->setProperty("visualRow", QVariantMap{
                    {"valid", true}, {"entryId", "folder-A"}, {"text", ""},
                    {"isFolder", true}, {"isSelected", true}, {"iconKey", key}});
                QCOMPARE(entry->property("fallbackIconColor").value<QColor>(),
                         root->property("markedTextColor").value<QColor>());
            }
            root->setProperty("showCursor", false);
        }
    }
}

void F4GalleryPointerTests::zoinIconsPreserveNativeAspectInEveryView_data()
{
    QTest::addColumn<QString>("asset");
    QTest::newRow("folder") << QStringLiteral("folders");
    QTest::newRow("parent") << QStringLiteral("parent-folder");
}

void F4GalleryPointerTests::zoinIconsPreserveNativeAspectInEveryView()
{
    QFETCH(QString, asset);
    for (int mode : {0, 1, 2, 3, 4, 5}) {
        GalleryIconResizeFixture fixture;
        QTRY_VERIFY(fixture.component.status() != QQmlComponent::Loading);
        QVERIFY2(fixture.component.isReady(), qPrintable(fixture.component.errorString()));
        QObject *root = fixture.component.create();
        QVERIFY(root);
        auto *entry = root->findChild<QObject *>("resizeEntry");
        QVERIFY(entry);
        entry->setProperty("presentationMode", mode);
        const bool compact = entry->property("compactPreview").toBool();
        entry->setProperty("visualRow", QVariantMap{
            {"valid", true}, {"entryId", asset}, {"text", asset == "parent-folder" ? ".." : ""},
            {"isFolder", true}, {"iconPath", "qrc:/F4QtHost/icons/zoin/" + asset + ".svg"},
            {"highlightStyle", QVariantMap{{"tintIcon", false}}}});
        fixture.view.setContent(QUrl("inline:GalleryIconResize.qml"), &fixture.component, root);
        fixture.view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.view));
        const auto sizes = compact ? QList<QSize>{{480, 32}, {640, 48}}
                                   : QList<QSize>{{128, 96}, {384, 288}};
        for (const QSize slot : sizes) {
            fixture.view.resize(slot);
            // A ready synchronous resource can still belong to the old
            // window geometry until the resize event reaches the root.
            QTRY_COMPARE(fixture.view.rootObject()->size(), QSizeF(slot));
            QQuickItem *image = nullptr;
            QTRY_VERIFY((image = root->findChild<QQuickItem *>("gallerySourceColorIcon-0")));
            QTRY_COMPARE(image->property("status").toInt(), 1);
            const qreal dpr = fixture.view.devicePixelRatio();
            const auto capture = fixture.view.grabWindow();
            const auto origin = image->mapToScene({});
            QVERIFY((origin * dpr - QPointF((origin * dpr).toPoint())).manhattanLength() < 0.001);
            QCOMPARE(image->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
            QCOMPARE(image->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
            // Compact icons are aspect-fitted inside a square provider canvas.
            // Measure the visible artwork, including the translucent folder tab.
            const auto pixels = capture.copy(QRect((origin * dpr).toPoint(), (image->size() * dpr).toSize()));
            QRect ink;
            bool originalColor = false;
            for (int y = 0; y < pixels.height(); ++y) {
                for (int x = 0; x < pixels.width(); ++x) {
                    const QColor color = pixels.pixelColor(x, y);
                    if (color.red() - color.blue() > 55 && color.green() > color.blue())
                        ink |= QRect(x, y, 1, 1);
                    originalColor |= color == QColor(0xf7, 0x9f, 0x57);
                }
            }
            QVERIFY2(originalColor, qPrintable(QString("missing folder colour in mode %1").arg(mode)));
            QVERIFY2(qAbs(ink.width() - ink.height() * 1.25) <= 2,
                     qPrintable(QString("mode %1: folder painted at %2x%3").arg(mode).arg(ink.width()).arg(ink.height())));
            if (!compact)
                QVERIFY2(image->property("smooth").toBool(),
                         "Native-aspect colored icons must retain antialiasing when fitted");
        }
    }
}

void F4GalleryPointerTests::iconsArtworkFillsSlotAfterLargeRasterArrives_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<int>("modeValue");
    QTest::addColumn<QString>("iconKey");
    for (const QString &mode : {QStringLiteral("icons"), QStringLiteral("grid")})
        for (const QString &icon : {QStringLiteral("folder"), QStringLiteral("folder-up"),
                                   QStringLiteral("file")})
            QTest::newRow(qPrintable(mode + u'-' + icon)) << mode << (mode == "icons" ? 4 : 3) << icon;
}

void F4GalleryPointerTests::iconsArtworkFillsSlotAfterLargeRasterArrives()
{
    QFETCH(QString, mode);
    QFETCH(int, modeValue);
    QFETCH(QString, iconKey);
    GalleryIconResizeFixture fixture;
    QTRY_VERIFY(fixture.component.status() != QQmlComponent::Loading);
    QVERIFY2(fixture.component.isReady(), qPrintable(fixture.component.errorString()));
    QObject *root = fixture.component.create();
    QVERIFY(root);
    root->setProperty("presentationMode", mode);
    auto *entry = root->findChild<QObject *>("resizeEntry");
    QVERIFY(entry->setProperty("presentationMode", modeValue));
    QVERIFY(entry->setProperty("visualRow", QVariantMap{
        {"valid", true}, {"entryId", "test-icon"}, {"text", ""},
        {"isFolder", iconKey.startsWith("folder")}, {"iconKey", iconKey}}));
    fixture.view.setContent(QUrl("inline:GalleryIconResize.qml"), &fixture.component, root);
    fixture.view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.view));
    for (const QSize slot : {QSize(128, 96), QSize(384, 288), QSize(512, 384)}) {
        fixture.view.resize(slot);
        QTRY_COMPARE(fixture.view.rootObject()->size(), QSizeF(slot));
        QTRY_VERIFY(fixture.icon());
        QTRY_COMPARE(fixture.icon()->property("paintedHeight").toReal(), fixture.icon()->height());
        QTRY_COMPARE(fixture.icon()->property("status").toInt(), 1);
        const QImage capture = fixture.view.grabWindow();
        QRect ink;
        for (int y = 0; y < capture.height(); ++y) {
            for (int x = 0; x < capture.width(); ++x) {
                const QColor color = capture.pixelColor(x, y);
                if ((color.green() > color.red() + 20 && color.blue() > color.red() + 20)
                    || (color.red() > color.green() + 20 && color.red() > color.blue() + 20))
                    ink |= QRect(x, y, 1, 1);
            }
        }
        auto *leaf = fixture.icon();
        const auto *available = leaf->parentItem()->parentItem();
        QCOMPARE(leaf->width(), available->width());
        QCOMPARE(leaf->height(), available->height());
        qInfo() << "[icon-fit]" << slot << ink << leaf->size()
                << leaf->property("paintedWidth") << leaf->property("paintedHeight")
                << leaf->property("sourceSize");
        QVERIFY(!ink.isEmpty());
        const QSize raster = leaf->property("sourceSize").toSize();
        QCOMPARE(raster, QSize(qRound(leaf->width()), qRound(leaf->height())));
        QVERIFY(qAbs(leaf->property("paintedWidth").toReal() - leaf->width()) < 0.01);
        QVERIFY(qAbs(leaf->property("paintedHeight").toReal() - leaf->height()) < 0.01);
        QVERIFY2(qAbs(ink.height() - leaf->height() * fixture.view.devicePixelRatio()) <= 2
                    || qAbs(ink.width() - leaf->width() * fixture.view.devicePixelRatio()) <= 2,
                 "Ready icon artwork must fill one slot axis without distorting aspect ratio");
        const QString error = fixture.readyLeafGeometryError(leaf);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }
}

void F4GalleryPointerTests::galleryEntryPreviewRetainsOnlySameEntryDuringAsyncResize_data()
{
    QTest::addColumn<int>("replacement");
    QTest::addColumn<int>("mode");
    QTest::newRow("same-entry-resize") << 0 << 0;
    QTest::newRow("grid-same-entry-resize") << 0 << 3;
    QTest::newRow("icons-same-entry-resize") << 0 << 4;
    QTest::newRow("replacement-clears-old-entry") << 1 << 0;
    QTest::newRow("replacement-with-same-url") << 2 << 0;
    QTest::newRow("icons-replacement-with-same-url") << 2 << 4;
}

void F4GalleryPointerTests::galleryEntryPreviewRetainsOnlySameEntryDuringAsyncResize()
{
    QFETCH(int, replacement);
    QFETCH(int, mode);
    GalleryIconResizeFixture fixture;
    if (!qFuzzyCompare(fixture.view.devicePixelRatio(), 1.75))
        QSKIP("Run this rendered regression with QT_SCALE_FACTOR=1.75");
    QVERIFY(fixture.captures.isValid());
    fixture.captures.setAutoRemove(false);
    QTRY_VERIFY(fixture.component.status() != QQmlComponent::Loading);
    QVERIFY2(fixture.component.isReady(), qPrintable(fixture.component.errorString()));
    QObject *root = fixture.component.create();
    QVERIFY2(root, qPrintable(fixture.component.errorString()));
    auto *entry = root->findChild<QObject *>("resizeEntry");
    QVERIFY(entry);
    QVERIFY(entry->setProperty("presentationMode", mode));
    fixture.view.setContent(QUrl("inline:GalleryIconResize.qml"), &fixture.component, root);
    fixture.view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.view));
    QTRY_VERIFY(fixture.icon());
    QTRY_COMPARE(fixture.icon()->property("status").toInt(), 1); // Image.Ready
    QPointer<QQuickItem> warmedIcon = fixture.icon();
    const QUrl originalSource = warmedIcon->property("source").toUrl();
    QCOMPARE(entry->property("entryId").toString(), QStringLiteral("folder-A"));
    QVERIFY(fixture.capture("before") > 0);
    QString geometryError = fixture.readyLeafGeometryError(warmedIcon);
    QVERIFY2(geometryError.isEmpty(), qPrintable(geometryError));
    const auto notifySignal = [&warmedIcon](const char *property) {
        const QMetaObject *meta = warmedIcon->metaObject();
        return meta->property(meta->indexOfProperty(property)).notifySignal();
    };
    QSignalSpy statuses(warmedIcon, notifySignal("status"));
    QSignalSpy sources(warmedIcon, notifySignal("source"));
    auto *blocker = root->findChild<QObject *>("resizeBlockerImage");
    QVERIFY(blocker);
    const auto unblock = qScopeGuard([&] { fixture.gate->release.release(); });
    QVERIFY(blocker->setProperty("source", QUrl("image://resize-blocker/hold")));
    QTRY_VERIFY(fixture.gate->started.load());
    fixture.view.resize(176, 240);
    QTRY_COMPARE(fixture.view.rootObject()->size(), QSizeF(176, 240));
    QTRY_COMPARE(fixture.icon()->property("status").toInt(), 2);
    const QUrl resizedSource = fixture.icon()->property("source").toUrl();
    if (replacement) {
        root->setProperty("sourceAtIdentityNotification", "unobserved");
        root->setProperty("sourceAtRowNotification", "unobserved");
        // A's resize is already queued behind the blocker. A pending
        // folder preview requires a reset even when its fallback URL is
        // identical. Purely static identical folders intentionally reuse it.
        QVERIFY(entry->setProperty("visualRow", QVariantMap{
            {"valid", true}, {"entryId", "file-B"}, {"text", ""},
            {"isFolder", replacement == 2},
            {"folderPreviewState", replacement == 2 ? 1 : 0},
            {"iconKey", replacement == 2 ? "folder" : "file-text"}}));
    }
    QCoreApplication::processEvents();
    QTRY_VERIFY(fixture.icon());
    // GalleryIconImage coalesces the new request in updatePolish().
    QTRY_COMPARE(fixture.icon()->property("status").toInt(), 2); // Image.Loading
    QVERIFY(fixture.icon()->property("source").toUrl() != originalSource);
    const int loadingPixels = fixture.capture("resized-loading");
    fixture.gate->release.release();
    QTRY_COMPARE(fixture.icon()->property("status").toInt(), 1);
    QVERIFY(fixture.capture("ready") > 0);
    geometryError = fixture.readyLeafGeometryError(fixture.icon());
    QVERIFY2(geometryError.isEmpty(), qPrintable(geometryError));
    QVERIFY(statuses.isValid());
    QVERIFY(sources.isValid());
    QVERIFY(!statuses.isEmpty());
    QVERIFY(!sources.isEmpty());
    if (replacement) {
        QCOMPARE(entry->property("entryId").toString(), QStringLiteral("file-B"));
        // A compatible leaf is reused. Its source and pixels must be
        // cleared on rebind before the new image arrives.
        QCOMPARE(fixture.icon(), warmedIcon.data());
        qInfo() << "[gallery-icon-identity] source at identity/row notifications"
                << root->property("sourceAtIdentityNotification")
                << root->property("sourceAtRowNotification")
                << "guard at identity/row notifications"
                << root->property("changingAtIdentityNotification")
                << root->property("changingAtRowNotification");
        QCOMPARE(loadingPixels, 0); // Never paint folder-A as file-B loads.
        QCOMPARE(root->property("sourceAtIdentityNotification").toString(), QString());
        QCOMPARE(root->property("sourceAtRowNotification").toString(), QString());
        QVERIFY(root->property("changingAtIdentityNotification").toBool());
        QVERIFY(root->property("changingAtRowNotification").toBool());
        QVERIFY(!entry->property("visualIdentityChanging").toBool());
        if (replacement == 2) {
            QCOMPARE(fixture.icon()->property("source").toUrl(), resizedSource);
        } else {
            QCOMPARE(fixture.cyanPixels, 0); // A's delayed folder result did not repaint B.
            QVERIFY(fixture.redPixels > 0);
        }
    } else {
        QCOMPARE(entry->property("entryId").toString(), QStringLiteral("folder-A"));
        QCOMPARE(fixture.icon(), warmedIcon.data());
        QVERIFY2(loadingPixels > 0, "Same-entry resize discarded the warmed icon texture while Loading");
    }
    fixture.finishCaptures();
}

void F4GalleryPointerTests::compactThumbnailRetainsSameEntryDuringAsyncResize_data()
{
    QTest::addColumn<int>("presentationMode");
    QTest::addColumn<bool>("replaceIdentity");
    QTest::newRow("details") << 2 << false;
    QTest::newRow("icons") << 4 << false;
    QTest::newRow("details-replacement-same-url") << 2 << true;
    QTest::newRow("icons-replacement-same-url") << 4 << true;
}

void F4GalleryPointerTests::compactThumbnailRetainsSameEntryDuringAsyncResize()
{
    QFETCH(int, presentationMode);
    QFETCH(bool, replaceIdentity);
    GalleryIconResizeFixture fixture;
    if (!qFuzzyCompare(fixture.view.devicePixelRatio(), 1.75))
        QSKIP("Run this rendered regression with QT_SCALE_FACTOR=1.75");
    QVERIFY(fixture.captures.isValid());
    fixture.captures.setAutoRemove(false);
    QTRY_VERIFY(fixture.component.status() != QQmlComponent::Loading);
    QVERIFY2(fixture.component.isReady(), qPrintable(fixture.component.errorString()));
    QObject *root = fixture.component.create();
    QVERIFY2(root, qPrintable(fixture.component.errorString()));
    fixture.view.setContent(QUrl("inline:GalleryIconResize.qml"), &fixture.component, root);
    auto *entry = root->findChild<QObject *>("resizeEntry");
    QVERIFY(entry);
    const QUrl thumbnailSource = fixture.icons.rasterizedLucideSource(
        "folder", 70, 1.75, QColor("#00a080"));
    // A Details preview is a square inside the Name column, not a tile.
    // The default 128x192 fixture cannot fit a 192-high icon in that column.
    const bool details = presentationMode == 2;
    if (details)
        fixture.view.resize(480, 32);
    QVERIFY(entry->setProperty("presentationMode", presentationMode));
    QVERIFY(entry->setProperty("visualRow", QVariantMap{
        {"valid", true}, {"entryId", "image-A"}, {"text", ""},
        {"isImage", true}, {"imageDimensionsKnown", true},
        {"imageIdUrl", thumbnailSource.toString()}}));
    fixture.view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.view));
    QQuickItem *image = nullptr;
    QTRY_VERIFY((image = fixture.compactImage()));
    QTRY_COMPARE(image->property("status").toInt(), 1);
    QPointer<QQuickItem> warmedImage = image;
    root->setProperty("inspectThumbnail", true);
    const QSize originalSize = image->property("sourceSize").toSize();
    QVERIFY(fixture.capture("compact-before", image) > 0);
    QString geometryError = fixture.readyLeafGeometryError(image);
    QVERIFY2(geometryError.isEmpty(), qPrintable(geometryError));
    auto *blocker = root->findChild<QObject *>("resizeBlockerImage");
    QVERIFY(blocker);
    const auto unblock = qScopeGuard([&] { fixture.gate->release.release(); });
    QVERIFY(blocker->setProperty("source", QUrl("image://resize-blocker/hold")));
    QTRY_VERIFY(fixture.gate->started.load());
    const QSize resized = details ? QSize(640, 48) : QSize(176, 240);
    fixture.view.resize(resized);
    QTRY_COMPARE(fixture.view.rootObject()->size(), QSizeF(resized));
    QCOMPARE(fixture.compactImage(), image);
    QCOMPARE(image->property("source").toUrl(), thumbnailSource);
    QCOMPARE(entry->property("entryId").toString(), QStringLiteral("image-A"));
    QVERIFY(image->property("sourceSize").toSize() != originalSize);
    if (replaceIdentity) {
        root->setProperty("sourceAtIdentityNotification", "unobserved");
        root->setProperty("sourceAtRowNotification", "unobserved");
        QVERIFY(entry->setProperty("visualRow", QVariantMap{
            {"valid", true}, {"entryId", "image-B"}, {"text", ""},
            {"isImage", true}, {"imageDimensionsKnown", true},
            {"imageIdUrl", thumbnailSource.toString()}}));
        QTRY_VERIFY((image = fixture.compactImage()));
        QCOMPARE(image, warmedImage.data());
        QCOMPARE(root->property("sourceAtIdentityNotification").toString(), QString());
        QCOMPARE(root->property("sourceAtRowNotification").toString(), QString());
        QVERIFY(root->property("changingAtIdentityNotification").toBool());
        QVERIFY(root->property("changingAtRowNotification").toBool());
    }
    QCOMPARE(image->property("status").toInt(), 2);
    const int loadingPixels = fixture.capture("compact-resized-loading", image);
    fixture.gate->release.release();
    QTRY_COMPARE(image->property("status").toInt(), 1);
    QVERIFY(fixture.capture("compact-ready", image) > 0);
    geometryError = fixture.readyLeafGeometryError(image);
    QVERIFY2(geometryError.isEmpty(), qPrintable(geometryError));
    QCOMPARE(image->property("source").toUrl(), thumbnailSource);
    QCOMPARE(entry->property("entryId").toString(),
             replaceIdentity ? QStringLiteral("image-B") : QStringLiteral("image-A"));
    if (replaceIdentity) {
        QCOMPARE(loadingPixels, 0);
        QVERIFY(!entry->property("visualIdentityChanging").toBool());
    } else {
        QCOMPARE(image, warmedImage.data());
        QVERIFY2(loadingPixels > 0, "Same-entry sourceSize resize discarded the compact thumbnail while Loading");
    }
    fixture.finishCaptures();
}

void F4GalleryPointerTests::quickViewHoverDoesNotMoveCursorOrFocus_data()
{
    QTest::addColumn<bool>("videos");
    QTest::newRow("directories") << false;
    QTest::newRow("native-videos") << true;
}

void F4GalleryPointerTests::quickViewHoverDoesNotMoveCursorOrFocus()
{
    QFETCH(bool, videos);
    QQmlEngine engine;
    engine.addImportPath(":");
    auto scene = galleryScene(4);
    if (videos) {
        ZoinGallery::RuntimeOptions options;
        options.enableVideoPlayback = true;
        options.storageNamespace = QStringLiteral("f4-qt-host");
        QVERIFY(ZoinGallery::GalleryRuntime::install(&engine, options));
        auto shell = scene["shell"].toMap();
        auto panel = shell["panels"].toList().first().toMap();
        auto entries = panel["entries"].toList();
        for (int i = 1; i < entries.size(); ++i) {
            auto video = entries.at(i).toMap();
            video["isDir"] = false;
            video["name"] = QString("clip-%1.mp4").arg(i);
            video["thumbnailKind"] = "video";
            entries[i] = video;
        }
        panel["entries"] = entries;
        shell["panels"] = QVariantList{panel};
        scene["shell"] = shell;
    }
    F4GalleryBridge bridge(&engine);
    bridge.synchronizeScene(scene);
    if (videos && !QTest::qWaitFor([&] { return bridge.videoPlaybackAvailable(); }, 2000))
        QSKIP("Video backend unavailable");
    engine.rootContext()->setContextProperty("testBridge", &bridge);
    QQmlComponent component(&engine);
    component.setData(R"QML(
        import QtQuick
        import QtQuick.Controls
        import "qrc:/F4QtHost/qml" as F4
        ApplicationWindow {
            id: root
            width: 640; height: 900; visible: true
            property bool overlay: false
            property bool embeddedPanelsShown: true
            property bool embeddedTerminalShown: false
            property bool queueDropdownOpen: false
            property bool nativeTwoPanelSurfaceActive: true
            signal recorded(var request)
            function action(request, preserve) {
                if (request.action === "quickView.preview") recorded(request)
            }
            property bool quickOpen: false
            readonly property var sceneStoreApi: ({quickViewDock: quickOpen ? {
                id:"quick", side:1, sourceSide:0, sourcePanelId:"pointer-left",
                catalogRevision:5, previewKind:"directory", entryId:"entry-0"} : null})
            function shellFrame() { return {id:"shell"} }
            function galleryPanelHost(side) { return panelLoader.item }
            function hasBlockingOverlay() { return overlay }
            function hasDocumentSurface() { return false }
            function hasOperationsQueueSurface() { return false }
            function needsFallbackGrid() { return false }
            Loader {
                id: panelLoader; objectName: "hoverSource"
                width: 320; height: 900
                source: testBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0; item.bridge = testBridge
                    item.panel = {catalogRevision:5}; item.panelActive = true
                }
            }
            F4.QuickViewController { objectName: "previewController"; hostWindow: root; bridge: testBridge }
        }
    )QML", QUrl("inline:QuickViewHover.qml"));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.data());
    QVERIFY(window);
    QSignalSpy previews(root.data(), SIGNAL(recorded(QVariant)));
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    auto *loader = root->findChild<QObject *>("hoverSource");
    QObject *host = nullptr;
    QTRY_VERIFY((host = loader->property("item").value<QObject *>()));
    QQuickItem *label = nullptr;
    QTRY_VERIFY((label = host->findChild<QQuickItem *>("galleryMasonryLabel-2")));
    QTest::qWait(100);
    auto *focusBefore = window->activeFocusItem();
    const auto cursorBefore = session->cursorEntryId();
    previews.clear(); actions.clear();
    const QPoint target = label->mapToScene(QPointF(label->width()/2, label->height()/2)).toPoint();
    auto *other = host->findChild<QQuickItem *>("galleryMasonryLabel-1");
    QVERIFY(other);
    const QPoint transient = other->mapToScene(QPointF(other->width()/2, other->height()/2)).toPoint();
    auto *gallery = host->property("galleryPanel").value<QObject *>();
    QVERIFY(gallery);
    // Ctrl+Q opens on the panel cursor even if the pointer already rests
    // over another row. The first movement within that row enables hover.
    QTest::mouseMove(window, target, 0);
    QCOMPARE(gallery->property("hoveredIndex").toInt(), 2);
    root->setProperty("quickOpen", true);
    QTest::qWait(50);
    QCOMPARE(bridge.quickView().value("entryId").toString(), QString("entry-0"));
    QVERIFY(previews.isEmpty());
    QVERIFY(!bridge.viewerMounted());
    QTest::mouseMove(window, target + QPoint(1, 0), 0);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    if (videos) {
        QVERIFY(bridge.viewerMounted());
        QCOMPARE(bridge.quickView().value("entryId"), session->entryIdAt(2));
    } else {
        QCOMPARE(previews.size(), 1);
        QCOMPARE(previews.first().first().toMap().value("entryId"), session->entryIdAt(2));
    }
    root->setProperty("quickOpen", false);
    root->setProperty("quickOpen", true);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QCOMPARE(previews.size(), videos ? 0 : 1);
    QVERIFY(!bridge.viewerMounted());
    previews.clear();
    const auto original = bridge.quickView();
    // Drain queued calls without waiting for a timer. Native video switches
    // must not request a new shell frame or change the source cursor.
    for (int i = 0; i < 20; ++i) {
        const int row = 1 + i % 2;
        QTest::mouseMove(window, row == 1 ? transient : target, 0);
        QCOMPARE(gallery->property("hoveredIndex").toInt(), row);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        if (videos) {
            QVERIFY(previews.isEmpty());
            QVERIFY(bridge.viewerMounted());
            QCOMPARE(bridge.quickView().value("entryId"), session->entryIdAt(row));
            QCOMPARE(bridge.quickView().value("previewKind").toString(), QString("video"));
            bridge.synchronizeQuickView(original);
            QCOMPARE(bridge.quickView().value("entryId"), session->entryIdAt(row));
        } else {
            QCOMPARE(previews.size(), i + 1);
        }
    }
    if (!videos) {
        const auto request = previews.last().first().toMap();
        QCOMPARE(request.value("action").toString(), QString("quickView.preview"));
        QCOMPARE(request.value("entryId").toString(), QString("entry-2"));
        QCOMPARE(request.value("catalogRevision").toInt(), 5);
        QCOMPARE(request.value("index").toInt(), 102);
    }
    QCOMPARE(session->cursorEntryId(), cursorBefore);
    QCOMPARE(window->activeFocusItem(), focusBefore);
    QVERIFY(actions.isEmpty());
    const int count = previews.size();
    QTest::mouseMove(window, target + QPoint(1, 0));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QCOMPARE(previews.size(), count); // Same entry is deduplicated.
    const auto isHovering = [&] {
        return videos ? bridge.viewerMounted()
                      : !previews.last().first().toMap().value("entryId").toString().isEmpty();
    };
    QVERIFY(QMetaObject::invokeMethod(host, "keyboardInput"));
    QVERIFY(!isHovering());
    QTest::mouseMove(window, target + QPoint(2, 0));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(isHovering());
    QTest::mouseMove(window, transient);
    root->setProperty("overlay", true);
    QTest::mouseMove(window, target + QPoint(3, 0));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(!isHovering());
    root->setProperty("overlay", false);
    QTest::mouseMove(window, target + QPoint(4, 0));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(isHovering());
    QTest::mouseMove(window, transient);
    QTest::mouseMove(window, QPoint(550, 300));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(!isHovering());
    QTest::mouseMove(window, transient);
    const auto actionsBeforeRefresh = previews.size();
    bridge.synchronizeScene(galleryScene(4, 0, true, 6));
    QTRY_COMPARE(session->catalogRevision(), qulonglong(6));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    // The core invalidates the old preview with the catalog. No action
    // targeting the replacement catalog should be sent until another move.
    QCOMPARE(previews.size(), actionsBeforeRefresh);
    QVERIFY(!bridge.viewerMounted());
    auto *controller = root->findChild<QObject *>("previewController");
    QVERIFY(controller);
    QVERIFY(controller->property("requestedEntry").toString().isEmpty());
    QCOMPARE(session->cursorEntryId(), cursorBefore);
    QVERIFY(actions.isEmpty());
}

void F4GalleryPointerTests::semanticGridPointerGatePreservesKeyboardFocus()
{
    QQuickView view;
    auto *grid = new VtuiGridItem(view.contentItem());
    grid->setWidth(320);
    grid->setHeight(200);
    view.setWidth(320);
    view.setHeight(200);
    view.show();
    view.requestActivate();

    grid->setPointerInputEnabled(false);
    QVERIFY(grid->isEnabled());
    QCOMPARE(grid->acceptedMouseButtons(), Qt::NoButton);
    grid->forceActiveFocus();
    QTRY_VERIFY(grid->hasActiveFocus());

    grid->setPointerInputEnabled(true);
    QCOMPARE(grid->acceptedMouseButtons(), Qt::AllButtons);
    QVERIFY(grid->hasActiveFocus());
}

void F4GalleryPointerTests::hiddenSemanticGridDefersRenderingUntilFallbackEnabled()
{
    QQuickView view;
    view.setColor(Qt::black);
    view.setWidth(160);
    view.setHeight(80);
    auto *grid = new CountingGridItem(view.contentItem());
    grid->setWidth(160);
    grid->setHeight(80);
    grid->setRenderingEnabled(false);
    QVERIFY(grid->isVisible());

    view.show();
    QTRY_VERIFY_WITH_TIMEOUT(view.isExposed(), 3000);
    QSignalSpy frameSwapped(&view, &QQuickWindow::frameSwapped);
    view.update();
    QTRY_VERIFY_WITH_TIMEOUT(!frameSwapped.isEmpty(), 3000);
    QTest::qWait(30);
    const int disabledBaseline = grid->paintNodeCallCount();
    const qulonglong retainedBaseline = grid->frameRevision();

    // Ingest multiple authoritative updates while the semantic surface owns
    // the window. The second frame must replace the first in the retained
    // cell buffer without scheduling the expensive texture path.
    QVERIFY(QMetaObject::invokeMethod(
        grid, "handleMessage", Qt::DirectConnection,
        Q_ARG(QVariantMap, terminalFrame('A'))));
    QCOMPARE(grid->frameRevision(), retainedBaseline + 1);
    QCOMPARE(grid->cellCharacter(0), quint64('A'));
    QVERIFY(QMetaObject::invokeMethod(
        grid, "handleMessage", Qt::DirectConnection,
        Q_ARG(QVariantMap, terminalFrame('B'))));
    QCOMPARE(grid->frameRevision(), retainedBaseline + 2);
    QCOMPARE(grid->cellCharacter(0), quint64('B'));
    const QVariantMap hiddenCursor{
        {QStringLiteral("type"), QStringLiteral("cursor")},
        {QStringLiteral("x"), 0},
        {QStringLiteral("y"), 0},
        {QStringLiteral("visible"), false},
        {QStringLiteral("shape"), 0},
    };
    QVERIFY(QMetaObject::invokeMethod(
        grid, "handleMessage", Qt::DirectConnection,
        Q_ARG(QVariantMap, hiddenCursor)));

    frameSwapped.clear();
    view.update();
    QTRY_VERIFY_WITH_TIMEOUT(!frameSwapped.isEmpty(), 3000);
    QTest::qWait(30);
    QCOMPARE(grid->paintNodeCallCount(), disabledBaseline);

    // Re-enabling performs one rebuild/upload from the latest accumulated
    // frame. Green (not the earlier red frame) proves state ingestion never
    // stopped while rendering was gated.
    frameSwapped.clear();
    grid->setRenderingEnabled(true);
    QTRY_COMPARE_WITH_TIMEOUT(grid->paintNodeCallCount(),
                              disabledBaseline + 1, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!frameSwapped.isEmpty(), 3000);
    QCOMPARE(grid->paintNodeCallCount(), disabledBaseline + 1);
}

void F4GalleryPointerTests::semanticImeCommitUsesTextProtocol()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
        QStringLiteral("ime-test-nonce"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket *peer = server.nextPendingConnection();
    QVERIFY(peer);

    QByteArray wireBuffer;
    QByteArray payload;
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("hello"));

    VtuiGridItem grid;
    grid.setController(&controller);
    QObject semanticFocusTarget;
    QSignalSpy forwardedText(&grid,
                             &VtuiGridItem::commanderTextInputForwarded);
    QSignalSpy keyboardActivity(&grid, &VtuiGridItem::keyboardActivity);

    // Preedit is composition UI owned by Qt and must not be sent as terminal
    // text until the input method commits it.
    grid.setInputMethodForwardingEnabled(true);
    QInputMethodEvent preedit(QStringLiteral("гал"), {});
    QCoreApplication::sendEvent(&semanticFocusTarget, &preedit);
    QTest::qWait(30);
    wireBuffer.append(peer->readAll());
    QVERIFY(wireBuffer.isEmpty());

    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("галерея🙂"));
    QVERIFY(QCoreApplication::sendEvent(&semanticFocusTarget, &commit));
    QVERIFY(commit.isAccepted());
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    const QVariantMap message = protocolStringFields(payload);
    QCOMPARE(message.value(QStringLiteral("type")), QStringLiteral("text"));
    QCOMPARE(message.value(QStringLiteral("text")),
             QStringLiteral("галерея🙂"));
    QCOMPARE(forwardedText.size(), 1);
    QCOMPARE(forwardedText.constFirst().at(0).toString(),
             QStringLiteral("галерея🙂"));
    QCOMPARE(forwardedText.constFirst().at(1).toInt(), 0);
    QCOMPARE(keyboardActivity.size(), 1);

    // Dialogs, document surfaces, and fallback views disable semantic IME
    // forwarding so their own focused control remains authoritative.
    grid.setInputMethodForwardingEnabled(false);
    QInputMethodEvent blockedCommit;
    blockedCommit.setCommitString(QStringLiteral("not-forwarded"));
    QCoreApplication::sendEvent(&semanticFocusTarget, &blockedCommit);
    QTest::qWait(30);
    wireBuffer.append(peer->readAll());
    QVERIFY(wireBuffer.isEmpty());
    QCOMPARE(keyboardActivity.size(), 1);
}

void F4GalleryPointerTests::semanticKeyRepeatSuppressesSyntheticRelease()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
        QStringLiteral("repeat-test-nonce"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket *peer = server.nextPendingConnection();
    QVERIFY(peer);

    QByteArray wireBuffer;
    QByteArray payload;
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("hello"));

    VtuiGridItem grid;
    grid.setController(&controller);
    const auto verifyKey = [](const QByteArray &messagePayload, bool down,
                              bool repeat) {
        const msgpack::object_handle handle = msgpack::unpack(
            messagePayload.constData(),
            static_cast<std::size_t>(messagePayload.size()));
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QCOMPARE(message.at("type").as<std::string>(), std::string("key"));
        QCOMPARE(message.at("vk").as<qint64>(), qint64(9));
        QCOMPARE(message.at("down").as<bool>(), down);
        QCOMPARE(message.at("repeat").as<bool>(), repeat);
    };

    grid.sendQtKeyEvent(Qt::Key_Tab, QStringLiteral("\t"), true,
                        Qt::NoModifier, 0, false);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    verifyKey(payload, true, false);

    // Qt/Windows can report a held key as release(repeat), press(repeat).
    // The first half is synthetic and must not terminate Go's held-key burst.
    grid.sendQtKeyEvent(Qt::Key_Tab, QString(), false,
                        Qt::NoModifier, 0, true);
    QTest::qWait(30);
    wireBuffer.append(peer->readAll());
    QVERIFY2(wireBuffer.isEmpty(),
             "synthetic autorepeat release reached the Go protocol");

    grid.sendQtKeyEvent(Qt::Key_Tab, QStringLiteral("\t"), true,
                        Qt::NoModifier, 0, true);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    verifyKey(payload, true, true);

    grid.sendQtKeyEvent(Qt::Key_Tab, QString(), false,
                        Qt::NoModifier, 0, false);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    verifyKey(payload, false, false);

    for (bool down : {true, false}) {
        grid.sendQtKeyEvent(Qt::Key_Backtab, QStringLiteral("\t"), down,
                            Qt::ShiftModifier, 0, false);
        QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
        verifyKey(payload, down, false);
        const auto handle = msgpack::unpack(payload.constData(), payload.size());
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QVERIFY((message.at("mods").as<qint64>() & 0x10) != 0);
    }
}

void F4GalleryPointerTests::semanticKeypadShortcuts()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
        QStringLiteral("keypad-test"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    auto *peer = server.nextPendingConnection();
    QByteArray buffer, payload;
    QVERIFY(takeProtocolPayload(peer, buffer, payload)); // Hello.
    VtuiGridItem grid;
    grid.setController(&controller);
    const auto check = [&](Qt::Key key, Qt::KeyboardModifiers mods, int vk) {
        for (bool down : {true, false}) {
            grid.sendQtKey(key, {}, down, mods);
            QVERIFY(takeProtocolPayload(peer, buffer, payload));
            const auto handle = msgpack::unpack(payload.constData(), payload.size());
            std::map<std::string, msgpack::object> message;
            handle.get().convert(message);
            QCOMPARE(message.at("vk").as<int>(), vk);
            QCOMPARE(message.at("mods").as<int>(), mods.testFlag(Qt::ControlModifier) ? 8 : 0);
            QCOMPARE(message.at("down").as<bool>(), down);
        }
    };
    check(Qt::Key_Minus, Qt::KeypadModifier, 0x6d);
    check(Qt::Key_Minus, Qt::KeypadModifier | Qt::ControlModifier, 0x6d);
    check(Qt::Key_Plus, Qt::KeypadModifier | Qt::ControlModifier, 0x6b);
    check(Qt::Key_5, Qt::KeypadModifier, 0x65);
    check(Qt::Key_Clear, Qt::KeypadModifier, 0x0c);
    check(Qt::Key_Minus, Qt::NoModifier, 0xbd);
    check(Qt::Key_5, Qt::NoModifier, '5');
}

void F4GalleryPointerTests::semanticKeyForwardingPreservesControlSide()
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_UNIX)
    QSKIP("No desktop Ctrl identity on this platform");
#else
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
        QStringLiteral("control-side-test"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    auto *peer = server.nextPendingConnection();
    QVERIFY(peer);
    QByteArray buffer, payload;
    QVERIFY(takeProtocolPayload(peer, buffer, payload)); // Hello.
    VtuiGridItem grid;
    grid.setController(&controller);
#if defined(Q_OS_MACOS)
    // The F-bar needs the modifier's own key events, even without a chord.
    const auto checkModifier = [&](Qt::Key key, Qt::KeyboardModifier modifier,
                                   int vk, int mask) {
        for (bool down : {true, false}) {
            grid.sendQtKeyEvent(key, {}, down, down ? modifier : Qt::NoModifier);
            QVERIFY(takeProtocolPayload(peer, buffer, payload));
            const auto handle = msgpack::unpack(payload.constData(), payload.size());
            std::map<std::string, msgpack::object> message;
            handle.get().convert(message);
            QCOMPARE(message.at("vk").as<int>(), vk);
            QCOMPARE(message.at("mods").as<int>(), down ? mask : 0);
            QCOMPARE(message.at("down").as<bool>(), down);
        }
    };
    checkModifier(Qt::Key_Meta, Qt::MetaModifier, 0xa3, 0x04); // Control
    checkModifier(Qt::Key_Control, Qt::ControlModifier, 0x11, 0x08); // Command
    // On the Russian layout the tree shortcut is Control + Cyrillic Е.
    // Cocoa may supply only a control character, or no text at all.
    const auto checkLetter = [&](int key, const QString &text, Qt::KeyboardModifiers mods,
                                 int vk, int ch) {
        for (bool down : {true, false}) {
            grid.sendQtKeyEvent(key, text, down, mods);
            QVERIFY(takeProtocolPayload(peer, buffer, payload));
            const auto handle = msgpack::unpack(payload.constData(), payload.size());
            std::map<std::string, msgpack::object> message;
            handle.get().convert(message);
            QCOMPARE(message.at("vk").as<int>(), vk);
            QCOMPARE(message.at("char").as<int>(), down ? ch : 0);
            QCOMPARE(message.at("mods").as<int>(), mods.testFlag(Qt::MetaModifier) ? 4 : 0);
        }
    };
    checkLetter(u'Е', {}, Qt::MetaModifier, 0, u'Е');
    checkLetter(u'Е', QStringLiteral("\x14"), Qt::MetaModifier, 0, u'Е');
    checkLetter(u'Е', QStringLiteral("е"), Qt::NoModifier, 0, u'е');
    checkLetter(Qt::Key_T, QStringLiteral("\x14"), Qt::MetaModifier, 'T', 0);
#else
    QObject semanticFocusTarget;

    const auto verifyDigits = [&](quint32 nativeMods, int expectedMods) {
        for (bool down : {true, false}) {
            QKeyEvent event(down ? QEvent::KeyPress : QEvent::KeyRelease,
                            Qt::Key_3, Qt::ControlModifier, 0, 0, nativeMods);
            QCoreApplication::sendEvent(&semanticFocusTarget, &event);
            grid.sendQtKeyEvent(Qt::Key_3, {}, down, Qt::ControlModifier);
            QVERIFY(takeProtocolPayload(peer, buffer, payload));
            const auto handle = msgpack::unpack(payload.constData(), payload.size());
            std::map<std::string, msgpack::object> message;
            handle.get().convert(message);
            QCOMPARE(message.at("vk").as<int>(), int('3'));
            QCOMPARE(message.at("mods").as<int>(), expectedMods);
            QCOMPARE(message.at("down").as<bool>(), down);
        }
    };

#if defined(Q_OS_WIN)
    verifyDigits(0x20, 0x04); // Windows Qt right Ctrl -> protocol right Ctrl.
    verifyDigits(0x02, 0x08);
    verifyDigits(0x22, 0x0c);
    verifyDigits(0, 0x08); // Synthetic Qt events without native data.
#else
    QKeyEvent rightPress(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier,
                         0, 0xffe4, 0);
    QCoreApplication::sendEvent(&semanticFocusTarget, &rightPress);
    verifyDigits(0, 0x04);
    QKeyEvent rightRelease(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier,
                           0, 0xffe4, 0);
    QCoreApplication::sendEvent(&semanticFocusTarget, &rightRelease);
    verifyDigits(0, 0x08);
#endif
#endif
#endif
}

void F4GalleryPointerTests::imageClipboardPasteUsesShortcutProtocol()
{
    auto *clipboard = QGuiApplication::clipboard();
    QVERIFY(clipboard);
    auto *saved = new QMimeData;
    if (const auto *original = clipboard->mimeData())
        for (const auto &format : original->formats())
            saved->setData(format, original->data(format));
    const auto restore = qScopeGuard([&] { clipboard->setMimeData(saved); });
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
                                  QStringLiteral("image-paste-test"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    auto *peer = server.nextPendingConnection();
    QVERIFY(peer);
    QByteArray buffer, payload;
    QVERIFY(takeProtocolPayload(peer, buffer, payload));
    VtuiGridItem grid;
    grid.setController(&controller);
    QSignalSpy textForwarded(&grid, &VtuiGridItem::commanderTextInputForwarded);
    grid.setPanelClipboardPasteEnabled(true);
    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(Qt::red);
    for (bool withText : {false, true}) {
        auto *mime = new QMimeData;
        mime->setImageData(image);
        if (withText) mime->setText("image alternative text");
        clipboard->setMimeData(mime);
        if (withText) {
            grid.sendClipboardPaste();
        } else {
            QKeyEvent press(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
            QCoreApplication::sendEvent(&grid, &press);
            QKeyEvent release(QEvent::KeyRelease, Qt::Key_V, Qt::ControlModifier);
            QCoreApplication::sendEvent(&grid, &release);
        }
        for (bool down : {true, false}) {
            QVERIFY2(takeProtocolPayload(peer, buffer, payload), "image paste did not reach Go");
            const auto handle = msgpack::unpack(payload.constData(), static_cast<std::size_t>(payload.size()));
            std::map<std::string, msgpack::object> message;
            handle.get().convert(message);
            QCOMPARE(message.at("type").as<std::string>(), std::string("key"));
            QCOMPARE(message.at("vk").as<int>(), int('V'));
            QCOMPARE(message.at("mods").as<int>(), 8);
            QCOMPARE(message.at("down").as<bool>(), down);
        }
        QCOMPARE(textForwarded.size(), 0);
    }
    clipboard->setText("echo one\necho two");
    grid.sendClipboardPaste();
    QVERIFY(takeProtocolPayload(peer, buffer, payload));
    QCOMPARE(protocolStringFields(payload).value("type"), QString("paste"));
    QCOMPARE(protocolStringFields(payload).value("text"), QString("echo one\necho two"));
    QCOMPARE(textForwarded.size(), 1);
    grid.setPanelClipboardPasteEnabled(false);
    auto *mixed = new QMimeData;
    mixed->setImageData(image);
    mixed->setText("editor alternative text");
    clipboard->setMimeData(mixed);
    grid.sendClipboardPaste();
    QVERIFY(takeProtocolPayload(peer, buffer, payload));
    QCOMPARE(protocolStringFields(payload).value("type"), QString("paste"));
    QCOMPARE(protocolStringFields(payload).value("text"), QString("editor alternative text"));
    grid.setPanelClipboardPasteEnabled(true);
    grid.setTerminalInputEnabled(false);
    clipboard->setImage(image);
    grid.sendClipboardPaste();
    QTest::qWait(20);
    buffer.append(peer->readAll());
    QVERIFY(buffer.isEmpty());
}

void F4GalleryPointerTests::consoleGridForwardsButtonlessHover()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
        QStringLiteral("console-hover-test-nonce"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket *peer = server.nextPendingConnection();
    QVERIFY(peer);

    QByteArray buffer;
    QByteArray payload;
    QVERIFY(takeProtocolPayload(peer, buffer, payload));
    QCOMPARE(protocolStringFields(payload).value("type"), QString("hello"));

    VtuiGridItem grid;
    grid.setController(&controller);
    QVERIFY(QMetaObject::invokeMethod(
        &grid, "handleMessage", Qt::DirectConnection,
        Q_ARG(QVariantMap, terminalFrame('A'))));
    const QPointF position(grid.cellWidth() * 2 + 0.25,
                           grid.cellHeight() + 0.25);
    const auto hover = [&](QEvent::Type type) {
        QHoverEvent event(type, position, position,
                           position - QPointF(1, 0), Qt::ShiftModifier);
        QCoreApplication::sendEvent(&grid, &event);
    };

    // Shift+F12's console surface receives QHoverEvent for unpressed motion,
    // not mouseMoveEvent. Preserve modifiers without synthesizing a click.
    for (QEvent::Type type : {QEvent::HoverEnter, QEvent::HoverMove}) {
        hover(type);
        QVERIFY2(takeProtocolPayload(peer, buffer, payload),
                 "buttonless console hover did not reach the Go input protocol");
        const auto handle = msgpack::unpack(payload.constData(), payload.size());
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QCOMPARE(message.at("type").as<std::string>(), std::string("mouse"));
        QCOMPARE(message.at("x").as<qint64>(), qint64(2));
        QCOMPARE(message.at("y").as<qint64>(), qint64(1));
        QCOMPARE(message.at("button").as<qint64>(), qint64(0));
        QCOMPARE(message.at("flags").as<qint64>(), qint64(1));
        QCOMPARE(message.at("down").as<bool>(), false);
        QCOMPARE(message.at("mods").as<qint64>(), qint64(0x10));
        QVERIFY(!grid.hasActiveFocus());
    }

    QMouseEvent press(QEvent::MouseButtonPress, position, position,
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&grid, &press);
    QVERIFY(takeProtocolPayload(peer, buffer, payload));
    hover(QEvent::HoverMove);
    QTest::qWait(30);
    buffer.append(peer->readAll());
    QVERIFY2(buffer.isEmpty(), "hover duplicated the active mouse-drag path");
    QMouseEvent release(QEvent::MouseButtonRelease, position, position,
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&grid, &release);
    QVERIFY(takeProtocolPayload(peer, buffer, payload));

    // Native QML surfaces own the pointer outside console fallback mode.
    grid.setPointerInputEnabled(false);
    hover(QEvent::HoverEnter);
    hover(QEvent::HoverMove);
    QTest::qWait(30);
    buffer.append(peer->readAll());
    QVERIFY2(buffer.isEmpty(), "semantic mode leaked hover to the console grid");
}

void F4GalleryPointerTests::semanticGridForwardsConsolePointerEvents()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
        QStringLiteral("console-pointer-test-nonce"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket *peer = server.nextPendingConnection();
    QVERIFY(peer);

    QByteArray wireBuffer;
    QByteArray payload;
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("hello"));

    VtuiGridItem grid;
    grid.setController(&controller);
    QVERIFY(QMetaObject::invokeMethod(
        &grid, "handleMessage", Qt::DirectConnection,
        Q_ARG(QVariantMap, terminalFrame('A'))));
    const qreal pointerX = grid.cellWidth() * 2 + 0.25;
    const qreal pointerY = grid.cellHeight() + 0.25;

    // Match native wheelEvent's 120-unit remainder conversion: an incomplete
    // step is retained, and the second half-step emits one wheel message.
    grid.sendQtWheelAt(pointerX, pointerY, 60, Qt::ShiftModifier);
    QTest::qWait(30);
    wireBuffer.append(peer->readAll());
    QVERIFY2(wireBuffer.isEmpty(),
             "a partial console wheel step reached the Go protocol");
    grid.sendQtWheelAt(pointerX, pointerY, 60, Qt::ShiftModifier);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    {
        const msgpack::object_handle handle = msgpack::unpack(
            payload.constData(),
            static_cast<std::size_t>(payload.size()));
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QCOMPARE(message.at("type").as<std::string>(), std::string("wheel"));
        QCOMPARE(message.at("x").as<qint64>(), qint64(2));
        QCOMPARE(message.at("y").as<qint64>(), qint64(1));
        QCOMPARE(message.at("dir").as<qint64>(), qint64(1));
        QCOMPARE(message.at("mods").as<qint64>(), qint64(0x0010));
    }

    // Middle down/up use the same cell and button-state mapping as native
    // VtuiGridItem mouse events. Go turns the down event into Enter without a
    // panel-coordinate selection operation.
    grid.sendQtMouseAt(pointerX, pointerY, int(Qt::MiddleButton), true,
                       Qt::ControlModifier);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    {
        const msgpack::object_handle handle = msgpack::unpack(
            payload.constData(),
            static_cast<std::size_t>(payload.size()));
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QCOMPARE(message.at("type").as<std::string>(), std::string("mouse"));
        QCOMPARE(message.at("x").as<qint64>(), qint64(2));
        QCOMPARE(message.at("y").as<qint64>(), qint64(1));
        QCOMPARE(message.at("button").as<qint64>(), qint64(0x0004));
        QCOMPARE(message.at("flags").as<qint64>(), qint64(0));
        QCOMPARE(message.at("down").as<bool>(), true);
        QCOMPARE(message.at("mods").as<qint64>(), qint64(0x0008));
    }
    grid.sendQtMouseAt(pointerX, pointerY, int(Qt::MiddleButton), false,
                       Qt::ControlModifier);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    {
        const msgpack::object_handle handle = msgpack::unpack(
            payload.constData(),
            static_cast<std::size_t>(payload.size()));
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QCOMPARE(message.at("type").as<std::string>(), std::string("mouse"));
        QCOMPARE(message.at("button").as<qint64>(), qint64(0));
        QCOMPARE(message.at("down").as<bool>(), false);
    }

    // ButtonState is the state after each event, matching the console input
    // contract consumed by vtui controls. In particular, a release must not
    // repeat the transitioned button: buttons use the zero state to fire and
    // dialogs use it to retire their pointer capture.
    QQuickView view;
    view.setWidth(160);
    view.setHeight(80);
    auto *nativeGrid = new VtuiGridItem(view.contentItem());
    nativeGrid->setWidth(view.width());
    nativeGrid->setHeight(view.height());
    nativeGrid->setController(&controller);
    QVERIFY(QMetaObject::invokeMethod(
        nativeGrid, "handleMessage", Qt::DirectConnection,
        Q_ARG(QVariantMap, terminalFrame('A'))));
    view.show();
    QTRY_VERIFY_WITH_TIMEOUT(view.isExposed(), 3000);

    const QPoint nativePointer(
        qRound(nativeGrid->cellWidth() * 2 + 0.25),
        qRound(nativeGrid->cellHeight() + 0.25));
    // A real window can deliver buttonless hover before a press, including
    // HoverEnter on exposure. Validate those packets separately from buttons.
    const auto takeButtonPayload = [&]() {
        for (int count = 0; count < 8; ++count) {
            if (!takeProtocolPayload(peer, wireBuffer, payload))
                return false;
            const auto handle = msgpack::unpack(payload.constData(), payload.size());
            std::map<std::string, msgpack::object> message;
            handle.get().convert(message);
            if (message.at("type").as<std::string>() != "mouse")
                return false;
            if (message.at("flags").as<qint64>() != 1)
                return true;
            if (message.at("button").as<qint64>() != 0 || message.at("down").as<bool>())
                return false;
        }
        return false;
    };
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, nativePointer);
    QVERIFY(takeButtonPayload());
    {
        const msgpack::object_handle handle = msgpack::unpack(
            payload.constData(), static_cast<std::size_t>(payload.size()));
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QCOMPARE(message.at("type").as<std::string>(), std::string("mouse"));
        QCOMPARE(message.at("button").as<qint64>(), qint64(0x0001));
        QCOMPARE(message.at("down").as<bool>(), true);
    }
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier,
                        nativePointer);
    QVERIFY(takeButtonPayload());
    {
        const msgpack::object_handle handle = msgpack::unpack(
            payload.constData(), static_cast<std::size_t>(payload.size()));
        std::map<std::string, msgpack::object> message;
        handle.get().convert(message);
        QCOMPARE(message.at("type").as<std::string>(), std::string("mouse"));
        QCOMPARE(message.at("button").as<qint64>(), qint64(0));
        QCOMPARE(message.at("down").as<bool>(), false);
    }
}

void F4GalleryPointerTests::viewerCaptureSurvivesHiddenGridFocusSlip()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QtShellController controller(
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),
        QStringLiteral("viewer-focus-slip-nonce"), 80, 24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket *peer = server.nextPendingConnection();
    QVERIFY(peer);

    QByteArray wireBuffer;
    QByteArray payload;
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("hello"));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString imagePath = directory.filePath(QStringLiteral("viewer.png"));
    QImage image(96, 64, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(QStringLiteral("#4c8bf5")));
    QVERIFY(image.save(imagePath));

    QQuickView view;
    view.setWidth(320);
    view.setHeight(200);
    auto *grid = new VtuiGridItem(view.contentItem());
    grid->setWidth(320);
    grid->setHeight(200);
    grid->setController(&controller);
    grid->setInputMethodForwardingEnabled(true);
    // Match main.qml's hidden semantic grid: pointer events belong to the viewer.
    grid->setPointerInputEnabled(false);

    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryImageScene({imagePath}, 0, 77));
    connect(&bridge, &F4GalleryBridge::viewerChanged, grid,
            [&bridge, grid]() {
        grid->setTerminalInputEnabled(!bridge.viewerVisible());
    });
    bridge.requestOpen(0, QStringLiteral("image-entry-0"), 100, true, 77);
    QTRY_VERIFY(bridge.viewerVisible());
    QVERIFY(!grid->terminalInputEnabled());

    view.show();
    view.requestActivate();
    grid->forceActiveFocus();
    QTRY_VERIFY(grid->hasActiveFocus());

    // Deliberately reproduce the Loader/native-activation race: the hidden
    // terminal grid has focus even though GalleryViewer is the modal surface.
    // Every raw local hotkey must still stop before the Go protocol.
    const QList<QPair<Qt::Key, Qt::KeyboardModifiers>> viewerKeys = {
        {Qt::Key_Z, Qt::NoModifier},
        {Qt::Key_F, Qt::NoModifier},
        {Qt::Key_Plus, Qt::ShiftModifier},
        {Qt::Key_Minus, Qt::NoModifier},
        {Qt::Key_Left, Qt::NoModifier},
        {Qt::Key_Right, Qt::NoModifier},
        {Qt::Key_Up, Qt::NoModifier},
        {Qt::Key_Down, Qt::NoModifier},
        {Qt::Key_Return, Qt::NoModifier},
        {Qt::Key_Escape, Qt::NoModifier},
        {Qt::Key_F3, Qt::NoModifier},
        {Qt::Key_Tab, Qt::NoModifier},
    };
    for (const auto &[key, modifiers] : viewerKeys) {
        QTest::keyClick(&view, key, modifiers);
    }
    // Cover the explicit semantic-surface sink and both text entry paths too.
    grid->sendQtKey(Qt::Key_V, QStringLiteral("v"), true,
                    Qt::ControlModifier);
    grid->sendQtKey(Qt::Key_V, QString(), false, Qt::ControlModifier);
    grid->sendQtText(QStringLiteral("viewer-only"));
    grid->sendClipboardPaste();
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("viewer-ime"));
    QCoreApplication::sendEvent(grid, &commit);
    QTest::qWait(30);
    wireBuffer.append(peer->readAll());
    QVERIFY2(wireBuffer.isEmpty(),
             "hidden terminal grid forwarded input while GalleryViewer owned the keyboard");

    // Cursor/selection synchronization is intentionally not terminal input.
    // These revisioned semantic actions remain available to GalleryViewer.
    controller.sendUiAction({
        {QStringLiteral("action"), QStringLiteral("panel.cursor")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("entryId"), QStringLiteral("image-entry-0")},
        {QStringLiteral("catalogRevision"), qulonglong(77)},
    });
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    const QVariantMap cursorMessage = protocolStringFields(payload);
    QCOMPARE(cursorMessage.value(QStringLiteral("type")),
             QStringLiteral("ui_action"));
    QCOMPARE(cursorMessage.value(QStringLiteral("action")),
             QStringLiteral("panel.cursor"));

    controller.sendUiAction({
        {QStringLiteral("action"), QStringLiteral("panel.setSelection")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("mode"), QStringLiteral("toggle")},
    });
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    const QVariantMap selectionMessage = protocolStringFields(payload);
    QCOMPARE(selectionMessage.value(QStringLiteral("type")),
             QStringLiteral("ui_action"));
    QCOMPARE(selectionMessage.value(QStringLiteral("action")),
             QStringLiteral("panel.setSelection"));

    // A key already forwarded to Go is explicitly released if the viewer
    // becomes modal between its physical press and release.
    bridge.closeViewer();
    QTRY_VERIFY(!bridge.viewerVisible());
    QVERIFY(grid->terminalInputEnabled());
    grid->sendQtKey(Qt::Key_Control, QString(), true,
                    Qt::ControlModifier);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("key"));

    bridge.requestOpen(0, QStringLiteral("image-entry-0"), 100, true, 77);
    QTRY_VERIFY(bridge.viewerVisible());
    QVERIFY(!grid->terminalInputEnabled());
    // setTerminalInputEnabled(false) emitted the balancing key-up.
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("key"));
    grid->sendQtKey(Qt::Key_Control, QString(), false, Qt::NoModifier);
    QTest::qWait(30);
    wireBuffer.append(peer->readAll());
    QVERIFY(wireBuffer.isEmpty());

    // Once the modal viewer closes (or an f4 overlay takes the top surface),
    // terminal input can be re-enabled without producing an orphan key-up.
    bridge.closeViewer();
    QTRY_VERIFY(grid->terminalInputEnabled());
    grid->sendQtKey(Qt::Key_F3, QString(), true, Qt::NoModifier);
    grid->sendQtKey(Qt::Key_F3, QString(), false, Qt::NoModifier);
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("key"));
    QVERIFY(takeProtocolPayload(peer, wireBuffer, payload));
    QCOMPARE(protocolStringFields(payload).value(QStringLiteral("type")),
             QStringLiteral("key"));
}

void F4GalleryPointerTests::quickSearchMatchMarkupTracksPanelStateAndPalette()
{
    QQuickView view;
    view.setWidth(640);
    view.setHeight(360);
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryScene(4));
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("quickSearchBridge"), &bridge);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            id: root
            width: 640
            height: 360
            property color searchColor: "#9aa7b5"
            property color guiSearchColor: "#c678dd"
            property bool neutralFileText: true
            property bool searchVisible: true
            property var panelState: ({
                "catalogRevision": 5,
                "fastFind": searchVisible,
                "fastFindText": searchVisible ? "*lder" : "",
                "fastFindMatchColor": searchColor,
                // Keep the old match map while closing to mirror a compact
                // state merge that has not yet received its transient-field
                // clear. The host must still stop painting matches as soon
                // as fastFind becomes false.
                "fastFindMatches": ({
                    "entry-1": { "start": 2, "length": 4 },
                    "entry-2": { "start": 1, "length": 1 }
                })
            })
            Loader {
                id: panelLoader
                objectName: "quickSearchPanelLoader"
                anchors.fill: parent
                source: quickSearchBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = quickSearchBridge
                    item.panel = Qt.binding(function() {
                        return root.panelState
                    })
                    item.panelActive = true
                    item.theme.panelBackground = "#141922"
                    item.theme.text = "#e8edf2"
                    item.theme.cursor = "#285d8f"
                    item.theme.selection = "#ffd43b"
                    item.theme.neutralFileTextColors = Qt.binding(function() {
                        return root.neutralFileText
                    })
                    item.theme.quickSearchMatch = Qt.binding(function() {
                        return root.guiSearchColor
                    })
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryQuickSearch.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading,
                             5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryQuickSearch.qml")),
                    &component, rootObject);
    const auto cleanup = qScopeGuard([&] { delete rootObject; });
    view.show();

    QObject *loader = rootObject->findChild<QObject *>(
        QStringLiteral("quickSearchPanelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QObject *host = loader->property("item").value<QObject *>();
    QObject *panel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panel);
    QObject *layout = panel->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(layout);
    QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 4, 5000);

    auto labelForRow = [panel](int row) {
        return panel->findChild<QObject *>(
            QStringLiteral("galleryMasonryLabel-%1").arg(row));
    };
    QTRY_VERIFY(labelForRow(1));
    QTRY_VERIFY_WITH_TIMEOUT(
        labelForRow(1)->property("text").toString().contains(
            QStringLiteral("<font color=\"#c678dd\">lder</font>")),
        3000);
    QCOMPARE(labelForRow(0)->property("text").toString(),
             QStringLiteral(".."));

    if (qAbs(view.devicePixelRatio() - 1.75) < .001) {
        auto *label = qobject_cast<QQuickItem *>(labelForRow(1));
        QVERIFY(label);
        QImage capture;
        const auto pinkPixelCount = [&] {
            capture = view.grabWindow();
            if (capture.isNull())
                return 0;
            const QRectF sceneRect = label->mapRectToItem(
                view.contentItem(), label->boundingRect());
            const qreal sx = qreal(capture.width()) / view.width();
            const qreal sy = qreal(capture.height()) / view.height();
            const QRect pixels = QRectF(sceneRect.x() * sx, sceneRect.y() * sy,
                sceneRect.width() * sx, sceneRect.height() * sy)
                .toAlignedRect().intersected(capture.rect());
            int count = 0;
            for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
                for (int x = pixels.left(); x <= pixels.right(); ++x) {
                    const QColor color = capture.pixelColor(x, y);
                    if (qAbs(color.red() - 198) < 30
                        && qAbs(color.green() - 120) < 30
                        && qAbs(color.blue() - 221) < 30)
                        ++count;
                }
            }
            return count;
        };
        QTRY_VERIFY_WITH_TIMEOUT(pinkPixelCount() >= 4, 3000);
        QVERIFY(capture.save("/tmp/f4-quick-search-pink-175.png"));
    }

    // Neutral GUI colors must override the still-gray semantic match color,
    // including live palette changes while quick search remains open.
    rootObject->setProperty("guiSearchColor", QColor(QStringLiteral("#61afef")));
    QTRY_VERIFY_WITH_TIMEOUT(
        labelForRow(1)->property("text").toString().contains(
            QStringLiteral("<font color=\"#61afef\">lder</font>")),
        3000);
    rootObject->setProperty("neutralFileText", false);
    rootObject->setProperty("searchColor", QColor(QStringLiteral("#c678dd")));
    QTRY_VERIFY_WITH_TIMEOUT(
        labelForRow(1)->property("text").toString().contains(
            QStringLiteral("<font color=\"#c678dd\">lder</font>")),
        3000);

    const QString emoji = QString::fromUcs4(U"\U0001F600");
    const QString emojiName = QStringLiteral("a") + emoji
        + QStringLiteral("bc");
    QVariant styledUnicode;
    QVERIFY(QMetaObject::invokeMethod(
        panel, "quickSearchStyledText", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, styledUnicode),
        Q_ARG(QVariant, emojiName),
        Q_ARG(QVariant, QStringLiteral("entry-2")), Q_ARG(QVariant, 0)));
    QVERIFY(styledUnicode.toString().contains(
        QStringLiteral(">") + emoji + QStringLiteral("</font>")));

    rootObject->setProperty("searchColor", QColor(QStringLiteral("#25a244")));
    QTRY_VERIFY_WITH_TIMEOUT(
        labelForRow(1)->property("text").toString().contains(
            QStringLiteral("<font color=\"#25a244\">lder</font>")),
        3000);
    rootObject->setProperty("searchVisible", false);
    QTRY_COMPARE_WITH_TIMEOUT(labelForRow(1)->property("text").toString(),
                              QStringLiteral("folder-01"), 3000);
    // A replacement panel while search is inactive carries no usable
    // matches. The first match after reactivation must still wake the label.
    rootObject->setProperty("searchColor", QColor(QStringLiteral("#61afef")));
    QCOMPARE(labelForRow(1)->property("text").toString(), QStringLiteral("folder-01"));
    rootObject->setProperty("searchVisible", true);
    QTRY_VERIFY_WITH_TIMEOUT(
        labelForRow(1)->property("text").toString().contains(
            QStringLiteral("<font color=\"#61afef\">lder</font>")), 3000);
    if (!QTest::currentTestFailed()) {
        qInfo().noquote() << "[FIX:quick-search-color] GUI pink and live palette;"
                            " semantic colors preserved when neutral=false; dpr="
                         << view.devicePixelRatio();
    }
}

void F4GalleryPointerTests::alternatingDetailsRows()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":/"));
    F4GalleryBridge bridge(&engine);
    QQuickView view(&engine, nullptr);
    bridge.synchronizeScene(galleryScene(6, 5));
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(640, 360);
    view.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)},
                               {"panel", QVariantMap{{"catalogRevision", 5}}},
                               {"panelActive", true}});
    view.setSource(bridge.panelComponentUrl());
    QTRY_COMPARE(view.status(), QQuickView::Ready);
    view.show();
    auto *panel = view.rootObject()->findChild<QQuickItem *>("embeddedGalleryPanel");
    QVERIFY(panel);
    QVERIFY(panel->setProperty("presentationMode", "details"));
    auto *theme = panel->property("theme").value<QObject *>();
    QVERIFY(theme);
    const auto surface = [panel](int row) {
        return panel->findChild<QQuickItem *>(QStringLiteral("gallerySelectionSurface-%1").arg(row));
    };
    QTRY_VERIFY(surface(1) && surface(2) && surface(3) && surface(5));
    const auto color = [&](int row) { return surface(row)->property("color").value<QColor>(); };
    QTRY_VERIFY(surface(5)->property("cursorVisible").toBool());
    const auto marked = color(1);
    const auto cursor = color(5);
    QCOMPARE(color(3).alpha(), 0);
    QVERIFY(theme->setProperty("alternatingRowColors", true));
    QTRY_VERIFY(color(3).alpha() > 0);
    const QColor stripe("#40537bad");
    QVERIFY(theme->setProperty("alternateRowColor", stripe));
    QTRY_COMPARE(color(3), stripe);
    QCOMPARE(color(2).alpha(), 0);
    QCOMPARE(color(1), marked);
    QCOMPARE(color(5), cursor);
    QVERIFY(panel->setProperty("hoveredIndex", 3));
    QTRY_VERIFY(color(3) != stripe);
    const auto hover = color(3);
    QVERIFY(theme->setProperty("alternatingRowColors", false));
    QCOMPARE(color(3), hover);
    QVERIFY(panel->setProperty("hoveredIndex", -1));
    QTRY_COMPARE(color(3).alpha(), 0);
}

void F4GalleryPointerTests::masonryIconCaptionsStayClear()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    view.resize(640, 360);
    F4GalleryBridge bridge(view.engine());
    bridge.synchronizeScene(galleryScene(4, 2));
    view.engine()->rootContext()->setContextProperty("testBridge", &bridge);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640; height: 360
            Loader {
                objectName: "captionPanelLoader"
                anchors.fill: parent
                source: testBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = testBridge
                    item.panel = {catalogRevision: 5}
                    item.panelActive = true
                    item.theme.cursor = "#285d8f"
                    item.theme.labelBackground = "#aa101216"
                }
            }
        }
    )QML", QUrl("inline:MasonryCursorCaption.qml"));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *root = component.create();
    QVERIFY2(root, qPrintable(component.errorString()));
    view.setContent(QUrl("inline:MasonryCursorCaption.qml"), &component, root);
    const auto cleanup = qScopeGuard([&] { delete root; });
    view.show();
    auto *loader = root->findChild<QObject *>("captionPanelLoader");
    QVERIFY(loader);
    QObject *host = nullptr;
    QTRY_VERIFY((host = loader->property("item").value<QObject *>()));
    auto backgroundForRow = [host](int row) -> QQuickItem * {
        return host->findChild<QQuickItem *>(
            QStringLiteral("galleryMasonryLabelBackground-%1").arg(row));
    };
    QTRY_VERIFY(backgroundForRow(2));
    QTRY_VERIFY(backgroundForRow(0));
    QVERIFY(!backgroundForRow(2)->isVisible());
    QVERIFY(!backgroundForRow(0)->isVisible());
    host->setProperty("panelActive", false);
    QVERIFY(!backgroundForRow(2)->isVisible());
    host->setProperty("panelActive", true);
    bridge.synchronizeScene(galleryScene(4, 0));
    QVERIFY(!backgroundForRow(0)->isVisible());
    QVERIFY(!backgroundForRow(2)->isVisible());
}

void F4GalleryPointerTests::menuFocusKeepsNonzeroCursorWithoutIntents()
{
    QQuickView view;
    view.resize(900, 500);
    F4GalleryBridge bridge(view.engine());
    const auto scene = galleryScene(6, 3);
    bridge.synchronizeScene(scene);
    view.engine()->rootContext()->setContextProperty("menuCursorBridge", &bridge);
    view.engine()->rootContext()->setContextProperty("menuCursorPanel",
        scene.value("shell").toMap().value("panels").toList().first());
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 900; height: 500
            Loader {
                objectName: "menuCursorLoader"
                anchors.fill: parent
                source: menuCursorBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = menuCursorBridge
                    item.panel = menuCursorPanel
                    item.panelActive = true
                    item.panelCursorVisible = true
                }
            }
            Item {
                objectName: "menuFocus"
                property int keyCount: 0
                Keys.onPressed: event => { keyCount++; event.accepted = true }
            }
        }
    )QML", QUrl("inline:MenuCursor.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *root = component.create();
    QVERIFY(root);
    view.setContent(QUrl("inline:MenuCursor.qml"), &component, root);
    const auto cleanup = qScopeGuard([&] { delete root; });
    view.show();
    auto *loader = root->findChild<QObject *>("menuCursorLoader");
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto *host = qobject_cast<QQuickItem *>(loader->property("item").value<QObject *>());
    QVERIFY(host);
    auto *panel = host->findChild<QObject *>("embeddedGalleryPanel");
    QVERIFY(panel);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QTRY_COMPARE(session->currentIndex(), 3);
    QTRY_COMPARE(panel->property("visualCursorIndex").toInt(), 3);
    auto *controller = panel->property("controller").value<QObject *>();
    QVERIFY(controller);
    int sourceIndex = -1;
    QVERIFY(QMetaObject::invokeMethod(controller, "sourceIndexAt",
        Q_RETURN_ARG(int, sourceIndex), Q_ARG(int, 3)));
    QCOMPARE(sourceIndex, 103);
    QSignalSpy indexChanges(session, SIGNAL(currentIndexChanged()));
    QSignalSpy visualChanges(panel, SIGNAL(visualCursorIndexChanged()));
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QVERIFY(indexChanges.isValid());
    QVERIFY(visualChanges.isValid());
    auto *menuFocus = root->findChild<QQuickItem *>("menuFocus");
    QVERIFY(menuFocus);
    for (int cycle = 0; cycle < 2; ++cycle) {
        host->setProperty("panelActive", false);
        menuFocus->forceActiveFocus();
        QTest::keyClick(&view, Qt::Key_Down);
        QCOMPARE(menuFocus->property("keyCount").toInt(), cycle + 1);
        for (int frame = 0; frame < 3; ++frame) {
            QVERIFY(panel->property("showCursor").toBool());
            QVERIFY(!view.grabWindow().isNull());
            QCOMPARE(session->currentIndex(), 3);
            QCOMPARE(panel->property("visualCursorIndex").toInt(), 3);
            QCoreApplication::processEvents();
        }
        host->setProperty("panelActive", true);
        host->forceActiveFocus();
        for (int frame = 0; frame < 3; ++frame) {
            QVERIFY(panel->property("showCursor").toBool());
            QVERIFY(!view.grabWindow().isNull());
            QCOMPARE(session->currentIndex(), 3);
            QCOMPARE(panel->property("visualCursorIndex").toInt(), 3);
            QCoreApplication::processEvents();
        }
    }
    QCOMPARE(indexChanges.size(), 0);
    QCOMPARE(visualChanges.size(), 0);
    QCOMPARE(actions.size(), 0);
    qInfo() << "[FIX:menu-cursor] nonzero cursor survives menu focus without intents; DPR"
            << view.devicePixelRatio();
}

void F4GalleryPointerTests::panelBoundarySelection_data()
{
    QTest::addColumn<bool>("last");
    QTest::addColumn<bool>("selected");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<bool>("fromMiddle");
    for (const QString &mode : {QStringLiteral("masonry"), QStringLiteral("grid"),
                               QStringLiteral("details"), QStringLiteral("columns")})
        for (bool last : {false, true})
            for (bool selected : {false, true})
                for (bool fromMiddle : {false, true})
                    QTest::newRow(qPrintable(QStringLiteral("%1-%2-%3-%4")
                        .arg(mode, last ? "last" : "first", selected ? "remove" : "add",
                             fromMiddle ? "moving" : "clamped")))
                        << last << selected << mode << fromMiddle;
}

void F4GalleryPointerTests::panelBoundarySelection()
{
    QFETCH(bool, last);
    QFETCH(bool, selected);
    QFETCH(QString, mode);
    QFETCH(bool, fromMiddle);
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    F4GalleryBridge bridge(view.engine());
    auto scene = galleryScene(4, fromMiddle ? (last ? 1 : 2) : (last ? 3 : 0));
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto model = panels.first().toMap();
    auto entries = model.value("entries").toList();
    for (int row = 0; row < entries.size(); ++row) {
        auto entry = entries[row].toMap();
        entry.insert("name", QStringLiteral("folder-%1").arg(row));
        entry.insert("selected", selected);
        entries[row] = entry;
    }
    model.insert("entries", entries);
    panels[0] = model;
    shell.insert("panels", panels);
    scene.insert("shell", shell);
    bridge.synchronizeScene(scene);
    view.engine()->rootContext()->setContextProperty("pointerBridge", &bridge);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640; height: 360
            Loader {
                objectName: "boundaryLoader"
                anchors.fill: parent
                source: pointerBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = pointerBridge
                    item.panel = ({ "catalogRevision": 5 })
                    item.panelActive = true
                }
            }
        }
    )QML", QUrl("inline:BoundarySelection.qml"));
    QTRY_VERIFY(component.isReady());
    QObject *root = component.create();
    QVERIFY(root);
    view.setContent(QUrl("inline:BoundarySelection.qml"), &component, root);
    view.show();
    auto *loader = root->findChild<QObject *>("boundaryLoader");
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto *panel = loader->property("item").value<QObject *>()
        ->findChild<QQuickItem *>("embeddedGalleryPanel");
    QVERIFY(panel);
    QVERIFY(panel->setProperty("presentationMode", mode));
    auto *layout = panel->findChild<QObject *>("galleryViewportItem");
    QTRY_COMPARE(layout->property("count").toInt(), 4);
    panel->forceActiveFocus();
    QTest::keyPress(&view, Qt::Key_Shift);
    QTest::keyPress(&view, last ? Qt::Key_End : Qt::Key_Home, Qt::ShiftModifier);
    QQmlExpression result(view.engine()->rootContext(), panel,
        QStringLiteral("selectionController.effectiveEntrySelected('entry-%1', %2)")
            .arg(last ? 3 : 0).arg(selected ? "true" : "false"));
    QTRY_COMPARE(result.evaluate().toBool(), !selected);
    if (fromMiddle) {
        for (int row = 0; row < 4; ++row) {
            const bool inRange = last ? row >= 1 : row <= 2;
            QQmlExpression rowSelection(view.engine()->rootContext(), panel,
                QStringLiteral("selectionController.effectiveEntrySelected('entry-%1', %2)")
                    .arg(row).arg(selected ? "true" : "false"));
            QCOMPARE(rowSelection.evaluate().toBool(), inRange ? !selected : selected);
        }
    }
    // Repeating against the clamp must not invert the gesture's intent.
    QTest::keyPress(&view, last ? Qt::Key_Down : Qt::Key_Up, Qt::ShiftModifier);
    QCOMPARE(result.evaluate().toBool(), !selected);
    QTest::keyPress(&view, last ? Qt::Key_PageDown : Qt::Key_PageUp, Qt::ShiftModifier);
    QCOMPARE(result.evaluate().toBool(), !selected);
    QTest::keyRelease(&view, Qt::Key_Shift);
}

void F4GalleryPointerTests::fileContextMenuHold()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    F4GalleryBridge bridge(view.engine());
    bridge.synchronizeScene(galleryScene(8, 1));
    view.engine()->rootContext()->setContextProperty("testBridge", &bridge);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 720; height: 420
            Loader {
                objectName: "holdLoader"
                x: 13.25; y: 9.75; width: 680; height: 388
                source: testBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = testBridge
                    item.panel = {catalogRevision: 5}
                    item.panelActive = true
                    item.theme.text = "#ffffff"
                    item.theme.panelBackground = "#101010"
                }
            }
        }
    )QML", QUrl("inline:Hold.qml"));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *root = component.create();
    QVERIFY2(root, qPrintable(component.errorString()));
    view.setContent(QUrl("inline:Hold.qml"), &component, root);
    const auto cleanup = qScopeGuard([&] { delete root; });
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *loader = root->findChild<QObject *>("holdLoader");
    QVERIFY(loader);
    QObject *host = nullptr;
    QTRY_VERIFY((host = loader->property("item").value<QObject *>()));
    const qreal dpr = view.devicePixelRatio();
    QVERIFY(host->setProperty("devicePixelRatio", dpr));
    auto row = [host](int index) {
        return host->findChild<QQuickItem *>(QString("gallerySelectionSurface-%1").arg(index));
    };
    QTRY_VERIFY(row(0) && row(1) && row(2));
    // The retained host can move after creation as title and panel chrome settle.
    QVERIFY(loader->setProperty("x", 17.5));
    QVERIFY(loader->setProperty("y", 23.25));
    QCoreApplication::processEvents();
    auto *indicator = host->findChild<QQuickItem *>("fileMenuHold-0");
    QVERIFY(indicator);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    const auto menus = [&] {
        return std::count_if(actions.cbegin(), actions.cend(), [](const auto &args) {
            return args.first().toMap().value("action") == "panel.fileContextMenu";
        });
    };
    const QPoint point = itemCenter(row(1));
    auto press = [&](QPoint p) { QTest::mousePress(&view, Qt::RightButton, Qt::NoModifier, p); };
    auto release = [&](QPoint p) { QTest::mouseRelease(&view, Qt::RightButton, Qt::NoModifier, p); };
    press(itemCenter(row(0)));
    QTest::qWait(210);
    QVERIFY(!indicator->isVisible());
    release(itemCenter(row(0)));
    press(point);
    release(point);
    QVERIFY(!firstActionSince(actions, 0, "panel.setSelection").isEmpty());
    QTest::qWait(210);
    QVERIFY(!indicator->isVisible());

    press(point);
    QTRY_VERIFY(indicator->isVisible());
    QTest::mouseMove(&view, itemCenter(row(2)));
    QTRY_VERIFY(!indicator->isVisible());
    release(itemCenter(row(2)));
    press(point);
    QTRY_VERIFY(indicator->isVisible());
    sendWheel(view, point, {}, QPoint(0, -120));
    QTRY_VERIFY(!indicator->isVisible());
    release(point);
    press(point);
    QTRY_VERIFY(indicator->isVisible());
    QTest::keyClick(&view, Qt::Key_Escape);
    QTRY_VERIFY(!indicator->isVisible());
    release(point);
    QCOMPARE(menus(), 0);

    QElapsedTimer clock;
    clock.start();
    press(point);
    QVERIFY(!indicator->isVisible());
    const QImage background = view.grabWindow();
    QVERIFY(!background.isNull());
    QTRY_VERIFY(indicator->isVisible());
    QVERIFY(clock.elapsed() >= 150);
    auto aligned = [&](QQuickItem *item) {
        const auto origin = item->mapToItem(view.contentItem(), QPointF{});
        for (qreal v : {origin.x(), origin.y(), item->width(), item->height()})
            if (qAbs(v * dpr - qRound(v * dpr)) > 0.001)
                return false;
        return (item->mapToScene({1, 0}) - origin - QPointF(1, 0)).manhattanLength() < 0.001
            && (item->mapToScene({0, 1}) - origin - QPointF(0, 1)).manhattanLength() < 0.001;
    };
    // Before tracking ancestor geometry: (513.438, 246.625) instead of (506, 223) at 175%.
    const auto physical = indicator->mapToScene(QPointF{}) * dpr;
    const QPointF expected(qRound(point.x() * dpr) + 5 * qRound(3 * dpr),
                           qRound(point.y() * dpr) + 5 * qRound(3 * dpr));
    QCOMPARE(physical, expected);
    QVERIFY(aligned(indicator));
    QCOMPARE(indicator->width(), indicator->height());
    QCOMPARE(qRound(indicator->width() * dpr), 2 * qRound(8 * dpr));
    const int radius = qRound(indicator->width() * dpr / 2);
    const auto center = physical.toPoint() + QPoint(radius, radius);
    const QRect interior(center - QPoint(radius / 2, radius / 2), QSize(radius, radius));
    const auto lit = [&](const QImage &frame, qreal x, qreal y) {
        const auto pixel = physical + QPointF(x, y) * (2 * radius);
        return frame.pixelColor(qFloor(pixel.x()), qFloor(pixel.y())).lightness() > 215;
    };
    // Only the stroke advances clockwise. The panel shows through the entire centre.
    QTRY_VERIFY(indicator->property("progress").toReal() >= .20);
    const QImage start = view.grabWindow();
    QVERIFY(!start.isNull());
    QCOMPARE(start.pixelColor(center), background.pixelColor(center));
    QCOMPARE(start.copy(interior), background.copy(interior));
    QVERIFY(lit(start, .81, .19));
    QVERIFY(!lit(start, .19, .81));
    QTRY_VERIFY(indicator->property("progress").toReal() >= .70);
    const QImage image = view.grabWindow();
    QVERIFY(!image.isNull());
    QCOMPARE(image.copy(interior), background.copy(interior));
    QVERIFY(lit(image, .81, .19));
    QVERIFY(lit(image, .19, .81));
    const QString capture = qEnvironmentVariable("F4_FILE_MENU_TEST_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(image.save(capture));
    QTRY_COMPARE(menus(), 1);
    QVERIFY(clock.elapsed() >= 700);
    QVERIFY(!indicator->isVisible());
    const auto menu = firstActionSince(actions, 0, "panel.fileContextMenu");
    QCOMPARE(menu.value("entryId").toString(), QString("entry-1"));
    QCOMPARE(menu.value("index").toInt(), 101);
    QCOMPARE(menu.value("panelId").toString(), QString("pointer-left"));
    QCOMPARE(menu.value("catalogRevision").toInt(), 5);
    QCOMPARE(menu.value("selectionRevision").toInt(), 7);
    QCOMPARE(menu.value("selectedBeforePress"), QVariant(true));
    QCOMPARE(menu.value("singleItem"), QVariant(false));
    QCOMPARE(menu.value("sceneX").toInt(), point.x());
    QCOMPARE(menu.value("sceneY").toInt(), point.y());
    release(point);
    const auto other = itemCenter(row(2));
    const auto beforeOther = actions.size();
    press(other);
    QTRY_COMPARE(menus(), 2);
    const auto otherMenu = firstActionSince(actions, beforeOther, "panel.fileContextMenu");
    QCOMPARE(otherMenu.value("entryId").toString(), QString("entry-2"));
    QCOMPARE(otherMenu.value("selectedBeforePress"), QVariant(false));
    QCOMPARE(otherMenu.value("singleItem"), QVariant(true));
    release(other);
#ifdef Q_OS_MACOS
    constexpr auto modifier = Qt::MetaModifier;
#else
    constexpr auto modifier = Qt::AltModifier;
#endif
    const auto beforeModified = actions.size();
    QTest::mousePress(&view, Qt::RightButton, modifier, point);
    QTRY_COMPARE(menus(), 3);
    const auto modified = firstActionSince(actions, beforeModified, "panel.fileContextMenu");
    QCOMPARE(modified.value("selectedBeforePress"), QVariant(true));
    QCOMPARE(modified.value("singleItem"), QVariant(true));
    QTest::mouseRelease(&view, Qt::RightButton, modifier, point);
    press(point);
    QTRY_VERIFY(indicator->isVisible());
    bridge.synchronizeScene(galleryScene(8, 1, true, 6));
    QTRY_VERIFY(!indicator->isVisible());
    release(point);
    QCOMPARE(menus(), 3);
}

void F4GalleryPointerTests::panelCapturesPointerAndAppliesSelectionModifiers()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryScene(18));
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("pointerBridge"), &bridge);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640
            height: 360
            property int leakedPresses: 0
            property int footerPresses: 0
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onPressed: mouse => {
                    parent.leakedPresses++
                    mouse.accepted = true
                }
            }
            Loader {
                id: panelLoader
                objectName: "pointerPanelLoader"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: footer.top
                source: pointerBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = pointerBridge
                    item.panel = ({ "catalogRevision": 5 })
                    item.panelActive = true
                    item.theme.panelBackground = "#141922"
                    item.theme.text = "#e8edf2"
                    item.theme.cursor = "#285d8f"
                    item.theme.selection = "#ffd43b"
                }
            }
            Rectangle {
                id: footer
                objectName: "pointerFooter"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 32
                color: "#1c2531"
                z: 3
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onPressed: mouse => {
                        parent.parent.footerPresses++
                        mouse.accepted = true
                    }
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryPointerPanel.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryPointerPanel.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *loader = rootObject->findChild<QObject *>(
        QStringLiteral("pointerPanelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QObject *host = loader->property("item").value<QObject *>();
    QObject *panel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panel);
    QObject *layout = panel->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(layout);
    // The reusable panel root deliberately permits its overlay scrollbar to
    // occupy the embedding host's trailing inset.  The actual viewport owns
    // clipping, so recycled masonry delegates still cannot leak pointer or
    // paint events outside the catalog surface.
    QVERIFY(!panel->property("clip").toBool());
    QVERIFY(layout->property("clip").toBool());
    QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 18, 5000);

    auto pointerForRow = [panel](int row) {
        return panel->findChild<QQuickItem *>(
            QStringLiteral("gallerySelectionSurface-%1").arg(row));
    };
    QTRY_VERIFY(pointerForRow(0));
    QTRY_VERIFY(pointerForRow(4));

    auto masonryLabelForRow = [panel](int row) {
        return panel->findChild<QObject *>(
            QStringLiteral("galleryMasonryLabel-%1").arg(row));
    };
    QTRY_VERIFY(masonryLabelForRow(0));
    QTRY_VERIFY(masonryLabelForRow(1));
    const QString parentLabel =
        masonryLabelForRow(0)->property("text").toString();
    const QString folderLabel =
        masonryLabelForRow(1)->property("text").toString();
    QCOMPARE(parentLabel, QStringLiteral(".."));
    QCOMPARE(folderLabel, QStringLiteral("folder-01"));
    QVERIFY(!parentLabel.contains(QChar(0x25b8)));
    QVERIFY(!folderLabel.contains(QChar(0x25b8)));

    auto *folderMaskIcon = panel->findChild<QObject *>(
        QStringLiteral("galleryFallbackIcon-0"));
    auto *folderIcon = panel->findChild<QObject *>(
        QStringLiteral("gallerySourceColorIcon-0"));
    QVERIFY(folderMaskIcon);
    QVERIFY(!folderIcon);
    QTRY_VERIFY(folderMaskIcon->property("visible").toBool());
    QVERIFY(folderMaskIcon->property("source").toUrl().toString().contains(
        QStringLiteral("FolderIcon.svg")));
    QVERIFY(folderMaskIcon->property("opacity").toReal() > 0.0);

    auto *selectionSurface = panel->findChild<QObject *>(
        QStringLiteral("gallerySelectionSurface-1"));
    QVERIFY(selectionSurface);
    QVERIFY(panel->property("cursorColor") != panel->property("selectionColor"));

    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    QQuickItem *rowOne = pointerForRow(1);
    QVERIFY(rowOne);
    // Tile MouseAreas own buttons only. Hover is tracked once by the shared
    // button-transparent pointer layer so recycled delegates do not fight
    // over hover state while the cursor moves.
    QTest::mouseMove(&view, itemCenter(rowOne));
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                      itemCenter(rowOne));
    QCOMPARE(rootObject->property("leakedPresses").toInt(), 0);
    QVERIFY(firstActionSince(actions, 0,
                             QStringLiteral("panel.activate")).isEmpty());
    QCOMPARE(firstActionSince(actions, 0, QStringLiteral("panel.cursor"))
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry-1"));

    // Clicking the same cursor row must also return command-line ownership.
    host->setProperty("commandLineOwnsNavigation", true);
    const int focusStart = actions.size();
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                      itemCenter(rowOne));
    QCOMPARE(firstActionSince(actions, focusStart, QStringLiteral("panel.activate"))
                 .value(QStringLiteral("side"), -1).toInt(), 0);
    host->setProperty("commandLineOwnsNavigation", false);

    int first = actions.size();
    QQuickItem *rowTwo = pointerForRow(2);
    QVERIFY(rowTwo);
    QTest::mouseClick(&view, Qt::LeftButton, Qt::ControlModifier,
                      itemCenter(rowTwo));
    QVariantMap selection = firstActionSince(
        actions, first, QStringLiteral("panel.setSelection"));
    QCOMPARE(selection.value(QStringLiteral("mode")).toString(),
             QStringLiteral("toggle"));
    QCOMPARE(selection.value(QStringLiteral("entryIds")).toList(),
             QVariantList{QStringLiteral("entry-2")});

    first = actions.size();
    QQuickItem *rowThree = pointerForRow(3);
    QVERIFY(rowThree);
    QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier,
                      itemCenter(rowThree));
    selection = firstActionSince(actions, first,
                                 QStringLiteral("panel.setSelection"));
    QCOMPARE(selection.value(QStringLiteral("mode")).toString(),
             QStringLiteral("toggle"));
    QCOMPARE(selection.value(QStringLiteral("entryIds")).toList(),
             QVariantList{QStringLiteral("entry-3")});
    QCOMPARE(selection.value(QStringLiteral("cursorEntryId")).toString(),
             QStringLiteral("entry-3"));
    QCOMPARE(selection.value(QStringLiteral("cursorIndex")).toInt(), 103);
    QCOMPARE(rootObject->property("leakedPresses").toInt(), 0);

    first = actions.size();
    QQuickItem *rowFour = pointerForRow(4);
    QVERIFY(rowFour);
    QTest::mouseClick(&view, Qt::LeftButton, Qt::ShiftModifier,
                      itemCenter(rowFour));
    selection = firstActionSince(actions, first,
                                 QStringLiteral("panel.setSelection"));
    QCOMPARE(selection.value(QStringLiteral("mode")).toString(),
             QStringLiteral("replace"));
    QCOMPARE(selection.value(QStringLiteral("entryIds")).toList(),
             QVariantList({QStringLiteral("entry-3"),
                           QStringLiteral("entry-4")}));

    first = actions.size();
    QVERIFY(!(rowFour->property("acceptedButtons").toInt()
              & int(Qt::MiddleButton)));
    QQuickItem *const middleButtonArea = panel->findChild<QQuickItem *>(
        QStringLiteral("galleryMiddleButtonArea"));
    QVERIFY(middleButtonArea);
    QVERIFY(middleButtonArea->property("acceptedButtons").toInt()
            & int(Qt::MiddleButton));
    // Middle-click is panel chrome, not a tile activation. In the default GUI
    // mode the first click arms the shared auto-scroll gesture and a second
    // click toggles it off; neither click changes the Go-side selection.
    QTest::mouseClick(&view, Qt::MiddleButton, Qt::NoModifier,
                      itemCenter(rowFour));
    QVERIFY(firstActionSince(actions, first, QStringLiteral("panel.open"))
                .isEmpty());
    QVERIFY(firstActionSince(actions, first,
                             QStringLiteral("panel.setSelection")).isEmpty());
    QVERIFY(panel->property("scrollingMode").toBool());
    QTest::mouseClick(&view, Qt::MiddleButton, Qt::NoModifier,
                      itemCenter(rowFour));
    QTRY_VERIFY_WITH_TIMEOUT(!panel->property("scrollingMode").toBool(),
                             1000);

    first = actions.size();
    QTest::mouseDClick(&view, Qt::LeftButton, Qt::NoModifier,
                       itemCenter(rowFour));
    bridge.synchronizeScene(galleryScene(18, 4));
    QCOMPARE(firstActionSince(actions, first, QStringLiteral("panel.open"))
                 .value(QStringLiteral("entryId")).toString(),
             QStringLiteral("entry-4"));

    first = actions.size();
    QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier,
                      itemCenter(pointerForRow(0)));
    QVERIFY(firstActionSince(actions, first,
                             QStringLiteral("panel.setSelection")).isEmpty());

    first = actions.size();
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
    QVERIFY(firstActionSince(actions, first,
                             QStringLiteral("panel.activate")).isEmpty());
    QCOMPARE(rootObject->property("leakedPresses").toInt(), 0);

    first = actions.size();
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                      QPoint(view.width() / 2, view.height() - 4));
    QCOMPARE(rootObject->property("footerPresses").toInt(), 1);
    QCOMPARE(actions.size(), first);

    delete rootObject;
}

void F4GalleryPointerTests::groupedPanelCapturesPointerForGroupedEntries()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    const QVariantMap ungrouped = galleryScene(18);
    const QVariantMap grouped = groupedGalleryScene(18);
    bridge.synchronizeScene(ungrouped);

    auto panelFromScene = [](const QVariantMap &scene) {
        const QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
        return shell.value(QStringLiteral("panels")).toList()
            .constFirst().toMap();
    };
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("groupedPointerBridge"), &bridge);
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("groupedPointerPanel"), panelFromScene(ungrouped));

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640
            height: 360
            property int leakedPresses: 0
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onPressed: mouse => {
                    parent.leakedPresses++
                    mouse.accepted = true
                }
            }
            Loader {
                id: panelLoader
                objectName: "groupedPointerPanelLoader"
                anchors.fill: parent
                source: groupedPointerBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = groupedPointerBridge
                    item.panel = groupedPointerPanel
                    item.panelActive = true
                    item.theme.panelBackground = "#141922"
                    item.theme.text = "#e8edf2"
                    item.theme.cursor = "#285d8f"
                    item.theme.selection = "#ffd43b"
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GroupedGalleryPointer.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    const auto cleanup = qScopeGuard([&] { delete rootObject; });
    view.setContent(QUrl(QStringLiteral("inline:F4GroupedGalleryPointer.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *loader = rootObject->findChild<QObject *>(
        QStringLiteral("groupedPointerPanelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QObject *host = loader->property("item").value<QObject *>();
    QObject *panel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panel);
    QObject *layout = panel->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(layout);
    auto *layoutItem = qobject_cast<QQuickItem *>(layout);
    QVERIFY(layoutItem);
    QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 18, 5000);
    host->setProperty("contentHorizontalInset", 8);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(layout->property("paddingLeft").toReal() - 14.0) < 0.01,
        1000);

    auto pointerForRow = [panel](int row) {
        return panel->findChild<QQuickItem *>(
            QStringLiteral("gallerySelectionSurface-%1").arg(row));
    };
    QTRY_VERIFY(pointerForRow(1));
    QTRY_VERIFY(pointerForRow(4));

    // Exercise the real production transition: grouping is applied after the
    // ungrouped catalog is already live in the host.
    const QVariantMap groupedPanel = panelFromScene(grouped);
    bridge.synchronizeScene(grouped);
    host->setProperty("panel", QVariant::fromValue(groupedPanel));
    QTRY_VERIFY_WITH_TIMEOUT(
        !layout->property("visibleGroupHeaders").toList().isEmpty(), 5000);
    QTRY_VERIFY(pointerForRow(1));
    QTRY_VERIFY(pointerForRow(4));
    const auto findQuickItem = [](auto &&self, QQuickItem *root,
                                  const QString &name) -> QQuickItem * {
        if (!root)
            return nullptr;
        if (root->objectName() == name)
            return root;
        for (QQuickItem *child : root->childItems()) {
            if (QQuickItem *match = self(self, child, name))
                return match;
        }
        return nullptr;
    };
    auto *panelItem = qobject_cast<QQuickItem *>(panel);
    QVERIFY(panelItem);
    QQuickItem *header = nullptr;
    QTRY_VERIFY((header = findQuickItem(
                     findQuickItem,
                     panelItem,
                     QStringLiteral("galleryGroupHeader-0-no-data"))) != nullptr);
    auto *galleryLayout = qobject_cast<QQuickItem *>(layout);
    QVERIFY(galleryLayout);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(galleryLayout->x()) < 0.01, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(galleryLayout->width() - panelItem->width()) < 0.01, 1000);
    QTest::qWait(100);
    const QPoint headerEdge = header->mapToScene(
        QPointF(2, header->height() / 2)).toPoint();
    QTest::mouseMove(&view, headerEdge);
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                      headerEdge);
    bool groupCollapsed = false;
    const auto readGroupCollapsed = [&] {
        return QMetaObject::invokeMethod(
                   layout, "isGroupCollapsed", Qt::DirectConnection,
                   Q_RETURN_ARG(bool, groupCollapsed),
                   Q_ARG(QString, QStringLiteral("no-data")))
            && groupCollapsed;
    };
    QTRY_VERIFY_WITH_TIMEOUT(readGroupCollapsed(), 1000);
    QCOMPARE(rootObject->property("leakedPresses").toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(
        layout, "setGroupCollapsed", Qt::DirectConnection,
        Q_RETURN_ARG(bool, groupCollapsed),
        Q_ARG(QString, QStringLiteral("no-data")), Q_ARG(bool, false)));

    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    for (const int row : {1, 4}) {
        QQuickItem *target = pointerForRow(row);
        QVERIFY(target);
        // The production transition is asynchronous; let the offscreen
        // window commit its active pointer target before injecting input.
        QTest::qWait(100);
        const QPoint sceneCenter = itemCenter(target);
        QTest::mouseMove(&view, sceneCenter);
        QTRY_COMPARE_WITH_TIMEOUT(panel->property("hoveredIndex").toInt(),
                                  row, 1000);
        const int first = actions.size();
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                          itemCenter(target));
        QCOMPARE(rootObject->property("leakedPresses").toInt(), 0);
        QCOMPARE(firstActionSince(actions, first, QStringLiteral("panel.cursor"))
                     .value(QStringLiteral("entryId")).toString(),
                 QStringLiteral("entry-%1").arg(row));
    }
}

void F4GalleryPointerTests::folderDoubleClickSurvivesAcknowledgementTiming()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryScene(18));
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("folderDoubleClickBridge"), &bridge);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            id: root
            width: 640
            height: 360
            property bool panelIsActive: true
            Loader {
                id: panelLoader
                objectName: "folderDoubleClickPanelLoader"
                anchors.fill: parent
                source: folderDoubleClickBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = folderDoubleClickBridge
                    item.panel = ({ "catalogRevision": 5 })
                    item.panelActive = Qt.binding(function() {
                        return root.panelIsActive
                    })
                    item.theme.panelBackground = "#141922"
                    item.theme.text = "#e8edf2"
                    item.theme.cursor = "#285d8f"
                    item.theme.selection = "#ffd43b"
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryFolderDoubleClick.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryFolderDoubleClick.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *loader = rootObject->findChild<QObject *>(
        QStringLiteral("folderDoubleClickPanelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QObject *host = loader->property("item").value<QObject *>();
    QObject *panel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panel);
    QObject *layout = panel->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(layout);
    QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 18, 5000);

    auto pointerForRow = [panel](int row) {
        return panel->findChild<QQuickItem *>(
            QStringLiteral("gallerySelectionSurface-%1").arg(row));
    };
    QTRY_VERIFY(pointerForRow(4));

    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    constexpr int iterations = 24;
    for (int iteration = 0; iteration < iterations; ++iteration) {
        const bool initiallyActive = iteration % 2 == 0;
        const bool cursorAcknowledgedBeforeDoubleClick = iteration % 4 < 2;
        rootObject->setProperty("panelIsActive", initiallyActive);
        bridge.synchronizeScene(galleryScene(18, 0, initiallyActive));
        QCoreApplication::processEvents();

        QQuickItem *target = pointerForRow(4);
        QVERIFY(target);
        const int first = actions.size();
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                          itemCenter(target));
        QCOMPARE(firstActionSince(actions, first,
                                  QStringLiteral("panel.cursor"))
                     .value(QStringLiteral("entryId")).toString(),
                 QStringLiteral("entry-4"));

        rootObject->setProperty("panelIsActive", true);
        if (cursorAcknowledgedBeforeDoubleClick) {
            // This is the flaky production ordering: Go confirms the first
            // press before Qt delivers doubleClicked. Any cursor action from
            // the second press is then a no-op and produces no semantic scene.
            bridge.synchronizeScene(galleryScene(18, 4, true));
        } else if (!initiallyActive) {
            // Exercise the other legal ordering too: activation is confirmed
            // while the cursor acknowledgement remains in flight.
            bridge.synchronizeScene(galleryScene(18, 0, true));
        }
        QCoreApplication::processEvents();

        QTest::mouseDClick(&view, Qt::LeftButton, Qt::NoModifier,
                           itemCenter(target));
        if (!cursorAcknowledgedBeforeDoubleClick) {
            // Folder opens carry a stable entry identity and do not depend on
            // a cursor acknowledgement. The later scene only reconciles the
            // cursor; it must not be what releases the double-click.
            QCOMPARE(firstActionSince(actions, first,
                                      QStringLiteral("panel.open"))
                         .value(QStringLiteral("entryId")).toString(),
                     QStringLiteral("entry-4"));
            bridge.synchronizeScene(galleryScene(18, 4, true));
        }

        int openCount = 0;
        int openActionIndex = -1;
        int cursorActionsAfterOpen = 0;
        QVariantMap open;
        for (int actionIndex = first; actionIndex < actions.size(); ++actionIndex) {
            const QVariantMap candidate = actionAt(actions, actionIndex);
            const QString actionName = candidate.value(
                QStringLiteral("action")).toString();
            if (actionName == QStringLiteral("panel.open")) {
                ++openCount;
                open = candidate;
                openActionIndex = actionIndex;
            } else if (openActionIndex >= 0
                       && actionName == QStringLiteral("panel.cursor")) {
                ++cursorActionsAfterOpen;
            }
        }
        QCOMPARE(openCount, 1);
        QCOMPARE(cursorActionsAfterOpen, 0);
        QCOMPARE(open.value(QStringLiteral("entryId")).toString(),
                 QStringLiteral("entry-4"));
        QCOMPARE(open.value(QStringLiteral("index")).toInt(), 104);
        QVERIFY(!open.contains(QStringLiteral("catalogRevision")));

        // Direct synchronization is test cleanup. The production renderer is
        // allowed to suppress this identical scene after the open was sent.
        bridge.synchronizeScene(galleryScene(18, 4, true));
    }

    delete rootObject;
}

void F4GalleryPointerTests::folderDoubleClickSurvivesStaleLoaderRevisionAndFocusStress()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryScene(18));
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("staleFolderDoubleClickBridge"), &bridge);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        FocusScope {
            id: root
            width: 640
            height: 360
            property bool panelLoaded: true
            property bool panelIsActive: true
            property int boundCatalogRevision: 5

            Item {
                id: displacedFocus
                objectName: "staleFolderDoubleClickFocusTarget"
                anchors.fill: parent
                focus: true
            }

            Loader {
                id: panelLoader
                objectName: "staleFolderDoubleClickPanelLoader"
                anchors.fill: parent
                active: root.panelLoaded
                source: active ? staleFolderDoubleClickBridge.panelComponentUrl : ""
                z: 1
                onLoaded: {
                    item.side = 0
                    item.bridge = staleFolderDoubleClickBridge
                    item.panel = Qt.binding(function() {
                        return ({ "catalogRevision": root.boundCatalogRevision })
                    })
                    item.panelActive = Qt.binding(function() {
                        return root.panelIsActive
                    })
                    item.theme.panelBackground = "#141922"
                    item.theme.text = "#e8edf2"
                    item.theme.cursor = "#285d8f"
                    item.theme.selection = "#ffd43b"
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryStaleFolderDoubleClick.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(
        QUrl(QStringLiteral("inline:F4GalleryStaleFolderDoubleClick.qml")),
        &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *loader = rootObject->findChild<QObject *>(
        QStringLiteral("staleFolderDoubleClickPanelLoader"));
    auto *focusTarget = rootObject->findChild<QQuickItem *>(
        QStringLiteral("staleFolderDoubleClickFocusTarget"));
    QVERIFY(loader);
    QVERIFY(focusTarget);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    constexpr int iterations = 64;
    for (int iteration = 0; iteration < iterations; ++iteration) {
        // Keep the physical target in the first masonry row. This test varies
        // bridge/Loader/focus timing, not scrolling, and a synthetic pointer
        // outside the native window would not model a real double-click.
        const int targetRow = 1 + (iteration % 2);
        const bool initiallyActive = (iteration & 1) == 0;
        const bool targetAlreadyCurrent = (iteration & 2) != 0;
        const bool recreateLoader = (iteration & 4) != 0;
        const bool displaceFocus = (iteration & 8) != 0;
        const bool acknowledgeActivationFirst = (iteration & 16) != 0;
        const bool staleLoaderRevision = (iteration & 32) != 0;
        const int initialCursor = targetAlreadyCurrent ? targetRow : 0;
        const qulonglong authoritativeRevision = 100 + iteration;
        const qulonglong loaderRevision = staleLoaderRevision
            ? authoritativeRevision - 1 : authoritativeRevision;

        bridge.synchronizeScene(galleryScene(
            18, initialCursor, initiallyActive, authoritativeRevision));
        session->setPanelScrollOffset(0);
        session->setPanelViewportCursorEntryId(
            QStringLiteral("entry-%1").arg(initialCursor));
        rootObject->setProperty("panelIsActive", initiallyActive);
        rootObject->setProperty("boundCatalogRevision", loaderRevision);

        QTRY_VERIFY(loader->property("item").value<QObject *>());
        QObject *host = loader->property("item").value<QObject *>();
        QCOMPARE(host->property("catalogRevision").toULongLong(), loaderRevision);
        QObject *panel = host->findChild<QObject *>(
            QStringLiteral("embeddedGalleryPanel"));
        QVERIFY(panel);
        QObject *layout = panel->findChild<QObject *>(
            QStringLiteral("galleryViewportItem"));
        QVERIFY(layout);
        QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 18, 5000);
        auto *target = panel->findChild<QQuickItem *>(
            QStringLiteral("gallerySelectionSurface-%1").arg(targetRow));
        QTRY_VERIFY(target);

        if (displaceFocus) {
            focusTarget->forceActiveFocus();
            QTRY_VERIFY(focusTarget->hasActiveFocus());
        }

        const int first = actions.size();
        // Supplying an explicit sub-interval delay keeps QtTest's synthetic
        // clock inside QApplication::doubleClickInterval(). Two independent
        // clicks therefore exercise Qt's real double-click recognition while
        // still allowing the event loop to process focus and Loader bindings
        // between the physical clicks.
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                          itemCenter(target), 10);

        if (!initiallyActive && acknowledgeActivationFirst) {
            rootObject->setProperty("panelIsActive", true);
            bridge.synchronizeScene(galleryScene(
                18, initialCursor, true, authoritativeRevision));
        }
        if (recreateLoader) {
            // The persistent GallerySession and bridge intent outlive this
            // transient presentation object. The second native click must be
            // recognized by the replacement MouseArea at the same geometry.
            rootObject->setProperty("panelLoaded", false);
            QTRY_VERIFY(!loader->property("item").value<QObject *>());
            rootObject->setProperty("panelLoaded", true);
            QTRY_VERIFY(loader->property("item").value<QObject *>());
            host = loader->property("item").value<QObject *>();
            QCOMPARE(host->property("catalogRevision").toULongLong(),
                     loaderRevision);
            panel = host->findChild<QObject *>(
                QStringLiteral("embeddedGalleryPanel"));
            QVERIFY(panel);
            layout = panel->findChild<QObject *>(
                QStringLiteral("galleryViewportItem"));
            QVERIFY(layout);
            QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 18,
                                      5000);
            target = panel->findChild<QQuickItem *>(
                QStringLiteral("gallerySelectionSurface-%1").arg(targetRow));
            QTRY_VERIFY(target);
        }
        if (displaceFocus) {
            focusTarget->forceActiveFocus();
            QTRY_VERIFY(focusTarget->hasActiveFocus());
        }
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                          itemCenter(target), 10);

        // Simulate Go's stable action validation. A stale catalog action is a
        // no-op and produces no semantic scene, which is the production race
        // that used to leave the pending directory open stranded forever.
        bool validCursorAction = targetAlreadyCurrent;
        for (int actionIndex = first; actionIndex < actions.size(); ++actionIndex) {
            const QVariantMap action = actionAt(actions, actionIndex);
            if (action.value(QStringLiteral("action")).toString()
                    != QStringLiteral("panel.cursor")
                || action.value(QStringLiteral("entryId")).toString()
                    != QStringLiteral("entry-%1").arg(targetRow)) {
                continue;
            }
            QCOMPARE(action.value(QStringLiteral("catalogRevision")).toULongLong(),
                     authoritativeRevision);
            validCursorAction = true;
        }

        if (!targetAlreadyCurrent) {
            QVERIFY(validCursorAction);
            bridge.synchronizeScene(galleryScene(
                18, targetRow,
                initiallyActive || acknowledgeActivationFirst,
                authoritativeRevision));
            if (!initiallyActive && !acknowledgeActivationFirst) {
                rootObject->setProperty("panelIsActive", true);
                bridge.synchronizeScene(galleryScene(
                    18, targetRow, true, authoritativeRevision));
            }
        }

        int openCount = 0;
        QVariantMap open;
        for (int actionIndex = first; actionIndex < actions.size(); ++actionIndex) {
            const QVariantMap action = actionAt(actions, actionIndex);
            if (action.value(QStringLiteral("action")).toString()
                    == QStringLiteral("panel.open")) {
                ++openCount;
                open = action;
            }
        }
        QCOMPARE(openCount, 1);
        QCOMPARE(open.value(QStringLiteral("entryId")).toString(),
                 QStringLiteral("entry-%1").arg(targetRow));
        QCOMPARE(open.value(QStringLiteral("index")).toInt(), 100 + targetRow);
        QVERIFY(!open.contains(QStringLiteral("catalogRevision")));
    }

    delete rootObject;
}

void F4GalleryPointerTests::doubleClickNonCurrentImageOpensViewer_data()
{
    QTest::addColumn<bool>("directTouch");
    QTest::newRow("mouse") << false;
    QTest::newRow("panel-double-tap") << true;
}

void F4GalleryPointerTests::doubleClickNonCurrentImageOpensViewer()
{
    QFETCH(bool, directTouch);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QStringList imagePaths = {
        directory.filePath(QStringLiteral("first.png")),
        directory.filePath(QStringLiteral("second.png")),
        directory.filePath(QStringLiteral("third.png")),
    };
    const QList<QSize> imageSizes = {
        QSize(720, 900), QSize(1200, 800), QSize(900, 900),
    };
    for (int row = 0; row < imagePaths.size(); ++row) {
        QImage image(imageSizes.at(row), QImage::Format_ARGB32_Premultiplied);
        image.fill(QColor::fromHsv((row * 95) % 360, 170, 215));
        QVERIFY(image.save(imagePaths.at(row)));
    }

    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryImageScene(imagePaths, 0));
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->currentIndex(), 0);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("image-entry-0"));
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("doubleClickBridge"), &bridge);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640
            height: 420
            Loader {
                id: panelLoader
                objectName: "doubleClickPanelLoader"
                anchors.fill: parent
                source: doubleClickBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = doubleClickBridge
                    item.panel = ({ "catalogRevision": 5 })
                    item.panelActive = true
                    item.theme.panelBackground = "#141922"
                    item.theme.text = "#e8edf2"
                    item.theme.cursor = "#285d8f"
                    item.theme.selection = "#ffd43b"
                }
            }
            Loader {
                anchors.fill: parent
                active: doubleClickBridge.viewerVisible
                source: active ? doubleClickBridge.viewerComponentUrl : ""
                onLoaded: {
                    item.bridge = doubleClickBridge
                    item.session = doubleClickBridge.viewerSession
                    item.sourcePanel = panelLoader.item
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryDoubleClick.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryDoubleClick.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *loader = rootObject->findChild<QObject *>(
        QStringLiteral("doubleClickPanelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QObject *host = loader->property("item").value<QObject *>();
    QObject *panel = host->findChild<QObject *>(
        QStringLiteral("embeddedGalleryPanel"));
    QVERIFY(panel);
    QObject *layout = panel->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QVERIFY(layout);
    QTRY_COMPARE_WITH_TIMEOUT(layout->property("count").toInt(), 3, 5000);

    auto pointerForRow = [panel](int row) {
        return panel->findChild<QQuickItem *>(
            QStringLiteral("gallerySelectionSurface-%1").arg(row));
    };
    QTRY_VERIFY(pointerForRow(0));
    QTRY_VERIFY(pointerForRow(1));
    QQuickItem *firstImage = pointerForRow(0);
    QQuickItem *secondImage = pointerForRow(1);
    QVERIFY(firstImage);
    QVERIFY(secondImage);

    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QSignalSpy viewerChanges(&bridge, &F4GalleryBridge::viewerChanged);

    // Double-clicking the already-authoritative image produces only no-op
    // cursor requests. Go deliberately suppresses the identical semantic
    // scene, so the real QML gesture must open immediately without waiting
    // for an acknowledgement that will never exist.
    QTest::mouseMove(&view, itemCenter(firstImage));
    QTest::mouseDClick(&view, Qt::LeftButton, Qt::NoModifier,
                       itemCenter(firstImage));
    QTRY_VERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
    QCOMPARE(bridge.viewerSession(), bridge.sessionForSide(0));
    QCOMPARE(session->cursorEntryId(), QStringLiteral("image-entry-0"));
    QCOMPARE(viewerChanges.size(), 1);
    QVERIFY(firstActionSince(actions, 0, QStringLiteral("panel.open")).isEmpty());
    const QPoint pinchPoint = itemCenter(firstImage);
    auto pinch = [&](qreal delta) {
        for (auto type : {Qt::BeginNativeGesture, Qt::ZoomNativeGesture, Qt::ZoomNativeGesture, Qt::EndNativeGesture}) {
            QNativeGestureEvent event(type, QPointingDevice::primaryPointingDevice(), 2,
                pinchPoint, pinchPoint, view.mapToGlobal(pinchPoint),
                type == Qt::ZoomNativeGesture ? delta : 0.0, {});
            QCoreApplication::sendEvent(&view, &event);
        }
    };
    auto *firstViewer = rootObject->findChild<QObject *>("embeddedGalleryViewer");
    QVERIFY(firstViewer);
    QTRY_COMPARE(firstViewer->property("transitionProgress").toReal(), 1.0);
    auto *firstViewport = firstViewer->findChild<QQuickItem *>("galleryViewerViewport");
    QVERIFY(firstViewport);
    QTRY_VERIFY(firstViewport->property("imageTextureReady").toBool());
    pinch(-0.25);
    QTRY_VERIFY(!bridge.viewerVisible());
    QTRY_VERIFY(!rootObject->findChild<QObject *>("embeddedGalleryViewer"));
    view.engine()->collectGarbage();
    actions.clear();
    viewerChanges.clear();

    // Exercise the real MouseArea sequence while the bridge still has image 0
    // as its authoritative cursor. No semantic acknowledgement is delivered
    // until the complete double-click has reached GalleryPanel.
    if (directTouch) {
        auto *area = host->findChild<QQuickItem *>(QStringLiteral("panelDoubleTapArea"));
        QVERIFY(area && area->isEnabled());
        const QPointF point = area->mapFromScene(itemCenter(secondImage));
        QVERIFY(QMetaObject::invokeMethod(area, "doubleTapped", Q_ARG(QPointF, point)));
    } else {
        QTest::mouseMove(&view, itemCenter(secondImage));
        QTest::mouseDClick(&view, Qt::LeftButton, Qt::NoModifier, itemCenter(secondImage));
    }

    QTRY_COMPARE(session->currentIndex(), 1);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("image-entry-1"));
    const QVariantMap cursor = firstActionSince(
        actions, 0, QStringLiteral("panel.cursor"));
    QCOMPARE(cursor.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("image-entry-1"));
    QVERIFY(firstActionSince(actions, 0, QStringLiteral("panel.open")).isEmpty());

    // The current bridge waits for f4 to validate the stable cursor. Whether a
    // future presentation opens optimistically or at acknowledgement time, the
    // same authoritative scene must leave exactly one viewer showing image 1.
    bridge.synchronizeScene(galleryImageScene(imagePaths, 1));
    QTRY_VERIFY(bridge.viewerVisible());
    QCOMPARE(bridge.viewerSide(), 0);
    QCOMPARE(bridge.viewerSession(), bridge.sessionForSide(0));
    QCOMPARE(session->currentIndex(), 1);
    QCOMPARE(session->cursorEntryId(), QStringLiteral("image-entry-1"));
    QCOMPARE(viewerChanges.size(), 1);
    QVERIFY(firstActionSince(actions, 0, QStringLiteral("panel.open")).isEmpty());

    QQuickItem *viewport = nullptr;
    QTRY_VERIFY((viewport = rootObject->findChild<QQuickItem *>("galleryViewerViewport")));
    QTRY_VERIFY(viewport->property("imageTextureReady").toBool());
    auto *viewer = rootObject->findChild<QObject *>("embeddedGalleryViewer");
    QVERIFY(viewer);
    QTRY_COMPARE(viewer->property("transitionProgress").toReal(), 1.0);
    QTRY_VERIFY(viewport->property("zoomFitView").toBool());
    auto scroll = [viewer](int delta, Qt::ScrollPhase phase) {
        QQmlExpression expression(QQmlEngine::contextForObject(viewer), viewer,
            QStringLiteral("handleViewerWheel(%1, 0, 0, 0, %2, 0, 0, true, false, 0, 0, false, 0, 0)")
                .arg(delta).arg(int(phase)));
        expression.evaluate();
        return expression.hasError() ? expression.error().toString() : QString();
    };
    for (int delta : {-220, 220}) {
        const int expectedRow = delta < 0 ? 2 : 1;
        QCOMPARE(scroll(0, Qt::ScrollBegin), QString());
        QCOMPARE(scroll(delta, Qt::ScrollUpdate), QString());
        QTRY_COMPARE(viewer->property("viewerNavigationTargetIndex").toInt(), expectedRow);
        QTRY_VERIFY(!viewer->property("viewerNavigationTargetSource").toUrl().isEmpty()
                    || viewport->property("image").value<QQuickItem *>()->property("hdrNeighbor").value<QObject *>());
        auto *neighbor = viewer->findChild<QQuickItem *>("galleryViewerNavigationNeighborShader");
        QVERIFY(neighbor);
        QTRY_VERIFY(neighbor->isVisible());
        QCOMPARE(scroll(0, Qt::ScrollEnd), QString());
        QTRY_COMPARE(viewer->property("presentedIndex").toInt(), expectedRow);
        bridge.synchronizeScene(galleryImageScene(imagePaths, expectedRow));
    }
    const qreal originalDensity = layout->property("density").toReal();
    const qreal originalZoom = viewport->property("zoomScale").toReal();
    pinch(0.4);
    QVERIFY(viewport->property("zoomScale").toReal() > originalZoom);
    QCOMPARE(layout->property("density").toReal(), originalDensity);
    bridge.closeViewer();
    QVERIFY(!bridge.viewerVisible());
    QTRY_VERIFY(!rootObject->findChild<QObject *>("embeddedGalleryViewer"));
    pinch(0.4);
    QVERIFY(layout->property("density").toReal() > originalDensity);
    delete rootObject;
}

void F4GalleryPointerTests::galleryModeSwitchPositionsCursorImmediately()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());

    // Start with a viewport identity left by an earlier Gallery visit. The
    // persistent bridge/session remains alive after f4 switches back to its
    // ordinary list Loader.
    bridge.synchronizeScene(galleryScene(60, 2));
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->currentIndex(), 2);
    QCOMPARE(session->panelScrollOffset(), qreal(0));
    session->setPanelViewportCursorEntryId(QStringLiteral("entry-2"));

    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("switchBridge"), &bridge);
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            id: root
            width: 480
            height: 230
            property bool galleryMode: false

            Component {
                id: listPanelComponent
                Item { objectName: "ordinaryListPanel" }
            }

            Loader {
                objectName: "switchListLoader"
                anchors.fill: parent
                active: !root.galleryMode
                visible: active
                sourceComponent: listPanelComponent
            }

            Loader {
                id: galleryLoader
                objectName: "switchGalleryLoader"
                anchors.fill: parent
                active: root.galleryMode
                visible: active
                source: active ? switchBridge.panelComponentUrl : ""
                onLoaded: {
                    item.side = 0
                    item.bridge = switchBridge
                    item.panel = ({ "catalogRevision": 5 })
                    item.panelActive = true
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryPresentationSwitch.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryPresentationSwitch.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *listLoader = rootObject->findChild<QObject *>(
        QStringLiteral("switchListLoader"));
    QObject *galleryLoader = rootObject->findChild<QObject *>(
        QStringLiteral("switchGalleryLoader"));
    QVERIFY(listLoader);
    QVERIFY(galleryLoader);
    QTRY_VERIFY(listLoader->property("item").value<QObject *>());
    QVERIFY(!galleryLoader->property("item").value<QObject *>());

    // Go moves the authoritative cursor while the list presentation is
    // active. Re-entering Gallery must reveal this new, far-down item without
    // visually scrolling from the viewport saved for entry 2.
    bridge.synchronizeScene(galleryScene(60, 50));
    QCOMPARE(session->currentIndex(), 50);
    QCOMPARE(session->panelScrollOffset(), qreal(0));
    QCOMPARE(session->panelViewportCursorEntryId(), QStringLiteral("entry-2"));

    rootObject->setProperty("galleryMode", true);
    QVERIFY(!listLoader->property("item").value<QObject *>());
    QTRY_VERIFY(galleryLoader->property("item").value<QObject *>());
    QObject *galleryHost = galleryLoader->property("item").value<QObject *>();
    QVERIFY(galleryHost);
    QObject *layout = galleryHost->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QObject *scrollAnimation = galleryHost->findChild<QObject *>(
        QStringLiteral("galleryPanelScrollAnimation"));
    QVERIFY(layout);
    QVERIFY(scrollAnimation);

    // Poll every event turn until layout geometry exists.  A 150 ms animated
    // reveal is long enough to be observed here, even if it started during
    // Loader construction.  Presentation switching must instead set the
    // destination contentY directly on its first viewport update.
    bool sawRunningAnimation =
        scrollAnimation->property("running").toBool();
    bool cursorPositioned = false;
    QRectF cursorGeometry;
    QElapsedTimer deadline;
    deadline.start();
    while (deadline.elapsed() < 5000 && !cursorPositioned) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        sawRunningAnimation = sawRunningAnimation
            || scrollAnimation->property("running").toBool();

        cursorGeometry = {};
        const bool hasGeometry = QMetaObject::invokeMethod(
            layout, "indexGeometry", Q_RETURN_ARG(QRectF, cursorGeometry),
            Q_ARG(int, 50));
        const qreal top = layout->property("contentY").toReal();
        const qreal bottom = top + layout->property("height").toReal();
        cursorPositioned = layout->property("count").toInt() == 60
            && layout->property("contentHeight").toReal()
                > layout->property("height").toReal()
            && hasGeometry && !cursorGeometry.isEmpty() && top > 0
            && cursorGeometry.top() >= top - 0.5
            && cursorGeometry.bottom() <= bottom + 0.5;
        if (!cursorPositioned)
            QTest::qWait(1);
    }

    QVERIFY2(cursorPositioned, qPrintable(QStringLiteral(
        "Gallery did not reveal cursor at %1..%2 in viewport %3..%4")
        .arg(cursorGeometry.top()).arg(cursorGeometry.bottom())
        .arg(layout->property("contentY").toReal())
        .arg(layout->property("contentY").toReal() + layout->property("height").toReal())));
    QVERIFY2(!sawRunningAnimation,
             "Gallery presentation switch animated from the top of the panel");
    QVERIFY(!scrollAnimation->property("running").toBool());
    QCOMPARE(session->currentIndex(), 50);
    QCOMPARE(session->panelViewportCursorEntryId(), QStringLiteral("entry-50"));

    delete rootObject;
}

void F4GalleryPointerTests::androidDriveSwitchClearsPreviousCatalogImmediately()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    auto scene = galleryScene(4);
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), 4);
    auto shell = scene.value("shell").toMap();
    auto panel = shell.value("panels").toList().first().toMap();
    panel["path"] = "android://";
    panel["sourceKind"] = "vfs";
    panel["entries"] = QVariantList{};
    panel["totalCount"] = 0;
    panel["catalogRevision"] = 6;
    panel["catalogProvisional"] = true;
    panel["loading"] = true;
    shell["panels"] = QVariantList{panel};
    scene["shell"] = shell;
    bridge.synchronizeScene(scene);
    QCOMPARE(session->model()->rowCount(), 0);
    panel["entries"] = QVariantList{QVariantMap{
        {"entryId", "phone"}, {"index", 0}, {"name", "Pixel"}, {"isDir", true}
    }};
    panel["totalCount"] = 1;
    panel["catalogRevision"] = 7;
    panel["catalogProvisional"] = false;
    panel["loading"] = false;
    shell["panels"] = QVariantList{panel};
    scene["shell"] = shell;
    bridge.synchronizeScene(scene);
    QCOMPARE(session->model()->rowCount(), 1);
}

void F4GalleryPointerTests::revisionOnlyRefreshDoesNotStartPresentationTransaction()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    auto scene = galleryScene(4);
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QSignalSpy transactions(&bridge, &F4GalleryBridge::panelPresentationTransactionStarted);
    QSignalSpy resets(session->model(), &QAbstractItemModel::modelReset);
    auto shell = scene.value("shell").toMap();
    auto panel = shell.value("panels").toList().first().toMap();
    const auto sync = [&] {
        shell["panels"] = QVariantList{panel};
        scene["shell"] = shell;
        bridge.synchronizeScene(scene);
    };
    panel["catalogRevision"] = qulonglong(6);
    panel["loading"] = false;
    sync();
    QCOMPARE(session->catalogRevision(), qulonglong(6));
    QCOMPARE(resets.size(), 0);
    QCOMPARE(transactions.size(), 0);
    // A layout configuration change still needs its atomic presentation commit.
    panel["catalogRevision"] = qulonglong(7);
    panel["galleryDensity"] = 180;
    sync();
    QCOMPARE(transactions.size(), 1);
    transactions.clear();
    auto entries = panel.value("entries").toList();
    entries.removeLast();
    panel["entries"] = entries;
    panel["catalogRevision"] = qulonglong(8);
    sync();
    QCOMPARE(transactions.size(), 1);
    QCOMPARE(session->model()->rowCount(), 3);
}

void F4GalleryPointerTests::sameFolderRefreshKeepsGalleryObjects()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    auto scene = galleryScene(4);
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    auto *model = session->model();
    const int role = model->roleNames().key("imageFileRole", -1);
    QVERIFY(role >= 0);
    const QVariant survivor = model->data(model->index(2,0),role);
    QSignalSpy resets(model, &QAbstractItemModel::modelReset);
    QSignalSpy ready(session, &ZoinGallery::GallerySession::catalogReadyChanged);
    session->setPanelScrollOffset(31.0);
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto panel = panels[0].toMap();
    auto entries = panel.value("entries").toList();
    // Sorting rereads the same folder: the stream-start snapshot only has
    // a preview page. It must not replace a complete, already visible catalog.
    auto provisionalPanel = panel;
    provisionalPanel["entries"] = entries.mid(0, 1);
    provisionalPanel["totalCount"] = entries.size();
    provisionalPanel["catalogRevision"] = 6;
    provisionalPanel["catalogProvisional"] = true;
    provisionalPanel["metadataDeferred"] = true;
    provisionalPanel["loading"] = true;
    auto provisionalShell = shell;
    provisionalShell["panels"] = QVariantList{provisionalPanel};
    auto provisionalScene = scene;
    provisionalScene["shell"] = provisionalShell;
    bridge.synchronizeScene(provisionalScene);
    QCOMPARE(resets.size(), 0);
    QCOMPARE(model->rowCount(), 4);
    QCOMPARE(model->data(model->index(2, 0), role), survivor);
    QCOMPARE(session->panelScrollOffset(), 31.0);
    // The rows-capable host also emits the retained old-order preview as an
    // authoritative sparse catalog while ReadDirectory is still in progress.
    provisionalPanel["catalogProvisional"] = false;
    provisionalPanel["catalogRowsDeferred"] = true;
    provisionalShell["panels"] = QVariantList{provisionalPanel};
    provisionalScene["shell"] = provisionalShell;
    bridge.synchronizeScene(provisionalScene);
    QCOMPARE(resets.size(), 0);
    QCOMPARE(model->rowCount(), 4);
    QCOMPARE(model->data(model->index(2, 0), role), survivor);
    entries.removeAt(1);
    for (int row=0; row<entries.size(); ++row) {
        auto entry = entries[row].toMap(); entry["index"]=row; entries[row]=entry;
    }
    panel["entries"]=entries; panel["totalCount"]=entries.size(); panel["catalogRevision"]=7;
    panels[0]=panel; shell["panels"]=panels; scene["shell"]=shell;
    bridge.synchronizeScene(scene);
    QCOMPARE(resets.size(),0);
    QCOMPARE(ready.size(),0);
    QCOMPARE(model->rowCount(),3);
    QCOMPARE(model->data(model->index(1,0),role),survivor);
    QCOMPARE(session->panelScrollOffset(),31.0);
}

void F4GalleryPointerTests::sameRevisionCompletionPatchExpandsSparseCatalog()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    auto scene = galleryScene(3);
    auto shell = scene.value("shell").toMap();
    auto panel = shell.value("panels").toList().first().toMap();
    panel["catalogProvisional"] = true;
    panel["totalCount"] = 3;
    shell["panels"] = QVariantList{panel};
    scene["shell"] = shell;
    bridge.synchronizeScene(scene);
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    QCOMPARE(session->model()->rowCount(), 3);
    bridge.synchronizePanelState({
        {"op", "state_update"}, {"side", 0}, {"panelId", panel.value("id")},
        {"catalogRevision", panel.value("catalogRevision")},
        {"panel", QVariantMap{{"catalogProvisional", false},
                              {"catalogRowsDeferred", true},
                              {"totalCount", 6275}, {"loading", false}}},
    });
    QCOMPARE(session->model()->rowCount(), 6275);
}

void F4GalleryPointerTests::sparseRefreshReachesGalleryAndCrossesPagingThreshold()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    auto scene = galleryScene(3);
    auto shell = scene.value("shell").toMap();
    auto panel = shell.value("panels").toList().first().toMap();
    auto entries = panel.value("entries").toList();
    for (int row = 0; row < entries.size(); ++row) {
        auto entry = entries[row].toMap();
        entry["index"] = row;
        entries[row] = entry;
    }
    panel["entries"] = entries;
    panel["cursor"] = 2;
    panel["cursorEntryId"] = "entry-2";
    // Delta ranges are sent only in the deferred-metadata protocol. An
    // eager scene instead takes the full-catalog replacement path.
    panel["metadataDeferred"] = true;
    panel["metadataRevision"] = 5;
    const auto sync = [&] {
        shell["panels"] = QVariantList{panel};
        scene["shell"] = shell;
        bridge.synchronizeScene(scene);
    };
    sync();
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(bridge.sessionForSide(0));
    QVERIFY(session);
    auto *model = session->model();
    const int role = model->roleNames().key("imageFileRole", -1);
    QVERIFY(role >= 0);
    const QVariant survivor = model->data(model->index(2, 0), role);
    QSignalSpy resets(model, &QAbstractItemModel::modelReset);
    QSignalSpy ready(session, &ZoinGallery::GallerySession::catalogReadyChanged);
    auto inserted = entries.first().toMap();
    inserted["entryId"] = "inserted";
    inserted["name"] = "inserted";
    panel["entries"] = QVariantList{inserted};
    panel["catalogRowsDeferred"] = true;
    panel["totalCount"] = 100000;
    panel["catalogRevision"] = 6;
    panel["metadataRevision"] = 6;
    panel["cursor"] = 3;
    panel["catalogDelta"] = QVariantMap{
        {"baseCatalogRevision", 5}, {"baseMetadataRevision", 5}, {"oldTotalCount", 3},
        {"ranges", QVariantList{QVariantMap{{"oldIndex", 0}, {"index", 1}, {"count", 3}}}}};
    sync();
    QCOMPARE(resets.size(), 0);
    QCOMPARE(model->rowCount(), 100000);
    QCOMPARE(model->data(model->index(3, 0), role), survivor);
    // A sparse-to-dense transition must also retain the surviving objects.
    panel["entries"] = entries;
    panel["catalogRowsDeferred"] = false;
    panel["totalCount"] = 3;
    panel["catalogRevision"] = 7;
    panel["metadataRevision"] = 7;
    panel["cursor"] = 2;
    panel["catalogDelta"] = QVariantMap{
        {"baseCatalogRevision", 6}, {"baseMetadataRevision", 6}, {"oldTotalCount", 100000},
        {"ranges", QVariantList{QVariantMap{{"oldIndex", 1}, {"index", 0}, {"count", 3}}}}};
    sync();
    QCOMPARE(resets.size(), 0);
    QCOMPARE(ready.size(), 0);
    QCOMPARE(model->rowCount(), 3);
    QCOMPARE(model->data(model->index(2, 0), role), survivor);
}

void F4GalleryPointerTests::panelVisibilityKeepsLiveGalleryViewport()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryScene(60));
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("visibilityBridge"), &bridge);

    // This mirrors main.qml's two cover layers: Ctrl+O hides the persistent
    // panel pair, while a single-side/Info-panel transition hides only the
    // persistent presentation Loader. Neither operation may deactivate a
    // Loader, because doing so reconstructs GalleryPanel and runs its initial
    // cursor-reveal path from a transient contentY of zero.
    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            id: root
            width: 480
            height: 230
            property bool terminalActive: false
            property bool panelShown: true

            Loader {
                id: pairLoader
                objectName: "visibilityPairLoader"
                anchors.fill: parent
                active: true
                visible: !root.terminalActive
                sourceComponent: Component {
                    Item {
                        Loader {
                            id: panelLoader
                            objectName: "visibilityPanelLoader"
                            anchors.fill: parent
                            active: true
                            visible: root.panelShown
                            source: visibilityBridge.panelComponentUrl
                            onLoaded: {
                                item.side = 0
                                item.bridge = visibilityBridge
                                item.panel = ({ "catalogRevision": 5 })
                                item.panelActive = Qt.binding(function() {
                                    return root.panelShown
                                            && !root.terminalActive
                                })
                            }
                        }
                    }
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryVisibilityPanel.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryVisibilityPanel.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *pairLoader = rootObject->findChild<QObject *>(
        QStringLiteral("visibilityPairLoader"));
    QObject *panelLoader = rootObject->findChild<QObject *>(
        QStringLiteral("visibilityPanelLoader"));
    QVERIFY(pairLoader);
    QTRY_VERIFY(panelLoader);
    QTRY_VERIFY(panelLoader->property("item").value<QObject *>());

    QPointer<QObject> originalPair = pairLoader->property("item").value<QObject *>();
    QPointer<QObject> originalHost = panelLoader->property("item").value<QObject *>();
    QVERIFY(originalPair);
    QVERIFY(originalHost);
    QPointer<QObject> originalLayout = originalHost->findChild<QObject *>(
        QStringLiteral("galleryViewportItem"));
    QObject *scrollAnimation = originalHost->findChild<QObject *>(
        QStringLiteral("galleryPanelScrollAnimation"));
    QVERIFY(originalLayout);
    QVERIFY(scrollAnimation);
    QTRY_VERIFY(originalLayout->property("contentHeight").toReal()
                > originalLayout->property("height").toReal());

    // Keep the cursor at index zero and deliberately scroll it off-screen.
    // Any accidental completion/reveal pass will therefore reset this value
    // and make the regression deterministic rather than timing-dependent.
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    session->setProperty("panelScrollOffset", 47.0);
    originalLayout->setProperty("contentY", 47.0);
    QCoreApplication::processEvents();
    QCOMPARE(qRound(originalLayout->property("contentY").toReal()), 47);

    const auto verifyIdentityAndOffset = [&]() {
        QCOMPARE(pairLoader->property("item").value<QObject *>(),
                 originalPair.data());
        QObject *currentPanelLoader = rootObject->findChild<QObject *>(
            QStringLiteral("visibilityPanelLoader"));
        QCOMPARE(currentPanelLoader, panelLoader);
        QCOMPARE(panelLoader->property("item").value<QObject *>(),
                 originalHost.data());
        QCOMPARE(originalHost->findChild<QObject *>(
                     QStringLiteral("galleryViewportItem")),
                 originalLayout.data());
        QCOMPARE(qRound(originalLayout->property("contentY").toReal()), 47);
        QVERIFY(!scrollAnimation->property("running").toBool());
    };

    rootObject->setProperty("panelShown", false);
    originalHost->setProperty("panel", QVariantMap{
        {QStringLiteral("catalogRevision"), qulonglong(5)},
        {QStringLiteral("galleryLayoutMode"), QStringLiteral("masonry")},
        {QStringLiteral("galleryDensity"), 150},
    });
    QCoreApplication::processEvents();
    QVERIFY(!panelLoader->property("visible").toBool());
    QVERIFY(!originalHost->property("panelActive").toBool());
    verifyIdentityAndOffset();
    rootObject->setProperty("panelShown", true);
    QCoreApplication::processEvents();
    QVERIFY(panelLoader->property("visible").toBool());
    QVERIFY(originalHost->property("panelActive").toBool());
    verifyIdentityAndOffset();

    rootObject->setProperty("terminalActive", true);
    originalHost->setProperty("panel", QVariantMap{
        {QStringLiteral("catalogRevision"), qulonglong(5)},
        {QStringLiteral("galleryLayoutMode"), QStringLiteral("masonry")},
        {QStringLiteral("galleryDensity"), 150},
    });
    QCoreApplication::processEvents();
    QVERIFY(!pairLoader->property("visible").toBool());
    QVERIFY(!originalHost->property("panelActive").toBool());
    verifyIdentityAndOffset();
    rootObject->setProperty("terminalActive", false);
    QCoreApplication::processEvents();
    QVERIFY(pairLoader->property("visible").toBool());
    QVERIFY(originalHost->property("panelActive").toBool());
    verifyIdentityAndOffset();

    delete rootObject;
}

void F4GalleryPointerTests::wheelBurstAcrossModes_data()
{
    QTest::addColumn<QString>("mode");
    for (const char *name : {"details", "columns", "grid", "icons", "masonry"})
        QTest::newRow(name) << QString::fromLatin1(name);
}

void F4GalleryPointerTests::wheelBurstAcrossModes()
{
    QFETCH(QString, mode);
    QQuickView view;
    if (qEnvironmentVariableIsSet("F4_TEST_WHEEL_PASSIVE")) {
        view.setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
                      | Qt::WindowTransparentForInput);
        view.setOpacity(0.01);
    }
    view.resize(960, 720);
    F4GalleryBridge bridge(view.engine());
    auto shell = galleryScene(2048).value("shell").toMap();
    auto panel = shell.value("panels").toList().first().toMap();
    panel.insert("galleryLayoutMode", mode);
    bridge.synchronizePanelCatalog(panel);
    panel.remove("entries");
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.create());
    QVERIFY(host);
    host->setSize(view.size());
    host->setProperty("bridge", QVariant::fromValue(&bridge));
    host->setProperty("panel", panel);
    host->setProperty("panelActive", true);
    host->setProperty("devicePixelRatio", view.devicePixelRatio());
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *gallery = host->findChild<QObject *>("embeddedGalleryPanel");
    auto *layout = host->findChild<QQuickItem *>("galleryViewportItem");
    auto *wheelArea = host->findChild<QQuickItem *>("galleryWheelArea");
    QVERIFY(gallery && layout && wheelArea);
    QTRY_COMPARE(gallery->property("presentationMode").toString(), mode);
    QTRY_COMPARE(layout->property("count").toInt(), 2048);
    const auto offset = [layout] { return layout->property("contentY").toReal(); };
    const QPoint center = itemCenter(wheelArea);
    const auto wheel = [&](int delta) {
        sendWheel(view, center, QPoint(0, delta), QPoint(0, delta));
    };
    wheel(-120);
    QTRY_VERIFY(offset() > 0);
    QTRY_VERIFY(!gallery->property("panelScrollAnimationRunning").toBool());
    const qreal start = offset();

    // Keep the cadence independent of event handling cost. Record GUI-side
    // delivery and viewport movement separately from display presentation.
    const int samples = qBound(8, qEnvironmentVariableIntValue("F4_TEST_WHEEL_SAMPLES"), 128);
    constexpr int intervalMs = 20;
    QList<double> handlers, late, updates;
    handlers.reserve(samples);
    late.reserve(samples);
    updates.reserve(samples * 4);
    QElapsedTimer clock;
    QEventLoop loop;
    struct Swaps {
        QMutex lock;
        QElapsedTimer clock;
        QList<double> intervals;
    };
    auto frames = std::make_shared<Swaps>();
    qreal previous = start;
    double previousUpdate = 0;
    const auto observer = connect(&view, &QQuickWindow::afterAnimating, &loop, [&] {
        const qreal y = offset();
        if (qFuzzyCompare(y, previous))
            return;
        const double now = clock.nsecsElapsed() / 1e6;
        updates.append(now - previousUpdate);
        previousUpdate = now;
        previous = y;
    });
    QTimer dispatch;
    dispatch.setTimerType(Qt::PreciseTimer);
    dispatch.setSingleShot(true);
    connect(&dispatch, &QTimer::timeout, &loop, [&] {
        const qint64 before = clock.nsecsElapsed();
        late.append(before / 1e6 - handlers.size() * intervalMs);
        wheel(-120);
        handlers.append((clock.nsecsElapsed() - before) / 1e6);
        if (handlers.size() == samples)
            loop.quit();
        else
            dispatch.start(qMax<qint64>(0, handlers.size() * intervalMs - clock.elapsed()));
    });
    // The threaded render loop emits frameSwapped on the render thread.
    // Keep its timestamps independent of delayed GUI event delivery.
    const auto swapObserver = connect(&view, &QQuickWindow::frameSwapped,
        &loop, [frames] {
            QMutexLocker lock(&frames->lock);
            if (frames->clock.isValid())
                frames->intervals.append(frames->clock.nsecsElapsed() / 1e6);
            frames->clock.start();
        }, Qt::DirectConnection);
    clock.start();
    dispatch.start(0);
    loop.exec();
    disconnect(observer);
    disconnect(swapObserver);
    QList<double> swaps;
    {
        QMutexLocker lock(&frames->lock);
        swaps = frames->intervals;
    }
    QCOMPARE(handlers.size(), samples);
    QTRY_VERIFY(!gallery->property("panelScrollAnimationRunning").toBool());
    const qreal end = offset();
    const qreal extent = mode == "columns" ? layout->width() : layout->height();
    const qreal maximum = layout->property("contentHeight").toReal() - extent;
    const qreal expected = qMin(maximum, start + 120.0 * samples);
    QVERIFY2(qAbs(end - expected) <= 0.5, qPrintable(QStringLiteral(
        "Wheel burst ended at %1, expected %2").arg(end).arg(expected)));
    QVERIFY(!updates.isEmpty());
    auto stats = [](QList<double> values) {
        if (values.isEmpty())
            return QStringLiteral("n/a");
        std::sort(values.begin(), values.end());
        return QStringLiteral("%1/%2/%3/%4").arg(values.at((values.size() - 1) / 2))
            .arg(values.at(qCeil(values.size() * .95) - 1))
            .arg(values.at(qCeil(values.size() * .99) - 1)).arg(values.last());
    };
    qInfo().noquote() << "wheel-burst" << mode << "DPR" << view.devicePixelRatio()
        << "renderer" << view.rendererInterface()->graphicsApi()
        << "refresh" << view.screen()->refreshRate()
        << "samples" << samples << "offsetDelta" << end - start << "p50/p95/p99/max ms"
        << "handler" << stats(handlers) << "late" << stats(late)
        << "updates" << updates.size() << stats(updates)
        << "swaps" << swaps.size() << stats(swaps);
    wheel(120);
    QTRY_VERIFY(offset() < end);
}

void F4GalleryPointerTests::pixelWheelAndLoaderRecreationPreserveScroll()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryScene(60));
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("scrollBridge"), &bridge);

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 480
            height: 230
            Loader {
                id: panelLoader
                objectName: "scrollPanelLoader"
                anchors.fill: parent
                source: scrollBridge.panelComponentUrl
                onLoaded: {
                    item.side = 0
                    item.bridge = scrollBridge
                    item.panel = ({ "catalogRevision": 5 })
                    item.panelActive = true
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryScrollPanel.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryScrollPanel.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *loader = rootObject->findChild<QObject *>(
        QStringLiteral("scrollPanelLoader"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto layoutForLoader = [loader]() -> QObject * {
        QObject *host = loader->property("item").value<QObject *>();
        return host ? host->findChild<QObject *>(
            QStringLiteral("galleryViewportItem")) : nullptr;
    };
    QTRY_VERIFY(layoutForLoader());
    QTRY_VERIFY(layoutForLoader()->property("contentHeight").toReal()
                > layoutForLoader()->property("height").toReal());

    QObject *panelHost = loader->property("item").value<QObject *>();
    QVERIFY(panelHost);
    auto *wheelArea = panelHost->findChild<QQuickItem *>(
        QStringLiteral("galleryWheelArea"));
    QVERIFY(wheelArea);
    QObject *scrollAnimation = panelHost->findChild<QObject *>(
        QStringLiteral("galleryPanelScrollAnimation"));
    QVERIFY(scrollAnimation);
    const int preWheelScrollOffset =
        qRound(layoutForLoader()->property("contentY").toReal());
    // GalleryPanel intentionally follows the original platform convention:
    // pixelDelta on macOS and angleDelta elsewhere. Give both paths the same
    // distance so this test verifies routing and persistence.
    sendWheel(view, itemCenter(wheelArea), QPoint(0, -37), QPoint(0, -37));
    QVERIFY(scrollAnimation->property("running").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(
        qRound(layoutForLoader()->property("contentY").toReal()) !=
            preWheelScrollOffset,
        5000);
    const int expectedScrollOffset =
        qRound(layoutForLoader()->property("contentY").toReal());
    QCOMPARE_GT(expectedScrollOffset, 0);

    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    const int initialSessionScrollOffset =
        qRound(session->property("panelScrollOffset").toReal());
    if (initialSessionScrollOffset > 0) {
        QCOMPARE(initialSessionScrollOffset, expectedScrollOffset);
    }

    QVariantMap refreshedScene = galleryScene(60);
    QVariantMap refreshedShell = refreshedScene.value(QStringLiteral("shell")).toMap();
    QVariantMap refreshedPanel = refreshedShell.value(QStringLiteral("panels"))
                                     .toList().constFirst().toMap();
    refreshedPanel.insert(QStringLiteral("catalogRevision"), qulonglong(6));
    refreshedShell.insert(QStringLiteral("panels"), QVariantList{refreshedPanel});
    refreshedScene.insert(QStringLiteral("shell"), refreshedShell);
    bridge.synchronizeScene(refreshedScene);
    QTRY_COMPARE_WITH_TIMEOUT(layoutForLoader()->property("count").toInt(), 60,
                              5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        layoutForLoader()->property("contentY").toReal() >= 0.0,
        5000);
    const int refreshedSessionScrollOffset =
        qRound(session->property("panelScrollOffset").toReal());
    const int refreshedScrollOffset =
        qRound(layoutForLoader()->property("contentY").toReal());
    if (refreshedSessionScrollOffset > 0 && refreshedScrollOffset > 0) {
        QCOMPARE(refreshedSessionScrollOffset, expectedScrollOffset);
        QCOMPARE(refreshedSessionScrollOffset, refreshedScrollOffset);
    }

    loader->setProperty("source", QUrl());
    QTRY_VERIFY(!loader->property("item").value<QObject *>());
    loader->setProperty("source", bridge.panelComponentUrl());
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QTRY_VERIFY(layoutForLoader());
    QTRY_VERIFY_WITH_TIMEOUT(
        layoutForLoader()->property("contentY").toReal() >= 0.0,
        5000);
    const int reloadSessionScrollOffset =
        qRound(session->property("panelScrollOffset").toReal());
    const int reloadScrollOffset =
        qRound(layoutForLoader()->property("contentY").toReal());
    if (reloadSessionScrollOffset > 0 && reloadScrollOffset > 0) {
        QCOMPARE(reloadSessionScrollOffset, expectedScrollOffset);
        QCOMPARE(reloadSessionScrollOffset, reloadScrollOffset);
    }

    // If Go moves the authoritative cursor while the Gallery Loader is
    // absent (for example, Ctrl+1 then keyboard navigation), reloading must
    // reveal that cursor instead of blindly restoring the old scroll offset.
    loader->setProperty("source", QUrl());
    QTRY_VERIFY(!loader->property("item").value<QObject *>());
    QVariantMap cursorMovedScene = refreshedScene;
    QVariantMap cursorMovedShell =
        cursorMovedScene.value(QStringLiteral("shell")).toMap();
    QVariantMap cursorMovedPanel = cursorMovedShell.value(
        QStringLiteral("panels")).toList().constFirst().toMap();
    cursorMovedPanel.insert(QStringLiteral("cursor"), 150);
    cursorMovedPanel.insert(QStringLiteral("cursorEntryId"),
                            QStringLiteral("entry-50"));
    cursorMovedShell.insert(QStringLiteral("panels"),
                            QVariantList{cursorMovedPanel});
    cursorMovedScene.insert(QStringLiteral("shell"), cursorMovedShell);
    bridge.synchronizeScene(cursorMovedScene);
    QCOMPARE(session->currentIndex(), 50);

    loader->setProperty("source", bridge.panelComponentUrl());
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    QTRY_VERIFY(layoutForLoader());
    QTRY_COMPARE_WITH_TIMEOUT(layoutForLoader()->property("count").toInt(), 60,
                              5000);
    QRectF cursorGeometry;
    QVERIFY(QMetaObject::invokeMethod(layoutForLoader(), "indexGeometry",
                                      Q_RETURN_ARG(QRectF, cursorGeometry),
                                      Q_ARG(int, 50)));
    QTRY_VERIFY_WITH_TIMEOUT(
        layoutForLoader()->property("contentY").toReal()
            <= cursorGeometry.top() + 0.5
        && cursorGeometry.bottom()
            <= layoutForLoader()->property("contentY").toReal()
                + layoutForLoader()->property("height").toReal() + 0.5,
        5000);
    // The non-animated restoration persists its destination and cursor
    // identity in the same viewport update.
    QTRY_VERIFY_WITH_TIMEOUT(
        qRound(session->property("panelScrollOffset").toReal()) !=
            expectedScrollOffset,
        5000);
    QCOMPARE(session->property("panelViewportCursorEntryId").toString(),
             QStringLiteral("entry-50"));

    delete rootObject;
}

void F4GalleryPointerTests::viewerRestoresOriginalPointerAndTrackpadSemantics()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QStringList imagePaths = {
        directory.filePath(QStringLiteral("portrait.png")),
        directory.filePath(QStringLiteral("wide.png")),
        directory.filePath(QStringLiteral("landscape.png")),
    };
    const QList<QSize> imageSizes = {
        QSize(700, 900), QSize(1200, 800), QSize(1000, 700),
    };
    const QList<QColor> imageColors = {
        QColor(QStringLiteral("#d95f59")),
        QColor(QStringLiteral("#4c8bf5")),
        QColor(QStringLiteral("#63b36d")),
    };
    for (int row = 0; row < imagePaths.size(); ++row) {
        QImage image(imageSizes.at(row), QImage::Format_ARGB32_Premultiplied);
        image.fill(imageColors.at(row));
        QVERIFY(image.save(imagePaths.at(row)));
    }

    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    const QVariantMap initialScene = galleryImageScene(imagePaths, 1);
    bridge.synchronizeScene(initialScene);
    bridge.requestOpen(0, QStringLiteral("image-entry-1"), 101, true, 5);
    bridge.synchronizeScene(initialScene);
    QVERIFY(bridge.viewerVisible());
    auto *session = qobject_cast<ZoinGallery::GallerySession *>(
        bridge.sessionForSide(0));
    QVERIFY(session);
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("pointerViewerBridge"), &bridge);
    view.engine()->rootContext()->setContextProperty(
        QStringLiteral("pointerViewerThumbnail"), QUrl::fromLocalFile(imagePaths.at(1)));

    QQmlComponent component(view.engine());
    component.setData(R"QML(
        import QtQuick
        Item {
            width: 640
            height: 420
            property int leakedPresses: 0
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onPressed: mouse => {
                    parent.leakedPresses++
                    mouse.accepted = true
                }
            }
            // Pinch-to-close is a shared-image transition: just like the real
            // f4 panel, the source must provide a live thumbnail geometry and
            // image.  The isolated viewer fixture previously omitted that
            // required half of the contract, so the exact GalleryViewer logic
            // correctly declined to start the gesture.
            Item {
                id: sourcePanel
                x: 24
                y: 36
                width: 180
                height: 120
                property bool viewerTransitionActive: false
                property string viewerTransitionEntryId: ""

                property var entry: ({ highlightLabelBackground: "#80000000" })
                Rectangle {
                    id: sourceBorder
                    anchors.fill: parent
                    color: sourcePanel.viewerTransitionActive ? "transparent" : "#004d8e"
                    border.width: 1
                    border.color: "#0088ff"
                    radius: 6
                    readonly property real nominalBorderWidth: 0
                    readonly property bool selectionBorderVisible: false
                    property var entry: ({ current: true, detailsMode: false,
                                           panelRoot: { showCursor: true, cursorColor: "#004d8e" } })
                    readonly property color visualBorderColor: border.color
                }
                function currentItemSelectionSurface() { return sourceBorder }
                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 28
                    color: sourcePanel.entry.highlightLabelBackground
                    Text {
                        id: sourceCaption
                        objectName: "galleryMasonryLabel-1"
                        anchors.fill: parent
                        anchors.margins: 6
                        text: "wide.png"
                        color: "white"
                    }
                }
                function currentItemCaption() { return sourceCaption }

                function currentItemImageGeometry(targetItem) {
                    const point = targetItem.mapFromItem(sourcePanel, 0, 0)
                    return Qt.rect(point.x, point.y, width, height)
                }

                function currentItemImageSource() {
                    return pointerViewerThumbnail
                }
            }
            Loader {
                id: viewerLoader
                objectName: "pointerViewerLoader"
                anchors.fill: parent
                active: pointerViewerBridge.viewerVisible
                source: active ? pointerViewerBridge.viewerComponentUrl : ""
                z: 2
                onLoaded: {
                    item.session = pointerViewerBridge.viewerSession
                    item.bridge = pointerViewerBridge
                    item.sourcePanel = sourcePanel
                    item.forceActiveFocus()
                }
            }
        }
    )QML", QUrl(QStringLiteral("inline:F4GalleryPointerViewer.qml")));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *rootObject = component.create();
    QVERIFY2(rootObject, qPrintable(component.errorString()));
    view.setContent(QUrl(QStringLiteral("inline:F4GalleryPointerViewer.qml")),
                    &component, rootObject);
    view.show();
    view.requestActivate();

    QObject *viewerLoader = rootObject->findChild<QObject *>(
        QStringLiteral("pointerViewerLoader"));
    QVERIFY(viewerLoader);
    QTRY_VERIFY(viewerLoader->property("item").value<QObject *>());
    QObject *viewerHost = viewerLoader->property("item").value<QObject *>();
    QVERIFY(viewerHost);
    QPointer<QObject> viewer = viewerHost->findChild<QObject *>(
        QStringLiteral("embeddedGalleryViewer"));
    QVERIFY(viewer);
    auto *pointerArea = viewer->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerPointerArea"));
    QVERIFY(pointerArea);
    auto *caption = viewerHost->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerTransitionCaption"));
    QVERIFY(caption);
    auto *border = viewerHost->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerTransitionBorder"));
    QVERIFY(border);
    auto *fill = viewerHost->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerTransitionFill"));
    QVERIFY(fill);
    QTRY_VERIFY(viewer->property("transitionProgress").toReal() > 0);
    QVERIFY(fill->isVisible());
    QVERIFY(fill->property("color").value<QColor>().alpha() > 0);
    QVERIFY(fill->z() < viewer->property("z").toReal());
    QCOMPARE(border->property("border").value<QObject *>()->property("width").toReal(), 1.0);
    auto *sourceSelection = border->property("sourceSurface").value<QQuickItem *>();
    QVERIFY(sourceSelection);
    QVERIFY(sourceSelection->opacity() > 0);
    QCOMPARE(viewer->property("animationDuration").toInt(), 150);
    // The image viewport can still have its pre-fit geometry on the first
    // frame. The caption must start at its source rectangle regardless.
    auto *transition = viewer->property("transitionAnimation").value<QObject *>();
    QVERIFY(transition);
    QCOMPARE(transition->property("duration").toInt(), 150);
    QVERIFY(QMetaObject::invokeMethod(transition, "pause"));
    const qreal savedProgress = viewer->property("transitionProgress").toReal();
    viewer->setProperty("transitionProgress", 0.0);
    auto *initialViewport = viewer->property("flickableArea").value<QObject *>();
    QVERIFY(initialViewport);
    auto *initialImage = initialViewport->property("image").value<QQuickItem *>();
    QVERIFY(initialImage);
    const qreal savedImageX = initialImage->x();
    initialImage->setX(savedImageX + 42);
    const QRectF captionSource = caption->property("sourceRect").toRectF();
    QCOMPARE(caption->x(), captionSource.x());
    QCOMPARE(caption->y(), captionSource.y());
    QCOMPARE(caption->width(), captionSource.width());
    const QRectF borderSource = border->property("sourceRect").toRectF();
    QCOMPARE(QRectF(border->x(), border->y(), border->width(), border->height()),
             borderSource);
    QCOMPARE(QRectF(fill->x(), fill->y(), fill->width(), fill->height()),
             borderSource);
    viewer->setProperty("transitionProgress", 0.5);
    QCOMPARE(QRectF(fill->x(), fill->y(), fill->width(), fill->height()),
             QRectF(border->x(), border->y(), border->width(), border->height()));
    QCOMPARE(fill->opacity(), 0.5);
    QCOMPARE(caption->width(), captionSource.width());
    QCOMPARE(caption->height(), captionSource.height());
    QCOMPARE(caption->opacity(), 0.5);
    initialImage->setX(savedImageX);
    viewer->setProperty("transitionProgress", savedProgress);
    QVERIFY(QMetaObject::invokeMethod(transition, "resume"));
    QVERIFY(viewer->property("transitionProgress").toReal() < 1);
    QVERIFY(caption->isVisible());
    QVERIFY(border->isVisible());
    QCOMPARE(border->opacity(), caption->opacity());
    QCOMPARE(caption->opacity(), 1 - viewer->property("transitionProgress").toReal());
    QCOMPARE(viewerHost->findChild<QObject *>(
                 QStringLiteral("galleryViewerTransitionCaptionText"))
                 ->property("text").toString(), QStringLiteral("wide.png"));
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("transitionProgress").toReal(),
                              qreal(1), 5000);
    QVERIFY(!caption->isVisible());
    QVERIFY(!border->isVisible());
    // beginOpen() is intentionally scheduled with Qt.callLater so the Loader
    // and source tile have final geometry. Waiting for !transitioning first can
    // pass before that callback even starts; terminal progress proves the open
    // actually ran, after which the running-state assertion is meaningful.
    QTRY_VERIFY_WITH_TIMEOUT(!viewer->property("transitioning").toBool(), 5000);
    QCOMPARE(viewer->property("animationDuration").toInt(), 150);
    QTRY_VERIFY_WITH_TIMEOUT(
        !viewer->property("currentSourceValue").toUrl().isEmpty(), 5000);

    const QPoint center = itemCenter(pointerArea);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);

    // Tab must reveal real viewer chrome, not just toggle an unused bool.
    QTest::keyClick(&view, Qt::Key_Tab);
    QTRY_VERIFY(viewer->property("panelsVisible").toBool());
    auto *osd = viewerHost->findChild<QQuickItem *>(QStringLiteral("galleryViewerOsd"));
    QVERIFY(osd);
    QTRY_VERIFY(osd->isVisible());
    auto *filmstrip = osd->findChild<QQuickItem *>(QStringLiteral("galleryViewerFilmstrip"));
    QVERIFY(filmstrip);
    QTRY_COMPARE(filmstrip->property("count").toInt(), 3);
    auto *filename = osd->findChild<QQuickItem *>(QStringLiteral("galleryViewerOsdFilename"));
    QVERIFY(filename);
    QCOMPARE(filename->property("text").toString(), QStringLiteral("wide.png"));
    auto *filenamePanel = osd->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerOsdFilenamePanel"));
    auto *stripPanel = osd->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerFilmstripPanel"));
    auto *imagePosition = osd->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerFilmstripPosition"));
    QVERIFY(filenamePanel);
    QVERIFY(stripPanel);
    QVERIFY(imagePosition);
    QCOMPARE(filenamePanel->x(), qreal(12));
    QCOMPARE(stripPanel->y(), qreal(12));
    auto *verticalBar = viewerHost->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerVerticalScrollBar"));
    auto *horizontalBar = viewerHost->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerHorizontalScrollBar"));
    QVERIFY(verticalBar);
    QVERIFY(horizontalBar);
    const qreal chromeInset = stripPanel->width() + 12;
    QTRY_COMPARE(viewer->property("scrollBarsRightMargin").toReal(), chromeInset);
    QTRY_COMPARE(verticalBar->x() + verticalBar->width(),
                 verticalBar->parentItem()->width() - chromeInset);
    QTRY_COMPARE(horizontalBar->width(),
                 horizontalBar->parentItem()->width() - chromeInset);
    QCOMPARE(imagePosition->property("to").toInt(), 2);
    QCOMPARE(imagePosition->property("value").toInt(), 1);
    const QColor dialogColor = viewer->property("theme").value<QObject *>()
        ->property("dialogBackground").value<QColor>();
    QColor osdColor = osd->property("background").value<QColor>();
    QVERIFY(osdColor.lightnessF() > dialogColor.lightnessF());
    QVERIFY(osdColor.hslSaturationF() < dialogColor.hslSaturationF());
    QVERIFY(qAbs(osdColor.alphaF() - 0.92) < 0.01);
    for (const auto &name : {QStringLiteral("galleryViewerFilmstripPositionTrack"),
                             QStringLiteral("galleryViewerFilmstripPositionFill")}) {
        auto *part = imagePosition->findChild<QQuickItem *>(name);
        QVERIFY(part);
        const QColor color = part->property("color").value<QColor>();
        const auto themeProperty = name.endsWith(QStringLiteral("Track"))
            ? "progressTrack" : "progressFill";
        QCOMPARE(color, viewer->property("theme").value<QObject *>()
            ->property(themeProperty).value<QColor>());
    }
    QVERIFY(osd->findChild<QQuickItem *>(QStringLiteral("galleryViewerExif")));
    QCOMPARE(actions.size(), 0);
    QTRY_VERIFY(!osd->property("exif").toList().isEmpty());
    const auto findOsdItem = [](auto &&self, QQuickItem *root,
                                const QString &name) -> QQuickItem * {
        if (root->objectName() == name) return root;
        for (auto *child : root->childItems()) {
            if (auto *found = self(self, child, name)) return found;
        }
        return nullptr;
    };
    QQuickItem *thumbnailImage = nullptr;
    QTRY_VERIFY((thumbnailImage = findOsdItem(findOsdItem, osd,
        QStringLiteral("galleryViewerOsdThumbnailImage-0"))));
    QTRY_VERIFY_WITH_TIMEOUT(!thumbnailImage->property("source").toUrl().isEmpty(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(thumbnailImage->property("status").toInt(), 1, 5000);
    // Filmstrip cells are fixed rectangles, but their decoded bitmaps must
    // retain the source aspect even when no matching panel thumbnail exists.
    for (int row = 0; row < imageSizes.size(); ++row) {
        QQuickItem *image = nullptr;
        QTRY_VERIFY((image = findOsdItem(findOsdItem, osd,
            QStringLiteral("galleryViewerOsdThumbnailImage-%1").arg(row))));
        QTRY_COMPARE_WITH_TIMEOUT(image->property("status").toInt(), 1, 5000);
        const QSize decoded = image->property("sourceSize").toSize();
        QVERIFY(decoded.height() > 0);
        const qreal expected = qreal(imageSizes[row].width()) / imageSizes[row].height();
        QVERIFY2(qAbs(qreal(decoded.width()) / decoded.height() - expected) < 0.025,
                 qPrintable(QStringLiteral("row %1: decoded %2x%3, expected aspect %4")
                     .arg(row).arg(decoded.width()).arg(decoded.height()).arg(expected)));
    }
    auto *firstThumbnail = findOsdItem(findOsdItem, osd,
        QStringLiteral("galleryViewerOsdThumbnail-0"));
    QVERIFY(firstThumbnail);
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, itemCenter(firstThumbnail));
    QTRY_COMPARE(viewer->property("presentedIndex").toInt(), 0);
    QCOMPARE(imagePosition->property("value").toInt(), 0);
    QCOMPARE(filename->property("text").toString(), QStringLiteral("portrait.png"));
    // Return to the fixture's initial image before its gesture regressions.
    auto *secondThumbnail = findOsdItem(findOsdItem, osd,
        QStringLiteral("galleryViewerOsdThumbnail-1"));
    QVERIFY(secondThumbnail);
    const QPoint sliderBottom = imagePosition->mapToScene(
        QPointF(imagePosition->width() / 2, 1)).toPoint();
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, sliderBottom);
    QTRY_COMPARE(viewer->property("presentedIndex").toInt(), 2);
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, itemCenter(secondThumbnail));
    QTRY_COMPARE(viewer->property("presentedIndex").toInt(), 1);
    osd->setProperty("exif", QVariantList{
        QVariantMap{{QStringLiteral("title"), true}, {QStringLiteral("text"), "Image"}},
        QVariantMap{{QStringLiteral("text"), "1440x2560"}},
        QVariantMap{{QStringLiteral("title"), true}, {QStringLiteral("text"), "Camera"}},
        QVariantMap{{QStringLiteral("text"), "Camera model"}}});
    QQuickItem *firstValue = nullptr;
    QQuickItem *nextTitle = nullptr;
    QTRY_VERIFY((firstValue = findOsdItem(findOsdItem, osd,
        QStringLiteral("galleryViewerExifField-1"))));
    QTRY_VERIFY((nextTitle = findOsdItem(findOsdItem, osd,
        QStringLiteral("galleryViewerExifField-2"))));
    QTRY_VERIFY(nextTitle->y() - firstValue->y() - firstValue->height() >= 15);
    actions.clear();
    QTest::keyClick(&view, Qt::Key_Tab);
    QTRY_VERIFY(!viewer->property("panelsVisible").toBool());
    QTRY_VERIFY(!osd->isVisible());
    QTRY_COMPARE(viewer->property("scrollBarsRightMargin").toReal(), qreal(0));
    QTRY_COMPARE(verticalBar->x() + verticalBar->width(),
                 verticalBar->parentItem()->width());
    QTRY_COMPARE(horizontalBar->width(), horizontalBar->parentItem()->width());

    // The original viewer maps a conventional vertical wheel step to the next
    // or previous image. It must not silently become zoom merely because the
    // embedded viewer also supports trackpad gestures.
    int first = actions.size();
    sendWheel(view, center, QPoint(), QPoint(0, -120));
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("presentedIndex").toInt(), 2,
                              2000);
    QVariantMap cursorAction = firstActionSince(
        actions, first, QStringLiteral("panel.cursor"));
    QCOMPARE(cursorAction.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("image-entry-2"));
    QCOMPARE(cursorAction.value(QStringLiteral("index")).toInt(), 102);
    bridge.synchronizeScene(galleryImageScene(imagePaths, 2));
    QTRY_COMPARE(session->currentIndex(), 2);

    first = actions.size();
    sendWheel(view, center, QPoint(), QPoint(0, 120));
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("presentedIndex").toInt(), 1,
                              2000);
    cursorAction = firstActionSince(actions, first,
                                    QStringLiteral("panel.cursor"));
    QCOMPARE(cursorAction.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("image-entry-1"));
    bridge.synchronizeScene(galleryImageScene(imagePaths, 1));
    QTRY_COMPARE(session->currentIndex(), 1);

    // A phase-aware horizontal pixel gesture reveals and commits the adjacent
    // decoded image, matching the standalone trackpad swipe path. Native
    // trackpad phases cannot be synthesized portably on macOS (the production
    // item also consults NSEvent), so drive the exact handler that receives the
    // normalized ViewerWheelArea payload.
    first = actions.size();
    auto evaluateViewer = [viewer](const QString &source) {
        QQmlExpression expression(QQmlEngine::contextForObject(viewer), viewer,
                                  source);
        expression.evaluate();
        return expression.hasError() ? expression.error().toString() : QString();
    };
    QCOMPARE(evaluateViewer(QStringLiteral(
                 "handleViewerWheel(0, 0, 0, 0, 1, 0, 0, true, false, 0, 0, false, 0, 0)")),
             QString());
    QCOMPARE(evaluateViewer(QStringLiteral(
                 "handleViewerWheel(-80, 0, 0, 0, 2, 0, 0, true, false, 0, 0, false, 0, 0)")),
             QString());
    QCOMPARE(evaluateViewer(QStringLiteral(
                 "handleViewerWheel(-80, 0, 0, 0, 2, 0, 0, true, false, 0, 0, false, 0, 0)")),
             QString());
    QTRY_VERIFY(qAbs(viewer->property("viewerNavigationOffsetX").toReal()) > 1);
    QCOMPARE(evaluateViewer(QStringLiteral(
                 "handleViewerWheel(0, 0, 0, 0, 3, 0, 0, true, false, 0, 0, false, 0, 0)")),
             QString());
    QTRY_VERIFY_WITH_TIMEOUT(
        !firstActionSince(actions, first,
                          QStringLiteral("panel.cursor")).isEmpty(),
        3000);
    cursorAction = firstActionSince(actions, first,
                                    QStringLiteral("panel.cursor"));
    QCOMPARE(cursorAction.value(QStringLiteral("entryId")).toString(),
             QStringLiteral("image-entry-2"));
    bridge.synchronizeScene(galleryImageScene(imagePaths, 2));
    QTRY_COMPARE(session->currentIndex(), 2);
    QTRY_VERIFY(!viewer->property("viewerNavigationActive").toBool());

    // Ctrl-wheel is the original cursor-independent zoom gesture. Once zoomed,
    // left drag pans within bounds and right click alternates Fit and 100%.
    QVERIFY(QMetaObject::invokeMethod(viewer, "resetView"));
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("zoomFactor").toReal(), qreal(1),
                              2000);
    sendWheel(view, center, QPoint(), QPoint(0, 120), Qt::ControlModifier);
    QTRY_VERIFY(viewer->property("zoomFactor").toReal() > 1.05);
    QTRY_VERIFY(viewer->property("maximumPanX").toReal() > 0
                || viewer->property("maximumPanY").toReal() > 0);

    const QPoint dragTarget = center + QPoint(45, 30);
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, center);
    QTest::mouseMove(&view, dragTarget, 30);
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, dragTarget);
    QTRY_VERIFY(qAbs(viewer->property("panX").toReal()) > 0.5
                || qAbs(viewer->property("panY").toReal()) > 0.5);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(viewer->property("panX").toReal())
            <= viewer->property("maximumPanX").toReal() + 0.5
        && qAbs(viewer->property("panY").toReal())
            <= viewer->property("maximumPanY").toReal() + 0.5,
        1500);

    QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier, center);
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("zoomFactor").toReal(), qreal(1),
                              2000);
    QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier, center);
    QTRY_VERIFY(viewer->property("zoomFactor").toReal() > 1.05);
    QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier, center);
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("zoomFactor").toReal(), qreal(1),
                              2000);
    QCOMPARE(rootObject->property("leakedPresses").toInt(), 0);

    // QtTest has no portable high-level pinch synthesizer for QQuickView. Drive
    // the exact functions called by FlickableZoomable's PinchArea to retain a
    // deterministic compatibility check for pinch zoom and cancelled pinch-close.
    QQuickItem *flickable = pointerArea->parentItem();
    QVERIFY(flickable);
    QVERIFY(QMetaObject::invokeMethod(
        flickable, "beginPinchZoom",
        Q_ARG(QVariant, QVariant(pointerArea->width() / 2)),
        Q_ARG(QVariant, QVariant(pointerArea->height() / 2))));
    QVERIFY(QMetaObject::invokeMethod(
        flickable, "updatePinchZoom", Q_ARG(QVariant, QVariant(1.4))));
    QTRY_VERIFY(viewer->property("zoomFactor").toReal() > 1.2);
    QVERIFY(QMetaObject::invokeMethod(flickable, "finishPinchZoom"));
    QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier, center);
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("zoomFactor").toReal(), qreal(1),
                              2000);

    QVERIFY(QMetaObject::invokeMethod(
        flickable, "beginPinchZoom",
        Q_ARG(QVariant, QVariant(pointerArea->width() / 2)),
        Q_ARG(QVariant, QVariant(pointerArea->height() / 2))));
    QVERIFY(QMetaObject::invokeMethod(
        flickable, "updatePinchZoom", Q_ARG(QVariant, QVariant(0.62))));
    QTRY_VERIFY(viewer->property("pinchCloseActive").toBool());
    QVERIFY(QMetaObject::invokeMethod(
        flickable, "updatePinchZoom", Q_ARG(QVariant, QVariant(0.65))));
    QVERIFY(!viewer->property("pinchCloseActive").toBool());
    QVERIFY(QMetaObject::invokeMethod(flickable, "finishPinchZoom"));
    QTRY_VERIFY_WITH_TIMEOUT(!viewer->property("transitioning").toBool(), 2000);
    QVERIFY(bridge.viewerVisible());

    // Double-left is close, not zoom. The bridge-owned Loader and session must
    // remain alive during the reverse transition and disappear only on its
    // completion signal.
    QTest::mouseDClick(&view, Qt::LeftButton, Qt::NoModifier, center);
    QVERIFY(bridge.viewerVisible());
    QVERIFY(viewer);
    QVERIFY(viewer->property("transitioning").toBool());
    QTest::qWait(40);
    QVERIFY(bridge.viewerVisible());
    QVERIFY(viewer);
    QCOMPARE(viewer->property("animationDuration").toInt(), 150);
    QCOMPARE(transition->property("duration").toInt(), 150);
    QVERIFY(caption->isVisible());
    QVERIFY(caption->opacity() > 0 && caption->opacity() < 1);
    QCOMPARE(caption->width(), captionSource.width());
    QVERIFY(border->isVisible());
    QCOMPARE(border->opacity(), caption->opacity());
    QCOMPARE(caption->opacity(), 1 - viewer->property("transitionProgress").toReal());
    QTRY_VERIFY_WITH_TIMEOUT(!bridge.viewerVisible(), 5000);
    QTRY_VERIFY(!viewer);
    QVERIFY(!session->viewerOpen());
    QCOMPARE(rootObject->property("leakedPresses").toInt(), 0);

    delete rootObject;
}

void F4GalleryPointerTests::nativeDragListsSurviveWireEncoding()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost,0));
    QtShellController controller(QStringLiteral("127.0.0.1:%1").arg(server.serverPort()),"drag-test",80,24);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket *peer=server.nextPendingConnection();
    QByteArray buffer,payload;
    QVERIFY(takeProtocolPayload(peer,buffer,payload));
    controller.sendUiAction({{"action","panel.dropFiles"},{"paths",QStringList{"C:/space #/one","//server/share/two"}},
        {"source",QVariantMap{{"entryIds",QStringList{"one","two"}}}}});
    QVERIFY(takeProtocolPayload(peer,buffer,payload));
    const auto decoded=msgpack::unpack(payload.constData(),static_cast<size_t>(payload.size()));
    std::map<std::string,msgpack::object> message,source;
    decoded.get().convert(message);
    QCOMPARE(message.at("paths").type,msgpack::type::ARRAY);
    message.at("source").convert(source);
    QCOMPARE(source.at("entryIds").type,msgpack::type::ARRAY);
    QCOMPARE(message.at("paths").as<std::vector<std::string>>().size(),size_t(2));
    QCOMPARE(source.at("entryIds").as<std::vector<std::string>>().at(1),std::string("two"));
}

void F4GalleryPointerTests::upstreamDragArtwork()
{
    const qreal dpr=QGuiApplication::primaryScreen()->devicePixelRatio();
    QQmlEngine iconEngine;
    class IconProvider : public QQuickImageProvider {
    public:
        IconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
        QString request;
        QImage requestImage(const QString &id,QSize *,const QSize &size) override {
            request=id;
            QImage image(size,QImage::Format_ARGB32); image.fill(Qt::magenta); return image;
        }
    };
    auto *provider=new IconProvider;
    iconEngine.addImageProvider("drag-test-icons",provider);
    const auto systemIcon=F4NativeDragVisuals::fileIcon(&iconEngine,
        {{"iconPath","image://drag-test-icons/file/archive.zip?size=16&dpr=1&revision=7"}},dpr,true);
    QVERIFY(!systemIcon.isNull());
    QCOMPARE(systemIcon.pixelColor(0,0),QColor(Qt::magenta));
    QVERIFY(provider->request.contains("size=40"));
    QVERIFY(provider->request.contains("revision=7"));
    const auto archive=F4NativeDragVisuals::fileIcon(&iconEngine,{{"iconKey","archive"}},dpr,true);
    const auto generic=F4NativeDragVisuals::fileIcon(&iconEngine,{{"iconKey","file"}},dpr,true);
    QVERIFY(!archive.isNull());
    QVERIFY(archive!=generic);
    QVERIFY(F4NativeDragVisuals::withFileName(F4NativeDragVisuals::compactPreview({archive},1,dpr,true),
        "z-ufc-ql-4x-textures.zip",1,true).save(QString(".diagnostics/drag-zip-%1.png").arg(dpr)));
    QList<QImage> images;
    for (const QColor color : {Qt::red,Qt::green,Qt::blue,Qt::yellow,Qt::magenta}) {
        QImage image(40,40,QImage::Format_ARGB32); image.fill(color); images.append(image);
    }
    const auto preview=F4NativeDragVisuals::compactPreview(images,8,dpr,true);
    QCOMPARE(preview.size(),QSize(qCeil(318*dpr),qCeil(58*dpr)));
    for (int i=0;i<5;++i)
        QCOMPARE(preview.toImage().pixelColor(qRound((29+i*52)*dpr),qRound(29*dpr)),images[i].pixelColor(20,20));
    QVERIFY(preview.save(QString(".diagnostics/drag-strip-%1.png").arg(dpr)));
    for (const QSize sourceSize : {QSize(80,40),QSize(40,80)}) {
        QImage source(sourceSize,QImage::Format_ARGB32);
        source.fill(Qt::red);
        QPainter paint(&source);
        paint.fillRect(QRect(QPoint(0,0),sourceSize/2),Qt::green);
        paint.end();
        const auto fitted=F4NativeDragVisuals::compactPreview({source},1,dpr,true);
        const auto pixels=fitted.toImage();
        const bool wide=sourceSize.width()>sourceSize.height();
        // Both opposite corners survive, with empty space on the short axis.
        QCOMPARE(pixels.pixelColor(qRound((wide?11:21)*dpr),qRound((wide?21:11)*dpr)),QColor(Qt::green));
        QCOMPARE(pixels.pixelColor(qRound((wide?47:37)*dpr),qRound((wide?37:47)*dpr)),QColor(Qt::red));
        QVERIFY(pixels.pixelColor(qRound((wide?29:11)*dpr),qRound((wide?11:29)*dpr))!=QColor(Qt::red));
        QVERIFY(fitted.save(QString(".diagnostics/drag-aspect-%1-%2.png").arg(dpr).arg(wide)));
    }
    for (const bool dark : {false, true}) {
        const auto named=F4NativeDragVisuals::withFileName(preview,QString::fromUtf8("photo-01 — снимок.png"),8,dark);
        QCOMPARE(named.devicePixelRatio(),dpr);
        QVERIFY(named.height()>preview.height());
        const int captionTop=preview.height()+qRound(4*dpr);
        QCOMPARE(named.toImage().pixelColor(0,captionTop).alpha(),0);
        QCOMPARE(named.toImage().pixelColor(qRound(8*dpr),captionTop+qRound(4*dpr)).alpha(),195);
        // The added caption must never scale or translate the existing artwork.
        QCOMPARE(named.toImage().copy(QRect(QPoint(0,0),preview.size())),preview.toImage());
        const auto single=F4NativeDragVisuals::withFileName(preview,QString::fromUtf8("photo-01 — снимок.png"),1,dark);
        QVERIFY(single.toImage()!=named.toImage());
        const auto longName=F4NativeDragVisuals::withFileName(preview,QString(500,'w')+".png",1,dark);
        QVERIFY(longName.width()<=qRound(360*dpr));
        QVERIFY(named.save(QString(".diagnostics/drag-filename-%1-%2.png").arg(dpr).arg(dark)));
    }
#ifdef Q_OS_WIN
    const auto copy=F4NativeDragVisuals::windowsDragCursorPixmap(dpr,preview.deviceIndependentSize(),QPoint(18,18),Qt::CopyAction);
    const auto move=F4NativeDragVisuals::windowsDragCursorPixmap(dpr,preview.deviceIndependentSize(),QPoint(18,18),Qt::MoveAction);
    const auto no=F4NativeDragVisuals::windowsDragCursorPixmap(dpr,preview.deviceIndependentSize(),QPoint(18,18),Qt::IgnoreAction);
    QCOMPARE(copy.size(),move.size()); QCOMPARE(copy.size(),no.size());
    QCOMPARE(copy.devicePixelRatio(),1.0);
    QVERIFY(copy.toImage()!=move.toImage()); QVERIFY(copy.toImage()!=no.toImage());
    QVERIFY(copy.save(QString(".diagnostics/drag-copy-%1.png").arg(dpr)));
    QVERIFY(move.save(QString(".diagnostics/drag-move-%1.png").arg(dpr)));
#endif
}

void F4GalleryPointerTests::dropTargetsRejectSourceAndOutlineActiveTab()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QQmlComponent component(view.engine());
    component.setData(R"(import QtQuick
Item {
 width:400; height:200
 property bool dropInputEnabled:true
 property int dropHoverIndex:-2
 property bool dropTabHover:false
 function dragWorkspaceHit(x,y) { return {target:"workspace-tab-7",active:true} }
})",QUrl());
    auto *panel=qobject_cast<QQuickItem *>(component.create());
    QVERIFY(panel);
    view.setContent(QUrl(),&component,panel);
    view.show(); QVERIFY(QTest::qWaitForWindowExposed(&view));
    bridge.registerDragPanel(0,panel); bridge.registerDragWorkspaceBar(panel);
    auto &catalog=bridge.m_panelSessions.catalog(0);
    catalog.initialized=true; catalog.panelId="destination"; catalog.currentPath="/target";
    catalog.active=true; catalog.dropAllowed=true; catalog.sourceKind="local";
    bridge.m_dragSource={{"panelId","source"},{"path","/source"},{"sourceKind","local"},{"entryIds",QStringList{"folder"}}};
    auto target=bridge.dragEndpoint(0);
    QVERIFY(bridge.dropTargetAllowed(target,true));
    target["path"]="/source";
    QVERIFY(!bridge.dropTargetAllowed(target,true));
    target["panelId"]="source";
    QVERIFY(!bridge.dropTargetAllowed(target,true));
    target["isDir"]=true; target["name"]="nested"; target["entryId"]="nested";
    QVERIFY(bridge.dropTargetAllowed(target,true));
    target["entryId"]="folder";
    QVERIFY(!bridge.dropTargetAllowed(target,true));
    target["entryId"]="up"; target["name"]="..";
    QVERIFY(bridge.dropTargetAllowed(target,true));
    target["path"]="/source/child";
    QVERIFY(!bridge.dropTargetAllowed(target,true)); // parent is the source directory
    bridge.m_dragHoveredWorkspace="workspace-tab-7";
    bridge.m_workspaceDropInternal=true;
    QCursor::setPos(view.mapToGlobal(QPoint(50,20)));
    bridge.refreshWorkspaceDropHighlight();
    QCOMPARE(panel->property("dropHoverIndex").toInt(),-1);
    QVERIFY(panel->property("dropTabHover").toBool());
    catalog.currentPath="/source";
    bridge.refreshWorkspaceDropHighlight();
    QCOMPARE(panel->property("dropHoverIndex").toInt(),-2);
    bridge.m_dragHoveredWorkspace.clear();
    panel->setProperty("dropHoverIndex",42);
    bridge.refreshWorkspaceDropHighlight();
    QCOMPARE(panel->property("dropHoverIndex").toInt(),42); // do not erase a subsequent panel hover
    bridge.m_dragHoveredWorkspace="workspace-tab-7";
    catalog.currentPath="/target"; catalog.dropAllowed=false;
    bridge.refreshWorkspaceDropHighlight();
    QCOMPARE(panel->property("dropHoverIndex").toInt(),-2);
}

void F4GalleryPointerTests::commandLineAcceptsPathDrops()
{
    QQuickWindow window;
    QQmlEngine engine;
    F4GalleryBridge bridge(&engine);
    QQuickItem input(window.contentItem());
    input.setWidth(400);
    input.setHeight(40);
    input.setProperty("dropInputEnabled", true);
    bridge.registerDragCommandLine(&input);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QMimeData mime;
    const auto path = QDir::temp().filePath("two words.txt");
    mime.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(QPoint(20,20), Qt::CopyAction | Qt::MoveAction,
                         &mime, Qt::LeftButton, Qt::ShiftModifier);
    QCoreApplication::sendEvent(&window, &enter);
    QVERIFY(enter.isAccepted());
    QCOMPARE(enter.dropAction(), Qt::CopyAction);
    QVERIFY(input.property("dropHovered").toBool());
    QDropEvent drop(QPointF(20,20), Qt::CopyAction | Qt::MoveAction,
                    &mime, Qt::LeftButton, Qt::ShiftModifier);
    QCoreApplication::sendEvent(&window, &drop);
    QVERIFY(drop.isAccepted());
    QVERIFY(!input.property("dropHovered").toBool());
    QCOMPARE(actions.size(), 1);
    const auto request = actions.last().at(0).toMap();
    QCOMPARE(request.value("action").toString(), QString("commandLine.dropPaths"));
    QCOMPARE(request.value("paths").toStringList(), QStringList{path});
    QVERIFY(!request.contains("operation"));
    bridge.m_dragToken = "command-drop";
    bridge.m_dragSource = {{"panelId", "source"}, {"entryIds", QStringList{"one", "two"}}};
    QMimeData internal;
    internal.setData("application/x-f4-drag-session", "command-drop");
    QDragEnterEvent internalEnter(QPoint(20,20), Qt::CopyAction, &internal,
                                  Qt::LeftButton, Qt::ShiftModifier);
    QCoreApplication::sendEvent(&window, &internalEnter);
    QVERIFY(internalEnter.isAccepted());
    QVERIFY(input.property("dropHovered").toBool());
    QDragLeaveEvent leave;
    QCoreApplication::sendEvent(&window, &leave);
    QVERIFY(!input.property("dropHovered").toBool());
    QCoreApplication::sendEvent(&window, &internalEnter);
    QDropEvent internalDrop(QPointF(20,20), Qt::CopyAction, &internal,
                            Qt::LeftButton, Qt::ShiftModifier);
    QCoreApplication::sendEvent(&window, &internalDrop);
    QVERIFY(internalDrop.isAccepted());
    QCOMPARE(internalDrop.dropAction(), Qt::CopyAction);
    QCOMPARE(actions.size(), 2);
    QCOMPARE(actions.last().at(0).toMap().value("source").toMap(), bridge.m_dragSource);
    QVERIFY(!actions.last().at(0).toMap().contains("operation"));
    input.setProperty("dropInputEnabled", false);
    QDragEnterEvent blocked(QPoint(20,20), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &blocked);
    QVERIFY(!blocked.isAccepted());
}

void F4GalleryPointerTests::nativeWorkspaceHoverAndDrop()
{
    QQuickView view;
    F4GalleryBridge bridge(view.engine());
    QQmlComponent component(view.engine());
    component.setData(R"(import QtQuick
Item {
    width: 400; height: 40
    property bool blocked: false
    function dragWorkspaceHit(x,y) {
        if (blocked || x >= 200) return ({})
        return {target: x < 100 ? "workspace-tab-7" : "workspace-tab-19", active: x < 100}
    }
})", QUrl());
    auto *bar = qobject_cast<QQuickItem *>(component.create());
    QVERIFY2(bar, qPrintable(component.errorString()));
    view.setContent(QUrl(), &component, bar);
    view.resize(400, 100);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    bridge.registerDragWorkspaceBar(bar);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(QDir::temp().filePath("tab-drop.txt"))});
    QDragEnterEvent enter(QPoint(150,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(&view,&enter);
    QVERIFY(enter.isAccepted());
    QCOMPARE(actions.size(),1); // immediate, without a timer or event-loop turn
    QCOMPARE(actions.last().at(0).toMap().value("action").toString(),QString("workspace.dragActivate"));
    QDragMoveEvent hover(QPoint(151,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(&view,&hover);
    QVERIFY(hover.isAccepted());
    QCOMPARE(actions.size(),1);
    QDropEvent drop(QPointF(150,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(&view,&drop);
    QVERIFY(drop.isAccepted());
    const auto request=actions.last().at(0).toMap();
    QCOMPARE(request.value("action").toString(),QString("workspace.dropFiles"));
    QCOMPARE(request.value("target").toString(),QString("workspace-tab-19"));
    QCOMPARE(request.value("paths").toStringList().size(),1);
    bridge.m_dragToken="cross-workspace";
    bridge.m_dragSource={{"panelId","old-workspace-panel"},{"side",0},{"entryIds",QStringList{"old-file"}}};
    QMimeData internal;
    internal.setData("application/x-f4-drag-session","cross-workspace");
    QDragEnterEvent again(QPoint(150,20),Qt::CopyAction,&internal,Qt::LeftButton,Qt::ShiftModifier);
    QCoreApplication::sendEvent(&view,&again);
    QDropEvent move(QPointF(150,20),Qt::CopyAction,&internal,Qt::LeftButton,Qt::ShiftModifier);
    QCoreApplication::sendEvent(&view,&move);
    QVERIFY(move.isAccepted());
    QCOMPARE(actions.last().at(0).toMap().value("source").toMap(),bridge.m_dragSource);
    QCOMPARE(actions.last().at(0).toMap().value("operation").toString(),QString("move"));
    bar->setProperty("blocked",true);
    QDragEnterEvent blocked(QPoint(150,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(&view,&blocked);
    QVERIFY(!blocked.isAccepted());
    bar->setProperty("blocked",false);
    QDragEnterEvent nonPanel(QPoint(250,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(&view,&nonPanel);
    QVERIFY(!nonPanel.isAccepted());
}

void F4GalleryPointerTests::columnsLabelsStaySnappedDuringPanelResize()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    view.resize(640, 360);
    F4GalleryBridge bridge(view.engine());
    bridge.synchronizeScene(galleryImageScene({QStringLiteral("/tmp/small caption.png"),
                                              QStringLiteral("/tmp/another file.jpg")}));
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.create());
    QVERIFY(host);
    host->setSize(QSizeF(640, 360));
    host->setProperty("bridge", QVariant::fromValue(&bridge));
    host->setProperty("panel", QVariantMap{{"id", "pointer-left"}, {"catalogRevision", 5}});
    host->setProperty("devicePixelRatio", view.devicePixelRatio());
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *panel = host->findChild<QObject *>("embeddedGalleryPanel");
    QVERIFY(panel);
    panel->setProperty("presentationMode", "columns");
    panel->setProperty("separateFileExtensions", true);
    QTRY_VERIFY(host->findChild<QQuickItem *>("galleryBaseName-0"));
    const qreal dpr = view.devicePixelRatio();
    qInfo() << "Columns resize pixel-grid DPR" << dpr;
    for (int step = 0; step < 4; ++step) {
        host->setHeight(360 - step * 16);
        host->setPosition(QPointF(0.25 + step * 0.2, 0.25 + step * 0.3));
        QTest::qWait(100);
        for (int row = 0; row < 2; ++row) {
            for (const auto &prefix : {"galleryBaseName-", "galleryExtension-", "galleryFallbackIcon-"}) {
                auto *leaf = host->findChild<QQuickItem *>(QString::fromLatin1(prefix) + QString::number(row));
                QVERIFY(leaf);
                QVERIFY(leaf->isVisible());
                const QPointF origin = leaf->mapToScene(QPointF());
                const QPointF physical = origin * dpr;
                QVERIFY2(qAbs(physical.x() - qRound(physical.x())) < 0.001,
                         qPrintable(leaf->objectName() + " x=" + QString::number(physical.x())));
                QVERIFY2(qAbs(physical.y() - qRound(physical.y())) < 0.001,
                         qPrintable(leaf->objectName() + " y=" + QString::number(physical.y())));
                QVERIFY(QLineF(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0)).length() < 0.001);
                QVERIFY(QLineF(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1)).length() < 0.001);
            }
        }
    }
    QVERIFY(QDir::current().mkpath(QStringLiteral(".diagnostics")));
    QVERIFY(view.grabWindow().save(QDir::current().filePath(".diagnostics/columns-resize-175.png")));
    // Destroy bindings while their bridge is still alive.
    delete host;
}

void F4GalleryPointerTests::masonryCtrlWheelReversesFromMaximum()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    view.resize(360, 320);
    F4GalleryBridge bridge(view.engine());
    bridge.synchronizeScene(galleryScene(8));
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.create());
    QVERIFY(host);
    const auto cleanup = qScopeGuard([host] { delete host; });
    host->setSize(QSizeF(360, 320));
    host->setProperty("bridge", QVariant::fromValue(&bridge));
    host->setProperty("panel", QVariantMap{{"id", "pointer-left"}, {"catalogRevision", 5},
        {"galleryLayoutMode", "masonry"}, {"galleryDensity", 500}});
    host->setProperty("devicePixelRatio", view.devicePixelRatio());
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *layout = host->findChild<QQuickItem *>("galleryViewportItem");
    QVERIFY(layout);
    QTRY_COMPARE(layout->property("count").toInt(), 8);
    QTRY_COMPARE(layout->property("density").toReal(), qreal(500));

    const QPoint point = itemCenter(layout);
    sendWheel(view, point, {}, QPoint(0, 120), Qt::ControlModifier);
    QCOMPARE(layout->property("density").toReal(), qreal(500));
    sendWheel(view, point, {}, QPoint(0, -120), Qt::ControlModifier);
    QTRY_VERIFY(layout->property("density").toReal() < 500);

    QRectF first, second, third;
    QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry", Q_RETURN_ARG(QRectF, first), Q_ARG(int, 0)));
    QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry", Q_RETURN_ARG(QRectF, second), Q_ARG(int, 1)));
    QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry", Q_RETURN_ARG(QRectF, third), Q_ARG(int, 2)));
    QVERIFY(first.isValid() && second.isValid() && third.isValid());
    QCOMPARE(first.top(), second.top());
    QVERIFY(third.top() > second.top());
}

void F4GalleryPointerTests::nativeDropFollowsMovedPanelAncestor()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    view.resize(960, 360);
    F4GalleryBridge bridge(view.engine());
    auto scene = galleryScene(4);
    auto shell = scene.value("shell").toMap();
    auto rightPanel = shell.value("panels").toList().first().toMap();
    rightPanel.insert("id", "pointer-right");
    rightPanel.insert("side", 1);
    shell.insert("panels", QVariantList{rightPanel});
    scene.insert("shell", shell);
    bridge.synchronizeScene(scene);
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QScopedPointer<QObject> object(component.create());
    auto *host = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(host);

    auto *ancestor = new QQuickItem(view.contentItem());
    ancestor->setPosition(QPointF(542.25, 6.25));
    auto *surface = new QQuickItem(ancestor);
    surface->setSize(QSizeF(380, 320));
    host->setParentItem(surface);
    host->setPosition(QPointF(14, 0));
    host->setSize(QSizeF(352, 320));
    host->setProperty("dropPanelSurface", QVariant::fromValue(surface));
    host->setProperty("devicePixelRatio", view.devicePixelRatio());
    host->setProperty("side", 1);
    host->setProperty("bridge", QVariant::fromValue(&bridge));
    host->setProperty("panel", QVariantMap{{"id", "pointer-right"}, {"catalogRevision", 5}});
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto *layout = host->findChild<QQuickItem *>("galleryViewportItem");
    auto *outline = host->findChild<QQuickItem *>("panelDropOutline-1");
    QVERIFY(layout && outline);
    QTRY_COMPARE(layout->property("count").toInt(), 4);
    host->setProperty("dropHoverIndex", -1);
    QTRY_VERIFY(outline->isVisible());
    const qreal dpr = view.devicePixelRatio();
    const QPointF initialOrigin = outline->mapToScene(QPointF()) * dpr;
    QCOMPARE(qRound(initialOrigin.x()), qRound(surface->mapToScene(QPointF()).x() * dpr));
    const QPointF localGutter(5, layout->height() / 2);
    int hitSide = -1;
    QVERIFY(!bridge.dragHit(&view, surface->mapToScene(localGutter), &hitSide).isEmpty());
    QCOMPARE(hitSide, 1);

    // A splitter ancestor can move without resizing or locally moving the panel.
    ancestor->setX(302.25);
    const auto snappedPixels = [dpr](const QPointF &position) {
        return QPointF(qRound(position.x() * dpr), qRound(position.y() * dpr));
    };
    const QPointF expected = snappedPixels(
        QPointF(surface->mapToScene(QPointF()).x(), layout->mapToScene(QPointF()).y()));
    QCoreApplication::processEvents();
    const qreal hitLeft = host->property("wholeDropSceneRect").toRectF().left() * dpr;
    QVERIFY2(qAbs(hitLeft - expected.x()) < 0.001,
             qPrintable(QStringLiteral("Drop hit area starts at physical x=%1, expected %2")
                        .arg(hitLeft).arg(expected.x())));
    const QPointF actual = outline->mapToScene(QPointF()) * dpr;
    QVERIFY2(QLineF(actual, expected).length() < 0.001,
             qPrintable(QStringLiteral("Outline origin in physical pixels: (%1,%2), expected (%3,%4)")
                        .arg(actual.x()).arg(actual.y()).arg(expected.x()).arg(expected.y())));
    const QPointF expectedEnd = snappedPixels(QPointF(
        surface->mapToScene(QPointF(surface->width(), 0)).x(),
        layout->mapToScene(QPointF(0, layout->height())).y()));
    QVERIFY(QLineF(outline->mapToScene(QPointF(outline->width(), outline->height())) * dpr,
                   expectedEnd).length() < 0.001);

    const QImage capture = view.grabWindow();
    QVERIFY(!capture.isNull());
    const QColor outlineColor = QQmlProperty::read(outline, "border.color").value<QColor>();
    const int midY = qRound((expected.y() + expectedEnd.y()) / 2);
    QCOMPARE(capture.pixelColor(qRound(expected.x()), midY), outlineColor);

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(QDir::temp().filePath("shifted-panel-drop.txt"))});
    const QPoint gutter = surface->mapToScene(localGutter).toPoint();
    QDragEnterEvent enter(gutter, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &enter);
    QVERIFY(enter.isAccepted());
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QDropEvent drop(gutter, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &drop);
    QVERIFY(drop.isAccepted());
    QCOMPARE(actions.size(), 1);
    QCOMPARE(actions.last().at(0).toMap().value("panelId").toString(), QString("pointer-right"));

    QRectF geometry;
    QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry",
                                      Q_RETURN_ARG(QRectF, geometry), Q_ARG(int, 1)));
    const QPoint source = layout->mapToScene(geometry.center()
        + QPointF(layout->property("paddingLeft").toReal(), 0)).toPoint();
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, source);
    QCOMPARE(bridge.m_dragArmedSide, 1);
    QVERIFY(bridge.m_dragPrepared);
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, source);
}

void F4GalleryPointerTests::nativePanelHeaderDrop()
{
    QQuickView view;
    view.engine()->addImportPath(QStringLiteral(":/"));
    view.resize(640, 360);
    F4GalleryBridge bridge(view.engine());
    bridge.synchronizeScene(galleryScene(4));
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QScopedPointer<QObject> object(component.create());
    auto *host = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(host);
    host->setParentItem(view.contentItem());
    host->setSize(QSizeF(640, 320));
    const auto dpr = view.devicePixelRatio();
    host->setProperty("devicePixelRatio", dpr);
    auto *outline = host->findChild<QQuickItem *>("panelDropOutline-0");
    QVERIFY(outline);
    host->setProperty("bridge", QVariant::fromValue(&bridge));
    host->setProperty("panel", QVariantMap{{"id", "pointer-left"}, {"catalogRevision", 5}});
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(QDir::temp().filePath("drag.txt"))});
    QQmlComponent header(view.engine());
    header.setData(R"(import QtQuick
        Item {
            id: root
            property Item dropHeader: root
            Item { id: up; x: 34.25; y: 4.25; width: 32; height: 32 }
            Item { id: crumb; x: 85.5; y: 4.25; width: 69; height: 32 }
            function headerDropTarget(levels) { return levels === -2 ? up : crumb }
            function headerDropHit(point) {
                return {valid: true, path: "/tmp/f4-gallery-pointer-test",
                        dropLevels: point.x < 80 ? 1 : 2, onUp: point.x < 80}
            }
        })", QUrl());
    QVERIFY2(header.isReady(), qPrintable(header.errorString()));
    auto *chrome = qobject_cast<QQuickItem *>(header.create());
    QVERIFY(chrome);
    chrome->setParent(view.contentItem());
    chrome->setParentItem(view.contentItem());
    chrome->setSize(view.size());
    host->setProperty("dropPanelSurface", QVariant::fromValue(chrome));
    host->setY(40);
    for (int x : {50, 120}) {
        const QPoint point(x, 20);
        QDragEnterEvent enter(point, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&view, &enter);
        QVERIFY(enter.isAccepted());
        QCOMPARE(host->property("dropHeaderHover").toInt(), x == 50 ? -2 : 2);
        QVERIFY(outline->isVisible());
        const auto start = outline->mapToScene(QPointF()) * dpr;
        const auto end = outline->mapToScene(QPointF(outline->width(), outline->height())) * dpr;
        const qreal left = x == 50 ? 34.25 : 85.5;
        QVERIFY(QLineF(start, (QPointF(left, 4.25) * dpr).toPoint()).length() < 0.001);
        QVERIFY(QLineF(end, (QPointF(left + (x == 50 ? 32 : 69), 36.25) * dpr).toPoint()).length() < 0.001);
        const auto capture = view.grabWindow();
        QVERIFY(!capture.isNull());
        const auto color = QQmlProperty::read(outline, "border.color").value<QColor>();
        // Qt's software renderer can paint the trailing stroke outside
        // the snapped edge. Check both strokes across the boundary.
        const auto hasStroke = [&](int edge) {
            for (int dx = -2; dx <= 1; ++dx) {
                if (capture.pixelColor(edge + dx, qRound(20 * dpr)) == color)
                    return true;
            }
            return false;
        };
        QVERIFY(hasStroke(qRound(start.x())));
        QVERIFY(hasStroke(qRound(end.x())));
        QVERIFY(capture.pixelColor(qRound(x * dpr), qRound(20 * dpr)) != color);
        QDropEvent drop(point, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&view, &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(host->property("dropHeaderHover").toInt(), -1);
        QVERIFY(!outline->isVisible());
        QCOMPARE(actions.size(), 1);
        const auto request = actions.takeFirst().at(0).toMap();
        QCOMPARE(request.value("dropLevels").toInt(), x == 50 ? 1 : 2);
        QCOMPARE(request.value("path").toString(), QStringLiteral("/tmp/f4-gallery-pointer-test"));
    }
}

void F4GalleryPointerTests::nativeDropUsesIdentityAndSnappedOutline()
{
    QQuickView view;
    view.setScreen(QGuiApplication::primaryScreen());
    view.setPosition(view.screen()->availableGeometry().topLeft() + QPoint(40, 40));
    view.engine()->addImportPath(QStringLiteral(":/"));
    view.resize(640, 360);
    F4GalleryBridge bridge(view.engine());
    bridge.synchronizeScene(galleryScene(4));
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.create());
    QVERIFY2(host, qPrintable(component.errorString()));
    host->setWidth(640); host->setHeight(360);
    host->setProperty("bridge", QVariant::fromValue(&bridge));
    host->setProperty("panel", QVariantMap{{"id", "pointer-left"}, {"catalogRevision", 5}});
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    host->setProperty("devicePixelRatio", view.devicePixelRatio());
    auto *surface = new QQuickItem(view.contentItem());
    surface->setWidth(680); surface->setHeight(360);
    host->setProperty("dropPanelSurface",QVariant::fromValue(surface));
    // Exercise a fractional ancestor offset, not only an integer root.
    host->setX(16.25);
    host->setY(0.25);
    auto *panel = host->findChild<QObject *>("embeddedGalleryPanel");
    QVERIFY(panel);
    auto *layout = panel->findChild<QQuickItem *>("galleryViewportItem");
    QVERIFY(layout);
    QTRY_COMPARE(layout->property("count").toInt(), 4);
    host->setProperty("contentHorizontalInset", 8);
    const auto pixelExtent = [&view](qreal value) {
        return qRound(value * view.devicePixelRatio()) / view.devicePixelRatio();
    };
    QTRY_VERIFY(qAbs(layout->property("paddingLeft").toReal() - pixelExtent(14.0)) < 0.01);
    QSignalSpy actions(&bridge, &F4GalleryBridge::uiActionRequested);
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(QDir::temp().filePath("drag space # тест.txt"))});
    for (const auto &mode : {"details", "columns", "grid", "icons", "masonry"}) {
        panel->setProperty("presentationMode", mode);
        QTest::qWait(250);
        const qreal expectedInset = pixelExtent(QString::fromLatin1(mode) == "details" ? 8.0 : 14.0);
        QCOMPARE(layout->property("paddingLeft").toReal(), expectedInset);
        QVERIFY(panel->property("reserveScrollBarSpace").toBool());
        const qreal expectedRight = QString::fromLatin1(mode) == "details"
            ? panel->property("detailsScrollBarWidth").toReal() : expectedInset;
        QCOMPARE(layout->property("paddingRight").toReal(), expectedRight);
        for (int targetRow : {0, 1}) {
            QRectF geometry;
            QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry", Q_RETURN_ARG(QRectF, geometry), Q_ARG(int, targetRow)));
            const QPoint point = layout->mapToScene(geometry.center()
                - QPointF(0, layout->property("contentY").toReal())).toPoint();
            QDragEnterEvent enter(point, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&view, &enter);
            QVERIFY2(enter.isAccepted(), mode);
            QCOMPARE(enter.dropAction(), Qt::CopyAction);
            QCOMPARE(host->property("dropHoverIndex").toInt(), 100 + targetRow);
            auto *outline = host->findChild<QQuickItem *>("panelDropOutline-0");
            QVERIFY(outline);
            QTRY_VERIFY(outline->isVisible());
            QRectF targetGeometry;
            QVERIFY(QMetaObject::invokeMethod(
                layout, "indexGeometry", Q_RETURN_ARG(QRectF, targetGeometry),
                Q_ARG(int, targetRow)));
            const qreal contentY = layout->property("contentY").toReal();
            const bool horizontal = QString::fromLatin1(mode) == "columns";
            const QPointF expectedViewportOrigin(
                targetGeometry.x() + layout->property("paddingLeft").toReal()
                    - (horizontal ? contentY : 0),
                targetGeometry.y() - (horizontal ? 0 : contentY));
            const QPointF expectedSceneOrigin = layout->mapToScene(
                expectedViewportOrigin);
            const QPointF actualSceneOrigin = outline->mapToScene(QPointF());
            const qreal dpr = view.devicePixelRatio();
            QVERIFY2(qRound(actualSceneOrigin.x() * dpr)
                         == qRound(expectedSceneOrigin.x() * dpr)
                         && qRound(actualSceneOrigin.y() * dpr)
                         == qRound(expectedSceneOrigin.y() * dpr),
                     qPrintable(QStringLiteral(
                         "%1 drop outline at (%2,%3), tile begins at (%4,%5), paddingLeft=%6")
                         .arg(QString::fromLatin1(mode))
                         .arg(actualSceneOrigin.x(), 0, 'f', 3)
                         .arg(actualSceneOrigin.y(), 0, 'f', 3)
                         .arg(expectedSceneOrigin.x(), 0, 'f', 3)
                         .arg(expectedSceneOrigin.y(), 0, 'f', 3)
                         .arg(layout->property("paddingLeft").toReal(), 0, 'f', 3)));
            for (const auto &p : {QPointF(0,0), QPointF(outline->width(),outline->height())}) {
                const QPointF physical = outline->mapToScene(p) * dpr;
                QVERIFY2(qAbs(physical.x() - qRound(physical.x())) < 0.001, qPrintable(QString::number(physical.x())));
                QVERIFY2(qAbs(physical.y() - qRound(physical.y())) < 0.001, qPrintable(QString::number(physical.y())));
            }
            const auto capture = view.grabWindow();
            QVERIFY(!capture.isNull());
            if (QString::fromLatin1(mode) == "details")
                QVERIFY(capture.save(QDir::current().filePath("drop-details-175.png")));
            QDropEvent drop(point, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::ShiftModifier);
            QCoreApplication::sendEvent(&view, &drop);
            QVERIFY(drop.isAccepted());
            const auto action = actions.last().at(0).toMap();
            QCOMPARE(action.value("action").toString(), QString("panel.dropFiles"));
            QCOMPARE(action.value("entryId").toString(), QString("entry-%1").arg(targetRow));
            QCOMPARE(action.value("index").toInt(), 100 + targetRow);
            QCOMPARE(action.value("operation").toString(), QString("copy"));
            QCOMPARE(action.value("paths").toStringList().constFirst(), mime.urls().first().toLocalFile());
            QCOMPARE(host->property("dropHoverIndex").toInt(), -2);
            host->setProperty("dropInputEnabled", false);
            QDragEnterEvent blocked(point, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&view, &blocked);
            QVERIFY(!blocked.isAccepted());
            host->setProperty("dropInputEnabled", true);
        }
    }
    host->setProperty("dropHoverIndex",-1);
    auto *wholeOutline=host->findChild<QQuickItem *>("panelDropOutline-0");
    QVERIFY(wholeOutline);
    QTRY_VERIFY(wholeOutline->isVisible());
    QCOMPARE(wholeOutline->parentItem(),surface);
    const qreal outlineDpr=view.devicePixelRatio();
    const QPointF left=wholeOutline->mapToScene(QPointF{});
    const QPointF right=wholeOutline->mapToScene(QPointF(wholeOutline->width(),0));
    QCOMPARE(qRound(left.x()*outlineDpr),qRound(surface->mapToScene(QPointF{}).x()*outlineDpr));
    QCOMPARE(qRound(right.x()*outlineDpr),qRound(surface->mapToScene(QPointF(surface->width(),0)).x()*outlineDpr));
    QVERIFY(qAbs(left.x()*outlineDpr-qRound(left.x()*outlineDpr))<0.001);
    QVERIFY(qAbs(right.x()*outlineDpr-qRound(right.x()*outlineDpr))<0.001);
    const auto bounds=host->property("wholeDropSceneRect").toRectF();
    // The first and last physical pixels inside the outline both accept drops.
    for (qreal x : {bounds.left()+0.5/outlineDpr,bounds.right()-0.5/outlineDpr}) {
        const QPointF point(x,bounds.center().y());
        int hitSide=-1;
        const auto target=bridge.dragHit(&view,point,&hitSide);
        QCOMPARE(hitSide,0); QVERIFY(!target.isEmpty());
        QVERIFY(!target.contains("entryId")); // gutter targets the directory
        QDropEvent drop(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
        const auto before=actions.size();
        QCoreApplication::sendEvent(&view,&drop);
        QVERIFY(drop.isAccepted()); QCOMPARE(actions.size(),before+1);
        QVERIFY(!actions.last().at(0).toMap().contains("entryId"));
    }
    for (const QPointF point : {QPointF(bounds.left()-0.5/outlineDpr,bounds.center().y()),
                               QPointF(bounds.right()+0.5/outlineDpr,bounds.center().y()),
                               QPointF(bounds.center().x(),bounds.top()-0.5/outlineDpr),
                               QPointF(bounds.center().x(),bounds.bottom()+0.5/outlineDpr)}) {
        int hitSide=-1;
        QVERIFY(bridge.dragHit(&view,point,&hitSide).isEmpty());
    }
    host->setProperty("dropHoverIndex",-2);
    QMimeData remote;
    remote.setUrls({QUrl("https://example.org/file")});
    QDragEnterEvent refused(QPoint(100,100), Qt::CopyAction, &remote, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &refused);
    QVERIFY(!refused.isAccepted());

    QRectF sourceRect;
    QVERIFY(QMetaObject::invokeMethod(layout,"indexGeometry",Q_RETURN_ARG(QRectF,sourceRect),Q_ARG(int,1)));
    const QPoint sourcePoint=layout->mapToScene(sourceRect.center()-QPointF(0,layout->property("contentY").toReal())).toPoint();
    QTest::mousePress(&view,Qt::LeftButton,Qt::NoModifier,sourcePoint);
    QVERIFY(bridge.m_dragPrepared);
    QCOMPARE(bridge.m_preparedDragUrls.size(),1);
    QTest::qWait(50); // a late delegate grab must not replace the compact tile
    QCOMPARE(bridge.m_dragPreviewPixmap.size(),QSize(qCeil(58*view.devicePixelRatio()),qCeil(58*view.devicePixelRatio())));
    QCOMPARE(bridge.m_dragPreviewHotSpot,QPoint(18,18));
    const QString releasedRequest = bridge.m_dragRequestId;
    QTest::mouseRelease(&view,Qt::LeftButton,Qt::NoModifier,sourcePoint);
    bridge.handleDragPrepared({{"type","drag_prepared"},{"requestId",releasedRequest},{"ok",true}});
    QCOMPARE(bridge.m_dragArmedSide,-1);

    auto &sourceState=bridge.m_panelSessions.catalog(0);
    sourceState.selectedEntryIdList={"entry-1","off-page-entry"};
    sourceState.selectedEntryIds={"entry-1","off-page-entry"};
    // Snapshot selection at press: unselected rows drag alone; the single-item
    // modifier overrides a marked set, while copy/move modifiers preserve it.
#ifdef Q_OS_MACOS
    const auto singleItemModifier = Qt::MetaModifier;
#else
    const auto singleItemModifier = Qt::AltModifier;
#endif
    for (int row : {1, 2}) {
        QRectF rect;
        QVERIFY(QMetaObject::invokeMethod(layout,"indexGeometry",Q_RETURN_ARG(QRectF,rect),Q_ARG(int,row)));
        const QPoint point=layout->mapToScene(rect.center()-QPointF(0,layout->property("contentY").toReal())).toPoint();
        for (Qt::KeyboardModifiers modifiers : {Qt::KeyboardModifiers(Qt::NoModifier),
                Qt::KeyboardModifiers(Qt::ShiftModifier), Qt::KeyboardModifiers(Qt::ControlModifier),
                Qt::KeyboardModifiers(singleItemModifier), Qt::KeyboardModifiers(singleItemModifier | Qt::ShiftModifier)}) {
            const QStringList expected = row == 1 && !modifiers.testFlag(singleItemModifier)
                ? sourceState.selectedEntryIdList : QStringList{QString("entry-%1").arg(row)};
            actions.clear();
            QTest::mousePress(&view,Qt::LeftButton,modifiers,point);
            QCOMPARE(bridge.m_dragSource.value("entryIds").toStringList(),expected);
            int prepareCount = 0;
            for (const auto &arguments : actions) {
                const auto action = arguments.at(0).toMap();
                if (action.value("action") != "panel.prepareDrag") continue;
                QCOMPARE(action.value("entryIds").toStringList(),expected);
                ++prepareCount;
            }
            QCOMPARE(prepareCount,1);
            QCOMPARE(bridge.m_dragPrepared,expected.size()==1);
            QTest::mouseRelease(&view,Qt::LeftButton,modifiers,point);
        }
    }
    QTest::mousePress(&view,Qt::LeftButton,Qt::NoModifier,sourcePoint);
    QVERIFY(!bridge.m_dragPrepared);
    bridge.handleDragPrepared({{"type","drag_prepared"},{"requestId",bridge.m_dragRequestId},
        {"ok",true},{"paths",QVariantList{QDir::temp().filePath("one"),QDir::temp().filePath("two")}}});
    QVERIFY(bridge.m_dragPrepared);
    QCOMPARE(bridge.m_preparedDragUrls.size(),2);
    QTest::mouseRelease(&view,Qt::LeftButton,Qt::NoModifier,sourcePoint);

    // Only a session created by this bridge can request a Go-owned move.
    bridge.m_dragToken = "test-live-session";
    bridge.m_dragSource = {{"side",0},{"panelId","source"},{"entryIds",QStringList{"one","two"}}};
    QMimeData internal;
    internal.setData("application/x-f4-drag-session", "test-live-session");
    QRectF g;
    QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry", Q_RETURN_ARG(QRectF,g), Q_ARG(int,1)));
    const QPoint point = layout->mapToScene(g.center()-QPointF(0,layout->property("contentY").toReal())).toPoint();
    QDragEnterEvent internalEnter(point,Qt::CopyAction,&internal,Qt::LeftButton,Qt::ShiftModifier);
    QCoreApplication::sendEvent(&view,&internalEnter);
    QVERIFY(internalEnter.isAccepted());
    QDropEvent internalDrop(point,Qt::CopyAction,&internal,Qt::LeftButton,Qt::ShiftModifier);
    QCoreApplication::sendEvent(&view,&internalDrop);
    QVERIFY(internalDrop.isAccepted());
    QCOMPARE(actions.last().at(0).toMap().value("operation").toString(),QString("move"));
    QCOMPARE(actions.last().at(0).toMap().value("source").toMap(),bridge.m_dragSource);
    bridge.m_dragToken.clear();
    // Async preparation may start the Windows transaction after the last
    // held-button move. A release during startup is recoverable; Escape or
    // an OLE transaction which already reached a target must not be replayed.
    bridge.m_nativeDragActive = true;
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, point);
    QVERIFY(bridge.nativeDragStartupWasReleased());
    QTest::keyPress(&view, Qt::Key_Escape);
    QVERIFY(!bridge.nativeDragStartupWasReleased());
    QTest::keyRelease(&view, Qt::Key_Escape);
    bridge.m_nativeDragCancelled = false;
    QDragEnterEvent observedEnter(point, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &observedEnter);
    QVERIFY(!bridge.nativeDragStartupWasReleased());
    bridge.m_nativeDragActive = false;
    bridge.m_nativeDragCancelled = false;
    bridge.m_dragSource = bridge.dragEndpoint(0);
    bridge.m_dragSource.insert("entryIds", QStringList{"entry-2"});
    const auto beforeFallback = actions.size();
    QVERIFY(bridge.finishInternalDrop(&view, point, Qt::ShiftModifier));
    QCOMPARE(actions.size(), beforeFallback + 1);
    QCOMPARE(actions.last().at(0).toMap().value("operation").toString(), QString("move"));
    bridge.m_dragSource.insert("catalogRevision", -1);
    QVERIFY(!bridge.finishInternalDrop(&view, point, Qt::NoModifier));
    QCOMPARE(actions.size(), beforeFallback + 1);
    bridge.m_nativeDragStartupPending = true;
    QTest::keyPress(&view, Qt::Key_Escape);
    QVERIFY(!bridge.m_nativeDragStartupPending);
    QVERIFY(bridge.m_dragSource.isEmpty());
    QTest::keyRelease(&view, Qt::Key_Escape);
    QDragEnterEvent forged(point,Qt::CopyAction,&internal,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(&view,&forged);
    QVERIFY(!forged.isAccepted());
    bridge.m_panelSessions.catalog(0).dropAllowed = false;
    QDragEnterEvent readonlyDrop(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(&view,&readonlyDrop);
    QVERIFY(!readonlyDrop.isAccepted());

    // Scrollbar presses must never prepare a file drag, even if a file's
    // layout geometry extends underneath the scrollbar overlay.
    host->setHeight(60);
    for (const auto &mode : {"details", "columns", "grid", "icons", "masonry"}) {
        panel->setProperty("presentationMode", mode);
        auto *bar = host->findChild<QQuickItem *>(
            QString::fromLatin1(mode) == "columns"
                ? "galleryPanelColumnsScrollBar" : "galleryPanelScrollBar");
        QVERIFY(bar);
        QTRY_VERIFY(bar->isVisible());
        QTest::qWait(50);
        const QPoint press = bar->mapToScene(QPointF(
            bar->width() / 2, bar->height() / 2)).toPoint();
        actions.clear();
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, press);
        QCOMPARE(bridge.m_dragArmedSide, -1);
        QVERIFY(bridge.m_dragRequestId.isEmpty());
        const QPoint move = press + (QString::fromLatin1(mode) == "columns"
            ? QPoint(30, 0) : QPoint(0, 20));
        QTest::mouseMove(&view, move);
        QCOMPARE(bridge.m_dragArmedSide, -1);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, move);
        for (const auto &action : actions)
            QVERIFY(action.at(0).toMap().value("action") != "panel.prepareDrag");
    }
}

QTEST_MAIN(F4GalleryPointerTests)

#include "F4GalleryPointerTests.moc"

void F4GalleryPointerTests::fullNameTooltipUsesCompleteCatalogNameAndPhysicalPixels()
{
    QQuickView view;
    view.resize(640, 360);
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    const QString fullName = QString("a complete long filename with spaces and Unicode ") + QString::fromUtf8("тест") + QString(100, 'x');
    auto scene = galleryScene(4);
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto panelData = panels[0].toMap();
    auto entries = panelData.value("entries").toList();
    auto entry = entries[1].toMap();
    entry.insert("name", fullName);
    entries[1] = entry;
    panelData.insert("entries", entries);
    panels[0] = panelData;
    shell.insert("panels", panels);
    scene.insert("shell", shell);
    bridge.synchronizeScene(scene);
    view.engine()->rootContext()->setContextProperty("nameBridge", &bridge);
    view.engine()->rootContext()->setContextProperty("testDpr", view.devicePixelRatio());
    QQmlComponent component(view.engine());
    component.setData(R"QML(
      import QtQuick
      Item {
        width: 640; height: 360
        Loader {
          objectName: "nameLoader"
          anchors.fill: parent
          source: nameBridge.panelComponentUrl
          onLoaded: {
            item.side = 0
            item.bridge = nameBridge
            item.panel = { "catalogRevision": 5 }
            item.devicePixelRatio = testDpr
          }
        }
      }
    )QML", QUrl("inline:FullNameTest.qml"));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *root = component.create();
    QVERIFY(root);
    const auto cleanup = qScopeGuard([&] { delete root; });
    view.setContent(QUrl("inline:FullNameTest.qml"), &component, root);
    view.show();
    QObject *loader = root->findChild<QObject *>("nameLoader");
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto *host = loader->property("item").value<QObject *>();
    auto *panel = host->findChild<QObject *>("embeddedGalleryPanel");
    QVERIFY(panel);
    QQuickItem *label = nullptr;
    QTRY_VERIFY((label = panel->findChild<QQuickItem *>("galleryMasonryLabel-1")) && label->isVisible());
    QTest::qWait(100);
    QTest::mouseMove(&view, label->mapToScene(QPointF(label->width()/2, label->height()/2)).toPoint());
    QTRY_COMPARE(panel->property("hoveredIndex").toInt(), 1);
    auto *tip = host->findChild<QObject *>("galleryFullNameTooltip-0");
    QVERIFY(tip);
    QTest::qWait(750);
    QVERIFY(!tip->property("opened").toBool());
    QVERIFY(!tip->property("visible").toBool());
}

void F4GalleryPointerTests::transitionCaptionFindsGridIconsAndMasonryLabels()
{
    QQuickView view;
    view.resize(640, 420);
    F4GalleryBridge bridge(view.engine());
    QVERIFY(bridge.available());
    bridge.synchronizeScene(galleryScene(3, 1));
    QQmlComponent component(view.engine(), bridge.panelComponentUrl());
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(component.create());
    QVERIFY2(host, qPrintable(component.errorString()));
    host->setWidth(view.width());
    host->setHeight(view.height());
    host->setProperty("bridge", QVariant::fromValue(&bridge));
    host->setProperty("panel", QVariantMap{{"id", "pointer-left"}, {"catalogRevision", 5}});
    host->setProperty("devicePixelRatio", view.devicePixelRatio());
    view.setContent(bridge.panelComponentUrl(), &component, host);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *panel = host->findChild<QObject *>("embeddedGalleryPanel");
    QVERIFY(panel);
    for (const auto &mode : {"grid", "icons", "masonry"}) {
        panel->setProperty("presentationMode", mode);
        const QString expected = QString::fromLatin1(mode) == "grid"
            ? QStringLiteral("galleryGridLabel-1")
            : QString::fromLatin1(mode) == "icons"
                ? QStringLiteral("galleryIconsLabel-1")
                : QStringLiteral("galleryMasonryLabel-1");
        QQuickItem *label = nullptr;
        QTRY_VERIFY((label = panel->findChild<QQuickItem *>(expected)) && label->isVisible());
        QQmlExpression caption(view.engine()->rootContext(), host,
                               QStringLiteral("currentItemCaption()"));
        QCOMPARE(caption.evaluate().value<QQuickItem *>(), label);
        QVERIFY2(!caption.hasError(), qPrintable(caption.error().toString()));
    }
}

void F4GalleryPointerTests::viewerTransitionDurationDefaultsToNormalWithDebugOptIn()
{
    for (const bool slow : {false, true}) {
        QQuickView view;
        F4GalleryBridge bridge(view.engine());
        QVERIFY(bridge.available());
        view.engine()->rootContext()->setContextProperty(
            QStringLiteral("f4SlowViewerTransition"), slow);
        QQmlComponent component(view.engine(), bridge.viewerComponentUrl());
        QTRY_VERIFY(component.status() != QQmlComponent::Loading);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        // Loading the viewer registers QtQuick.Effects. A standalone
        // panel drop test cannot assume this module was already loaded.
        QVERIFY(QFileInfo::exists(":/data/shaders/multieffect_cm0.frag.qsb"));
        QVERIFY(QFileInfo::exists(":/data/shaders/multieffect_c.vert.qsb"));
        auto *host = qobject_cast<QQuickItem *>(component.create());
        QVERIFY2(host, qPrintable(component.errorString()));
        host->setProperty("bridge", QVariant::fromValue(&bridge));
        auto *viewer = host->findChild<QObject *>("embeddedGalleryViewer");
        QVERIFY(viewer);
        QCOMPARE(viewer->property("animationDuration").toInt(), slow ? 3000 : 150);
        delete host;
    }
}
