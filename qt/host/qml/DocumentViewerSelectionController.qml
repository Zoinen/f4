pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Item {
    id: controller

    required property ApplicationWindow hostWindow
    required property ListView documentList
    required property DocumentViewportController viewportController
    property var frame: ({})
    property real textHorizontalInset: 0
    property real terminalCellWidth: 1
    objectName: "viewerSelectionController"
    visible: false
    width: 0
    height: 0
    property bool selectionVisible: false
    property bool selectionDragging: false
    property bool blockSelection: false
    property string selectionUnit: ""
    property real anchorOffset: -1
    property int anchorColumn: 0
    property real focusOffset: -1
    property int focusColumn: 0
    // A docked viewer survives both file changes and reflow. Visual columns
    // from a previous layout must never select text in its replacement.
    readonly property string documentKey: String(frame.documentKey || frame.id || "")
    readonly property int layoutRevision: Number(frame.layoutRevision || 0)
    onDocumentKeyChanged: clear()
    onLayoutRevisionChanged: clear()

    function clear() {
        selectionUnit = ""
        selectionVisible = false
        selectionDragging = false
    }

    function columnCount() {
        const columns = Math.floor(Number(frame.viewportColumns || 0))
        if (columns > 0)
            return columns
        return Math.max(1, Math.floor((documentList.width
            - textHorizontalInset) / terminalCellWidth))
    }

    function pointAt(pointX, pointY) {
        const index = viewportController.windowIndexAtViewportY(pointY)
        const rows = viewportController.displayedRows || []
        if (index < 0 || index >= rows.length)
            return null
        const row = viewportController.committedRowAt(index)
        if (!row)
            return null
        const rawColumn = (pointX - textHorizontalInset)
            / Math.max(1, terminalCellWidth)
        return {
            "offset": Number(row.offset || 0),
            "column": Math.max(0, Math.min(columnCount(), Math.floor(rawColumn + 0.5))),
            "cell": Math.max(0, Math.min(columnCount() - 1, Math.floor(rawColumn))),
            "row": row
        }
    }

    // The core knows the source bytes beyond the current window, including
    // any part of a word or logical line that has scrolled out of view.
    function sendUnit(phase) {
        hostWindow.action({
            target: hostWindow.cleanText(frame.id), action: "viewer.selectUnit",
            documentKey: documentKey, layoutRevision: layoutRevision,
            phase: phase, unit: selectionUnit, rowOffset: focusOffset, column: focusColumn
        }, true)
    }

    function press(mouse, unit) {
        const point = pointAt(mouse.x, mouse.y)
        if (unit === "" || !point) {
            if (selectionUnit !== "")
                sendUnit("clear")
            clear()
            beginAt(point, (mouse.modifiers & Qt.AltModifier) !== 0)
            return
        }
        selectionUnit = unit
        blockSelection = false
        focusOffset = point.offset
        focusColumn = point.cell
        selectionVisible = true
        selectionDragging = true
        sendUnit("press")
    }

    function pointAtViewportEdge(pointX, pointY) {
        return pointAt(pointX, Math.max(0, Math.min(documentList.height - 0.001, pointY)))
    }

    function beginAt(point, block) {
        if (!point)
            return
        blockSelection = block === true
        anchorOffset = point.offset
        anchorColumn = point.column
        focusOffset = point.offset
        focusColumn = point.column
        selectionVisible = true
        selectionDragging = true
    }

    function extendTo(point) {
        if (!selectionDragging || !point)
            return
        if (selectionUnit !== "") {
            if (focusOffset === point.offset && focusColumn === point.cell)
                return
            focusOffset = point.offset
            focusColumn = point.cell
            sendUnit("move")
            return
        }
        focusOffset = point.offset
        focusColumn = point.column
    }

    function normalized() {
        if (selectionUnit !== "")
            return {startOffset: frame.selectionAnchorRow, startColumn: frame.selectionAnchorColumn,
                    endOffset: frame.cursorAbsoluteRow, endColumn: frame.cursorAbsoluteColumn}
        let startOffset = anchorOffset
        let startColumn = anchorColumn
        let endOffset = focusOffset
        let endColumn = focusColumn
        if (startOffset > endOffset
                || (startOffset === endOffset && startColumn > endColumn)) {
            const offset = startOffset
            const column = startColumn
            startOffset = endOffset
            startColumn = endColumn
            endOffset = offset
            endColumn = column
        }
        return {
            "startOffset": startOffset,
            "startColumn": startColumn,
            "endOffset": endOffset,
            "endColumn": endColumn,
            "blockStartColumn": Math.min(anchorColumn, focusColumn),
            "blockEndColumn": Math.max(anchorColumn, focusColumn)
        }
    }

    function rangeForRow(rowData) {
        if (!selectionVisible || !rowData || rowData.offset === undefined
                || (selectionUnit !== "" && !frame.selection))
            return {"valid": false, "start": 0, "end": 0}
        const selection = normalized()
        const offset = Number(rowData.offset)
        if (offset < selection.startOffset || offset > selection.endOffset)
            return {"valid": false, "start": 0, "end": 0}
        const columns = columnCount()
        let start = blockSelection ? selection.blockStartColumn
            : offset === selection.startOffset ? selection.startColumn : 0
        let end = blockSelection ? selection.blockEndColumn
            : offset === selection.endOffset ? selection.endColumn : columns
        start = Math.max(0, Math.min(columns, start))
        end = Math.max(start, Math.min(columns, end))
        return {"valid": end > start, "start": start, "end": end}
    }

    function commit() {
        if (!selectionDragging)
            return
        selectionDragging = false
        if (selectionUnit !== "") {
            sendUnit("release")
            return
        }
        if (anchorOffset === focusOffset && anchorColumn === focusColumn) {
            selectionVisible = false
            return
        }
        const selectedRows = []
        const rows = viewportController.displayedRows || []
        const quickView = frame.kind === "quick_view"
        let lastLine = -1
        for (let index = 0; index < rows.length; ++index) {
            const row = viewportController.committedRowAt(index)
            const range = rangeForRow(row)
            if (!range.valid)
                continue
            const fragment = {
                "text": hostWindow.rowText(row),
                "origin": Number(row.displayColumn || 0),
                "width": columnCount(),
                "start": range.start,
                "end": range.end
            }
            if (quickView && !blockSelection && row.logicalLine !== undefined
                    && row.logicalLine === lastLine)
                fragment.continuation = true
            lastLine = row.logicalLine
            selectedRows.push(fragment)
        }
        const request = {
            "target": hostWindow.cleanText(frame.id),
            "action": quickView ? "quickView.copySelection" : "viewer.copySelection",
            "block": blockSelection,
            "rows": selectedRows
        }
        if (quickView) {
            request.contentKey = documentKey
            request.layoutRevision = layoutRevision
        }
        hostWindow.action(request, true)
    }

    function cancel() {
        if (selectionDragging && selectionUnit !== "") {
            sendUnit("clear")
            clear()
        }
        selectionDragging = false
    }
}
