pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

Item {
    id: controller
    required property ApplicationWindow hostWindow
    required property var bridge
    readonly property var preferences: bridge && bridge.quickViewPreferences !== undefined
                                       ? bridge.quickViewPreferences : null
    readonly property var shell: hostWindow.shellFrame() || ({})
    readonly property var view: {
        const candidate = hostWindow.sceneStoreApi.quickViewDock || ({})
        const sideVisible = Number(candidate.side) === 0 ? shell.showLeftPanel !== false : shell.showRightPanel !== false
        return hostWindow.embeddedPanelsShown && sideVisible && !hostWindow.embeddedTerminalShown ? candidate : ({})
    }
    readonly property var sourceHost: view.id ? hostWindow.galleryPanelHost(Number(view.sourceSide)) : null
    readonly property var sourceGallery: sourceHost ? sourceHost.galleryPanel : null
    readonly property var sourceSession: sourceHost ? sourceHost.session : null
    readonly property bool blocked: !view.id || !preferences || !preferences.values.previewOnHover
        || bridge.viewerVisible || hostWindow.queueDropdownOpen || (sourceGallery && sourceGallery.dragCursorActive) || hostWindow.hasBlockingOverlay()
        || hostWindow.hasDocumentSurface() || hostWindow.hasOperationsQueueSurface()
        || hostWindow.needsFallbackGrid() || !hostWindow.nativeTwoPanelSurfaceActive
    readonly property string viewIdentity: String(view.id || "")
    readonly property bool nativeRendering: !hostWindow.needsFallbackGrid()
    onNativeRenderingChanged: configure()
    onViewIdentityChanged: {
        requestedEntry = ""
        // Opening the dock is keyboard navigation, not a pointer move.
        // Ignore the row already under the mouse until pointerMoved().
        hoverArmed = false
    }
    property string configuredShell: ""
    property string requestedEntry: ""
    property real generation: 0
    property bool hoverArmed: false
    visible: false

    function configure() {
        if (!preferences || !shell.id) return
        const nativeImages = !preferences.values.useBuiltinF4Viewer && !hostWindow.needsFallbackGrid()
        const nativeVideos = nativeImages && sourceSession
                && sourceSession.videoPlaybackAvailable === true
        const key = shell.id + ":" + nativeImages + ":" + nativeVideos
        if (configuredShell === key) return
        configuredShell = key
        hostWindow.action({action: "quickView.configure", target: shell.id,
            nativeImages: nativeImages, nativeVideos: nativeVideos}, true)
    }
    function synchronize() {
        configure()
        if (typeof bridge.synchronizeQuickView === "function")
            bridge.synchronizeQuickView(view)
    }
    function preview(entryId, index) {
        if (!view.id || !sourceSession || requestedEntry === entryId) return
        requestedEntry = entryId
        generation = Math.max(generation, Number(view.previewGeneration || 0)) + 1
        hostWindow.action({action: "quickView.preview", target: view.id,
            sourcePanelId: view.sourcePanelId, catalogRevision: sourceSession.catalogRevision,
            entryId: entryId, index: index, generation: generation}, true)
    }
    function hover() {
        if (blocked || !hoverArmed || !sourceSession || !sourceGallery
                || !sourceGallery.hoverPointerInside || sourceGallery.hoveredIndex < 0) {
            clearHover()
            return
        }
        const index = sourceGallery.hoveredIndex
        if (bridge && typeof bridge.setQuickViewVideoHover === "function"
                && bridge.setQuickViewVideoHover(sourceSession, index)) {
            // Cancel a previous provider preview once. Video-to-video
            // switches never send a shell action or change the panel cursor.
            preview("", -1)
            return
        }
        preview(sourceSession.entryIdAt(index), sourceSession.sourceIndexAt(index))
    }
    function pointerMoved() {
        // Coordinates change before hit testing has published the new row.
        if (hoverArmed || blocked || !sourceGallery || !sourceGallery.hoverPointerInside) return
        hoverArmed = true
        Qt.callLater(hover)
    }
    function clearVideoHover() {
        if (bridge && typeof bridge.setQuickViewVideoHover === "function")
            bridge.setQuickViewVideoHover(null, -1)
    }
    function clearHover() {
        clearVideoHover()
        preview("", -1)
    }
    function keyboardNavigation() {
        hoverArmed = false
        clearHover()
    }
    Connections {
        target: controller.sourceHost
        ignoreUnknownSignals: true
        function onKeyboardInput() { controller.keyboardNavigation() }
    }
    onViewChanged: synchronize()
    onShellChanged: configure()
    onSourceSessionChanged: {
        clearVideoHover()
        requestedEntry = ""
        synchronize()
    }
    onBlockedChanged: {
        if (blocked) {
            hoverArmed = false
            // Removing the dock also notifies viewerVisible, a dependency
            // of blocked. Let the binding finish before changing the dock.
            Qt.callLater(hover)
        }
    }
    Component.onCompleted: synchronize()
    Connections {
        target: controller.preferences
        function onChanged() { controller.synchronize(); controller.hover() }
    }
    Connections {
        target: controller.sourceGallery
        // Finish pointer delivery before touching the viewer. Read the
        // live row on dispatch so a superseded event cannot open a file.
        function onHoveredIndexChanged() { Qt.callLater(controller.hover) }
        function onHoverPointerInsideChanged() {
            if (controller.sourceGallery.hoverPointerInside) controller.pointerMoved()
            else controller.clearHover()
        }
        function onHoverPointerXChanged() { controller.pointerMoved() }
        function onHoverPointerYChanged() { controller.pointerMoved() }
    }
    Connections {
        target: controller.sourceSession
        function onCurrentIndexChanged() { controller.keyboardNavigation() }
        function onVideoPlaybackAvailableChanged() {
            controller.configuredShell = ""
            controller.synchronize()
        }
        function onCatalogRevisionChanged() {
            controller.clearVideoHover()
            controller.requestedEntry = ""
            controller.hoverArmed = false
            controller.synchronize()
        }
    }
}
