pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import ZoinGallery 1.0 as ZG
import QWindowKit 1.0

Item {
    id: surfaces

    readonly property var officeFrame: {
        const frame = hostWindow.currentDocumentFrame()
        return frame && frame.mode === "office" && !hostWindow.needsFallbackGrid() ? frame : null
    }
    function officeKey(event) {
        return officeLayer.item && officeLayer.item.handleKey(event)
    }

    readonly property var markdownFrame: {
        const frame = hostWindow.currentDocumentFrame()
        return frame && frame.markdownSource !== undefined && !hostWindow.needsFallbackGrid()
            ? frame : null
    }
    readonly property bool markdownSplit: markdownFrame !== null && markdownFrame.kind === "editor"
    readonly property real previewWidth: markdownSplit ? hostWindow.snapPx(width / 2) : width
    function markdownKey(event) {
        return markdownLayer.item && markdownLayer.item.handleKey(event)
    }
    function quickViewKey(event) {
        const panels = panelsLayer.item
        return panels && panels.panelPair && hostWindow.embeddedPanelsShown
            && !hostWindow.embeddedTerminalShown && !hostWindow.hasDocumentSurface()
            && !hostWindow.needsFallbackGrid() && !hostWindow.galleryViewerOwnsKeyboard()
            && panels.panelPair.quickViewKey(event)
    }

    function cancelDocumentWindowIntentForEdgeNavigation() {
        const document = documentLayer.item
        if (document && document.interactionActive
                && !surfaces.hostWindow.hasBlockingOverlay()
                && !surfaces.hostWindow.queueDropdownOpen
                && !surfaces.hostWindow.hasOperationsQueueSurface()
                && (document.frame.kind === "viewer"
                    || document.frame.kind === "editor"))
            document.cancelPendingWindowIntent()
    }

    required property ApplicationWindow hostWindow
    required property WindowAgent nativeWindowAgent
    required property bool nativeWindowAgentReady
    required property Item focusTarget
    required property var shellController
    required property var galleryController
    required property Window themeEditor
    required property ZG.GalleryThemePalette galleryTheme
    required property ZG.GalleryPresentationMetrics galleryMetrics
    property bool usesQwk: false
    readonly property bool fullscreenGallery: surfaces.galleryController.viewerVisible && galleryViewerLayer.visible
        && surfaces.hostWindow.visibility === Window.FullScreen

    readonly property alias titleBarItem: titleBar
    readonly property alias systemDragAreaItem: systemDragArea
    readonly property alias menuBar: semanticMenu
    readonly property alias appIconButton: titleBar.appIconButton
    readonly property alias workspaceBarItem: titleBar.workspaceBarItem
    readonly property alias macSystemButtonAreaItem:
        titleBar.macSystemButtonAreaItem
    readonly property alias galleryViewerLoader: galleryViewerLayer
    readonly property alias operationsQueueLoader: operationsQueueLayer
    readonly property alias overlayController: overlayHost

    QuickViewController {
        id: quickViewController
        hostWindow: surfaces.hostWindow
        bridge: surfaces.galleryController
    }

    Rectangle {
        anchors.fill: parent
        color: surfaces.hostWindow.useTransparentWindowBackground
               ? surfaces.hostWindow.windowBackgroundColor : "transparent"
    }

    Item {
        id: systemDragArea
        objectName: "systemDragArea"
        anchors.left: parent.left
        anchors.right: parent.right
        readonly property real resizeBorderInset: {
            const dpr = surfaces.hostWindow.dpr
            if (Qt.platform.os !== "windows" || !surfaces.nativeWindowAgentReady
                    || surfaces.hostWindow.visibility === Window.Maximized
                    || typeof qtDialogGeometry === "undefined")
                return 0
            // QWindowKit gives the top resize border priority over the caption.
            return (qtDialogGeometry.systemResizeBorderPixels(surfaces.hostWindow) + 1) / dpr
        }
        y: surfaces.hostWindow.titleBarHidden ? resizeBorderInset : 0
        height: surfaces.hostWindow.titleBarHidden
            ? surfaces.hostWindow.snapPx(surfaces.hostWindow.verticalContentSpacing)
            : surfaces.hostWindow.menuBarHeight
        visible: !surfaces.fullscreenGallery
        z: 20

        MouseArea {
            anchors.fill: parent
            visible: surfaces.hostWindow.titleBarHidden
            acceptedButtons: Qt.LeftButton
            // Some window managers deliver the overlay press as a client event.
            onPressed: surfaces.hostWindow.startSystemMove()
        }

        ShellTitleBar {
            id: titleBar
            hostWindow: surfaces.hostWindow
            semanticLayer: surfaces
            nativeWindowAgent: surfaces.nativeWindowAgent
            nativeWindowAgentReady: surfaces.nativeWindowAgentReady
            usesQwk: surfaces.usesQwk
            themeEditor: surfaces.themeEditor
            anchors.left: parent.left
            anchors.right: parent.right
            height: visible ? parent.height : 0
            visible: !surfaces.hostWindow.titleBarHidden
            onApplicationMenuRequested: applicationMenu.popup(titleBar.appIconButton, 0,
                                                            titleBar.appIconButton.height)
        }
    }

    SemanticMenuBar {
        id: semanticMenu
        objectName: "panelMenuBar"
        hostWindow: surfaces.hostWindow
        semanticLayer: surfaces
        nativeWindowAgent: surfaces.nativeWindowAgent
        nativeWindowAgentReady: surfaces.nativeWindowAgentReady
        usesQwk: false
        menu: surfaces.hostWindow.menuBarModel
        visible: menu.active === true && (menu.items || []).length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        y: surfaces.hostWindow.menuBarHeight
        height: surfaces.hostWindow.panelPathRowHeight
        // Match the path row's translucent foreground over the title surface.
        color: surfaces.hostWindow.titleBarBg
        overlayColor: surfaces.hostWindow.panelPathBg
        z: 90

        Rectangle {
            objectName: "panelMenuBarSeparator"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: surfaces.hostWindow.separatorWidth
            color: surfaces.hostWindow.separatorColor
        }
    }

    ApplicationMenuPopup {
        id: applicationMenu
        hostWindow: surfaces.hostWindow
    }

    Item {
        anchors.fill: parent
        opacity: surfaces.hostWindow.normalSurfaceOpacity

        Loader {
            id: panelsLayer
            objectName: "persistentPanelsLayer"
            anchors.fill: parent
            active: surfaces.hostWindow.retainedShellSurfaceCreated
            visible: !surfaces.hostWindow.hasOperationsQueueSurface()
            opacity: surfaces.hostWindow.hasStandaloneDocumentSurface() ? 0 : 1
            sourceComponent: PanelsSurface {
                panelChromeLayer: surfaces
                splitterHovered: mainPanelSplitter.hovered
                splitterDragging: mainPanelSplitter.dragging
                enabled: !surfaces.hostWindow.queueDropdownOpen
                hostWindow: surfaces.hostWindow
                menuBar: surfaces.menuBar
                focusTarget: surfaces.focusTarget
                galleryController: surfaces.galleryController
                galleryTheme: surfaces.galleryTheme
                galleryMetrics: surfaces.galleryMetrics
            }
        }

        Loader {
            id: documentLayer
            objectName: "persistentDocumentLayer"
            anchors.fill: parent
            anchors.rightMargin: surfaces.markdownSplit ? surfaces.previewWidth : 0
            active: surfaces.hostWindow.retainedDocumentSurfaceCreated
                    || surfaces.hostWindow.documentSurfacePrewarmed
            visible: surfaces.hostWindow.hasStandaloneDocumentSurface()
                     && !surfaces.officeFrame
                     && (!surfaces.markdownFrame || surfaces.markdownSplit)
            sourceComponent: DocumentSurface {
                enabled: !surfaces.hostWindow.queueDropdownOpen
                hostWindow: surfaces.hostWindow
                menuBar: surfaces.menuBar
                // The store publishes each non-null document here. Closing
                // changes visibility only: rebinding the hidden document to
                // an equivalent fallback re-evaluates every text run on Esc.
                frame: surfaces.hostWindow.retainedDocumentFrame.mode === "markdown"
                    || surfaces.hostWindow.retainedDocumentFrame.mode === "office"
                    ? ({}) : surfaces.hostWindow.retainedDocumentFrame
                interactionActive:
                    documentLayer.visible
                    && !surfaces.hostWindow.needsFallbackGrid()
            }
            z: 10
        }

        Loader {
            id: officeLayer
            active: surfaces.officeFrame !== null
            width: parent.width
            y: surfaces.hostWindow.menuBarHeight
            height: Math.max(0, parent.height - y - surfaces.hostWindow.keyBarHeight())
            z: 11
            sourceComponent: OfficeSurface {
                hostWindow: surfaces.hostWindow
                frame: surfaces.officeFrame || ({})
                keyTarget: surfaces.focusTarget
            }
        }

        Loader {
            id: markdownLayer
            active: surfaces.markdownFrame !== null
            anchors.right: parent.right
            width: surfaces.previewWidth
            y: surfaces.hostWindow.menuBarHeight
            height: Math.max(0, parent.height - y - surfaces.hostWindow.keyBarHeight())
            z: 11
            sourceComponent: MarkdownSurface {
                hostWindow: surfaces.hostWindow
                frame: surfaces.markdownFrame || ({})
                keyTarget: surfaces.focusTarget
                split: surfaces.markdownSplit
            }
        }

        Timer {
            interval: 0
            running: surfaces.hostWindow.retainedShellSurfaceCreated
                     && !surfaces.hostWindow.documentSurfacePrewarmed
            onTriggered: surfaces.hostWindow.documentSurfacePrewarmed = true
        }

    }

    Popup {
        id: queueDropdown
        readonly property PopupKeyContext keyContext: PopupKeyContext {
            popup: queueDropdown
        }
        objectName: "operationsQueueDropdown"
        parent: Overlay.overlay
        x: surfaces.hostWindow.snapPx(Math.max(8, parent.width - width - 8))
        y: surfaces.hostWindow.menuTop
        width: surfaces.hostWindow.snapPx(Math.min(920, parent.width - 16))
        height: Math.min(surfaces.hostWindow.menuAvailableHeight,
            surfaces.hostWindow.snapPx((operationsQueueLayer.item?.preferredHeight ?? 200) + 2 * padding))
        padding: 1 / surfaces.hostWindow.dpr
        modal: true
        dim: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Shortcut {
            sequence: "Escape"
            enabled: queueDropdown.visible
            onActivated: surfaces.hostWindow.queueDropdownOpen = false
        }
        visible: surfaces.hostWindow.nativeQueueDropdownEnabled && surfaces.hostWindow.queueDropdownOpen && !surfaces.hostWindow.hasBlockingOverlay()
        // Synchronize at the start of dismissal. A delayed closed signal can
        // otherwise clear a newer open request from the title-bar button.
        onAboutToHide: if (!surfaces.hostWindow.hasBlockingOverlay()) surfaces.hostWindow.queueDropdownOpen = false
        background: Rectangle {
            color: surfaces.hostWindow.controlBorder
            radius: surfaces.hostWindow.snapPx(10)
        }
        contentItem: Loader {
            id: operationsQueueLayer
            objectName: "operationsQueueLayer"
            active: surfaces.hostWindow.retainedOperationsQueueCreated || surfaces.hostWindow.queueDropdownOpen
            sourceComponent: OperationsQueueSurface {
                hostWindow: surfaces.hostWindow
                availableHeight: surfaces.hostWindow.menuAvailableHeight - 2 * queueDropdown.padding
                menuBar: surfaces.menuBar
                queue: surfaces.hostWindow.operationsQueueFrame()
                dropdown: true
                interactionActive: surfaces.hostWindow.queueDropdownOpen
            }
        }
    }

    Loader {
        id: galleryViewerLayer
        objectName: "galleryViewerLayer"
        readonly property int presentationState: surfaces.galleryController.viewerState === undefined ? 3 : surfaces.galleryController.viewerState
        readonly property int dockSide: surfaces.galleryController.quickViewSide === undefined ? -1 : surfaces.galleryController.quickViewSide
        property real fullProgress: 1
        function updatePresentation() {
            const target = dockSide < 0 || presentationState === 2 || presentationState === 3 ? 1 : 0
            presentationAnimation.stop()
            if (dockSide >= 0 && (presentationState === 2 || presentationState === 4)) {
                presentationAnimation.to = target
                presentationAnimation.start()
            } else {
                fullProgress = target
            }
        }
        onPresentationStateChanged: updatePresentation()
        onDockSideChanged: updatePresentation()
        Component.onCompleted: updatePresentation()
        NumberAnimation {
            id: presentationAnimation
            target: galleryViewerLayer
            property: "fullProgress"
            duration: 150
            onFinished: {
                surfaces.galleryController.settleViewer()
                if (galleryViewerLayer.presentationState === 1 && galleryViewerLayer.item && galleryViewerLayer.item.item)
                    galleryViewerLayer.item.item.focusSource()
            }
        }
        readonly property real dockX: dockSide < 0 ? 0 : surfaces.hostWindow.nativePanelX(dockSide)
        readonly property real dockY: surfaces.hostWindow.menuBarHeight
        readonly property real dockWidth: dockSide < 0 ? parent.width : surfaces.hostWindow.nativePanelWidth(dockSide)
        readonly property real dockHeight: dockSide < 0 ? parent.height - dockY : surfaces.hostWindow.nativePanelHeight(dockSide, dockY)
        readonly property real fullY: surfaces.fullscreenGallery ? 0 : titleBar.height
        x: surfaces.hostWindow.snapPx(dockX * (1 - fullProgress))
        y: surfaces.hostWindow.snapPx(dockY + (fullY - dockY) * fullProgress)
        width: surfaces.hostWindow.snapPx(dockWidth + (parent.width - dockWidth) * fullProgress)
        height: surfaces.hostWindow.snapPx(dockHeight + (parent.height - fullY - dockHeight) * fullProgress)
        clip: true
        active: (surfaces.galleryController.viewerMounted === undefined ? surfaces.galleryController.viewerVisible : surfaces.galleryController.viewerMounted)
                && !surfaces.hostWindow.hasDocumentSurface()
                && !surfaces.hostWindow.needsFallbackGrid()
        visible: active && !surfaces.hostWindow.hasOperationsQueueSurface()
        sourceComponent: active ? galleryViewerSurface : undefined
        z: 60
    }

    // Docked Quick View sits above the panels, including their overlapping
    // gutter. Keep the divider at shell level so it owns that pointer region.
    PanelSplitter {
        id: mainPanelSplitter
        objectName: "mainPanelSplitter"
        devicePixelRatio: surfaces.hostWindow.dpr
        x: surfaces.hostWindow.snapPx(splitPosition - width / 2)
        y: surfaces.hostWindow.menuBarHeight
        height: Math.max(surfaces.hostWindow.nativePanelHeight(0, y),
                         surfaces.hostWindow.nativePanelHeight(1, y))
        availableWidth: parent.width
        minimumPanelWidth: surfaces.hostWindow.panelMinimumWidth
        ratio: surfaces.hostWindow.panelSplitRatio
        defaultRatio: 0.5
        keySink: surfaces.focusTarget
        surfaceActive: panelsLayer.item !== null && surfaces.hostWindow.nativeTwoPanelSurfaceActive
                       && !surfaces.hostWindow.queueDropdownOpen
                       && surfaces.hostWindow.widePanelSide() < 0
                       && panelsLayer.item.hasPanelForSide(0)
                       && panelsLayer.item.hasPanelForSide(1)
        surfaceVisible: panelsLayer.item !== null && surfaces.hostWindow.nativeTwoPanelSurfaceVisible
                        && surfaces.hostWindow.widePanelSide() < 0
                        && panelsLayer.item.hasPanelForSide(0)
                        && panelsLayer.item.hasPanelForSide(1)
        hoverLineColor: surfaces.hostWindow.separatorHoverColor
        activeLineColor: surfaces.hostWindow.separatorActiveColor
        trackColor: "transparent"
        separatorColor: surfaces.hostWindow.separatorColor
        separatorWidth: surfaces.hostWindow.separatorWidth
        gutterWidth: surfaces.hostWindow.panelContentSpacing * 2
        // The left panel owns its edge controls, including its scrollbar.
        // Keep the divider above docked viewers without stealing that lane.
        leadingHitInset: Math.floor((width - separatorWidth) / 2
                                   * devicePixelRatio) / devicePixelRatio
        opacity: surfaces.hostWindow.normalSurfaceOpacity
        // Keep the gutter interactive above docked Quick View, but do not
        // paint it across the expanding full-area image.
        z: surfaces.galleryController.viewerVisible
           && galleryViewerLayer.dockSide < 0 ? 59 : 61

        onRatioRequested: (nextRatio) => {
            if (panelsLayer.item && panelsLayer.item.panelPair)
                panelsLayer.item.panelPair.publishSplitRatio(nextRatio)
        }
        onDraggingChanged: {
            if (!dragging && panelsLayer.item && panelsLayer.item.panelPair)
                panelsLayer.item.panelPair.flushSplitUpdate()
        }
        onFocusReleaseRequested: {
            Qt.callLater(surfaces.hostWindow.restoreSurfaceFocus)
        }
    }

    Component {
        id: galleryViewerSurface

        Loader {
            anchors.fill: parent
            // Incubate the first docked viewer between frames. Subsequent
            // hovers reuse the same item and the current session binding.
            asynchronous: galleryViewerLayer.presentationState === 1
            source: surfaces.galleryController.viewerComponentUrl

            onLoaded: {
                if (!item)
                    return
                // Cached sessions publish image dimensions synchronously.
                // Use the concrete window's render DPR before converting them
                // to logical units. On fractional-scale Wayland the screen's
                // integer wl_output scale can differ from QQuickWindow's
                // effective render-target DPR.
                item.devicePixelRatio = Qt.binding(
                            () => surfaces.hostWindow.devicePixelRatio)
                item.bridge = surfaces.galleryController
                item.session = Qt.binding(
                            () => surfaces.galleryController.viewerSession)
                item.sourcePanel = Qt.binding(
                            () => surfaces.hostWindow.galleryPanelHost(
                                surfaces.galleryController.viewerSide))
                if (item.hostWindow !== undefined) item.hostWindow = surfaces.hostWindow
                if (item.fullViewProgress !== undefined) item.fullViewProgress = Qt.binding(() => galleryViewerLayer.fullProgress)
                if (item.presentationMoving !== undefined) item.presentationMoving = Qt.binding(() => presentationAnimation.running)
                item.keySink = surfaces.focusTarget
                item.theme = surfaces.galleryTheme
                item.surfaceActive = Qt.binding(
                            () => (surfaces.galleryController.viewerVisible
                                   || (surfaces.galleryController.quickView && surfaces.galleryController.quickView.active === true))
                              && !surfaces.hostWindow.hasBlockingOverlay()
                              && !surfaces.hostWindow.hasDocumentSurface()
                              && !surfaces.hostWindow.hasOperationsQueueSurface()
                              && !surfaces.hostWindow.needsFallbackGrid())
                if (item.surfaceActive) item.forceActiveFocus()
            }
        }
    }

    OverlayHost {
        id: overlayHost
        hostWindow: surfaces.hostWindow
        menuBar: surfaces.menuBar
        semanticLayer: surfaces
        shellController: surfaces.shellController
        frames: surfaces.hostWindow.overlayFrames()
        anchors.fill: parent
        z: 100
    }

    // Qt's overlay treats presses on a sibling Item as clicks outside its
    // active Popup. Hosting the shared bar in its own non-modal Popup keeps
    // the menu stack and keyboard focus intact when a shortcut is clicked.
    Popup {
        id: localShortcutHost
        parent: Overlay.overlay
        popupType: Popup.Item
        visible: !!surfaces.hostWindow.localPopupKeyContext
        x: 0
        y: surfaces.height - height
        width: surfaces.width
        height: surfaces.hostWindow.keyBarHeight()
        padding: 0
        modal: false
        dim: false
        focus: false
        closePolicy: Popup.NoAutoClose
        z: 1200
        background: null
        contentItem: Item {}
    }
    KeyBarView {
        parent: surfaces.hostWindow.localPopupKeyContext ? localShortcutHost.contentItem : surfaces
        hostWindow: surfaces.hostWindow
        shellController: surfaces.shellController
        focusTarget: surfaces.focusTarget
        keyBar: {
            const bar = surfaces.hostWindow.keyBarModel
            if (!markdownLayer.item?.finding || surfaces.markdownSplit || bar.popup || !bar.items?.[2])
                return bar
            const flags = surfaces.hostWindow.keyBarModifierFlags(bar.modifier)
            const items = bar.items.slice()
            const next = {modifier: "normal", text: qsTr("Next match"), icon: "search"}
            const previous = {modifier: "shift", text: qsTr("Previous match"), icon: "search"}
            const alternatives = (items[2].alternatives || []).filter(
                item => surfaces.hostWindow.keyBarModifierFlags(item.modifier) & 0x0002)
            alternatives.push(next, previous)
            const f3 = Object.assign({}, items[2], {alternatives: alternatives})
            if (!(flags & 0x0002)) {
                f3.text = flags & 0x0010 ? previous.text : next.text
                f3.icon = "search"
                f3.disabled = false
            }
            items[2] = f3
            return Object.assign({}, bar, {items: items})
        }
        // A click bypasses Qt's Shortcut and Keys handlers. Give the same
        // document-local shortcuts first refusal before forwarding to Go.
        localFunctionKey: function(index, modifiers) {
            if (!surfaces.hostWindow.currentDocumentFrame() || surfaces.hostWindow.hasBlockingOverlay())
                return false
            if (index === 11 && modifiers === 0x0010 && !galleryVisible) {
                surfaces.hostWindow.action({target: "app", action: "presentation.toggle"}, true)
                return true
            }
            if (!surfaces.markdownFrame || surfaces.markdownSplit)
                return false
            const mods = (modifiers & 0x0010 ? Qt.ShiftModifier : 0)
                       | (modifiers & 0x0008 ? Qt.ControlModifier : 0)
                       | (modifiers & 0x0002 ? Qt.AltModifier : 0)
            return surfaces.markdownKey({key: Qt.Key_F1 + index, modifiers: mods, text: ""})
        }
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: surfaces.hostWindow.keyBarHeight()
        opacity: surfaces.hostWindow.normalSurfaceOpacity
        z: surfaces.hostWindow.localPopupKeyContext ? 1200 : (keyBar.popup ? 101 : 40)
    }

    ToastView {
        hostWindow: surfaces.hostWindow
        toast: surfaces.hostWindow.toastModel
        anchors.horizontalCenter: parent.horizontalCenter
        y: surfaces.hostWindow.menuBarHeight + 8
        opacity: surfaces.hostWindow.normalSurfaceOpacity
        z: 200

        onDismissRequested: surfaces.hostWindow.action({
            "action": "toast.dismiss",
            "target": "toast"
        })
    }
}
