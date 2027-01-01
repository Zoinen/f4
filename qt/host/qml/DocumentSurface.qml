pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import ZoinGallery 1.0 as ZG
import ZoinGallery.PixelGrid 1.0

Rectangle {
    id: documentRoot
    required property ApplicationWindow hostWindow
    required property Item menuBar
    property string surfaceObjectName: "documentSurface"
    objectName: surfaceObjectName
    property var frame: ({})
    readonly property string documentKind: frame.kind || ""
    readonly property int rendererColumns: Math.max(0, Number(presentationFrame.viewportColumns || 0))
    readonly property string runDefaultBackground:
        hostWindow.cleanText(presentationFrame.defaultBackground).toLowerCase()
    // Standalone F3/F4 owns the full application surface. Embedded
    // Quick View is already laid out between its own header and footer,
    // so applying the global menu/keybar insets there would double-pad it.
    property bool reportsNativeViewport: true
    property bool retainNativeViewportWhenInactive: false
    property real nativeViewportHeight: -1
    property bool embedded: false
    property bool interactionActive: true
    property real scrollBarRightInset: 0
    property alias displayedRows: viewportController.displayedRows
    property alias windowInitialized: viewportController.windowInitialized
    property alias rebasingWindow: viewportController.rebasingWindow
    property alias windowRequestPending: viewportController.windowRequestPending
    property alias pendingWindowIntent: viewportController.pendingWindowIntent
    property alias requestedExtent: viewportController.requestedExtent
    property alias requestedFraction: viewportController.requestedFraction
    property alias requestedGeneration: viewportController.requestedGeneration
    property alias resumeVelocity: viewportController.resumeVelocity
    property alias requestPreservesLiveAnchor: viewportController.requestPreservesLiveAnchor
    property alias wheelGestureActive: viewportController.wheelGestureActive
    property alias middleAutoScrollActive: viewportController.middleAutoScrollActive
    property alias stableTopExtent: viewportController.stableTopExtent
    property alias stableTopFraction: viewportController.stableTopFraction
    property alias lastViewportStart: viewportController.lastViewportStart
    property alias wheelTarget: viewportController.wheelTarget
    property alias queuedScrollBarPosition: viewportController.queuedScrollBarPosition
    property alias appliedWindowSignature: viewportController.appliedWindowSignature
    property alias appliedDocumentKey: viewportController.appliedDocumentKey
    property alias appliedLayoutRevision: viewportController.appliedLayoutRevision
    property alias appliedWindowGeneration: viewportController.appliedWindowGeneration
    property alias canceledWindowGeneration: viewportController.canceledWindowGeneration
    property alias reportedViewportColumns: viewportController.reportedViewportColumns
    property alias geometryRevision: viewportController.geometryRevision
    property alias loadedSlotStart: viewportController.loadedSlotStart
    property alias loadedSlotEnd: viewportController.loadedSlotEnd
    property int liveRowDelegateCount: 0
    property alias poolSlotWriteCount: viewportController.poolSlotWriteCount
    property alias latestWindowRows: viewportController.latestWindowRows
    property alias reportedViewportRows: viewportController.reportedViewportRows
    property alias reportedViewportTarget: viewportController.reportedViewportTarget
    property alias reportedViewportAction: viewportController.reportedViewportAction
    property alias lastEditorMouseColumn: editorPointerController.lastMouseColumn
    property alias lastEditorMouseRow: editorPointerController.lastMouseRow
    property alias pendingEditorMouseMove: editorPointerController.pendingMouseMove
    property alias terminalSelectionVisible: terminalSelectionController.selectionVisible
    property alias terminalSelectionDragging: terminalSelectionController.selectionDragging
    property alias terminalSelectionBlockSelection: terminalSelectionController.blockSelection
    property alias terminalSelectionAnchorRow: terminalSelectionController.anchorRow
    property alias terminalSelectionAnchorColumn: terminalSelectionController.anchorColumn
    property alias terminalSelectionFocusRow: terminalSelectionController.focusRow
    property alias terminalSelectionFocusColumn: terminalSelectionController.focusColumn
    property alias terminalClickCount: terminalSelectionController.clickCount
    property alias terminalLastClickAt: terminalSelectionController.lastClickAt
    property alias terminalLastClickRow: terminalSelectionController.lastClickRow
    property alias terminalLastClickColumn: terminalSelectionController.lastClickColumn
    property alias terminalSelectionPointerX: terminalSelectionController.pointerX
    property alias terminalSelectionPointerY: terminalSelectionController.pointerY
    property alias terminalSelectionAutoScrollDistance: terminalSelectionController.autoScrollDistance
    property alias terminalSelectionAutoScrollLastTick: terminalSelectionController.autoScrollLastTick
    property alias viewerSelectionVisible: viewerSelectionController.selectionVisible
    property alias viewerSelectionDragging: viewerSelectionController.selectionDragging
    property alias viewerBlockSelection: viewerSelectionController.blockSelection
    property alias terminalFollowTailIntent: viewportController.terminalFollowTailIntent
    property alias terminalFollowTailInitialized: viewportController.terminalFollowTailInitialized
    readonly property var presentationFrame: viewportController.presentationFrame
    readonly property var selectionCursorFrame: editorPointerController.blockPreview || cursorFrame
    readonly property bool occurrencePreviewActive: editorPointerController.blockPreview !== null
        && !!presentationFrame.occurrenceBackground
    readonly property var occurrenceWindow: {
        if (!occurrencePreviewActive)
            return null
        // A publication can change text without changing its row coordinates.
        const revision = presentationFrame.nativeWindowRevision
        const rows = viewportController.displayedRows
        const source = []
        for (let i = 0; i < rows.length; ++i)
            source.push(viewportController.committedRowAt(i))
        return editorSelectionController.prepareWindow(source)
    }
    readonly property var pointerOccurrences: {
        const preview = editorPointerController.blockPreview
        if (!preview || !occurrenceWindow)
            return null
        return editorSelectionController.pointerMatches(preview, occurrenceWindow)
    }
    readonly property int editorSelectionOverlayCount: {
        if (documentKind !== "editor" || presentationFrame.hexMode === true
                || presentationFrame.decodeMode === true)
            return 0
        const carets = cursorFrame.secondaryCarets || []
        if (selectionCursorFrame.selection === true || selectionCursorFrame.rectSelection === true)
            return 1 + carets.length
        for (const caret of carets) {
            if (caret.selection === true || caret.rectSelection === true)
                return 1 + carets.length
        }
        return 0
    }
    property var presentedCursorUpdate: null
    readonly property var cursorUpdateForPresentedFrame: {
        const update = hostWindow.documentSurfaceStateOverride
        return update !== null
                && update.windowRevision === presentationFrame.nativeWindowRevision
            ? update : null
    }
    onCursorUpdateForPresentedFrameChanged: {
        if (cursorUpdateForPresentedFrame !== null
                && cursorUpdateForPresentedFrame.windowRevision !== undefined)
            presentedCursorUpdate = cursorUpdateForPresentedFrame
    }
    onPresentationFrameChanged: {
        if (presentedCursorUpdate !== null
                && presentedCursorUpdate.windowRevision !== presentationFrame.nativeWindowRevision)
            presentedCursorUpdate = cursorUpdateForPresentedFrame
    }
    readonly property var cursorFrame: {
        // A new row publication can arrive before its render-boundary commit.
        // Keep the latest caret for the rows that are still on screen.
        const update = cursorUpdateForPresentedFrame || presentedCursorUpdate
        if (update === null || update.windowRevision !== presentationFrame.nativeWindowRevision)
            return presentationFrame
        const state = update.state
        if (hostWindow.cleanText(state.id) !== hostWindow.cleanText(frame.id)
                || hostWindow.cleanText(state.documentKey) !== hostWindow.cleanText(documentKey)
                || (standaloneViewport && (presentationFrame.layoutPending === true
                    || (state.layoutRevision !== undefined
                        && Number(state.layoutRevision) !== appliedLayoutRevision)
                    || (state.windowGeneration !== undefined
                        && Number(state.windowGeneration) !== appliedWindowGeneration))))
            return presentationFrame
        return state
    }
    readonly property bool showsConsoleTopBar:
        !embedded && (frame.kind === "viewer" || frame.kind === "editor")
    readonly property bool terminalSurface: frame.kind === "terminal"
    readonly property bool terminalAlternateScreen: terminalSurface && frame.altScreen === true
    readonly property bool standaloneViewport:
        !embedded && !terminalSurface && surfaceObjectName === "documentSurface"
    readonly property bool quickViewText:
        embedded && frame.kind === "quick_view" && frame.mode === "text"
    readonly property bool usesDocumentMetrics: standaloneViewport || quickViewText
    readonly property bool inputPresentationActive:
        interactionActive && visible && hostWindow.active
        && !hostWindow.hasBlockingOverlay()
    readonly property bool middleAutoScrollAllowed:
        (usesDocumentMetrics || terminalSurface) && inputPresentationActive
        && hostWindow.mouseWheelMode === "gui"
    readonly property bool terminalSelectionEnabled:
        terminalSurface && frame.selectionEnabled === true
    readonly property int terminalMouseMode: terminalSurface && hostWindow.terminalActive()
        ? Number(frame.mouseTrackingMode || 0) : 0
    readonly property bool viewerSelectionEnabled:
        (quickViewText || (frame.kind === "viewer" && frame.mode === "text"))
        && frame.hexMode !== true && frame.decodeMode !== true
    readonly property string topBarLeftText: {
        const path = hostWindow.cleanText(presentationFrame.path).trim()
        const legacyCaption = hostWindow.cleanText(
                    presentationFrame.topBarLeft).trim()
        const baseName = hostWindow.cleanText(
                    presentationFrame.baseName).trim()
        // Generated/plugin editor buffers deliberately replace their
        // temporary file name with a meaningful caption. Ordinary files use
        // the full logical path supplied by the core.
        const explicitEditorCaption = presentationFrame.kind === "editor"
                && baseName !== "" && legacyCaption !== baseName
        if (showsConsoleTopBar && path !== "" && !explicitEditorCaption)
            return path
        return legacyCaption
    }
    readonly property string topBarRightText:
        viewportController.loadError !== ""
        ? "Read error: " + viewportController.loadError
        : hostWindow.cleanText(cursorFrame.topBarRight !== undefined
                       ? cursorFrame.topBarRight : presentationFrame.topBarRight).trim()
    readonly property string documentFileName:
        hostWindow.cleanText(presentationFrame.baseName).trim() !== ""
        ? hostWindow.cleanText(presentationFrame.baseName).trim() : topBarLeftText
    readonly property url documentFileIconSource: documentHeader.fileIcon.iconSource
    readonly property color documentFileIconColor: documentHeader.fileIcon.tint
    readonly property bool documentFileIconAvailable: documentHeader.fileIcon.visible
    readonly property real surfaceMenuInset:
        embedded ? 0 : hostWindow.menuBarHeight
    readonly property real documentHeaderHeight:
        showsConsoleTopBar
        ? prospectiveHeaderHeight
        : 0
    readonly property real prospectiveHeaderHeight: hostWindow.snapPx(
        Math.max(25, hostWindow.ch * 1.25) + hostWindow.verticalContentSpacing
        + hostWindow.pathRowExtraHeight)
    readonly property real documentGutterWidth: usesDocumentMetrics
        ? hostWindow.snapPx(15) + Math.max(0, scrollBarRightInset) : 0
    readonly property real prospectiveViewportWidth:
        Math.max(0, width - 2 * textHorizontalInset - documentGutterWidth)
    readonly property real prospectiveViewportHeight: Math.max(0,
        height - surfaceMenuInset - prospectiveHeaderHeight - bottomInset)
    readonly property bool kineticActive: viewportController.kineticActive
    readonly property bool terminalMiddlePixelMotion: terminalSurface
        && middleAutoScrollController.animationRunning

    onTerminalMiddlePixelMotionChanged: {
        if (documentList)
            documentList.contentItem.PixelGridScope.motionActive = terminalMiddlePixelMotion || documentList.moving
    }
    readonly property bool hasWindowProtocol:
        viewportController.hasWindowProtocol
    readonly property string documentKey: viewportController.documentKey
    readonly property real contentExtent: viewportController.contentExtent
    readonly property bool contentExtentKnown:
        viewportController.contentExtentKnown
    readonly property real topInset:
        surfaceMenuInset + documentHeaderHeight
    readonly property real bottomInset: embedded ? 0
        : hostWindow.keyBarHeight()
    readonly property int documentFontPixelSize: terminalSurface
        ? hostWindow.typography.terminalFontPixelSize : hostWindow.guiMonospaceFontPixelSize
    readonly property real rowHeight: terminalSurface
        ? hostWindow.snapPx(Math.max(20, hostWindow.ch) * hostWindow.typography.terminalFontScale)
        : usesDocumentMetrics
        ? hostWindow.snapPx(Math.max(20, hostWindow.ch)) : Math.max(20, hostWindow.ch)
    readonly property real textHorizontalInset: terminalSurface ? 0
        : usesDocumentMetrics ? hostWindow.snapPx(10) : 10
    readonly property real terminalCellWidth:
        Math.max(1, (usesDocumentMetrics || terminalSurface)
                                      ? documentCellProbe.implicitWidth / 64
                                      : documentFontMetrics.advanceWidth("M"))
    function pixelOffsetX(item) {
        return (usesDocumentMetrics || terminalSurface)
                ? hostWindow.dialogPixelOffsetX(item, hostWindow.contentItem) : 0
    }
    function pixelOffsetY(item) {
        return (usesDocumentMetrics || terminalSurface)
                ? hostWindow.dialogPixelOffsetY(item, hostWindow.contentItem) : 0
    }

    function runBackground(value) {
        var background = hostWindow.cleanText(value).toLowerCase()
        var defaultBackground = runDefaultBackground
        if ((defaultBackground !== ""
                && background === defaultBackground)
                || background === "#000000"
                || background === "#ff000000"
                || background === "black")
            return "transparent"
        return background !== "" ? value : "transparent"
    }

    function editorSelectionRangeForRow(visualRow, visualWidth, caretState) {
        return editorSelectionController.rangeForRow(visualRow, visualWidth, caretState)
    }


    function editorMouseButton(buttons) {
        return editorPointerController.mouseButton(buttons)
    }
    function editorMouseAction(mouse, phase, moved, doubleClick) {
        return editorPointerController.mouseAction(mouse, phase, moved,
                                                   doubleClick)
    }
    function flushEditorMouseMove() {
        editorPointerController.flushMouseMove()
    }
    function sendEditorMouse(mouse, phase, moved, doubleClick) {
        editorPointerController.sendMouse(mouse, phase, moved, doubleClick)
    }
    function releaseEditorMouse() {
        editorPointerController.releaseMouse()
    }

    function terminalSelectionPointAt(pointX, pointY) {
        return terminalSelectionController.pointAt(pointX, pointY)
    }
    function terminalSelectionPoint(mouse) {
        return terminalSelectionController.point(mouse)
    }
    function terminalSelectionPointAtViewportEdge() {
        return terminalSelectionController.pointAtViewportEdge()
    }
    function terminalColumnCount(rowWidth) {
        return terminalSelectionController.columnCount(rowWidth)
    }
    function handleTerminalSelectionPressAt(row, column, cellColumn, timestamp) {
        return terminalSelectionController.handlePressAt(
                    row, column, cellColumn, timestamp, false)
    }
    function handleTerminalSelectionPressAtWithBlock(row, column, cellColumn,
                                                      timestamp, block) {
        return terminalSelectionController.handlePressAt(
                    row, column, cellColumn, timestamp, block)
    }
    function terminalSelectionAutoScrollVelocity(distance) {
        return terminalSelectionController.autoScrollVelocity(distance)
    }
    function stopTerminalSelectionAutoScroll() {
        terminalSelectionController.stopAutoScroll()
    }
    function updateTerminalSelectionPointer(pointX, pointY) {
        terminalSelectionController.updatePointer(pointX, pointY)
    }
    function beginTerminalSelectionAt(row, column) {
        terminalSelectionController.beginAt(row, column)
    }
    function extendTerminalSelectionTo(row, column) {
        terminalSelectionController.extendTo(row, column)
    }
    function commitTerminalSelection() {
        terminalSelectionController.commit()
    }
    function terminalSelectionRangeForRow(row, rowWidth) {
        return terminalSelectionController.rangeForRow(row, rowWidth)
    }
    function viewerSelectionRangeForRow(rowData) {
        return viewerSelectionController.rangeForRow(rowData)
    }

    function rowExtent(index, rows) {
        return viewportController.rowExtent(index, rows)
    }
    function indexForExtent(extent, rows) {
        return viewportController.indexForExtent(extent, rows)
    }
    function topState() {
        return viewportController.topState()
    }
    function sendWindowRequest(extent, fraction, velocity,
                               preserveLiveAnchor) {
        return viewportController.sendWindowRequest(
                    extent, fraction, velocity, preserveLiveAnchor)
    }
    function maybeRequestWindow() {
        viewportController.maybeRequestWindow()
    }
    function applyFrameWindow() {
        viewportController.applyFrameWindow()
    }
    function scrollTerminalHistory(key) {
        viewportController.scrollTerminalHistory(key)
    }

    function handleWheel(wheel) {
        if (!handleTerminalZoomWheel(wheel))
            viewportController.handleWheel(wheel)
    }
    function handleTerminalZoomWheel(wheel) {
        if (!terminalSurface || !hostWindow.terminalActive()
                || !hostWindow.typography.zoomTerminalWheel(wheel, rowHeight))
            return false
        wheel.accepted = true
        return true
    }
    function beginMiddleAutoScroll() {
        return viewportController.beginMiddleAutoScroll()
    }
    function endMiddleAutoScroll(commitPosition) {
        return viewportController.endMiddleAutoScroll(commitPosition)
    }
    function cancelPendingWindowIntent() {
        viewportController.cancelPendingIntent()
    }

    color: terminalSurface && hostWindow.terminalPalette.enabled
           ? hostWindow.terminalPalette.colors[0] : "transparent"

    DocumentHeader {
        id: documentHeader
        hostWindow: documentRoot.hostWindow
        documentRoot: documentRoot
    }

    FontMetrics {
        id: documentFontMetrics
        font.family: hostWindow.guiMonospaceFontFamily
        font.pixelSize: documentRoot.documentFontPixelSize
    }

    // FontMetrics resolves a different native font/DPI size from QQuickText
    // on Windows (11 px vs the actual 7 px Consolas 13 advance). Measure the
    // same renderer and resolved font as the real leaves, before opening any
    // document. A long string avoids rounding one fractional glyph advance.
    Text {
        id: documentCellProbe
        objectName: "documentCellProbe"
        visible: false
        text: "M".repeat(64)
        textFormat: Text.PlainText
        font.family: hostWindow.guiMonospaceFontFamily
        font.pixelSize: documentRoot.documentFontPixelSize
        renderType: hostWindow.fontRenderType
    }

    ListView {
        id: documentList
        objectName: "documentList"
        // Never expose the previous file during a new document's first load.
        // Keep its slots untouched until the new ready window commits once.
        visible: !viewportController.usesPagedWindow
                 || (documentRoot.interactionActive
                     && documentRoot.windowInitialized
                     && documentRoot.documentKey
                        === documentRoot.appliedDocumentKey)
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: documentRoot.topInset
        anchors.bottom: parent.bottom
        anchors.bottomMargin: documentRoot.bottomInset
        clip: true
        model: viewportController.rowsModel
        interactive: documentRoot.interactionActive
                     && (!documentRoot.terminalSurface || viewportController.terminalOverflow)
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        cacheBuffer: documentRoot.rowHeight * 2

        delegate: DocumentRowDelegate {
            hostWindow: documentRoot.hostWindow
            documentRoot: documentRoot
            documentList: documentList
            viewportController: viewportController
        }

        onContentYChanged: viewportController.contentYChanged()
        onHeightChanged: viewportController.viewportHeightChanged()
        onMovementEnded: viewportController.movementEnded()
    }

    Rectangle {
        id: editorCursor
        objectName: "editorCursor"
        parent: documentList.contentItem
        property alias blinkOn: editorCursorBlinkController.blinkOn
        property alias blinkInterval: editorCursorBlinkController.interval
        readonly property bool blinkTimerRunning:
            editorCursorBlinkController.running
        readonly property bool block:
            documentRoot.cursorFrame.cursorShape === "block"
        readonly property int windowRow:
            frame.kind === "editor" || frame.kind === "terminal"
            ? documentRoot.indexForExtent(
                  Number(documentRoot.selectionCursorFrame.cursorAbsoluteRow || 0),
                                          documentRoot.displayedRows)
            : -1
        readonly property var rowDelegate:
            windowRow >= 0 ? viewportController.rowItem(windowRow) : null
        x: hostWindow.snapPx(documentRoot.textHorizontalInset + Math.max(0, Number(
                frame.kind === "terminal"
                ? documentRoot.cursorFrame.cursorX || 0
                : documentRoot.selectionCursorFrame.cursorVisualColumn || 0))
                * documentRoot.terminalCellWidth)
        y: rowDelegate !== null
           ? hostWindow.snapPx(rowDelegate.y + (block ? 1 : 2))
           : -documentRoot.rowHeight
        width: block ? documentRoot.terminalCellWidth
                     : 2
        height: documentRoot.rowHeight - (block ? 2 : 4)
        color: hostWindow.textColor
        opacity: editorPointerController.blockPreview !== null || blinkOn ? 1 : 0
        visible: (frame.kind === "editor" || frame.kind === "terminal")
                 && (!documentRoot.standaloneViewport
                     || documentRoot.cursorFrame.layoutRevision === undefined
                     || Number(documentRoot.cursorFrame.layoutRevision)
                        === documentRoot.appliedLayoutRevision)
                 && documentRoot.selectionCursorFrame.cursorVisible === true
                 && windowRow >= 0
                 && rowDelegate !== null
                 && Number(frame.kind === "terminal"
                           ? documentRoot.cursorFrame.cursorX
                           : documentRoot.selectionCursorFrame.cursorVisualColumn) >= 0
        z: 5
        transform: Translate {
            x: documentRoot.pixelOffsetX(editorCursor)
            y: documentRoot.pixelOffsetY(editorCursor)
        }

        function restartBlink() {
            editorCursorBlinkController.restart()
        }

        ActivityBoundedCursorBlink {
            id: editorCursorBlinkController
            objectName: documentRoot.surfaceObjectName
                        + "CursorBlinkController"
            active: editorCursor.visible
                    && documentRoot.inputPresentationActive
            activityRevision: hostWindow.keyboardActivityRevision
        }
    }

    Repeater {
        model: frame.kind === "editor" ? (documentRoot.cursorFrame.secondaryCarets || []).length : 0
        delegate: Rectangle {
            id: secondaryCursor
            required property int index
            readonly property var modelData: (documentRoot.cursorFrame.secondaryCarets || [])[index] || {}
            objectName: "editorSecondaryCursor-" + index
            parent: documentList.contentItem
            readonly property int windowRow: documentRoot.indexForExtent(
                Number(modelData.cursorAbsoluteRow), documentRoot.displayedRows)
            readonly property var rowDelegate: windowRow >= 0 ? viewportController.rowItem(windowRow) : null
            readonly property real column: Number(modelData.cursorAbsoluteColumn)
                - Number(documentRoot.presentationFrame.scrollLeft || 0)
            x: documentRoot.textHorizontalInset + column * documentRoot.terminalCellWidth
            y: rowDelegate !== null ? rowDelegate.y + (editorCursor.block ? 1 : 2) : 0
            width: hostWindow.snapPx(editorCursor.width)
            height: hostWindow.snapPx(editorCursor.height)
            color: editorCursor.color
            opacity: editorCursor.opacity
            visible: rowDelegate !== null && column >= 0
                && column < Number(documentRoot.presentationFrame.viewportColumns || 1000000)
                && (!documentRoot.standaloneViewport
                    || documentRoot.cursorFrame.layoutRevision === undefined
                    || Number(documentRoot.cursorFrame.layoutRevision) === documentRoot.appliedLayoutRevision)
            z: 5
            transform: Translate {
                x: documentRoot.pixelOffsetX(secondaryCursor)
                y: documentRoot.pixelOffsetY(secondaryCursor)
            }
        }
    }

    MouseArea {
        anchors.left: documentList.left
        anchors.right: documentScrollBar.visible
                       ? documentScrollBar.left : documentList.right
        anchors.top: documentList.top
        anchors.bottom: documentList.bottom
        acceptedButtons: frame.kind === "editor"
                         ? Qt.LeftButton | Qt.RightButton
                           | (documentRoot.standaloneViewport
                              && hostWindow.mouseWheelMode === "gui"
                              ? Qt.NoButton : Qt.MiddleButton)
                         : documentRoot.terminalSelectionEnabled
                           ? Qt.LeftButton
                         : documentRoot.viewerSelectionEnabled
                           ? Qt.LeftButton
                         : Qt.NoButton
        preventStealing: frame.kind === "editor"
                         || documentRoot.terminalSelectionEnabled
                         || documentRoot.viewerSelectionEnabled
        propagateComposedEvents: true
        enabled: documentRoot.inputPresentationActive
        cursorShape: frame.kind === "editor"
                     || documentRoot.terminalSelectionEnabled
                     || documentRoot.viewerSelectionEnabled
                     ? Qt.IBeamCursor : Qt.ArrowCursor
        z: 8
        property var lastDoublePress: null

        function checkDoublePressDistance(mouse) {
            if (lastDoublePress === null)
                return
            const distance = Qt.styleHints.mouseDoubleClickDistance
            if (Math.abs(mouse.x - lastDoublePress.x) > distance
                    || Math.abs(mouse.y - lastDoublePress.y) > distance)
                lastDoublePress = null
        }

        function pressDocument(mouse, doubleClick) {
            const editor = frame.kind === "editor"
            const plainLeft = mouse.button === Qt.LeftButton && mouse.modifiers === Qt.NoModifier
            const multi = plainLeft && (editor || frame.kind === "viewer")
            // Qt follows this press with its own double-click event.
            if (multi && !doubleClick && (mouse.flags & Qt.MouseEventCreatedDoubleClick) !== 0)
                return
            checkDoublePressDistance(mouse)
            const now = Date.now()
            const tripleClick = multi && !doubleClick && lastDoublePress !== null
                && lastDoublePress.documentKey === (frame.documentKey || frame.id)
                && lastDoublePress.layoutRevision === frame.layoutRevision
                && now >= lastDoublePress.time && now - lastDoublePress.time <= Qt.styleHints.mouseDoubleClickInterval
            lastDoublePress = multi && doubleClick
                ? { x: mouse.x, y: mouse.y, time: now,
                    documentKey: frame.documentKey || frame.id, layoutRevision: frame.layoutRevision }
                : null
            if (editor) {
                editorPointerController.sendMouse(mouse, "press", false, doubleClick, tripleClick)
            } else if (!doubleClick || multi) {
                viewportController.stopMotion()
                viewerSelectionController.press(mouse, tripleClick ? "line" : doubleClick ? "word" : "")
            }
        }

        onPressed: mouse => {
            hostWindow.focusTarget.forceActiveFocus()
            editorCursor.restartBlink()
            if (documentRoot.terminalSelectionEnabled) {
                documentList.cancelFlick()
                viewportController.stopMotion()
                var point = documentRoot.terminalSelectionPoint(mouse)
                documentRoot.handleTerminalSelectionPressAtWithBlock(
                            point.row, point.column,
                            point.cellColumn, Date.now(),
                            (mouse.modifiers & Qt.AltModifier) !== 0)
                documentRoot.updateTerminalSelectionPointer(mouse.x,
                                                              mouse.y)
            } else {
                if (documentRoot.viewerSelectionEnabled && (mouse.modifiers & Qt.ControlModifier) !== 0) {
                    lastDoublePress = null
                    mouse.accepted = false
                    return
                }
                pressDocument(mouse, false)
            }
            mouse.accepted = true
        }
        onPositionChanged: mouse => {
            checkDoublePressDistance(mouse)
            if (frame.kind === "editor" && mouse.buttons !== Qt.NoButton) {
                editorCursor.restartBlink()
                documentRoot.sendEditorMouse(mouse, "move", true, false)
            } else if (documentRoot.terminalSelectionDragging
                     && mouse.buttons !== Qt.NoButton) {
                editorCursor.restartBlink()
                documentRoot.updateTerminalSelectionPointer(mouse.x,
                                                              mouse.y)
                var point = documentRoot.terminalSelectionPointAtViewportEdge()
                documentRoot.extendTerminalSelectionTo(point.row,
                                                        point.column)
            } else if (documentRoot.viewerSelectionDragging
                       && mouse.buttons !== Qt.NoButton) {
                var viewerPoint = viewerSelectionController.pointAtViewportEdge(mouse.x, mouse.y)
                viewerSelectionController.extendTo(viewerPoint)
            }
        }
        onReleased: mouse => {
            checkDoublePressDistance(mouse)
            editorCursor.restartBlink()
            if (frame.kind === "editor") {
                documentRoot.sendEditorMouse(mouse, "release", false, false)
            } else if (documentRoot.terminalSelectionDragging) {
                documentRoot.updateTerminalSelectionPointer(mouse.x,
                                                              mouse.y)
                var point = documentRoot.terminalSelectionPointAtViewportEdge()
                documentRoot.extendTerminalSelectionTo(point.row,
                                                        point.column)
                documentRoot.commitTerminalSelection()
            } else if (documentRoot.viewerSelectionDragging) {
                var viewerPoint = viewerSelectionController.pointAtViewportEdge(mouse.x, mouse.y)
                viewerSelectionController.extendTo(viewerPoint)
                viewerSelectionController.commit()
            }
            mouse.accepted = true
        }
        onCanceled: {
            lastDoublePress = null
            if (frame.kind === "editor")
                documentRoot.releaseEditorMouse()
            else {
                documentRoot.terminalSelectionDragging = false
                documentRoot.stopTerminalSelectionAutoScroll()
                viewerSelectionController.cancel()
            }
        }
        onDoubleClicked: mouse => {
            editorCursor.restartBlink()
            if (frame.kind === "editor" || documentRoot.viewerSelectionEnabled)
                pressDocument(mouse, true)
            else if (documentRoot.terminalSelectionEnabled
                     && documentRoot.terminalClickCount === 1) {
                // Most Qt platforms emit onPressed for the second press;
                // this fallback covers backends that surface only the
                // composed double-click signal.
                var point = documentRoot.terminalSelectionPoint(mouse)
                documentRoot.handleTerminalSelectionPressAtWithBlock(
                            point.row, point.column,
                            point.cellColumn, Date.now(),
                            (mouse.modifiers & Qt.AltModifier) !== 0)
            }
            mouse.accepted = true
        }
        // Wheel gestures stay in the native QML scrolling pipeline for
        // both viewers and editors.  Only button/drag selection events
        // need the canonical Go editor mouse handler.
        onWheel: wheel => documentRoot.handleWheel(wheel)
    }

    TapHandler {
        parent: documentList
        enabled: documentRoot.frame.kind === "viewer"
                 && !documentRoot.viewerSelectionEnabled
                 && documentRoot.inputPresentationActive
        acceptedButtons: Qt.LeftButton
        onTapped: documentRoot.hostWindow.focusTarget.forceActiveFocus()
    }

    MouseArea {
        id: terminalMouse
        anchors.fill: documentList
        enabled: documentRoot.terminalMouseMode !== 0 && documentRoot.inputPresentationActive
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        hoverEnabled: documentRoot.terminalMouseMode === 1003
        preventStealing: true
        z: 10
        property point lastCell: Qt.point(-1, -1)
        property int heldButtons: Qt.NoButton
        property int lastModifiers: 0
        property real wheelRemainder: 0

        function gridCell(event) {
            const point = documentRoot.terminalSelectionPointAt(event.x, event.y)
            const row = point.row - Number(frame.selectionActiveStart || 0)
                                  - Number(frame.selectionActiveOffset || 0)
            return Qt.point(point.cellColumn, row)
        }
        function sendPointer(cell, phase, button, mods, direction) {
            const intent = {target: documentRoot.frame.id, action: "terminal.pointer",
                            column: cell.x, row: cell.y, phase, button, mods}
            if (phase === "wheel")
                intent.direction = direction
            hostWindow.action(intent, true)
        }
        function sendButton(event, phase) {
            const cell = gridCell(event)
            const mods = hostWindow.vtuiKeyModifiers(event.modifiers)
            const moved = phase === "move"
            if (cell.y < 0 || (moved && cell.x === lastCell.x && cell.y === lastCell.y
                               && event.buttons === heldButtons && mods === lastModifiers))
                return
            lastCell = cell
            lastModifiers = mods
            heldButtons = event.buttons
            sendPointer(cell, phase, moved ? event.buttons : event.button, mods)
        }
        onPressed: mouse => {
            if (gridCell(mouse).y < 0) { mouse.accepted = false; return }
            hostWindow.focusTarget.forceActiveFocus()
            sendButton(mouse, "press")
        }
        onReleased: mouse => {
            if (gridCell(mouse).y >= 0)
                sendButton(mouse, "release")
            else
                releaseButtons()
        }
        onPositionChanged: mouse => {
            if (documentRoot.terminalMouseMode === 1003
                    || (documentRoot.terminalMouseMode === 1002 && mouse.buttons !== Qt.NoButton))
                sendButton(mouse, "move")
        }
        function releaseButtons() {
            for (const button of [Qt.LeftButton, Qt.MiddleButton, Qt.RightButton]) {
                if ((heldButtons & button) !== 0)
                    sendPointer(lastCell, "release", button, lastModifiers)
            }
            heldButtons = Qt.NoButton
        }
        onCanceled: releaseButtons()
        onWheel: wheel => {
            if (documentRoot.handleTerminalZoomWheel(wheel)) {
                wheelRemainder = 0
                return
            }
            const cell = gridCell(wheel)
            if (cell.y < 0) { wheel.accepted = false; return }
            // Precision wheels and touchpads can split a detent over several events.
            wheelRemainder += wheel.angleDelta.y !== 0 ? wheel.angleDelta.y
                : wheel.pixelDelta.y * 120 / documentRoot.rowHeight
            const mods = hostWindow.vtuiKeyModifiers(wheel.modifiers)
            while (Math.abs(wheelRemainder) >= 120) {
                const direction = wheelRemainder > 0 ? 1 : -1
                sendPointer(cell, "wheel", Qt.NoButton, mods, direction)
                wheelRemainder -= direction * 120
            }
            wheel.accepted = true
        }
        onEnabledChanged: {
            if (enabled)
                lastCell = Qt.point(-1, -1)
            wheelRemainder = 0
        }
    }

    // The browser-style middle gesture owns a stable panel-level pointer
    // area. hoverEnabled is essential: a stationary click releases the
    // button while leaving auto-scroll armed, and later buttonless movement
    // must continue updating the shared frame-driven controller.
    MouseArea {
        id: documentMiddleButtonArea
        objectName: "documentMiddleButtonArea"
        anchors.left: documentList.left
        anchors.right: documentScrollBar.visible
                       ? documentScrollBar.left : documentList.right
        anchors.top: documentList.top
        anchors.bottom: documentList.bottom
        acceptedButtons: Qt.MiddleButton
        hoverEnabled: enabled
        preventStealing: true
        enabled: documentRoot.middleAutoScrollAllowed
        cursorShape: middleAutoScrollController.scrollingMode
                     ? Qt.SizeVerCursor
                     : frame.kind === "editor" || documentRoot.viewerSelectionEnabled ? Qt.IBeamCursor
                                                : Qt.ArrowCursor
        z: 9

        onPressed: mouse => {
            if (middleAutoScrollController.scrollingMode)
                documentRoot.endMiddleAutoScroll(true)
            else
                documentRoot.beginMiddleAutoScroll()
            mouse.accepted = true
        }
        onPositionChanged: middleAutoScrollController.updatePointerMotion()
        onReleased: mouse => {
            if (middleAutoScrollController.scrollingStarted)
                documentRoot.endMiddleAutoScroll(true)
            mouse.accepted = true
        }
        onCanceled: documentRoot.endMiddleAutoScroll(true)
    }

    // AutoScrollController also drives the gallery's middle gesture. This
    // zero-size adapter gives its reusable contentY/setScrollingMode contract
    // to ListView without duplicating its frame-rate-independent speed math.
    Item {
        id: documentAutoScrollLayout
        visible: false
        width: 0
        height: 0
        property alias contentY: documentList.contentY
        property bool scrollingMode: false
        property int scrollingDirection: 0
        readonly property var boundedLayout: ({
            get contentY() { return documentList.contentY },
            set contentY(y) { viewportController.moveTerminalMiddleScroll(y) },
            setScrollingMode(active, direction) {
                documentAutoScrollLayout.setScrollingMode(active, direction)
            }
        })

        // Keep the panel's cursor transition on the shared native path. The
        // adapter deliberately coalesces repeated frame callbacks: changing
        // the SVG cursor is a presentation transition, not per-frame work.
        function setScrollingMode(active, direction) {
            const nextMode = active === true
            const nextDirection = nextMode
                    ? Number(direction || 0) : 0
            if (scrollingMode === nextMode
                    && scrollingDirection === nextDirection)
                return
            scrollingMode = nextMode
            scrollingDirection = nextDirection

            const gallery = documentRoot.hostWindow.galleryControllerApi
            if (gallery && typeof gallery.setScrollingMouseCursor
                    === "function") {
                gallery.setScrollingMouseCursor(
                    nextMode, nextDirection,
                    Number(documentRoot.hostWindow.dpr || 1))
            }
        }

        Component.onDestruction: {
            if (scrollingMode)
                setScrollingMode(false, 0)
        }
    }

    ZG.AutoScrollController {
        id: middleAutoScrollController
        objectName: "documentMouseAutoScrollController"
        layout: documentRoot.terminalSurface ? documentAutoScrollLayout.boundedLayout
                                             : documentAutoScrollLayout
        pointerSource: documentMiddleButtonArea
        horizontal: false
        scrollExtent: documentRoot.hostWindow.height
    }

    F4ScrollBar {
        id: documentScrollBar
        objectName: "documentScrollBar"
        hostWindow: documentRoot.hostWindow
        parent: documentRoot
        anchors.top: documentList.top
        anchors.bottom: documentList.bottom
        anchors.right: documentList.right
        anchors.rightMargin: Math.max(0,
                                      documentRoot.scrollBarRightInset)
        thickness: 15
        orientation: Qt.Vertical
        policy: T.ScrollBar.AlwaysOn
        visible: documentRoot.hasWindowProtocol
                 && documentRoot.interactionActive
                 && documentRoot.contentExtentKnown
                 && (documentRoot.terminalSurface ? viewportController.terminalOverflow
                     : documentRoot.contentExtent > Math.max(0, Number(frame.viewportSpan || 0)))
        z: 10

        onPositionChanged: viewportController.scrollBarPositionChanged()
        onPressedChanged: viewportController.scrollBarPressedChanged()
    }

    DocumentTerminalSelectionController {
        id: terminalSelectionController
        hostWindow: documentRoot.hostWindow
        documentList: documentList
        fontMetrics: documentFontMetrics
        viewportController: viewportController
        frame: documentRoot.frame
        interactionActive: documentRoot.inputPresentationActive
        rowHeight: documentRoot.rowHeight
        textHorizontalInset: documentRoot.textHorizontalInset
        terminalCellWidth: documentRoot.terminalCellWidth
    }

    DocumentEditorSelectionController {
        id: editorSelectionController
        frame: documentRoot.frame
        presentationFrame: documentRoot.presentationFrame
        selectionCursorFrame: documentRoot.selectionCursorFrame
    }

    DocumentViewerSelectionController {
        id: viewerSelectionController
        hostWindow: documentRoot.hostWindow
        documentList: documentList
        viewportController: viewportController
        frame: documentRoot.presentationFrame
        textHorizontalInset: documentRoot.textHorizontalInset
        terminalCellWidth: documentRoot.terminalCellWidth
    }

    DocumentEditorPointerController {
        id: editorPointerController
        hostWindow: documentRoot.hostWindow
        documentList: documentList
        fontMetrics: documentFontMetrics
        viewportController: viewportController
        frame: documentRoot.frame
        cursorState: documentRoot.cursorFrame
        rowHeight: documentRoot.rowHeight
        textHorizontalInset: documentRoot.textHorizontalInset
        textViewportWidth: documentRoot.prospectiveViewportWidth
        documentCellWidth: documentRoot.terminalCellWidth
    }

    DocumentViewportController {
        id: viewportController
        hostWindow: documentRoot.hostWindow
        documentList: documentList
        documentScrollBar: documentScrollBar
        terminalSelectionController: terminalSelectionController
        editorPointerController: editorPointerController
        middleAutoScrollController: middleAutoScrollController
        frame: documentRoot.frame
        embedded: documentRoot.embedded
        interactionActive: documentRoot.interactionActive
        showsConsoleTopBar: documentRoot.showsConsoleTopBar
        terminalSurface: documentRoot.terminalSurface
        reportsNativeViewport: documentRoot.reportsNativeViewport
        retainNativeViewportWhenInactive: documentRoot.retainNativeViewportWhenInactive
        nativeViewportHeight: documentRoot.nativeViewportHeight
        rowHeight: documentRoot.rowHeight
        standaloneViewport: documentRoot.standaloneViewport
        quickViewText: documentRoot.quickViewText
        textViewportWidth: documentRoot.prospectiveViewportWidth
        // The docked header and footer are already outside the document.
        textViewportHeight: documentRoot.quickViewText ? documentList.height
                                                      : documentRoot.prospectiveViewportHeight
        documentCellWidth: documentRoot.terminalCellWidth
        middleAutoScrollAllowed: documentRoot.middleAutoScrollAllowed
    }

}
