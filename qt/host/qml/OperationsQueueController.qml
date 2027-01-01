pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as Templates

Item {
    id: queueController
    required property ApplicationWindow hostWindow
    required property Item menuBar
    required property ListView listView
    required property real surfaceWidth
    property string filterKey: "all"
    property var counts: ({})
    readonly property alias rowsModel: queueRowsModel
    visible: false
    width: 0
    height: 0

    property var queue: ({})
    property bool interactionActive: true
    property int localSelectedTaskId: -1
    property int pendingSelectedTaskId: -1
    property int lastSemanticSelectedTaskId: -1
    property bool syncingModel: false
    property bool initialPositionPending: false
    property bool dropdown: false
    readonly property real topInset: dropdown ? 0 : hostWindow.menuBarHeight
    readonly property real bottomInset:
                                         !dropdown && Object.keys(hostWindow.keyBarModel).length > 0
                                         ? hostWindow.keyBarHeight() : 0
    readonly property bool compact: surfaceWidth < hostWindow.uiTextSize(690)
    readonly property bool narrow: surfaceWidth < hostWindow.uiTextSize(460)
    readonly property bool shortWindow: hostWindow.height - hostWindow.menuBarHeight
        < rowHeight + 4 * lineHeight + hostWindow.dialogControlHeight + 62
    readonly property real inset: hostWindow.snapPx(narrow ? 12 : 20)
    readonly property real lineHeight: hostWindow.capacityPx(Math.max(
        hostWindow.uiTextSize(22), hostWindow.typography.uiLineHeight + 3))
    // ListView estimates distant offsets in whole logical pixels. A multiple
    // of four also lands exactly on each quarter-scale desktop pixel grid.
    readonly property real rowHeight: hostWindow.snapPx(4 * Math.round(
        (lineHeight * (compact ? 3 : 2) + (compact ? 18 : 24)) / 4))
    readonly property bool light: hostWindow.dialogBg.hslLightness > 0.55
    readonly property color liveColor: light ? Qt.darker(hostWindow.dialogAccent, 1.5)
                                             : Qt.lighter(hostWindow.dialogAccent, 1.28)
    readonly property color successColor: light ? "#127247" : "#71d7a4"
    readonly property color pauseColor: light ? "#8c5806" : "#f1be67"
    readonly property color errorColor: light ? "#b62632" : "#ff888d"
    readonly property int selectedIndex: indexForTaskId(localSelectedTaskId)

    function normalizedItem(item, fallbackIndex) {
        item = item || ({})
        return {
            "stableId": hostWindow.cleanText(item.id || ("queue-task-" + item.taskId)),
            "taskId": Number(item.taskId || 0),
            "itemIndex": Number(item.index !== undefined
                                  ? item.index : fallbackIndex),
            "taskType": hostWindow.cleanText(item.type),
            "description": hostWindow.cleanText(item.description),
            "state": hostWindow.cleanText(item.state),
            "stateClass": hostWindow.cleanText(item.stateClass),
            "currentFile": hostWindow.cleanText(item.currentFile),
            "displayText": hostWindow.cleanText(item.displayText),
            "currentProgress": item.currentProgress === undefined
                               ? -1 : Math.max(-1, Math.min(100,
                                            Number(item.currentProgress))),
            "progress": item.progress === undefined
                        ? -1 : Math.max(-1, Math.min(100,
                                       Number(item.progress))),
            "totalText": hostWindow.cleanText(item.totalText),
            "speed": hostWindow.cleanText(item.speed),
            "elapsed": hostWindow.cleanText(item.elapsed),
            "eta": hostWindow.cleanText(item.eta),
            "error": hostWindow.cleanText(item.error),
            "cancellable": item.cancellable === true,
            "pausable": item.pausable === true,
            "resumable": item.resumable === true,
            "hasDetails": item.hasDetails === true,
            "terminal": item.terminal === true,
            "active": item.active === true
        }
    }

    function modelIndexForStableId(stableId, first) {
        for (var i = Math.max(0, Number(first || 0));
                i < queueRowsModel.count; ++i) {
            if (queueRowsModel.get(i).stableId === stableId)
                return i
        }
        return -1
    }

    function indexForTaskId(taskId) {
        for (var i = 0; i < queueRowsModel.count; ++i) {
            if (Number(queueRowsModel.get(i).taskId) === Number(taskId))
                return i
        }
        return -1
    }

    function updateRole(index, role, value) {
        if (queueRowsModel.get(index)[role] !== value)
            queueRowsModel.setProperty(index, role, value)
    }

    function updateRow(index, row) {
        updateRole(index, "stableId", row.stableId)
        updateRole(index, "taskId", row.taskId)
        updateRole(index, "itemIndex", row.itemIndex)
        updateRole(index, "taskType", row.taskType)
        updateRole(index, "description", row.description)
        updateRole(index, "state", row.state)
        updateRole(index, "stateClass", row.stateClass)
        updateRole(index, "currentFile", row.currentFile)
        updateRole(index, "displayText", row.displayText)
        updateRole(index, "currentProgress", row.currentProgress)
        updateRole(index, "progress", row.progress)
        updateRole(index, "totalText", row.totalText)
        updateRole(index, "speed", row.speed)
        updateRole(index, "elapsed", row.elapsed)
        updateRole(index, "eta", row.eta)
        updateRole(index, "error", row.error)
        updateRole(index, "cancellable", row.cancellable)
        updateRole(index, "pausable", row.pausable)
        updateRole(index, "resumable", row.resumable)
        updateRole(index, "hasDetails", row.hasDetails)
        updateRole(index, "terminal", row.terminal)
        updateRole(index, "active", row.active)
    }

    function groupFor(state) {
        switch (state) {
        case "scanning": case "starting": case "cancelling": case "active": return "running"
        case "pausing": return "paused"
        case "success": case "done": return "completed"
        case "error": return "errors"
        default: return state
        }
    }

    function chooseFilter(key) {
        if (key === filterKey)
            return
        filterKey = key
        listView.cancelFlick()
        syncItems()
        listView.positionViewAtBeginning()
        revealSelection()
    }

    function syncItems() {
        if (syncingModel)
            return
        syncingModel = true
        const items = queue.items || []
        const totals = {all: items.length}
        const incoming = filterKey === "all" ? items : []
        if (!items.length)
            filterKey = "all"
        for (const item of items) {
            const group = groupFor(hostWindow.cleanText(item.stateClass || item.state).toLowerCase())
            totals[group] = (totals[group] || 0) + 1
            if (filterKey !== "all" && group === filterKey)
                incoming.push(item)
        }
        counts = totals
        var previousSelectedTaskId = localSelectedTaskId
        var wasEmpty = queueRowsModel.count === 0
        for (var index = 0; index < incoming.length; ++index) {
            var row = normalizedItem(incoming[index], index)
            var existing = modelIndexForStableId(row.stableId, index)
            if (existing < 0)
                queueRowsModel.insert(index, row)
            else {
                if (existing !== index)
                    queueRowsModel.move(existing, index, 1)
                updateRow(index, row)
            }
        }
        if (queueRowsModel.count > incoming.length) {
            // Clamp the viewport before shrinking the model.  Qt can
            // otherwise keep incubating a delegate at the old tail and
            // emit DelegateModel::cancel out-of-range during the batch.
            var nextMaximumY = Math.max(0, incoming.length * rowHeight
                                        - listView.height)
            if (listView.contentY > nextMaximumY) {
                listView.cancelFlick()
                listView.contentY = nextMaximumY
            }
            if (incoming.length === 0)
                queueRowsModel.clear()
            else
                queueRowsModel.remove(incoming.length,
                                      queueRowsModel.count - incoming.length)
        }

        var semanticTaskId = Number(queue.selectedTaskId || 0)
        if (pendingSelectedTaskId >= 0
                && indexForTaskId(pendingSelectedTaskId) >= 0) {
            if (semanticTaskId === pendingSelectedTaskId) {
                pendingSelectedTaskId = -1
                selectionAckTimer.stop()
            }
        } else {
            pendingSelectedTaskId = -1
            var semanticIndex = Math.max(0,
                                Math.min(incoming.length - 1,
                                         Number(queue.selected || 0)))
            localSelectedTaskId = semanticTaskId > 0
                    ? semanticTaskId
                    : incoming.length > 0
                      ? Number(incoming[semanticIndex].taskId || 0) : -1
        }
        if (incoming.length === 0)
            localSelectedTaskId = -1
        else if (indexForTaskId(localSelectedTaskId) < 0)
            localSelectedTaskId = Number(incoming[0].taskId || 0)
        var semanticSelectionChanged = semanticTaskId > 0
                && semanticTaskId !== lastSemanticSelectedTaskId
        lastSemanticSelectedTaskId = semanticTaskId
        syncingModel = false
        if (wasEmpty && incoming.length > 0 && filterKey === "all") {
            initialPositionPending = true
            Qt.callLater(queueController.applySemanticTop)
        } else if (semanticSelectionChanged
                 && previousSelectedTaskId
                    !== localSelectedTaskId)
            Qt.callLater(queueController.revealSelection)
    }

    function selectedItem() {
        return selectedIndex >= 0 && selectedIndex < queueRowsModel.count
                ? queueRowsModel.get(selectedIndex) : null
    }

    function controlOwnsActivation() {
        return hostWindow.activeFocusItem instanceof Templates.AbstractButton
    }

    function delegateForTaskId(taskId) {
        var rowIndex = indexForTaskId(taskId)
        return rowIndex >= 0
                ? listView.itemAtIndex(rowIndex) : null
    }

    function selectIndex(index, notifyBackend) {
        if (queueRowsModel.count < 1)
            return false
        index = Math.max(0, Math.min(queueRowsModel.count - 1, index))
        var row = queueRowsModel.get(index)
        localSelectedTaskId = Number(row.taskId)
        listView.forceActiveFocus()
        revealSelection()
        if (notifyBackend === true) {
            pendingSelectedTaskId = localSelectedTaskId
            selectionAckTimer.restart()
            hostWindow.action({
                "target": hostWindow.cleanText(queue.id),
                "action": "queue.select",
                "taskId": Number(row.taskId)
            }, true)
        }
        return true
    }

    function revealSelection() {
        if (selectedIndex >= 0 && listView.visible)
            listView.positionViewAtIndex(selectedIndex,
                                                     ListView.Contain)
    }

    function applySemanticTop() {
        // The popup loader can receive its model before its first real width.
        // Wait until the compact/wide delegate height has been resolved.
        if (!initialPositionPending || listView.width <= 0 || !listView.visible)
            return
        initialPositionPending = false
        if (queueRowsModel.count < 1 || filterKey !== "all")
            return
        listView.forceLayout()
        var top = Math.max(0, Math.min(queueRowsModel.count - 1,
                                       Number(queue.top || 0)))
        listView.positionViewAtIndex(top, ListView.Beginning)
    }

    function navigate(command) {
        if (queueRowsModel.count < 1)
            return false
        var index = selectedIndex >= 0 ? selectedIndex : 0
        var page = Math.max(1, Math.floor(listView.height
                                          / rowHeight) - 1)
        if (command === "up")
            index -= 1
        else if (command === "down")
            index += 1
        else if (command === "pageUp")
            index -= page
        else if (command === "pageDown")
            index += page
        else if (command === "home")
            index = 0
        else if (command === "end")
            index = queueRowsModel.count - 1
        return selectIndex(index, true)
    }

    function activateItem(row) {
        if (!row)
            return false
        hostWindow.action({
            "target": hostWindow.cleanText(queue.id),
            "action": "queue.activate",
            "taskId": Number(row.taskId)
        }, true)
        return true
    }

    function activateSelection() {
        return activateItem(selectedItem())
    }

    function cancelSelection() {
        var row = selectedItem()
        if (!row || row.cancellable !== true)
            return false
        hostWindow.action({
            "target": hostWindow.cleanText(queue.id),
            "action": "queue.cancel",
            "taskId": Number(row.taskId)
        }, true)
        return true
    }

    function togglePause(row) {
        if (!row || (!row.pausable && !row.resumable)) return false
        hostWindow.action({target: hostWindow.cleanText(queue.id),
            action: row.resumable ? "queue.resume" : "queue.pause", taskId: Number(row.taskId)}, true)
        return true
    }

    function clearCompleted() {
        if (queue.canClear !== true)
            return false
        hostWindow.action({
            "target": hostWindow.cleanText(queue.id),
            "action": "queue.clearCompleted"
        }, true)
        return true
    }

    function stateColor(group) {
        switch (group) {
        case "running": return liveColor
        case "completed": return successColor
        case "errors": return errorColor
        case "paused": return pauseColor
        default: return hostWindow.mutedText
        }
    }

    function stateIconName(group) {
        switch (group) {
        case "running": return "circle-play"
        case "completed": return "circle-check"
        case "errors": return "triangle-alert"
        case "paused": return "circle-pause"
        case "cancelled": return "circle-x"
        default: return "clock-3"
        }
    }

    onQueueChanged: syncItems()
    onInteractionActiveChanged: {
        if (interactionActive)
            return
        listView.cancelFlick()
        selectionAckTimer.stop()
        pendingSelectedTaskId = -1
    }
    Component.onCompleted: syncItems()

    Timer {
        id: selectionAckTimer
        interval: 700
        onTriggered: {
            queueController.pendingSelectedTaskId = -1
            queueController.syncItems()
        }
    }

    ListModel {
        id: queueRowsModel
        objectName: "operationsQueueRowsModel"
        dynamicRoles: true
    }
}
