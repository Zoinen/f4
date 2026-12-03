pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Item {
    id: controller

    required property ApplicationWindow hostWindow
    required property ListView documentList
    required property FontMetrics fontMetrics
    required property DocumentViewportController viewportController
    property var frame: ({})
    property real rowHeight: 20
    property real textHorizontalInset: 10
    property real textViewportWidth: 0
    property real documentCellWidth: 1

    property int lastMouseColumn: 0
    property int lastMouseRow: 0
    property var pendingMouseMove: null
    property var lastMouseAction: null
    property var lastDoublePress: null
    property var activePointer: null
    property string pointerDocumentKey: ""
    property real pointerLayoutRevision: 0
    property string lastEdgeEndpoint: ""
    property var cursorState: ({})
    property var blockPreview: null
    property var blockAnchor: null
    property string pendingReleaseId: ""
    property int releaseCounter: 0
    property real legacyAckWindowRevision: -1
    property real lastAbsoluteRow: 0
    property real lastAbsoluteColumn: 0

    function updateBlockPreview(action) {
        if (action.phase === "press") {
            blockPreview = null
            pendingReleaseId = ""
            legacyAckWindowRevision = -1
            blockAnchor = action.button === "left" && !action.ctrl && !action.doubleClick && !action.tripleClick
                ? { row: lastAbsoluteRow,
                    column: action.alt ? action.column + (action.scrollLeft || 0) : lastAbsoluteColumn,
                    rectangular: action.alt } : null
        } else if (action.moved && blockAnchor !== null) {
            const column = blockAnchor.rectangular ? Math.max(0, action.column + (action.scrollLeft || 0))
                                                  : lastAbsoluteColumn
            if (blockPreview === null && blockAnchor.row === lastAbsoluteRow && blockAnchor.column === column)
                return
            if (blockPreview !== null && blockPreview.cursorAbsoluteRow === lastAbsoluteRow
                    && blockPreview.cursorAbsoluteColumn === lastAbsoluteColumn
                    && (!blockAnchor.rectangular || blockPreview.rectFocusColumn === column))
                return
            blockPreview = Object.assign({}, cursorState, {
                rectSelection: blockAnchor.rectangular, selection: !blockAnchor.rectangular,
                selectionAnchorRow: blockAnchor.row, selectionAnchorColumn: blockAnchor.column,
                cursorAbsoluteRow: lastAbsoluteRow, cursorAbsoluteColumn: lastAbsoluteColumn,
                cursorVisualColumn: lastAbsoluteColumn - (action.scrollLeft ?? frame.scrollLeft ?? 0),
                cursorVisible: true,
                rectAnchorRow: blockAnchor.row, rectAnchorColumn: blockAnchor.column,
                rectFocusRow: lastAbsoluteRow,
                rectFocusColumn: Math.max(0, action.column + (action.scrollLeft || 0))
            })
        }
    }

    function legacyPreviewMatches(state) {
        const rectangularMatch = blockPreview.rectSelection === true && (state.rectSelection === undefined
                // Older Go cores paint block selections directly into the
                // published rows and expose only the text caret's endpoint.
                ? state.nativeWindowRevision !== undefined
                  && state.cursorAbsoluteRow === blockPreview.cursorAbsoluteRow
                  && state.cursorAbsoluteColumn === blockPreview.cursorAbsoluteColumn
                : state.rectSelection === true
                  && state.rectAnchorRow === blockPreview.rectAnchorRow
                  && state.rectAnchorColumn === blockPreview.rectAnchorColumn
                  && state.rectFocusRow === blockPreview.rectFocusRow
                  && state.rectFocusColumn === blockPreview.rectFocusColumn)
        const streamMatch = blockPreview.selection === true
                // Go resolves exact byte/character boundaries (tabs and wide
                // characters). Hand those columns back when the endpoint row
                // arrives, rather than retaining a guessed column forever.
                && (state.selection === true
                    ? state.selectionAnchorRow === blockPreview.selectionAnchorRow
                    : blockPreview.selectionAnchorRow === blockPreview.cursorAbsoluteRow
                      && blockPreview.selectionAnchorColumn === blockPreview.cursorAbsoluteColumn)
                && state.cursorAbsoluteRow === blockPreview.cursorAbsoluteRow
        return rectangularMatch || streamMatch
    }

    function acknowledgeBlockPreview() {
        if (activePointer !== null || blockPreview === null)
            return
        const appliedRevision = Number(viewportController.presentationFrame.nativeWindowRevision)
        if (pendingReleaseId !== "" ? cursorState.pointerReleaseId === pendingReleaseId
                : legacyPreviewMatches(cursorState)
                  || (legacyAckWindowRevision >= 0 && appliedRevision >= legacyAckWindowRevision)) {
            blockPreview = null
            pendingReleaseId = ""
            legacyAckWindowRevision = -1
        }
    }
    onCursorStateChanged: acknowledgeBlockPreview()
    readonly property bool pointerAtEdge: activePointer !== null
        && viewportController.standaloneViewport
        && (activePointer.y < 0 || activePointer.y >= documentList.height
            || activePointer.x < textHorizontalInset
            || activePointer.x >= textHorizontalInset + textViewportWidth)

    visible: false
    width: 0
    height: 0

    function mouseButton(buttons) {
        if ((buttons & Qt.LeftButton) !== 0)
            return "left"
        if ((buttons & Qt.RightButton) !== 0)
            return "right"
        if ((buttons & Qt.MiddleButton) !== 0)
            return "middle"
        return "none"
    }

    function mouseAction(mouse, phase, moved, doubleClick) {
        if (frame.kind !== "editor")
            return null
        const cellWidth = Math.max(1, viewportController.standaloneViewport
            ? documentCellWidth : fontMetrics.advanceWidth("M"))
        const rawColumn = Math.floor((mouse.x - textHorizontalInset) / cellWidth)
        const column = viewportController.standaloneViewport
                ? rawColumn : Math.max(0, rawColumn)
        // A held edge points into the current overscan, never an arbitrary
        // distance inferred from an off-window physical mouse coordinate.
        const pointerY = viewportController.standaloneViewport
                ? Math.max(-2 * rowHeight, Math.min(mouse.y,
                            documentList.height + 2 * rowHeight)) : mouse.y
        const windowIndex = viewportController.windowIndexAtViewportY(pointerY)
        const rows = viewportController.displayedRows
        const absoluteRow = windowIndex >= 0 && windowIndex < rows.length
                ? viewportController.rowExtent(windowIndex)
                : Number(frame.viewportStart || 0)
                  + Math.floor(mouse.y / rowHeight)
        const row = Math.max(0, Math.floor(
                    absoluteRow - (viewportController.standaloneViewport
                                   ? viewportController.appliedViewportStart
                                   : Number(frame.viewportStart || 0))))
        lastAbsoluteRow = absoluteRow
        lastAbsoluteColumn = Math.max(0, column + (viewportController.standaloneViewport
                                ? viewportController.appliedScrollLeft : Number(frame.scrollLeft || 0)))
        lastMouseColumn = column
        lastMouseRow = row
        const buttons = phase === "release" ? Qt.NoButton
                                               : (mouse.buttons || mouse.button)
        const action = {
            "target": hostWindow.cleanText(frame.id),
            "action": "editor.mouse",
            "phase": phase,
            "button": mouseButton(buttons),
            "column": column,
            "row": row,
            "moved": moved === true,
            "doubleClick": doubleClick === true,
            "shift": (mouse.modifiers & Qt.ShiftModifier) !== 0,
            "ctrl": (mouse.modifiers & Qt.ControlModifier) !== 0,
            "alt": (mouse.modifiers & Qt.AltModifier) !== 0
        }
        if (viewportController.standaloneViewport) {
            if (!viewportController.windowInitialized || rows.length === 0)
                return null
            const displayedRow = viewportController.committedRowAt(
                        Math.max(0, Math.min(windowIndex, rows.length - 1)))
            if (displayedRow === null || displayedRow.offset === undefined)
                return null
            if (displayedRow.visualWidth !== undefined)
                lastAbsoluteColumn = Math.min(lastAbsoluteColumn, Number(displayedRow.visualWidth))
            // The core places the caret before a tab or wide grapheme when
            // the pointer lands inside it, just as it does on a keyboard move.
            const boundaries = displayedRow.occurrenceColumns
            if (boundaries && lastAbsoluteColumn >= boundaries[0]
                    && lastAbsoluteColumn < boundaries[boundaries.length - 1]) {
                let i = 0
                while (boundaries[i + 1] <= lastAbsoluteColumn)
                    ++i
                lastAbsoluteColumn = boundaries[i]
            }
            action.documentKey = viewportController.appliedDocumentKey
            action.layoutRevision = viewportController.appliedLayoutRevision
            action.rowOffset = Number(displayedRow.offset)
            action.scrollLeft = viewportController.appliedScrollLeft
        }
        lastMouseAction = action
        return action
    }

    function flushMouseMove() {
        if (pendingMouseMove === null)
            return
        const actionMap = pendingMouseMove
        pendingMouseMove = null
        hostWindow.action(actionMap, true)
    }

    function nearDoublePress(mouse) {
        const distance = Qt.styleHints.mouseDoubleClickDistance
        return Math.abs(mouse.x - lastDoublePress.x) <= distance
            && Math.abs(mouse.y - lastDoublePress.y) <= distance
    }

    function pressMouse(mouse, doubleClick) {
        const plainLeft = mouse.button === Qt.LeftButton && mouse.modifiers === Qt.NoModifier
        // Qt follows this press with its own double-click event.
        if (plainLeft && !doubleClick && (mouse.flags & Qt.MouseEventCreatedDoubleClick) !== 0)
            return
        const now = Date.now()
        const tripleClick = plainLeft && !doubleClick && lastDoublePress !== null
            && lastDoublePress.documentKey === (frame.documentKey || frame.id)
            && lastDoublePress.layoutRevision === frame.layoutRevision
            && now >= lastDoublePress.time && now - lastDoublePress.time <= Qt.styleHints.mouseDoubleClickInterval
            && nearDoublePress(mouse)
        lastDoublePress = plainLeft && doubleClick
            ? { x: mouse.x, y: mouse.y, time: now,
                documentKey: frame.documentKey || frame.id, layoutRevision: frame.layoutRevision }
            : null
        sendMouse(mouse, "press", false, doubleClick, tripleClick)
    }

    function sendMouse(mouse, phase, moved, doubleClick, tripleClick) {
        const previous = lastMouseAction
        if (phase === "release")
            activePointer = null
        if (lastDoublePress !== null && phase !== "press" && !nearDoublePress(mouse))
            lastDoublePress = null
        const actionMap = mouseAction(mouse, phase, moved, doubleClick)
        if (actionMap === null) {
            if (phase === "release")
                releaseMouse()
            return
        }
        if (tripleClick === true)
            actionMap.tripleClick = true
        if (phase === "release" && blockAnchor !== null && previous !== null
                && previous.documentKey === actionMap.documentKey
                && previous.layoutRevision === actionMap.layoutRevision) {
            // Go releases capture without relocating the caret. Qt can deliver
            // a button-up at a cell which never had a drag-motion event.
            const previousRow = previous.rowOffset ?? previous.row
            const releaseRow = actionMap.rowOffset ?? actionMap.row
            if (previousRow !== releaseRow
                    || previous.column + (previous.scrollLeft || 0) !== actionMap.column + (actionMap.scrollLeft || 0)) {
                flushMouseMove()
                const endpoint = Object.assign({}, actionMap, {phase: "move", moved: true, button: "left"})
                updateBlockPreview(endpoint)
                pendingMouseMove = endpoint
            }
            if (blockPreview !== null && actionMap.rowOffset !== undefined
                    && typeof frame.pointerReleaseId === "string") {
                pendingReleaseId = Date.now().toString(36) + "-" + (++releaseCounter).toString(36)
                actionMap.pointerReleaseId = pendingReleaseId
            }
        } else {
            updateBlockPreview(actionMap)
        }
        if (phase === "press")
            viewportController.cancelPendingIntent()
        if (viewportController.standaloneViewport && phase !== "release") {
            const endpoint = endpointSignature(actionMap)
            const repeatedEndpoint = moved === true && endpoint === lastEdgeEndpoint
            activePointer = { "x": mouse.x, "y": mouse.y,
                "buttons": mouse.buttons || mouse.button,
                "button": mouse.button, "modifiers": mouse.modifiers }
            pointerDocumentKey = viewportController.appliedDocumentKey
            pointerLayoutRevision = viewportController.appliedLayoutRevision
            lastEdgeEndpoint = endpoint
            if (pointerAtEdge)
                hostWindow.update()
            if (repeatedEndpoint)
                return
        }
        if (moved === true) {
            // Only the newest pointer endpoint can become visible in this
            // presentation frame, so coalesce native drag samples locally.
            pendingMouseMove = actionMap
            if (!mouseMoveTimer.running)
                mouseMoveTimer.start()
            return
        }
        mouseMoveTimer.stop()
        flushMouseMove()
        hostWindow.action(actionMap, true)
        if (phase === "release") {
            blockAnchor = null
            acknowledgeBlockPreview()
        }
    }

    function releaseMouse() {
        if (lastMouseAction === null || lastMouseAction.phase === "release")
            return
        mouseMoveTimer.stop()
        flushMouseMove()
        const action = Object.assign({}, lastMouseAction, {phase: "cancel", button: "none", moved: false})
        hostWindow.action(action, true)
        reset()
    }

    function reset() {
        mouseMoveTimer.stop()
        pendingMouseMove = null
        lastMouseAction = null
        lastDoublePress = null
        activePointer = null
        lastEdgeEndpoint = ""
        blockPreview = null
        blockAnchor = null
        pendingReleaseId = ""
        legacyAckWindowRevision = -1
    }

    function endpointSignature(action) {
        return action.documentKey + ":" + action.layoutRevision + ":"
                + action.rowOffset + ":" + action.column + ":" + action.scrollLeft
                + ":" + action.button + ":" + action.shift + ":" + action.ctrl
                + ":" + action.alt
    }

    function continueEdgeSelection() {
        if (!pointerAtEdge)
            return
        if (viewportController.documentKey !== pointerDocumentKey
                || Number(frame.layoutRevision || 0) !== pointerLayoutRevision) {
            reset()
            return
        }
        if (viewportController.frameWindowSyncPending) {
            // The viewport commits later at this same animation boundary.
            // Resolve the next edge fragment only from that committed frame.
            hostWindow.update()
            return
        }
        const action = mouseAction(activePointer, "move", true, false)
        if (action === null)
            return
        const endpoint = endpointSignature(action)
        if (endpoint === lastEdgeEndpoint)
            return
        lastEdgeEndpoint = endpoint
        updateBlockPreview(action)
        pendingMouseMove = null
        mouseMoveTimer.stop()
        hostWindow.action(action, true)
        hostWindow.update()
    }

    onFrameChanged: {
        if ((activePointer !== null || blockPreview !== null)
                && (hostWindow.cleanText(frame.documentKey || frame.id)
                    !== pointerDocumentKey
                    || Number(frame.layoutRevision || 0) !== pointerLayoutRevision)) {
            reset()
        } else if (activePointer === null && blockPreview !== null && pendingReleaseId === ""
                   && frame.nativeWindowRevision !== undefined && legacyPreviewMatches(frame)) {
            // Older cores use coordinates. Two full publications can arrive
            // before polish. Remember the matching one, but keep the preview
            // on screen until this publication or a newer one is presented.
            legacyAckWindowRevision = Number(frame.nativeWindowRevision)
        }
    }

    Connections {
        target: controller.hostWindow
        enabled: controller.pointerAtEdge
        function onAfterAnimating() { controller.continueEdgeSelection() }
    }

    Timer {
        id: mouseMoveTimer
        interval: 0
        onTriggered: controller.flushMouseMove()
    }
}
