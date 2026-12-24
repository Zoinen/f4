pragma ComponentBehavior: Bound

import QtQuick

Item {
    id: pool

    property real rowHeight: 20
    property real viewportHeight: 0
    property int slotWriteCount: 0
    property bool sparseRows: false
    property string nativeDocumentKey: ""
    property real nativeDocumentRevision: 0
    // ListView reuses delegates across close/reopen and preview mode changes.
    // Their required roles must stay bound to the same model for that lifetime.
    readonly property var rowsModel: qtShell.surfaceRegistry.createDocumentRowsModel(pool)
    readonly property int count: rowsModel.count

    visible: false
    width: 0
    height: 0

    function capacityFor(rows) {
        const viewportRows = Math.max(
                    1, Math.ceil(viewportHeight / rowHeight))
        // Physical slots are bounded by viewport capacity and semantic
        // overscan. The count never depends on total document size.
        return Math.max(120, viewportRows * 12,
                        (rows ? rows.length : 0) + viewportRows * 6)
    }

    function ensureCapacity(capacity) {
        rowsModel.ensureCapacity(capacity, sparseRows)
    }

    function commit() {
        rowsModel.commit()
    }

    function moveWindow(sourceStart, count, destinationStart) {
        return rowsModel.moveWindow(sourceStart, count, destinationStart)
    }

    function replaceWindow(start, rows, previousStart, previousEnd,
                           forceReplacement, clearOutside) {
        const writes = nativeDocumentKey !== ""
            ? qtShell.surfaceRegistry.replaceDocumentWindow(rowsModel, nativeDocumentKey,
                nativeDocumentRevision, start, previousStart, previousEnd,
                forceReplacement === true, clearOutside === true, sparseRows)
            : rowsModel.replaceWindow(start, rows,
                previousStart, previousEnd, forceReplacement === true,
                clearOutside === true)
        slotWriteCount += Math.max(0, writes)
        return writes
    }
}
