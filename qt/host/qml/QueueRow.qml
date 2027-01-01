pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T

Rectangle {
    id: row
    required property OperationsQueueController controller
    required property bool presentationActive
    required property int index
    required property int taskId
    required property string taskType
    required property string description
    required property string state
    required property string stateClass
    required property string currentFile
    required property string displayText
    required property real progress
    required property string totalText
    required property string speed
    required property string error
    required property bool pausable
    required property bool resumable
    required property bool hasDetails
    required property bool active

    readonly property ApplicationWindow hostWindow: controller.hostWindow
    readonly property bool current: taskId === controller.localSelectedTaskId
    readonly property bool compact: controller.compact
    readonly property real gap: hostWindow.snapPx(10)
    readonly property real line: controller.lineHeight
    readonly property real firstLine: hostWindow.centerPx(height, line * (compact ? 3 : 2))
    readonly property real labelX: tile.x + (tile.visible ? tile.width + hostWindow.snapPx(14) : 0)
    readonly property real textEnd: (compact ? action.x : status.x) - gap
    readonly property string group: controller.groupFor((stateClass || state).toLowerCase())
    readonly property string statusKey: stateClass === "cancelling" ? "cancelled" : group
    readonly property color tone: controller.stateColor(statusKey)
    readonly property bool measuring: stateClass === "scanning" || stateClass === "starting"
    readonly property bool showProgress: progress >= 0 && !measuring && group !== "queued"
        && (progress > 0 || stateClass === "running" || totalText !== "")
    readonly property string file: currentFile || (displayText !== description ? displayText : "")
    readonly property string fileName: file.split(/[\\/]/).pop() || file
    readonly property string subtitle: error || description || (file !== fileName ? file : "")
    readonly property string total: totalText.replace(/^Total:\s*/, "")
    readonly property string liveSpeed: stateClass === "running" ? speed : ""

    function operationIcon() {
        switch (taskType.toLowerCase()) {
        case "copy": return "copy"
        case "move": return "folder-input"
        case "delete": case "trash": return "trash-2"
        case "archive": return "file-archive"
        case "extract": return "archive"
        case "mkdir": return "folder-plus"
        case "apply": return "square-terminal"
        default: return "file-cog"
        }
    }

    function activate() {
        controller.selectIndex(index, true)
        controller.activateItem(controller.rowsModel.get(index))
    }

    objectName: "operationsQueueRow-" + taskId
    height: controller.rowHeight
    color: current ? Qt.tint(hostWindow.dialogBg, Qt.alpha(hostWindow.dialogAccent, 0.17))
                   : hover.hovered ? hostWindow.controlHoverBg : hostWindow.dialogBg
    Accessible.role: Accessible.ListItem
    Accessible.name: [taskType, file, description, state].filter(Boolean).join(", ")
    Accessible.description: [error, showProgress ? progress + "%" : "", total, liveSpeed].filter(Boolean).join(", ")
    Accessible.selected: current
    Accessible.onPressAction: activate()

    Rectangle {
        objectName: row.objectName + "Marker"
        visible: row.current
        width: row.hostWindow.snapPx(3)
        height: parent.height
        color: row.controller.liveColor
    }
    Rectangle {
        objectName: row.objectName + "Separator"
        width: parent.width
        height: 1 / row.hostWindow.dpr
        y: parent.height - height
        color: row.hostWindow.separatorColor
    }
    HoverHandler { id: hover }
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        scrollGestureEnabled: false
        onClicked: row.controller.selectIndex(row.index, true)
        onDoubleClicked: row.activate()
    }

    Rectangle {
        id: tile
        x: row.controller.inset
        width: row.hostWindow.snapPx(38)
        height: width
        y: row.hostWindow.centerPx(parent.height, height)
        radius: row.hostWindow.snapPx(9)
        visible: !row.controller.narrow
        color: row.current ? Qt.alpha(row.tone, 0.14) : row.hostWindow.controlBg

        HostPixelAlignedImage {
            objectName: row.objectName + "OperationIcon"
            hostWindow: row.hostWindow
            width: hostWindow.snapPx(20)
            height: width
            x: hostWindow.centerPx(parent.width, width)
            y: hostWindow.centerPx(parent.height, height)
            sourceSize: Qt.size(20, 20)
            source: hostWindow.lucideIconSource(row.operationIcon(), 20,
                    row.current ? row.tone : hostWindow.chromeText)
        }
    }

    QueueLabel {
        id: operation
        objectName: row.objectName + "Operation"
        hostWindow: row.hostWindow
        x: row.labelX
        y: row.firstLine + (row.subtitle ? 0 : hostWindow.snapPx(row.line / 2))
        width: Math.max(0, Math.min(hostWindow.capacityPx(implicitWidth), row.textEnd - x))
        height: row.line
        text: row.taskType
        font.pixelSize: hostWindow.uiTextSize(15)
        font.weight: Font.DemiBold
    }
    QueueLabel {
        id: name
        objectName: row.objectName + "File"
        hostWindow: row.hostWindow
        x: operation.x + operation.width + row.gap
        y: operation.y
        width: Math.max(0, row.textEnd - x)
        height: row.line
        text: row.fileName
        font.pixelSize: hostWindow.uiTextSize(15)
        elide: Text.ElideMiddle
    }
    QueueLabel {
        id: detail
        objectName: row.objectName + "Description"
        hostWindow: row.hostWindow
        x: row.labelX
        y: row.firstLine + row.line
        width: Math.max(0, row.textEnd - x)
        height: row.line
        text: row.subtitle
        color: row.error ? row.controller.errorColor : hostWindow.mutedText
        elide: row.error ? Text.ElideRight : Text.ElideMiddle
    }

    Item {
        id: status
        x: row.compact ? row.labelX : metrics.x - width - row.gap
        y: row.firstLine + (row.compact ? 2 * row.line
                            : row.liveSpeed ? 0 : row.hostWindow.snapPx(row.line / 2))
        width: row.hostWindow.snapPx(row.hostWindow.uiTextSize(115))
        height: row.line
        readonly property real extent: row.hostWindow.snapPx(16)

        HostPixelAlignedImage {
            objectName: row.objectName + "StatusIcon"
            hostWindow: row.hostWindow
            visible: !busy.visible
            width: status.extent
            height: width
            y: hostWindow.centerPx(parent.height, height)
            sourceSize: Qt.size(16, 16)
            source: hostWindow.lucideIconSource(row.controller.stateIconName(row.statusKey), 16, row.tone)
        }
        T.BusyIndicator {
            id: busy
            objectName: "operationsQueueBusy-" + row.taskId
            width: status.extent
            height: width
            y: row.hostWindow.centerPx(parent.height, height)
            padding: 0
            visible: row.active && row.group === "running" && !row.showProgress
            running: visible && row.presentationActive
            palette.dark: row.tone
            Accessible.name: row.state
        }
        QueueLabel {
            objectName: row.objectName + "State"
            hostWindow: row.hostWindow
            x: status.extent + hostWindow.snapPx(6)
            width: parent.width - x
            height: row.line
            text: row.state
            font.weight: Font.DemiBold
            color: row.tone
        }
        QueueLabel {
            objectName: row.objectName + "Speed"
            hostWindow: row.hostWindow
            visible: !row.compact && text !== ""
            width: parent.width
            y: row.line
            height: row.line
            text: row.liveSpeed
            color: hostWindow.chromeText
        }
    }

    Item {
        id: metrics
        readonly property real rightEdge: row.compact ? row.width - row.controller.inset
                                                     : action.x - row.hostWindow.snapPx(20)
        width: row.compact ? Math.max(0, rightEdge - status.x - status.width - row.gap)
                           : row.hostWindow.snapPx(row.hostWindow.uiTextSize(184))
        x: rightEdge - width
        y: row.compact ? status.y : row.firstLine
        height: row.line

        Rectangle {
            id: track
            objectName: row.objectName + "ProgressTrack"
            visible: row.showProgress && width > row.hostWindow.snapPx(28)
            width: Math.max(0, percent.x - row.gap)
            height: row.hostWindow.snapPx(6)
            y: row.hostWindow.centerPx(parent.height, height)
            color: row.hostWindow.controlBorder
            radius: row.hostWindow.snapPx(height / 2)
            Accessible.role: Accessible.ProgressBar
            Accessible.name: row.taskType + " " + percent.text

            Rectangle {
                objectName: row.objectName + "ProgressFill"
                width: row.hostWindow.snapPx(parent.width * row.progress / 100)
                height: parent.height
                radius: parent.radius
                color: row.tone
            }
        }
        QueueLabel {
            id: percent
            objectName: row.objectName + "Percent"
            hostWindow: row.hostWindow
            visible: row.showProgress
            width: Math.min(parent.width, hostWindow.snapPx(hostWindow.uiTextSize(45)))
            height: parent.height
            x: parent.width - width
            text: Math.round(row.progress) + "%"
            horizontalAlignment: Text.AlignRight
            font.weight: Font.DemiBold
            font.pixelSize: hostWindow.uiTextSize(14)
        }
        QueueLabel {
            id: amount
            objectName: row.objectName + "Total"
            hostWindow: row.hostWindow
            width: parent.width
            height: parent.height
            y: row.compact ? 0 : row.showProgress ? row.line : hostWindow.snapPx(row.line / 2)
            visible: text !== "" && (!row.compact || !row.showProgress)
            text: row.total
            color: hostWindow.chromeText
            horizontalAlignment: Text.AlignRight
        }
    }

    QueueActionButton {
        id: action
        objectName: row.objectName + "Action"
        hostWindow: row.hostWindow
        x: row.width - width - row.controller.inset
        y: row.compact ? row.firstLine + hostWindow.centerPx(2 * row.line, height)
                       : hostWindow.centerPx(row.height, height)
        readonly property bool toggle: row.pausable || row.resumable
        visible: toggle || row.hasDetails
        iconName: toggle ? (row.resumable ? "play" : "pause") : "info"
        iconColor: row.resumable ? row.controller.pauseColor : hostWindow.chromeText
        toolTipText: toggle ? (row.resumable ? qsTr("Resume") : qsTr("Pause")) : qsTr("Show details")
        Accessible.name: toolTipText + " " + row.taskType + " " + row.fileName
        onClicked: {
            if (toggle)
                row.controller.togglePause(row)
            else
                row.activate()
        }
    }

    F4ToolTip {
        hostWindow: row.hostWindow
        visible: hover.hovered && !action.hovered
            && (name.truncated || detail.truncated || amount.truncated || row.file !== row.fileName)
        text: [row.file, row.description, row.error, row.total].filter(Boolean).join("\n")
    }
}
