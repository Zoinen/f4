pragma ComponentBehavior: Bound

import QtQuick

// GalleryPanelMotion's 150 ms OutSine curve for ordinary Flickables. Their
// text hit testing and scrollbars need the live contentY on the GUI thread.
// Retarget the current clock so fast wheel packets never defer the next frame.
FrameAnimation {
    id: motion
    required property Flickable viewport
    property real from: 0
    property real to: 0
    property real elapsed: 0
    readonly property real duration: 0.150
    signal settled()

    function retarget(destination) {
        if (running && to === destination) return
        from = viewport.contentY
        to = destination
        elapsed = 0
        if (!running && from !== to) start()
    }

    onTriggered: {
        elapsed += frameTime
        const progress = Math.min(1, elapsed / duration)
        if (progress >= 1) {
            viewport.contentY = to
            stop()
            settled()
        } else {
            viewport.contentY = from + (to - from) * Math.sin(progress * Math.PI / 2)
        }
    }
}
