pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import ZoinGallery 1.0 as ZG
import "ViewerKeys.js" as ViewerKeys

FocusScope {
    id: host

    property var session: null
    property var hostWindow: null
    property bool managedPresentation: bridge && bridge.quickViewSide !== undefined && bridge.quickViewSide >= 0
    property real fullViewProgress: 1
    property bool presentationMoving: false
    // Development-only opt-in supplied by the Qt host at startup.
    readonly property bool slowViewerTransition:
        typeof f4SlowViewerTransition !== "undefined" && f4SlowViewerTransition
    readonly property bool transitionDebug:
        Qt.application.arguments.indexOf("--debug-viewer-transition") >= 0
    readonly property bool docked: managedPresentation && bridge.viewerState === 1
    // finishClose clears completingClose before the deferred bridge teardown.
    readonly property bool closing: galleryViewer.completingClose || !galleryViewer.viewerContentVisible
    readonly property string videoPlaybackMode: {
        if (docked && bridge && bridge.quickViewPreferences
                && bridge.quickViewPreferences.values)
            return String(bridge.quickViewPreferences.values.videoPlaybackMode
                          || "autoplay-muted")
        if (bridge && bridge.settings && bridge.settings.values)
            return String(bridge.settings.values.videoPlaybackMode
                          || "autoplay-muted")
        return "autoplay-muted"
    }
    readonly property var videoIconSources: {
        if (!hostWindow || typeof hostWindow.lucideIconSource !== "function")
            return ({})
        const tint = theme.text
        return ({
            audio: hostWindow.lucideIconSource("audio-lines", 18, tint),
            captions: hostWindow.lucideIconSource("captions", 18, tint),
            keyboard: hostWindow.lucideIconSource("keyboard", 18, tint),
            play: hostWindow.lucideIconSource("play", 18, tint),
            pause: hostWindow.lucideIconSource("pause", 18, tint),
            loop: hostWindow.lucideIconSource("repeat", 18, tint),
            muted: hostWindow.lucideIconSource("volume-x", 18, tint),
            sound: hostWindow.lucideIconSource("volume-2", 18, tint)
        })
    }
    readonly property bool playbackPresentationVisible: {
        const targetWindow = host.Window.window
        const windowVisible = targetWindow && targetWindow.visible
                && targetWindow.visibility !== Window.Minimized
                && targetWindow.visibility !== Window.Hidden
        const viewerVisible = docked || (bridge && bridge.viewerVisible)
        return Boolean(windowVisible && viewerVisible && host.hostWindow
                       && !host.hostWindow.hasOperationsQueueSurface()
                       && !host.hostWindow.hasDocumentSurface()
                       && !host.hostWindow.needsFallbackGrid())
    }
    function focusSource() {
        if (!bridge) return
        bridge.requestActivate(bridge.viewerSide)
        const panel = hostWindow ? hostWindow.galleryPanelHost(bridge.viewerSide) : null
        if (panel) panel.forceActiveFocus()
    }
    function closePresentation() {
        if (docked) focusSource()
        else if (managedPresentation) bridge.collapseQuickView()
    }
    // The viewer receives focus before its deferred beginOpen(). Let that
    // transition settle before starting the return flight, even if Enter
    // repeats faster than the animation. The pending close belongs to this
    // Loader instance and must never carry over to the next image viewer.
    property bool closeAfterOpen: false
    property bool reopenAfterClose: false
    readonly property bool fullyOpen: !closing && !galleryViewer.transitioning
                                      && galleryViewer.transitionProgress === 1
    onFullyOpenChanged: {
        // Avoid restarting the same animation from inside its completion signal.
        if (fullyOpen && closeAfterOpen)
            Qt.callLater(finishPendingClose)
    }
    function finishPendingClose() {
        if (!closeAfterOpen) return
        closeAfterOpen = false
        if (fullyOpen && !managedPresentation)
            galleryViewer.requestClose()
    }
    function handleKey(event, down) {
        if ((event.key === Qt.Key_F3 && event.modifiers === Qt.NoModifier)
                || ViewerKeys.isKeypad5(event)) {
            event.accepted = true
            if (down && !event.isAutoRepeat) {
                bridge.suppressKeyRelease(event.key)
                if (docked) bridge.expandQuickView()
                else galleryViewer.requestImmediateClose()
            }
            return true
        }
        const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter
        if (enter && !down && !event.isAutoRepeat)
            reopenAfterClose = false
        if (enter && down && !managedPresentation && !(event.modifiers & Qt.AltModifier)) {
            if (fullyOpen)
                galleryViewer.requestClose()
            else if (!closing)
                closeAfterOpen = true
            else if (event.isAutoRepeat && galleryViewer.completingClose
                     && galleryViewer.transitionHasGeometry && !galleryViewer.currentIsVideo)
                reopenAfterClose = true
            event.accepted = true
            return true
        }
        if (galleryViewer.handleImageHdrKey(event, down))
            return true
        if (event.key === Qt.Key_F12 && event.modifiers === Qt.NoModifier
                && bridge && bridge.settings) {
            event.accepted = true
            if (down && !event.isAutoRepeat)
                bridge.settings.showCheckerboard = !bridge.settings.showCheckerboard
            return true
        }
        if (down && event.key === Qt.Key_Escape && !docked
                && !managedPresentation && bridge) {
            // Gallery's immediate close destroys the focused surface before
            // key-up. Pair Escape ownership before invoking its close handler.
            bridge.suppressKeyRelease(event.key)
        }
        // Qt maps physical Control to Meta on macOS. Leave Command+Q to Quit.
        if (managedPresentation && event.key === Qt.Key_Q
                && event.modifiers === (Qt.platform.os === "osx" ? Qt.MetaModifier : Qt.ControlModifier)) {
            event.accepted = true
            if (keySink) keySink.sendQtKeyEvent(event.key, event.text, down, event.modifiers, event.nativeScanCode, event.isAutoRepeat)
            return true
        }
        if (!docked) return false
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            if (down && !event.isAutoRepeat) bridge.expandQuickView()
            return true
        }
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Tab) {
            event.accepted = true
            if (down) focusSource()
            return true
        }
        return false
    }
    TapHandler {
        enabled: host.docked
        onPressedChanged: if (pressed) {
            host.bridge.requestActivate(host.bridge.quickViewSide)
            host.forceActiveFocus()
        }
    }
    // The persistent panel host remains loaded below the full-area viewer and
    // supplies the thumbnail geometry/source for both halves of the shared
    // expand/collapse transition.
    property var sourcePanel: null
    property var bridge: null
    // Kept for source compatibility with older host loaders.  The full-area
    // viewer never calls this sink: its keyboard surface is modal.
    property var keySink: null
    property ZG.GalleryThemePalette theme: ZG.GalleryThemePalette {}
    // The host keeps this Loader alive beneath commander dialogs. Reacquire
    // focus when the viewer becomes the top input surface again.
    property bool surfaceActive: true
    property var hostCapabilities: ({
        cursor: true,
        open: true,
        selection: true,
        viewer: true
    })
    property real devicePixelRatio: 1.0
    property int nonFullscreenVisibility: Window.Windowed
    // Expose the viewer's exact animation/gesture progress so the embedding
    // shell can fade its chrome in lockstep with the image transition.
    readonly property real surfaceProgress: managedPresentation ? fullViewProgress : galleryViewer.surfaceProgress
    readonly property bool viewedFileSelected: {
        const revision = session ? session.selectionRevision : 0
        const catalogRevision = session ? session.catalogRevision : 0
        return session && galleryViewer.presentedIndex >= 0
            && session.isSelectedAt(galleryViewer.presentedIndex)
    }
    readonly property string tabTitle: {
        const revision = session ? session.catalogRevision : 0
        const index = galleryViewer.presentedIndex
        const name = session && index >= 0 ? session.entryNameAt(index) : ""
        const percent = galleryViewer.flickableArea.zoomScale * 100
        const zoom = percent < 10 ? Number(percent.toFixed(1)) : Math.round(percent)
        return name === "" ? "" : name + " — " + zoom + "%"
    }

    onSurfaceActiveChanged: {
        if (surfaceActive)
            forceActiveFocus()
    }

    function toggleFullscreen() {
        const targetWindow = host.Window.window
        if (!targetWindow)
            return
        if (docked) bridge.expandQuickView()
        if (targetWindow.visibility === Window.FullScreen) {
            const restoreVisibility =
                    host.nonFullscreenVisibility === Window.Maximized
                    ? Window.Maximized : Window.Windowed
            targetWindow.visibility = restoreVisibility
        } else {
            host.nonFullscreenVisibility =
                    targetWindow.visibility === Window.Maximized
                    ? Window.Maximized : Window.Windowed
            targetWindow.visibility = Window.FullScreen
        }
        Qt.callLater(() => {
            if (host.surfaceActive)
                host.forceActiveFocus()
        })
    }

    // GalleryViewer dispatches its local key map first.  This parent handler is
    // the safety net for an older module or a future unhandled key: no press or
    // release may bubble into f4 while the full-area viewer owns the surface.
    Keys.priority: Keys.AfterItem
    Keys.onPressed: event => { host.handleKey(event, true); event.accepted = true }
    Keys.onReleased: event => { host.handleKey(event, false); event.accepted = true }

    // The panel exposes its cursor underlay during the handoff, so its own
    // selection surface becomes transparent. Carry the fill in the moving
    // geometry behind the image; the border and caption remain above it.
    Rectangle {
        id: transitionFill
        objectName: "galleryViewerTransitionFill"
        readonly property var sourceEntry: transitionBorder.sourceSurface
                ? transitionBorder.sourceSurface.entry : null
        z: -1
        visible: transitionBorder.visible
        opacity: transitionBorder.opacity
        x: transitionBorder.x
        y: transitionBorder.y
        width: transitionBorder.width
        height: transitionBorder.height
        radius: transitionBorder.radius
        color: sourceEntry
               ? (sourceEntry.detailsMode
                  ? (sourceEntry.visualModel.cursorBackground
                     || sourceEntry.panelRoot.cursorBackgroundColor)
                  : sourceEntry.panelRoot.cursorColor)
               : "transparent"
    }

    Loader {
        id: osdLoader
        anchors.fill: parent
        z: 10
        property bool opened: false
        active: opened && !host.docked
        Connections {
            target: galleryViewer
            function onPanelsVisibleChanged() {
                if (galleryViewer.panelsVisible) osdLoader.opened = true
            }
        }
        sourceComponent: ZG.GalleryViewerOsd {
            viewer: galleryViewer
            opacity: host.surfaceProgress * (galleryViewer.panelsVisible ? 1 : 0)
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 150 } }
        }
    }

    ZG.GalleryViewer {
        id: galleryViewer
        objectName: "embeddedGalleryViewer"
        scrollBarsRightMargin: panelsVisible && osdLoader.item
            ? osdLoader.item.rightChromeInset : 0
        animationDuration: host.slowViewerTransition ? 3000 : 150
        anchors.fill: parent
        focus: host.surfaceActive
        autoFocus: host.surfaceActive
        session: host.session
        sourcePanel: host.managedPresentation ? null : host.sourcePanel
        managedPresentation: host.managedPresentation
        externalPresentationMoving: host.presentationMoving
        previewEntryId: host.docked ? String(host.bridge.quickView.entryId || "") : ""
        videoPlaybackMode: host.videoPlaybackMode
        videoIconSources: host.videoIconSources
        pageIconPrefix: "qrc:/F4QtHost/icons/lucide"
        pageLabels: host.hostWindow?.shellControllerApi?.shellState?.galleryPageLabels ?? ({})
        playbackPresentationVisible: host.playbackPresentationVisible
        checkerboardEnabled: host.bridge && host.bridge.settings ? host.bridge.settings.showCheckerboard !== false : true
        hostKeyHandler: host.handleKey
        hostDoubleClickHandler: () => {
            if (!host.docked) return false
            host.bridge.expandQuickView()
            return true
        }
        onPresentationCloseRequested: host.closePresentation()
        theme: host.theme
        hostCapabilities: host.hostCapabilities
        devicePixelRatio: host.devicePixelRatio
        onTransitioningChanged: {
            if (host.transitionDebug)
                console.debug("[FIX:viewer-transition] transitioning=", transitioning,
                              "progress=", transitionProgress,
                              "fillColor=", transitionFill.color,
                              "captionWidth=", transitionCaption.width,
                              "sourceOpacity=", transitionBorder.sourceSurface
                              ? transitionBorder.sourceSurface.opacity : -1)
        }
        onNavigationRequested: (entryId, sourceIndex) => {
            if (!host.bridge || !host.session || entryId === "")
                return
            if (typeof host.bridge.requestViewerCursor === "function") {
                host.bridge.requestViewerCursor(entryId, sourceIndex)
                return
            }
            host.bridge.requestCursor(host.bridge.viewerSide, entryId,
                                      sourceIndex,
                                      Number(host.session.catalogRevision || 0))
        }
        onSelectionRequested: (mode, entryIds) => {
            if (!host.bridge || !host.session)
                return
            host.bridge.requestSelection(host.bridge.viewerSide, mode, entryIds,
                                         Number(host.session.catalogRevision || 0))
        }
        onFullscreenToggleRequested: host.toggleFullscreen()
        // requestClose() deliberately keeps the session and Loader alive while
        // the image animates back into its panel tile. Only completion may tear
        // down the bridge-owned full-area surface.
        onCloseCompleted: {
            // A repeat during the return flight can reuse the same texture.
            // Handing it back to the tile and recreating the Loader here can
            // leave a frame with neither image drawn.
            if (host.reopenAfterClose && host.surfaceActive && activeFocus
                    && !host.managedPresentation && session
                    && session.cursorEntryId === presentedEntryId) {
                host.reopenAfterClose = false
                beginOpen()
                return
            }
            // Do not synchronously destroy this Loader while GalleryViewer is
            // still emitting its completion signals.
            const owningBridge = host.bridge
            if (owningBridge) {
                Qt.callLater(() => owningBridge.closeViewer())
            }
        }
    }

    Rectangle {
        id: transitionBorder
        objectName: "galleryViewerTransitionBorder"
        readonly property var sourceSurface: host.sourcePanel
                && typeof host.sourcePanel.currentItemSelectionSurface === "function"
                ? host.sourcePanel.currentItemSelectionSurface() : null
        readonly property real progress: galleryViewer.transitionProgress
        readonly property rect sourceRect: sourceSurface
                ? sourceSurface.parent.mapToItem(host, sourceSurface.x, sourceSurface.y,
                                                sourceSurface.width, sourceSurface.height)
                : Qt.rect(0, 0, 0, 0)
        readonly property rect targetRect: transitionCaption.imageRect
        visible: sourceSurface !== null && galleryViewer.transitionHasGeometry
                 && galleryViewer.viewerContentVisible && progress < 1
        opacity: 1 - progress
        x: galleryViewer.lerp(sourceRect.x, targetRect.x, progress)
        y: galleryViewer.lerp(sourceRect.y, targetRect.y, progress)
        width: galleryViewer.lerp(sourceRect.width, targetRect.width, progress)
        height: galleryViewer.lerp(sourceRect.height, targetRect.height, progress)
        color: "transparent"
        // The panel suppresses its cursor stroke while handing the image to
        // the viewer. Preserve the semantic stroke, not that temporary zero.
        border.width: sourceSurface
                ? Math.max(sourceSurface.nominalBorderWidth,
                           sourceSurface.selectionBorderVisible
                           || (sourceSurface.entry && sourceSurface.entry.current) ? 1 : 0)
                : 0
        border.color: sourceSurface ? sourceSurface.visualBorderColor : "transparent"
        radius: sourceSurface ? sourceSurface.radius * (1 - progress) : 0
        antialiasing: true
    }

    // Carry the source caption above the expanding image. Leaving it in the
    // panel makes the opaque viewer image cover it on the first frame.
    Item {
        id: transitionCaption
        objectName: "galleryViewerTransitionCaption"
        readonly property var sourceLabel: host.sourcePanel
                && typeof host.sourcePanel.currentItemCaption === "function"
                ? host.sourcePanel.currentItemCaption() : null
        readonly property bool masonryCaption: sourceLabel
                && String(sourceLabel.objectName).startsWith("galleryMasonryLabel-")
        readonly property var sourceVisual: sourceLabel
                ? (masonryCaption ? sourceLabel.parent : sourceLabel) : null
        readonly property var sourceEntry: masonryCaption
                ? sourceLabel.parent.parent.entry : null
        readonly property real progress: galleryViewer.transitionProgress
        readonly property rect sourceRect: sourceVisual
                ? sourceVisual.parent.mapToItem(host,
                    sourceVisual.x, sourceVisual.y,
                    sourceVisual.width, sourceVisual.height)
                : Qt.rect(0, 0, 0, 0)
        // Use the mathematical endpoint, not the live image item: its fit,
        // translation and decoded dimensions settle independently at startup.
        readonly property rect imageRect:
            galleryViewer.flickableArea.imageRectFittedInRect(
                Qt.rect(0, 0, galleryViewer.width, galleryViewer.height))
        visible: sourceLabel !== null && galleryViewer.transitionHasGeometry
                 && progress < 1 && galleryViewer.viewerContentVisible
        opacity: 1 - progress
        x: galleryViewer.lerp(sourceRect.x,
                             imageRect.x + (imageRect.width - sourceRect.width) / 2,
                             progress)
        y: galleryViewer.lerp(sourceRect.y,
                             imageRect.y + imageRect.height - height, progress)
        width: sourceRect.width
        height: sourceRect.height
        clip: true
        Binding {
            target: transitionCaption.sourceVisual
            property: "opacity"
            value: 0
            when: transitionCaption.visible
            restoreMode: Binding.RestoreBindingOrValue
        }
        Rectangle {
            objectName: "galleryViewerTransitionCaptionBackground"
            anchors.fill: parent
            color: transitionCaption.sourceEntry
                   ? transitionCaption.sourceEntry.highlightLabelBackground : "transparent"
            radius: 3
        }
        Text {
            objectName: "galleryViewerTransitionCaptionText"
            anchors.fill: parent
            anchors.margins: transitionCaption.masonryCaption ? 6 : 0
            text: transitionCaption.sourceLabel ? transitionCaption.sourceLabel.text : ""
            textFormat: transitionCaption.sourceLabel
                        ? transitionCaption.sourceLabel.textFormat : Text.PlainText
            font: transitionCaption.sourceLabel ? transitionCaption.sourceLabel.font : Qt.font({pixelSize: 12})
            color: transitionCaption.sourceLabel ? transitionCaption.sourceLabel.color : "white"
            horizontalAlignment: transitionCaption.sourceLabel
                                 ? transitionCaption.sourceLabel.horizontalAlignment
                                 : Text.AlignHCenter
            verticalAlignment: transitionCaption.sourceLabel
                               ? transitionCaption.sourceLabel.verticalAlignment
                               : Text.AlignVCenter
            elide: transitionCaption.sourceLabel
                   ? transitionCaption.sourceLabel.elide : Text.ElideMiddle
            wrapMode: transitionCaption.sourceLabel
                      ? transitionCaption.sourceLabel.wrapMode : Text.NoWrap
            maximumLineCount: transitionCaption.sourceLabel
                              ? transitionCaption.sourceLabel.maximumLineCount : 1
        }
    }
}
