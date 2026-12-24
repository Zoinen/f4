pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import ZoinGallery 1.0 as ZG
import ZoinGallery.PixelGrid 1.0

// One gallery pointer layer spans both panes. Keep the middle gesture on
// the pane where it began, including when the pointer crosses the divider.
ZG.GalleryPointerLayer {
    id: input
    objectName: "markdownScrollInput"
    required property Flickable documentView
    property Flickable outlineView: null
    property real outlineWidth: 0
    property bool useOutline: false
    readonly property Flickable viewport: useOutline ? outlineView : documentView
    required property ApplicationWindow hostWindow
    required property int zoom
    signal zoomRequested(int value)
    // Paginated views can continue past a scroll boundary. Continuous
    // documents keep their normal clamp and momentum behaviour.
    property bool paginated: false
    property string motionName: "markdownWheelMotion"
    signal pageRequested(int direction)
    property int pinchStart: 100
    readonly property real minimum: viewport.originY
    readonly property real maximum: minimum + Math.max(0, viewport.contentHeight - viewport.height)
    readonly property real maximumX: Math.max(0, viewport.contentWidth - viewport.width)
    readonly property bool inMotion: roll.running || animationRunning || viewport.moving
    wheelMode: "gui"
    presentationMode: "details"
    densityAdjustmentEnabled: true
    primarySelectionEnabled: false
    autoScrollExtent: hostWindow.height

    function stop() {
        roll.stop()
        if (scrollingMode) endAutoScroll()
        if (viewport.flicking) viewport.cancelFlick()
    }
    function chooseViewport(x) {
        const next = !!outlineView && x < outlineWidth && outlineView.visible
                  && outlineView.contentHeight > outlineView.height
        if (next === useOutline) return
        stop()
        useOutline = next
    }
    function bounded(y) { return Math.min(maximum, Math.max(minimum, y)) }
    function settle() {
        viewport.contentY = hostWindow.snapPx(bounded(viewport.contentY))
        viewport.contentX = hostWindow.snapPx(Math.max(0, Math.min(maximumX, viewport.contentX)))
    }
    onInMotionChanged: {
        viewport.contentItem.PixelGridScope.motionActive = inMotion
        if (!inMotion) settle()
    }
    onMaximumChanged: if (roll.running && roll.to > maximum) stop()
    onOutlineWidthChanged: if (useOutline && outlineWidth <= 0) chooseViewport(0)
    onEnabledChanged: if (!enabled) stop()

    layout: Item {
        id: adapter
        width: input.width
        height: input.height
        property real contentY: 0
        property int cursorDirection: 0
        property real overrun: 0
        property bool cursorActive: false
        onContentYChanged: {
            if (!input.scrollingMode) return
            const y = input.bounded(contentY)
            if (input.paginated && contentY !== y) {
                overrun += contentY - y
                if (Math.abs(overrun) >= 120) {
                    const direction = Math.sign(overrun)
                    overrun = 0
                    input.pageRequested(direction)
                }
            }
            if (contentY !== y) contentY = y
            input.viewport.contentY = y
        }
        function setScrollingMode(active, direction) {
            const next = active ? Number(direction || 0) : 0
            if (cursorActive === active && cursorDirection === next) return
            cursorActive = active
            cursorDirection = next
            const gallery = input.hostWindow.galleryControllerApi
            if (gallery && typeof gallery.setScrollingMouseCursor === "function")
                gallery.setScrollingMouseCursor(active, next, input.hostWindow.dpr)
        }
        Component.onDestruction: if (cursorActive) setScrollingMode(false, 0)
    }
    FlickableWheelMotion {
        id: roll
        objectName: input.motionName
        viewport: input.viewport
    }
    onMiddlePressed: (x, y, modifiers) => {
        if (scrollingMode) {
            endAutoScroll()
            return
        }
        chooseViewport(x)
        stop()
        if (maximum <= minimum && !paginated) return
        adapter.overrun = 0
        adapter.contentY = viewport.contentY
        startAutoScroll()
    }
    onMiddleReleased: if (scrollingStarted) endAutoScroll()
    onWheelRequested: (x, y, pixelY, angleY, modifiers, pixelX, angleX, phase) => {
        if (scrollingMode) endAutoScroll()
        chooseViewport(x)
        if (viewport.flicking) viewport.cancelFlick()
        // On Windows a detent can carry a smaller pixel estimate as well.
        // Use the panel distance unless this is a phased or pixel-only gesture.
        const precise = (pixelY !== 0 || pixelX !== 0)
            && (Qt.platform.os === "osx" || phase !== Qt.NoScrollPhase || (!angleY && !angleX))
        const delta = precise ? pixelY : angleY
        if (modifiers & Qt.ControlModifier) {
            stop()
            if (delta !== 0) zoomRequested(zoom + (delta > 0 ? 10 : -10))
            return
        }
        if (phase === Qt.ScrollBegin) roll.stop()
        const horizontal = (modifiers & Qt.ShiftModifier) && maximumX > 0
        const dx = horizontal && delta ? delta : precise ? pixelX : angleX
        if (dx && maximumX > 0)
            viewport.contentX = Math.min(maximumX, Math.max(0, viewport.contentX - dx))
        if (horizontal) {
            roll.stop()
            settle()
            return
        }
        if (paginated && !roll.running && delta && phase !== Qt.ScrollMomentum
                && (delta < 0 ? viewport.contentY >= maximum - 0.01 : viewport.contentY <= minimum + 0.01)) {
            pageRequested(delta < 0 ? 1 : -1)
            return
        }
        if (precise) {
            // Finger and momentum packets already carry the OS velocity.
            roll.stop()
            viewport.contentY = bounded(viewport.contentY - delta)
        } else if (delta !== 0) {
            const target = hostWindow.snapPx(bounded((roll.running ? roll.to : viewport.contentY) - delta))
            roll.retarget(target)
        }
        if (!roll.running && (phase === Qt.ScrollEnd || phase === Qt.NoScrollPhase))
            settle()
    }
    onPinchStarted: {
        stop()
        pinchStart = zoom
    }
    onPinchUpdated: scale => zoomRequested(10 * Math.round(pinchStart * scale / 10))
    Connections {
        target: input.viewport.ScrollBar.vertical
        function onPressedChanged() { if (target.pressed) input.stop() }
    }
    Connections {
        target: input.hostWindow
        function onActiveChanged() { if (!input.hostWindow.active) input.stop() }
    }
}
