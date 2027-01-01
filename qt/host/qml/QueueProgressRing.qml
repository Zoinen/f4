pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

Shape {
    id: ring

    required property ApplicationWindow hostWindow
    required property bool highlighted
    readonly property var queue: hostWindow.currentOperationsQueue()
    property var activeIds: new Set()
    property int finished: 0
    property real progress: -1
    readonly property bool indeterminate: progress < 0
    readonly property real thickness: hostWindow.snapPx(2)
    readonly property real radius: (width - thickness) / 2
    readonly property color surface: highlighted ? hostWindow.selectedBg : hostWindow.titleBarBg
    readonly property color accent: surface.hslLightness > 0.55
        ? Qt.darker(hostWindow.dialogAccent, 1.5) : Qt.lighter(hostWindow.dialogAccent, 1.28)

    // Queue percentages cover whole tasks, including multi-file operations.
    // Retain the share of tasks that leave this batch while others continue,
    // even if the user clears history. Old history never starts a batch.
    onQueueChanged: {
        const items = queue?.items ?? []
        const next = new Set()
        let continuing = 0
        let sum = 0
        let measured = false
        for (const item of items) {
            if (!item.active)
                continue
            next.add(item.taskId)
            if (activeIds.has(item.taskId))
                ++continuing
            if (item.stateClass === "queued" || item.stateClass === "starting"
                    || item.stateClass === "scanning" || !(item.progress >= 0))
                continue
            sum += Math.min(100, item.progress)
            measured = true
        }
        finished = continuing ? finished + activeIds.size - continuing : 0
        activeIds = next
        progress = measured || finished ? (sum + finished * 100) / (next.size + finished) : -1
    }

    objectName: "operationsQueueProgressRing"
    visible: activeIds.size > 0
    width: hostWindow.snapPx(30)
    height: width
    preferredRendererType: Shape.CurveRenderer
    property real phase: 0
    rotation: visible && indeterminate ? phase : 0
    NumberAnimation on phase {
        running: ring.visible && ring.indeterminate && ring.hostWindow.visible
        from: 0
        to: 360
        duration: 1200
        loops: Animation.Infinite
    }

    ShapePath {
        strokeColor: ring.highlighted ? Qt.alpha(ring.hostWindow.titleBarBg, 0.55)
                                      : Qt.alpha(ring.hostWindow.chromeText, 0.24)
        strokeWidth: ring.thickness
        fillColor: "transparent"
        PathAngleArc {
            centerX: ring.width / 2
            centerY: ring.height / 2
            radiusX: ring.radius
            radiusY: ring.radius
            sweepAngle: 360
        }
    }
    ShapePath {
        strokeColor: ring.accent
        strokeWidth: ring.thickness
        capStyle: ShapePath.RoundCap
        fillColor: "transparent"
        PathAngleArc {
            centerX: ring.width / 2
            centerY: ring.height / 2
            radiusX: ring.radius
            radiusY: ring.radius
            startAngle: -90
            sweepAngle: ring.indeterminate ? 90 : ring.progress * 3.6
        }
    }
}
