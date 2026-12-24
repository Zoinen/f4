pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T

Rectangle {
    id: queueRoot
    required property ApplicationWindow hostWindow
    required property Item menuBar
    objectName: "operationsQueueSurface"
    OperationsQueueController {
        id: queueController
        hostWindow: queueRoot.hostWindow
        menuBar: queueRoot.menuBar
        listView: operationsQueueList
        surfaceWidth: queueRoot.width
    }

    property alias queue: queueController.queue
    property alias dropdown: queueController.dropdown
    property alias interactionActive: queueController.interactionActive
    property alias localSelectedTaskId: queueController.localSelectedTaskId
    property alias pendingSelectedTaskId: queueController.pendingSelectedTaskId
    readonly property real topInset: queueController.topInset
    readonly property real bottomInset: queueController.bottomInset
    readonly property real rowHeight: queueController.rowHeight
    readonly property int selectedIndex: queueController.selectedIndex
    readonly property bool presentationActive:
        interactionActive && hostWindow.active
        && !hostWindow.hasBlockingOverlay()

    function navigate(command) { return queueController.navigate(command) }
    function activateSelection() { return queueController.activateSelection() }
    function controlOwnsActivation() {
        return queueController.controlOwnsActivation()
    }
    function selectedItem() { return queueController.selectedItem() }
    function delegateForTaskId(taskId) {
        return queueController.delegateForTaskId(taskId)
    }
    function cancelSelection() { return queueController.cancelSelection() }
    function clearCompleted() { return queueController.clearCompleted() }

    required property real availableHeight
    readonly property real fixedHeight: topInset + bottomInset + queueHeader.height + queueFooter.height
    readonly property int capacity: Math.max(0, Math.min(8,
        Math.floor((availableHeight - fixedHeight) / rowHeight)))
    readonly property bool scrollable: queueController.rowsModel.count > capacity
    readonly property real preferredHeight: fixedHeight + (queueController.rowsModel.count
        ? Math.min(Math.max(1, capacity), queueController.rowsModel.count) * rowHeight
        : hostWindow.snapPx(144))
    color: hostWindow.dialogHeaderBg
    radius: hostWindow.snapPx(9)
    Accessible.role: Accessible.Table
    Accessible.name: hostWindow.cleanText(queue.title || qsTr("Operations Queue"))
    Accessible.description: hostWindow.cleanText(queue.accessibleDescription)

    QueueHeader {
        id: queueHeader
        controller: queueController
        width: parent.width
        y: queueRoot.topInset
    }

    Rectangle {
        objectName: "operationsQueueHeaderSeparator"
        width: parent.width
        height: 1 / queueRoot.hostWindow.dpr
        y: queueHeader.y + queueHeader.height - height
        color: queueRoot.hostWindow.controlBorder
        z: 1
    }

    ListView {
        id: operationsQueueList
        onWidthChanged: if (queueController.initialPositionPending)
                            Qt.callLater(queueController.applySemanticTop)
        onVisibleChanged: if (visible && queueController.initialPositionPending)
                              Qt.callLater(queueController.applySemanticTop)
        objectName: "operationsQueueList"
        anchors.left: parent.left
        anchors.right: queueRoot.scrollable
                       ? queueScrollBar.left : parent.right
        anchors.top: queueHeader.bottom
        anchors.bottom: queueFooter.top
        clip: true
        model: queueController.rowsModel
        reuseItems: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        interactive: queueController.interactionActive
        keyNavigationEnabled: false
        Accessible.role: Accessible.List
        Accessible.name: queueRoot.Accessible.name

        delegate: QueueRow {
            controller: queueController
            presentationActive: queueRoot.presentationActive
            width: operationsQueueList.width
        }

        WheelHandler {
            enabled: queueController.interactionActive
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            target: null
            onWheel: (event) => {
                var delta = Number(event.pixelDelta.y)
                if (delta === 0)
                    delta = Number(event.angleDelta.y) / 120
                            * queueController.rowHeight * 2
                var maximum = Math.max(0,
                                       operationsQueueList.contentHeight
                                       - operationsQueueList.height)
                operationsQueueList.contentY = Math.max(0,
                    Math.min(maximum, queueRoot.hostWindow.snapPx(
                        operationsQueueList.contentY - delta)))
                event.accepted = true
            }
        }
    }

    F4ScrollBar {
        id: queueScrollBar
        objectName: "operationsQueueScrollBar"
        hostWindow: queueRoot.hostWindow
        anchors.top: operationsQueueList.top
        anchors.bottom: operationsQueueList.bottom
        anchors.right: parent.right
        enabled: queueController.interactionActive
        policy: queueRoot.scrollable ? T.ScrollBar.AlwaysOn : T.ScrollBar.AlwaysOff
        orientation: Qt.Vertical
        size: operationsQueueList.contentHeight > 0
              ? Math.min(1, operationsQueueList.height
                         / operationsQueueList.contentHeight) : 1
        position: operationsQueueList.contentHeight
                  > operationsQueueList.height
                  ? operationsQueueList.contentY
                    / operationsQueueList.contentHeight : 0
        onPositionChanged: {
            if (!pressed || operationsQueueList.contentHeight
                    <= operationsQueueList.height)
                return
            operationsQueueList.contentY = position
                    * operationsQueueList.contentHeight
        }
        Accessible.name: hostWindow.cleanText(queue.scrollBarText
                                         || "Operations scroll bar")
    }

    Item {
        id: empty
        objectName: "operationsQueueEmptyState"
        anchors.fill: operationsQueueList
        visible: queueController.rowsModel.count === 0
        readonly property string problem: queueRoot.hostWindow.cleanText(queueRoot.queue.error)
        readonly property bool filtering: queueController.filterKey !== "all"
        readonly property real gap: queueRoot.hostWindow.snapPx(10)
        readonly property real center: queueRoot.hostWindow.centerPx(height,
            title.height + (caption.visible ? caption.height : 0)
            + (illustration.visible ? illustration.height + gap : 0))
        Accessible.role: Accessible.StaticText
        Accessible.name: title.text
        Accessible.description: caption.text

        HostPixelAlignedImage {
            id: illustration
            objectName: "operationsQueueEmptyIcon"
            hostWindow: queueRoot.hostWindow
            visible: empty.height > queueController.lineHeight * 4
            x: hostWindow.centerPx(parent.width, width)
            y: empty.center
            width: hostWindow.snapPx(32)
            height: width
            sourceSize: Qt.size(32, 32)
            source: hostWindow.lucideIconSource(empty.problem ? "triangle-alert" : "list-checks",
                    32, empty.problem ? queueController.errorColor : queueController.liveColor)
        }
        QueueLabel {
            id: title
            objectName: "operationsQueueEmptyTitle"
            hostWindow: queueRoot.hostWindow
            width: Math.max(0, parent.width - 2 * x)
            height: queueController.lineHeight
            x: queueController.inset
            y: empty.center + (illustration.visible ? illustration.height + empty.gap : 0)
            text: empty.problem || (empty.filtering ? qsTr("No matching operations")
                  : hostWindow.cleanText(queueRoot.queue.emptyText || qsTr("No operations")))
            color: empty.problem ? queueController.errorColor : hostWindow.textColor
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: hostWindow.uiTextSize(16)
            font.weight: Font.DemiBold
        }
        QueueLabel {
            id: caption
            objectName: "operationsQueueEmptyDescription"
            hostWindow: queueRoot.hostWindow
            width: title.width
            height: queueController.lineHeight
            x: title.x
            y: title.y + title.height
            visible: !empty.problem && empty.height >= height * 2
            text: empty.filtering ? qsTr("Choose All to see the rest of the queue.")
                  : hostWindow.cleanText(queueRoot.queue.emptyDescription
                    || qsTr("File operations you add to the queue will appear here."))
            color: hostWindow.mutedText
            horizontalAlignment: Text.AlignHCenter
        }
    }

    QueueSelection {
        id: queueFooter
        controller: queueController
        width: parent.width
        y: parent.height - height - queueRoot.bottomInset
        topLeftRadius: 0
        topRightRadius: 0
        radius: queueRoot.radius
    }
}
