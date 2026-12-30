pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

// The current panel stays marked while a different category is highlighted.
Rectangle {
    id: marker
    required property ApplicationWindow hostWindow
    required property string categoryId
    readonly property bool current: categoryId === "panel-left" ? hostWindow.effectiveActivePanelSide() === 0
        : categoryId === "panel-right" && hostWindow.effectiveActivePanelSide() === 1

    visible: current
    width: hostWindow.snapPx(2.5)
    height: hostWindow.snapPx(14)
    y: hostWindow.centerPx(parent.height, height)
    radius: width / 2
    color: hostWindow.dialogAccent
    transform: Translate {
        x: marker.current ? marker.hostWindow.dialogPixelOffsetX(marker, marker.hostWindow.contentItem) : 0
        y: marker.current ? marker.hostWindow.dialogPixelOffsetY(marker, marker.hostWindow.contentItem) : 0
    }
}
