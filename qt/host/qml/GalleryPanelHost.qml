pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes
import ZoinGallery 1.0 as ZG
import ZoinGallery.Native 1.0 as ZGN

FocusScope {
    id: host
    property bool dropInputEnabled: true
    property bool debugLayoutZones: false
    property Item dropPanelSurface: null
    property bool dropTabHover: false
    property int dropHoverIndex: -2
    // -1 clears the header, -2 highlights Up, other values count ancestors.
    property int dropHeaderHover: -1
    property point dropPointer: Qt.point(0, 0)
    // Used by sticky group headers when Gallery panel colors are transparent.
    property color groupHeaderBackdropColor: "#191d23"

    function dropGeometryDependency(item) {
        // Item mapping does not subscribe to geometry changes. Include every
        // ancestor so a retained panel can move without resizing its viewport.
        let geometry = 0
        for (let ancestor = item; ancestor; ancestor = ancestor.parent) {
            geometry += ancestor.x + ancestor.y + ancestor.width + ancestor.height
                      + ancestor.scale + ancestor.rotation
        }
        return geometry
    }

    ZGN.PanelDoubleTapArea {
        objectName: "panelDoubleTapArea"
        parent: embeddedGalleryPanel.galleryLayout
        anchors.fill: parent
        enabled: host.dropInputEnabled && embeddedGalleryPanel.controllerReady
        onDoubleTapped: position => {
            const index = embeddedGalleryPanel.galleryLayout.indexAtViewport(position.x, position.y)
            if (index >= 0)
                embeddedGalleryPanel.selectIndex(index, true)
        }
    }

    // Shared scene-space bounds for painting and hit testing, including gutters.
    readonly property rect wholeDropSceneRect: {
        const layout = embeddedGalleryPanel.galleryLayout
        const surface = host.dropPanelSurface || layout
        if (!Number.isFinite(dropGeometryDependency(layout) + dropGeometryDependency(surface)))
            return Qt.rect(0, 0, 0, 0)
        const top = layout.mapToItem(null, 0, 0)
        const left = surface.mapToItem(null, 0, 0).x
        const right = surface.mapToItem(null, surface.width, 0).x
        const bottom = layout.mapToItem(null, 0, layout.height).y
        const dpr = host.devicePixelRatio
        const x = Math.round(left * dpr) / dpr
        const y = Math.round(top.y * dpr) / dpr
        return Qt.rect(x, y, Math.round(right * dpr) / dpr - x,
                       Math.round(bottom * dpr) / dpr - y)
    }
    function dragHit(x, y) {
        const header = dropPanelSurface?.dropHeader
        if (header && y < 0)
            return header.headerDropHit(header.mapFromItem(host, x, y))
        // The native window filter runs before QML accepts the press. Never
        // arm a file drag from geometry underneath an interactive scrollbar.
        for (const bar of embeddedGalleryPanel.scrollBars) {
            if (!bar.visible || !bar.enabled)
                continue
            const point = bar.mapFromItem(host, x, y)
            if (bar.contains(point)) {
                if (embeddedGalleryPanel.benchmarkTracingEnabled)
                    embeddedGalleryPanel.traceBenchmarkStage(
                        "drag.scrollbar.excluded", {"side": side})
                return { valid: false }
            }
        }
        const layout = embeddedGalleryPanel.galleryLayout
        const p = layout.mapFromItem(host, x, y)
        const scene = host.mapToItem(null, x, y)
        const bounds = host.wholeDropSceneRect
        if (scene.x < bounds.x || scene.y < bounds.y
                || scene.x >= bounds.x + bounds.width || scene.y >= bounds.y + bounds.height)
            return { valid: false }
        dropPointer = p
        const inViewport = p.x >= 0 && p.y >= 0 && p.x < layout.width && p.y < layout.height
        const index = inViewport ? layout.indexAtViewport(p.x, p.y) : -1
        return { valid: true, index: index < 0 ? -1
                 : embeddedGalleryPanel.controller.sourceIndexAt(index) }
    }
    function endNativeDragPointer() { embeddedGalleryPanel.endPointerDrag() }
    function registerDragPanel() {
        if (bridge && typeof bridge.registerDragPanel === "function")
            bridge.registerDragPanel(side, host)
    }
    onBridgeChanged: registerDragPanel()
    onSideChanged: registerDragPanel()
    onDropHoverIndexChanged: {
        const gallery = embeddedGalleryPanel
        if (gallery && gallery.benchmarkTracingEnabled)
            gallery.traceBenchmarkStage("drop.indicator.target",
                {"fix": "[FIX:drop-indicator-content-padding]",
                 "side": side,
                 "index": dropHoverIndex,
                 "mode": gallery.presentationMode,
                 "paddingLeft": gallery.galleryLayout.paddingLeft,
                 "paddingRight": gallery.galleryLayout.paddingRight})
    }

    // Only this new outline is painted. Its edges are snapped in scene space;
    // existing text and icons retain their original transforms.
    Rectangle {
        id: dropOutline
        parent: host.dropPanelSurface || host
        objectName: "panelDropOutline-" + host.side
        z: 100
        visible: host.dropInputEnabled && (host.dropHoverIndex !== -2 || host.dropHeaderHover !== -1)
                 && width > 0 && height > 0
        color: "transparent"
        border.color: host.theme.selection
        border.width: 2 / host.devicePixelRatio
        function snappedRect(surface, scene, sceneEnd) {
            const dpr = host.devicePixelRatio
            const a = surface.mapFromItem(null, Math.round(scene.x * dpr) / dpr,
                                              Math.round(scene.y * dpr) / dpr)
            const end = surface.mapFromItem(null, Math.round(sceneEnd.x * dpr) / dpr,
                                                Math.round(sceneEnd.y * dpr) / dpr)
            return Qt.rect(a.x, a.y, end.x - a.x, end.y - a.y)
        }

        function headerRect(surface) {
            const button = surface.dropHeader?.headerDropTarget(host.dropHeaderHover)
            if (!button || !button.visible || !button.enabled
                    || !Number.isFinite(host.dropGeometryDependency(button)))
                return Qt.rect(0, 0, 0, 0)
            const start = button.mapToItem(null, 0, 0)
            const end = button.mapToItem(null, button.width, button.height)
            // The outline is outside the scrolling breadcrumb viewport.
            for (let item = button.parent; item && item !== surface; item = item.parent) {
                if (!item.clip)
                    continue
                const origin = item.mapToItem(null, 0, 0)
                start.x = Math.max(start.x, origin.x)
                start.y = Math.max(start.y, origin.y)
                end.x = Math.min(end.x, origin.x + item.width)
                end.y = Math.min(end.y, origin.y + item.height)
            }
            return snappedRect(surface, start, end)
        }
        readonly property rect targetRect: {
            const layout = embeddedGalleryPanel.galleryLayout
            const surface = dropOutline.parent
            if (host.dropHeaderHover !== -1)
                return headerRect(surface)
            if (!Number.isFinite(host.dropGeometryDependency(surface)
                                 + host.dropGeometryDependency(layout)))
                return Qt.rect(0, 0, 0, 0)
            if (host.dropHoverIndex < 0) {
                const bounds = host.wholeDropSceneRect
                const a = surface.mapFromItem(null, bounds.x, bounds.y)
                const b = surface.mapFromItem(null, bounds.x + bounds.width, bounds.y + bounds.height)
                return Qt.rect(a.x, a.y, b.x - a.x, b.y - a.y)
            }
            const revision = layout.layoutRevision
            const contentY = layout.contentY
            const horizontal = embeddedGalleryPanel.presentationMode === "columns"
            let r = Qt.rect(0, 0, layout.width, layout.height)
            if (host.dropHoverIndex >= 0) {
                for (const idx of layout.visibleIndexes) {
                    if (embeddedGalleryPanel.controller.sourceIndexAt(idx) === host.dropHoverIndex) {
                        const g = layout.indexGeometry(idx)
                        r = Qt.rect(
                            g.x + layout.paddingLeft - (horizontal ? contentY : 0),
                            g.y - (horizontal ? 0 : contentY),
                            g.width, g.height)
                        break
                    }
                }
            }
            const left = host.dropHoverIndex >= 0
                ? layout.paddingLeft : 0
            const rightEdge = host.dropHoverIndex >= 0
                ? layout.width - layout.paddingRight : layout.width
            const right = Math.min(rightEdge, r.x + r.width)
            const bottom = Math.min(layout.height, r.y + r.height)
            r = Qt.rect(Math.max(left, r.x), Math.max(0, r.y),
                        Math.max(0, right - Math.max(left, r.x)),
                        Math.max(0, bottom - Math.max(0, r.y)))
            const scene = layout.mapToItem(null, r.x, r.y)
            const sceneEnd = layout.mapToItem(null, r.x + r.width, r.y + r.height)
            return snappedRect(surface, scene, sceneEnd)
        }
        x: targetRect.x
        y: targetRect.y
        width: targetRect.width
        height: targetRect.height
    }
    Timer {
        interval: 60
        repeat: true
        running: host.dropInputEnabled && !host.dropTabHover && host.dropHoverIndex !== -2
        onTriggered: {
            const layout = embeddedGalleryPanel.galleryLayout
            const y = host.dropPointer.y
            const direction = y < 28 ? -1 : y > layout.height - 28 ? 1 : 0
            if (direction) {
                layout.contentY = Math.max(0, Math.min(layout.contentHeight - layout.height,
                                                      layout.contentY + direction * 18))
                const index = layout.indexAtViewport(host.dropPointer.x, y)
                host.dropHoverIndex = index >= 0 && host.session.isDirectoryAt(index)
                    ? embeddedGalleryPanel.controller.sourceIndexAt(index) : -1
            }
        }
    }

    property int side: 0
    property var panel: ({})
    property var layoutState: null
    property var bridge: null
    property var keySink: null
    property var iconProvider: null
    property string mouseWheelMode: "gui"
    property ZG.GalleryThemePalette theme: ZG.GalleryThemePalette {}
    property ZG.GalleryPresentationMetrics metrics:
        ZG.GalleryPresentationMetrics {}
    property var hostCapabilities: ({
        cursor: true,
        open: true,
        selection: true,
        viewer: true
    })
    property bool panelActive: false
    // Paint eligibility is independent of keyboard ownership while a menu or dialog
    // covers the panel. Other embedders retain the existing default.
    property bool panelCursorVisible: panelActive
    property bool commandLineHasText: false
    property bool commandLineFocused: false
    property bool commandLineOwnsNavigation: false
    property bool fastFindActive: false
    property alias pendingCommanderInput: inputRouter.pendingCommanderInput
    property alias pendingCommanderInputTimeoutMs:
        inputRouter.pendingCommanderInputTimeoutMs
    property alias pendingPointerActivation:
        inputRouter.pendingPointerActivation
    property alias pendingPointerActivationPanelId:
        inputRouter.pendingPointerActivationPanelId
    property alias pendingPointerActivationTimeoutMs:
        inputRouter.pendingPointerActivationTimeoutMs
    property real devicePixelRatio: 1.0
    property real defaultListDensity: 22
    // FilePanelView owns the full panel surface. Keep its normal horizontal
    // content gap inside GalleryPanel so separators and pointer input still
    // cover the complete panel width.
    property real contentHorizontalInset: 0
    property bool viewerTransitionActive: false
    property string viewerTransitionEntryId: ""
    property alias forwardedKeysDown: inputRouter.forwardedKeysDown
    property alias panelSession: panelAdapter.panelSession

    readonly property alias galleryPanel: embeddedGalleryPanel
    // Arrow keys and Page Down can move the painted cursor locally before
    // the next Go state update. Use that row's branch-relative parent,
    // independently of the optional full Path column.
    readonly property string branchParentPath: {
        if (panel.path !== "branch:" || !embeddedGalleryPanel.controllerReady)
            return ""
        const controller = embeddedGalleryPanel.controller
        const row = controller.visualCursorIndex
        const model = controller.catalogModel
        if (!model || !controller.catalogReady || !controller.catalogRevision || row < 0)
            return ""
        const snapshot = model.data(model.index(row, 0), ZGN.GalleryCatalogModel.VisualSnapshotRole)
        return snapshot?.displayFields?.branchParent || ""
    }
    readonly property var emptyQuickSearchMatches: ({})
    readonly property var noGroups: []
    readonly property alias effectiveHostCapabilities:
        inputRouter.effectiveHostCapabilities
    readonly property alias commanderInputActive: inputRouter.commanderInputActive
    readonly property alias session: panelAdapter.panelSession
    readonly property alias benchmarkTracingEnabled:
        panelAdapter.benchmarkTracingEnabled
    readonly property alias benchmarkTraceOutputEnabled:
        panelAdapter.benchmarkTraceOutputEnabled
    readonly property alias catalogRevision: panelAdapter.catalogRevision
    readonly property alias requestedRendererState:
        panelAdapter.requestedRendererState
    readonly property alias requestedPresentationMode:
        panelAdapter.requestedPresentationMode
    readonly property alias requestedColumnCount:
        panelAdapter.requestedColumnCount
    readonly property alias densityAdjustable: panelAdapter.densityAdjustable
    readonly property alias requestedDensity: panelAdapter.requestedDensity
    readonly property alias currentDensity: panelAdapter.currentDensity
    readonly property alias minimumDensity: panelAdapter.minimumDensity
    readonly property alias maximumDensity: panelAdapter.maximumDensity
    readonly property alias densityStep: panelAdapter.densityStep
    property alias appliedPresentationMode:
        panelAdapter.appliedPresentationMode
    property alias appliedColumnSchema: panelAdapter.appliedColumnSchema
    property alias appliedRendererConfigSignature:
        panelAdapter.appliedRendererConfigSignature
    property bool applyingRendererState: false
    readonly property var nativeGroupCatalogEpoch:
        host.bridge && host.bridge.groupCatalogEpoch !== undefined
            ? host.bridge.groupCatalogEpoch : 0

    signal keyboardInput()
    signal pointerActivationPreviewRequested(int side)

    // Host resource URLs terminate at this adapter boundary. ZoinGallery only
    // receives semantic icon keys plus an injected resolver.
    ZGN.GalleryIconResolver {
        id: f4GalleryIconResolver
        compactPrefix: "qrc:/F4QtHost/icons/lucide"
        largePrefix: "qrc:/F4QtHost/icons/lucide-gallery"
    }

    GalleryPanelHostAdapter {
        id: panelAdapter
        side: host.side
        panel: host.panel
        layoutState: host.layoutState
        bridge: host.bridge
        galleryPanel: embeddedGalleryPanel
        defaultListDensity: host.defaultListDensity
        onRendererTransactionStateChanged: (active) => {
            host.applyingRendererState = active
        }
    }

    GalleryPanelInputRouter {
        id: inputRouter
        side: host.side
        panel: host.panel
        adapter: panelAdapter
        galleryPanel: embeddedGalleryPanel
        bridge: host.bridge
        keySink: host.keySink
        hostCapabilities: host.hostCapabilities
        panelActive: host.panelActive
        commandLineHasText: host.commandLineHasText
        commandLineFocused: host.commandLineFocused
        commandLineOwnsNavigation: host.commandLineOwnsNavigation
        fastFindActive: host.fastFindActive
        onPointerActivationPreviewRequested: (requestedSide) => {
            host.pointerActivationPreviewRequested(requestedSide)
        }
    }

    function panelId(panelState) {
        return panelAdapter.panelId(panelState)
    }

    function legacyPanelId() {
        return "@legacy-side:" + side
    }

    function rendererStateFor(panelState) {
        return panelAdapter.rendererStateFor(panelState)
    }

    function densityIsAdjustable(mode) {
        return panelAdapter.densityIsAdjustable(mode)
    }

    function defaultDensityFor(mode) {
        return panelAdapter.defaultDensityFor(mode)
    }

    function previewDensity(value) {
        panelAdapter.previewDensity(value)
    }

    function commitDensity(value) {
        panelAdapter.commitDensity(value)
    }

    function applyRendererState() {
        panelAdapter.applyRendererState()
    }

    function currentItemCaption() {
        const mode = embeddedGalleryPanel.presentationMode
        if (mode === "grid")
            return currentItemDecoration("galleryGridLabel-")
        if (mode === "icons")
            return currentItemDecoration("galleryIconsLabel-")
        if (mode === "masonry")
            return currentItemDecoration("galleryMasonryLabel-")
        return null
    }

    function currentItemSelectionSurface() {
        return currentItemDecoration("gallerySelectionSurface-")
    }

    function currentItemDecoration(prefix) {
        const entry = embeddedGalleryPanel.currentTransitionItem()
        function findLabel(item) {
            if (!item)
                return null
            if (String(item.objectName).startsWith(prefix))
                return item
            for (const child of item.children) {
                const label = findLabel(child)
                if (label)
                    return label
            }
            return null
        }
        return findLabel(entry)
    }

    function currentItemImageGeometry(targetItem) {
        if (!targetItem
                || typeof embeddedGalleryPanel.currentItemImageGeometry
                        !== "function")
            return Qt.rect(0, 0, 0, 0)
        return embeddedGalleryPanel.currentItemImageGeometry(targetItem)
    }

    function currentItemImageSource() {
        if (typeof embeddedGalleryPanel.currentItemImageSource !== "function")
            return ""
        return embeddedGalleryPanel.currentItemImageSource()
    }

    function beginPendingPointerActivation(semanticPanelId) {
        inputRouter.beginPendingPointerActivation(semanticPanelId)
    }

    function finishPendingPointerActivation() {
        inputRouter.finishPendingPointerActivation()
    }

    function forwardConsoleWheel(x, y, angleDeltaY, modifiers) {
        inputRouter.forwardConsoleWheel(x, y, angleDeltaY, modifiers)
    }

    function forwardConsoleMouseButton(x, y, button, down, modifiers) {
        inputRouter.forwardConsoleMouseButton(
                    x, y, button, down, modifiers)
    }

    Keys.priority: Keys.BeforeItem
    function tryOpenViewerFromKeyBar() {
        host.keyboardInput()
        return inputRouter.tryOpenViewer(null)
    }

    Keys.onPressed: (event) => { host.keyboardInput(); inputRouter.handlePressed(event) }
    Keys.onReleased: (event) => inputRouter.handleReleased(event)

    function reportSettledMetadataViewport() {
        // Catalog synchronization can emit layout signals before the bridge
        // commits its revision. Re-report after that transaction has settled,
        // including navigation that leaves the numeric visible range unchanged.
        embeddedGalleryPanel.publishMetadataVisibleRange()
    }

    property string appliedCursorReveal: ""

    function scheduleCursorReveal() {
        if (Number(panel.cursorRevealRevision || 0) > 0)
            Qt.callLater(host.revealRequestedCursor)
    }

    function revealRequestedCursor() {
        const revision = Number(panel.cursorRevealRevision || 0)
        const key = String(panel.id || "") + ":" + revision
        const gallery = embeddedGalleryPanel
        if (!revision || key === appliedCursorReveal || !gallery
                || !gallery.visible || gallery.galleryLayout.height <= 0
                || !gallery.controllerReady || !gallery.controller.catalogReady
                || panel.catalogProvisional === true
                || gallery.controller.cursorEntryId !== String(panel.cursorEntryId || ""))
            return

        // A remembered directory position or a switch from a later stripe
        // can leave this file offscreen. Use keyboard navigation's whole-row
        // alignment in Details, including when the cursor is the bottom row.
        if (gallery.pathViewportPlacementPending && !gallery.placeViewportForPathChange())
            return
        const index = gallery.controller.currentIndex
        gallery.expandGroupForIndex(index)
        gallery.ensureCurrentVisible(false, 0)
        const geometry = gallery.galleryLayout.indexGeometry(index)
        if (geometry.width > 0 && geometry.height > 0)
            appliedCursorReveal = key
    }

    onPanelChanged: {
        inputRouter.reconcilePanelIdentity(host.panel)
        panelAdapter.synchronizePanel(host.panel, host.layoutState)
        scheduleCursorReveal()
        Qt.callLater(host.reportSettledMetadataViewport)
    }
    onLayoutStateChanged: {
        panelAdapter.synchronizeLayout(host.panel, host.layoutState)
    }
    onDefaultListDensityChanged: panelAdapter.synchronizeLayout(
                                     host.panel, host.layoutState)
    onPanelActiveChanged: {
        if (host.panelActive)
            inputRouter.finishPendingPointerActivation()
        else
            inputRouter.finishPendingCommanderInput()
    }
    onCommandLineHasTextChanged: {
        if (host.commandLineHasText)
            inputRouter.acknowledgePendingCommanderInput()
    }
    onFastFindActiveChanged: {
        if (host.fastFindActive)
            inputRouter.acknowledgePendingCommanderInput()
    }

    Component.onCompleted: {
        registerDragPanel()
        panelAdapter.refreshPanelSession(host.panel)
        panelAdapter.synchronizeLayout(host.panel, host.layoutState)
        scheduleCursorReveal()
    }

    // Keep the circle and its centre on physical pixels even in a split
    // panel with a fractional scene offset.
    Shape {
        id: fileMenuIndicator
        objectName: "fileMenuHold-" + host.side
        property real progress: -1
        property point scenePosition
        readonly property real dpr: host.devicePixelRatio
        readonly property real unit: Math.max(1, Math.round(3 * dpr)) / dpr
        readonly property real thickness: Math.max(1, Math.round(1.5 * dpr)) / dpr
        readonly property real radius: (width - thickness) / 2
        readonly property point origin: visible && Number.isFinite(host.dropGeometryDependency(host))
            ? host.mapToItem(null, 0, 0) : Qt.point(0, 0)
        function offset(value, origin, extent, size) {
            const point = value + 5 * unit + size <= origin + extent
                ? value + 5 * unit : value - 2 * unit - size
            return Math.round(Math.max(origin, point) * dpr) / dpr - origin
        }
        visible: progress >= 0 && host.dropInputEnabled
        z: 100
        width: 2 * Math.round(8 * dpr) / dpr
        height: width
        preferredRendererType: Shape.CurveRenderer
        x: offset(scenePosition.x, origin.x, host.width, width)
        y: offset(scenePosition.y, origin.y, host.height, height)

        Connections {
            target: host.bridge
            ignoreUnknownSignals: true
            function onFileMenuProgress(side, position, fraction) {
                if (side === host.side) {
                    fileMenuIndicator.scenePosition = position
                    fileMenuIndicator.progress = fraction
                }
            }
        }
        ShapePath {
            strokeWidth: fileMenuIndicator.thickness
            strokeColor: Qt.alpha(host.theme.text, 0.24)
            fillColor: "transparent"
            PathAngleArc {
                centerX: fileMenuIndicator.width / 2
                centerY: fileMenuIndicator.height / 2
                radiusX: fileMenuIndicator.radius
                radiusY: fileMenuIndicator.radius
                sweepAngle: 360
            }
        }
        ShapePath {
            strokeWidth: fileMenuIndicator.thickness
            strokeColor: host.theme.text
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            PathAngleArc {
                centerX: fileMenuIndicator.width / 2
                centerY: fileMenuIndicator.height / 2
                radiusX: fileMenuIndicator.radius
                radiusY: fileMenuIndicator.radius
                startAngle: -90
                sweepAngle: Math.max(0, fileMenuIndicator.progress) * 360
            }
        }
    }

    // Read the complete name from the native catalog, independent of the
    // console's horizontal name offset and the current gallery presentation.
    readonly property string hoveredEntryName: session !== null
        && embeddedGalleryPanel.hoveredIndex >= 0
        ? session.entryNameAt(embeddedGalleryPanel.hoveredIndex) : ""
    TextMetrics {
        id: fullNameMetrics
        text: host.hoveredEntryName
        font: fullNameTip.font
    }
    F4ToolTip {
        id: fullNameTip
        objectName: "galleryFullNameTooltip-" + host.side
        parent: host
        visible: false // Full-name hover tooltips are disabled for now.
        text: host.hoveredEntryName
        x: Math.min(host.width - width, Math.max(0, embeddedGalleryPanel.hoverPointerX))
        y: Math.max(0, Math.min(host.height - height, embeddedGalleryPanel.hoverPointerY + 20))
        width: Math.round(Math.min(host.width, 480, fullNameMetrics.advanceWidth + leftPadding + rightPadding)
                          * host.devicePixelRatio) / host.devicePixelRatio
        mainTextObjectName: "galleryFullNameText-" + host.side
    }

    // Keep the three bundled folder rasters in Qt's image cache at the
    // current compact size. Only local resources are requested here.
    FontMetrics {
        id: compactIconMetrics
        font: embeddedGalleryPanel.iconLabelFont
    }
    Repeater {
        model: host.iconProvider?.name === "zoin"
               && typeof host.iconProvider.compactFileArtworkSource === "function"
               && (embeddedGalleryPanel.presentationMode === "details"
                   || embeddedGalleryPanel.presentationMode === "columns")
               ? ["folders", "parent-folder", "folder-symlink"] : []
        delegate: Image {
            required property string modelData
            objectName: "galleryFolderIconCache-" + host.side + "-" + modelData
            visible: false
            asynchronous: true
            // Qt keys provider rasters by the requested fit as well as the
            // URL and source size. Match the visible source-color image.
            fillMode: Image.PreserveAspectFit
            readonly property int extent: Math.max(1, Math.round(
                Math.max(embeddedGalleryPanel.density, Math.ceil(compactIconMetrics.height) + 6)
                - 2 * host.metrics.detailsIconVerticalPadding))
            sourceSize: Qt.size(extent, extent)
            source: {
                // Before attachment Qt uses the highest screen DPR for the
                // provider request, missing the real window's cache entry.
                if (!Window.window)
                    return ""
                const revision = host.iconProvider.revision
                return host.iconProvider.compactFileArtworkSource(
                    "qrc:/F4QtHost/icons/zoin/" + modelData + ".svg", extent, host.devicePixelRatio)
            }
        }
    }

    ZG.GalleryPanel {
        showTransparentGrid: host.bridge && host.bridge.settings ? host.bridge.settings.showCheckerboard !== false : true
        densityAdjustmentEnabled: !host.bridge?.viewerVisible
        liveSelectionUpdates: true
        id: embeddedGalleryPanel
        objectName: "embeddedGalleryPanel"
        // Gallery consumes Shift for range selection before it reaches the
        // host. Mirror both edges here so the F-bar follows the held key.
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Shift && !event.isAutoRepeat)
                inputRouter.forwardQtKey(event, true)
        }
        Keys.onReleased: event => {
            if (event.key === Qt.Key_Shift && !event.isAutoRepeat)
                inputRouter.forwardQtKey(event, false)
        }
        onPathViewportPlacementPendingChanged: {
            if (!pathViewportPlacementPending)
                host.scheduleCursorReveal()
        }
        onGroupDescriptorsChanged: host.scheduleCursorReveal()
        onVisibleChanged: host.scheduleCursorReveal()
        debugLayoutZones: host.debugLayoutZones
        anchors.fill: parent
        session: host.session
        fileFieldDescriptors: host.panel.fileFieldDescriptors || []
        iconResolver: f4GalleryIconResolver
        iconProvider: host.iconProvider
        presentationDensities: ({})
        theme: host.theme
        folderPreviewColor: host.iconProvider && host.iconProvider.folderArtworkColor
            ? host.iconProvider.folderArtworkColor : host.theme.folderIcon
        groupHeaderBackdropColor: host.groupHeaderBackdropColor
        metrics: host.metrics
        animateLayoutChanges: host.bridge && host.bridge.settings
            ? host.bridge.settings.animateResizing : false
        emptyStateEnabled: host.session !== null
                           && host.panel.loading !== true
                           && host.panel.catalogProvisional !== true
        emptyStateText: qsTr("Folder is empty")
        scrollBarsReady: host.panel.catalogProvisional !== true
        waitForScrollRows: true
        quickSearchMatches: host.panel.fastFind === true
                            ? (host.panel.fastFindMatches
                               || host.emptyQuickSearchMatches)
                            : host.emptyQuickSearchMatches
        quickSearchMatchColor: {
            if (host.theme.neutralFileTextColors)
                return host.theme.quickSearchMatch
            const supplied = String(host.panel.fastFindMatchColor || "")
            return supplied !== "" ? supplied : host.theme.quickSearchMatch
        }
        groupDescriptors: {
            // The bridge exposes only a complete group vector. For a large
            // catalog the epoch binding reevaluates this expression after the
            // bounded page lane commits its final page.
            const epoch = host.nativeGroupCatalogEpoch
            if (!host.panel.groupBy || host.panel.groupBy === "None")
                return host.noGroups
            if (host.bridge
                    && typeof host.bridge.groupCatalogForSide === "function")
                return host.bridge.groupCatalogForSide(host.side)
            return host.panel.groups || []
        }
        groupingMode: String(host.panel.groupBy || "None")
        groupingReverse: host.panel.groupReverse === true
        groupingFoldersSeparately: host.panel.groupFoldersSeparately === true
        groupStateKey: groupingMode === "None" ? "" : "side=" + String(host.side)
                          + "|path=" + String(host.panel.path || "")
                          + "|mode=" + String(host.panel.groupBy || "None")
                          + "|field=" + String(host.panel.groupFileField || "")
                          + "|reverse="
                          + (host.panel.groupReverse === true ? "1" : "0")
                          + "|folders="
                          + (host.panel.groupFoldersSeparately === true
                             ? "1" : "0")
                          + "|reverse=" + (host.panel.groupReverse === true)
                          + "|folders="
                          + (host.panel.groupFoldersSeparately === true)
        groupHeaderObjectSuffix: String(host.side)
        showDetailsHeader: false
        contentHorizontalInset: host.contentHorizontalInset
        hostCapabilities: host.effectiveHostCapabilities
        devicePixelRatio: host.devicePixelRatio
        viewerTransitionActive: host.viewerTransitionActive
        viewerTransitionEntryId: host.viewerTransitionEntryId
        showCursor: host.panelCursorVisible
                    || (host.pendingPointerActivation
                        && host.pendingPointerActivationPanelId
                           === panelAdapter.panelId(host.panel))
        focus: true
        autoFocus: false
        mouseWheelMode: host.mouseWheelMode
        benchmarkTracingEnabled: host.benchmarkTracingEnabled

        onActivateRequested: {
            // Row presses emit activation before their deferred cursor.
            // Let that cursor carry inactive-panel activation atomically;
            // only empty/current-row presses need a separate activation.
            Qt.callLater(function() {
                if (host.bridge && !host.pendingPointerActivation
                        && (!host.panelActive || host.commandLineOwnsNavigation))
                    host.bridge.requestActivate(host.side)
            })
        }
        onCursorRequested: (entryId, index, deferCommit) => {
            if (!host.bridge)
                return
            if (!host.panelActive) {
                inputRouter.beginPendingPointerActivation(
                            panelAdapter.panelId(host.panel))
                inputRouter.pointerActivationPreviewRequested(host.side)
            }
            const revision = Number(host.panel.catalogRevision || 0)
            host.bridge.requestCursor(
                        host.side, entryId, index, revision,
                        deferCommit,
                        deferCommit
                        && (embeddedGalleryPanel.keyboardShiftSelectionActive
                            || embeddedGalleryPanel.keyboardToggleSelectionActive))
        }
        onOpenRequested: (entryId, index, isImage, autoRepeat) => {
            if (host.bridge) {
                host.bridge.requestOpen(
                            host.side, entryId, index, isImage,
                            Number(host.panel.catalogRevision || 0), autoRepeat)
            }
        }
        onSelectionRequested: (mode, entryIds) => {
            if (host.bridge) {
                host.bridge.requestSelection(
                            host.side, mode, entryIds,
                            Number(host.panel.catalogRevision || 0))
            }
        }
        onSelectionTransactionRequested: (changes, cursorEntryId,
                                           cursorIndex) => {
            if (host.bridge) {
                host.bridge.requestSelectionTransaction(
                            host.side, changes, cursorEntryId, cursorIndex,
                            Number(host.panel.catalogRevision || 0))
            }
        }
        onMetadataVisibleRangeChanged: (firstRow, lastRow) => {
            if (host.bridge) {
                host.bridge.reportMetadataVisibleRange(
                            host.side, firstRow, lastRow,
                            Number(host.panel.catalogRevision || 0))
            }
        }
        onBenchmarkStage: (stage, metadata) => {
            panelAdapter.forwardBenchmarkStage(stage, metadata)
        }
        onConsoleWheelRequested: (x, y, angleDeltaY, modifiers) => {
            inputRouter.forwardConsoleWheel(x, y, angleDeltaY, modifiers)
        }
        onConsoleMouseButtonRequested: (x, y, button, down, modifiers) => {
            inputRouter.forwardConsoleMouseButton(
                        x, y, button, down, modifiers)
        }
    }
}
