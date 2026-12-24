pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Rectangle {
    id: footer
    required property OperationsQueueController controller
    readonly property ApplicationWindow hostWindow: controller.hostWindow
    readonly property var task: controller.selectedItem()
    readonly property real gap: hostWindow.snapPx(8)
    readonly property real line: controller.lineHeight
    readonly property bool compact: controller.compact
    readonly property bool shortFooter: controller.shortWindow
    readonly property bool extraLine: compact && !shortFooter && !!task?.totalText
    readonly property string metrics: {
        if (!task)
            return ""
        const parts = [task.taskType + " #" + task.taskId]
        if (!compact && fileProgress)
            parts.push(fileProgress)
        if (compact && task.speed && task.stateClass === "running")
            parts.push(task.speed)
        if (!compact && task.elapsed)
            parts.push(task.elapsed)
        if (!controller.narrow && task.stateClass === "running" && task.eta && !task.eta.includes("??"))
            parts.push(task.eta)
        return parts.join("   ·   ")
    }
    readonly property string fileProgress: task?.stateClass === "running" && task.currentProgress >= 0
        ? qsTr("File %1%").arg(Math.round(task.currentProgress)) : ""

    objectName: "operationsQueueSelection"
    height: !task ? 0 : shortFooter ? hostWindow.snapPx(hostWindow.dialogControlHeight + 8)
                                  : hostWindow.snapPx(line * (extraLine ? 3 : 2) + 20)
    visible: !!task
    color: hostWindow.dialogHeaderBg

    Rectangle {
        objectName: "operationsQueueSelectionSeparator"
        width: parent.width
        height: 1 / footer.hostWindow.dpr
        color: footer.hostWindow.controlBorder
    }

    QueueLabel {
        id: summary
        objectName: "operationsQueueSelectionMetrics"
        hostWindow: footer.hostWindow
        x: footer.controller.inset
        width: Math.max(0, actions.x - footer.gap - x)
        y: hostWindow.centerPx(parent.height, height * (footer.shortFooter ? 1 : footer.extraLine ? 3 : 2))
        height: footer.line
        text: footer.metrics
        color: hostWindow.chromeText
        font.weight: Font.DemiBold
    }
    QueueLabel {
        id: total
        objectName: "operationsQueueSelectionTotal"
        hostWindow: footer.hostWindow
        visible: footer.extraLine
        x: summary.x
        width: summary.width
        height: footer.line
        y: summary.y + summary.height
        text: footer.task ? [footer.fileProgress, footer.task.totalText.replace(/^Total:\s*/, "")]
            .filter(Boolean).join("   ·   ") : ""
        color: hostWindow.chromeText
    }
    QueueLabel {
        id: path
        objectName: "operationsQueueSelectionPath"
        hostWindow: footer.hostWindow
        x: summary.x
        visible: !footer.shortFooter
        y: summary.y + summary.height + (footer.extraLine ? footer.line : 0)
        width: footer.extraLine ? parent.width - 2 * x : summary.width
        height: footer.line
        text: {
            const item = footer.task
            if (!item)
                return ""
            return item.error ? item.description : item.currentFile || item.description
        }
        color: hostWindow.mutedText
        elide: Text.ElideMiddle
    }
    HoverHandler { id: hover }
    F4ToolTip {
        hostWindow: footer.hostWindow
        visible: hover.hovered && hover.point.position.x < actions.x
            && (summary.truncated || path.truncated || footer.compact)
        text: [path.text, footer.task?.totalText, footer.task?.elapsed,
            footer.task?.stateClass === "running" ? footer.task.eta : ""].filter(Boolean).join("\n")
    }

    Row {
        id: actions
        x: footer.width - width - footer.controller.inset
        y: footer.hostWindow.centerPx(footer.height - (footer.extraLine ? footer.line : 0), height)
        spacing: footer.gap

        QueueActionButton {
            objectName: "operationsQueueDetailsButton"
            hostWindow: footer.hostWindow
            visible: !!footer.task?.hasDetails
            iconName: "info"
            text: footer.compact ? "" : hostWindow.cleanText(footer.controller.queue.detailsText || qsTr("Details"))
            toolTipText: qsTr("Show details")
            onClicked: footer.controller.activateSelection()
        }
        QueueActionButton {
            objectName: "operationsQueuePauseButton"
            hostWindow: footer.hostWindow
            enabled: !!footer.task && (footer.task.pausable || footer.task.resumable)
            visible: enabled
            iconName: footer.task?.resumable ? "play" : "pause"
            toolTipText: footer.task?.resumable ? qsTr("Resume") : qsTr("Pause")
            text: footer.compact ? "" : toolTipText
            onClicked: footer.controller.togglePause(footer.task)
        }
        QueueActionButton {
            objectName: "operationsQueueCancelButton"
            hostWindow: footer.hostWindow
            enabled: !!footer.task?.cancellable
            visible: enabled
            iconName: "circle-x"
            iconColor: footer.controller.errorColor
            readonly property string caption: hostWindow.cleanText(footer.controller.queue.cancelText || qsTr("Cancel task"))
            text: footer.compact ? "" : caption
            toolTipText: caption.replace(/&/g, "")
            onClicked: footer.controller.cancelSelection()
        }
    }
}
