pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl

IconImage {
    id: image

    required property ApplicationWindow hostWindow
    property real alignmentRevision: 0

    // Qt Quick applies the window DPR to this logical size before requesting
    // the raster. All uses of the same icon should share the same cache key.
    sourceSize: Qt.size(Math.round(width), Math.round(height))
    smooth: false
    color: "transparent"
    transform: Translate {
        x: image.hostWindow ? image.hostWindow.dialogPixelOffsetX(image, image.hostWindow.contentItem) : 0
        y: image.hostWindow ? image.hostWindow.dialogPixelOffsetY(image, image.hostWindow.contentItem) : 0
    }
}
