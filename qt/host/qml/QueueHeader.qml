pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Item {
    id: header
    required property OperationsQueueController controller
    readonly property ApplicationWindow hostWindow: controller.hostWindow
    readonly property var queue: controller.queue
    readonly property real inset: controller.inset
    readonly property real titleHeight: hostWindow.snapPx(closeButton.height + (shortHeader ? 8 : 20))
    readonly property bool populated: controller.counts.all > 0
    readonly property bool shortHeader: populated && controller.shortWindow
    readonly property real gap: hostWindow.snapPx(8)
    readonly property bool minimal: width < hostWindow.uiTextSize(390)

    objectName: "operationsQueueHeader"
    height: titleHeight + (populated && !shortHeader ? tabs.height : 0)

    QueueLabel {
        objectName: "operationsQueueTitle"
        visible: !header.shortHeader
        hostWindow: header.hostWindow
        x: header.inset
        width: Math.max(0, (clearButton.visible ? clearButton.x : closeButton.x) - x - header.gap)
        height: header.titleHeight
        text: hostWindow.cleanText(header.queue.title || qsTr("Operations Queue"))
        font.pixelSize: hostWindow.uiTextSize(header.minimal ? 16 : 19)
        font.weight: Font.DemiBold
        Accessible.role: Accessible.Heading
        Accessible.name: text
    }

    QueueActionButton {
        id: clearButton
        objectName: "operationsQueueClearButton"
        hostWindow: header.hostWindow
        x: closeButton.x - header.gap - width
        y: hostWindow.centerPx(header.titleHeight, height)
        readonly property string caption: hostWindow.cleanText(header.queue.clearText || qsTr("Clear completed"))
        text: header.controller.narrow || header.shortHeader ? "" : caption
        enabled: header.queue.canClear === true
        visible: enabled
        iconName: "trash-2"
        toolTipText: qsTr("Remove completed, failed and canceled operations from the list")
        Accessible.name: caption.replace(/&/g, "")
        Accessible.description: toolTipText
        onClicked: header.controller.clearCompleted()
    }

    QueueActionButton {
        id: closeButton
        objectName: "operationsQueueCloseButton"
        hostWindow: header.hostWindow
        x: parent.width - width - header.gap
        y: hostWindow.centerPx(header.titleHeight, height)
        iconName: "x"
        toolTipText: qsTr("Close operations queue")
        onClicked: hostWindow.queueDropdownOpen = false
    }

    Row {
        id: tabs
        visible: header.populated
        x: header.hostWindow.snapPx(8)
        y: header.shortHeader ? 0 : header.titleHeight
        height: header.shortHeader ? header.titleHeight : header.hostWindow.snapPx(header.controller.lineHeight + 16)
        readonly property real available: header.shortHeader
            ? (clearButton.visible ? clearButton.x : closeButton.x) - 2 * x : header.width - 2 * x
        readonly property int density: {
            let full = 0
            let compact = 0
            for (const tab of children) {
                if (!tab.visible)
                    continue
                full += tab.labeledWidth
                compact += tab.condensedWidth
            }
            return full <= available ? 0 : compact <= available ? 1 : 2
        }

        component Category: QueueSummaryItem {
            controller: header.controller
            condensed: tabs.density > 0
            iconsOnly: tabs.density === 2
        }
        Category { statusName: "all"; text: qsTr("All") }
        Category { statusName: "running"; text: qsTr("Running") }
        Category { statusName: "paused"; text: qsTr("Paused") }
        Category { statusName: "queued"; text: qsTr("Queued") }
        Category { statusName: "completed"; text: qsTr("Done") }
        Category { statusName: "errors"; text: qsTr("Errors") }
        Category { statusName: "cancelled"; text: qsTr("Canceled") }
    }
}
