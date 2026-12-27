pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import F4QtHost 1.0

Rectangle {
    id: root
    objectName: "officeSurface"
    required property ApplicationWindow hostWindow
    required property Item keyTarget
    required property var frame
    property bool embedded: false
    property var transport: typeof qtOfficeMedia === "undefined" ? null : qtOfficeMedia
    readonly property string resource: frame.documentKey || ""
    property bool workbook: false
    property bool delimited: false
    property int separatorIndex: 0
    readonly property bool canNavigate: visible && !hostWindow.hasBlockingOverlay()
        && !hostWindow.queueDropdownOpen && !hostWindow.hasOperationsQueueSurface()
    property bool grid: false
    property int sheet: 0
    property int page: 0
    property int pages: 0
    property string requestId: ""
    property string operation: ""
    property string failure: ""
    property string partial: ""
    property bool busy: false
    property bool hasContent: false
    property bool startAtBottom: false
    property bool finding: false
    property bool found: true
    property bool initialized: false
    property var names: []
    readonly property int sequence: frame.officeSequence || 0
    onSequenceChanged: {
        if (!initialized || !sequence) return
        switch (frame.officeCommand) {
        case "Viewer.Search": openSearch(); break
        case "Viewer.SearchNext": if (finding) search(false); else openSearch(); break
        case "Viewer.SearchPrevious": if (finding) search(true); else openSearch(); break
        case "Viewer.OfficeZoomIn": canvas.zoom += 10; break
        case "Viewer.OfficeZoomOut": canvas.zoom -= 10; break
        case "Viewer.OfficeZoomReset": canvas.resetZoom(); break
        case "Viewer.OfficeCopy": canvas.copy(); break
        case "Viewer.OfficePrevious": step(-1); break
        case "Viewer.OfficeNext": step(1); break
        case "Viewer.OfficeNavigate": if (grid) canvas.navigate(-16384, -1048576, false); else canvas.scrollTo(0, 0); break
        }
    }
    color: Qt.tint(hostWindow.windowBackgroundColor, hostWindow.galleryPanelBackgroundColor)
    function px(n) { return hostWindow.snapPx(n) }
    function cancel() {
        if (transport && requestId.length) transport.cancel(requestId)
        requestId = ""
    }
    function request(op, offset) {
        operation = op
        if (transport && resource.length)
            requestId = transport.officeChunk(resource, op, offset)
    }
    function showIndex(index, bottom = false) {
        if (index < 0 || (grid && names.length && index >= names.length)
                || (!grid && pages && index >= pages)) return
        closeSearch()
        cancel()
        failure = ""
        partial = ""
        if (!motion.scrollingMode) motion.stop()
        startAtBottom = bottom
        canvas.discardPending()
        if (grid) sheet = index
        else page = index
        busy = !!transport
        operation = (grid ? "sheet" : canvas.pageFormat) + ":" + index
        if (delimited && separatorIndex)
            operation += ":" + separator.keys[separatorIndex]
        if (!grid && canvas.displayCachedPage(index)) return
        request(operation, 0)
    }
    function open() {
        // Drop the previous page before grid and toolbar geometry changes.
        // Otherwise a file switch can fit and rasterize the outgoing page.
        cancel()
        hasContent = false
        canvas.clear()
        names = []
        if (!resource.length) {
            busy = false
            choices.control = null
            closeSearch()
            return
        }
        const name = frame.baseName || frame.path || ""
        workbook = /\.xlsx?$/i.test(name)
        delimited = /\.(csv|tsv|tab)$/i.test(name)
        grid = workbook || delimited
        separatorIndex = 0
        sheet = page = pages = 0
        showIndex(0)
    }
    function fail(message) {
        busy = false
        if (operation.startsWith("more:") && canvas.moreRows) {
            partial = qsTr("Showing only the first %1 rows. %2").arg(canvas.moreRows).arg(message)
            return
        }
        failure = message || qsTr("Unable to display this file")
    }
    function step(n) {
        const i = grid ? sheet : page
        if (n > 0 && i + 1 >= (grid ? names.length : pages)) return
        showIndex(i + n)
    }
    function openSearch() {
        if (!canvas.searchable) return
        finding = true
        query.forceActiveFocus()
        query.selectAll()
    }
    function closeSearch() {
        if (!finding) return
        finding = false
        query.text = ""
        canvas.find("", false)
        keyTarget.forceActiveFocus()
    }
    function search(previous) {
        found = canvas.find(query.text, previous) || !query.length
    }
    function handleKey(event) {
        if (!canNavigate) return false
        const key = event.key
        const ctrl = !!(event.modifiers & Qt.ControlModifier)
        const shift = !!(event.modifiers & Qt.ShiftModifier)
        if (event.modifiers & (Qt.MetaModifier | Qt.AltModifier)) return false
        if (ctrl && key === Qt.Key_F) openSearch()
        else if (embedded && key === Qt.Key_F7) {
            if (finding) search(shift)
            else openSearch()
        }
        else if (ctrl && (key === Qt.Key_C || key === Qt.Key_Insert)) canvas.copy()
        else if (ctrl && (key === Qt.Key_Equal || key === Qt.Key_Plus)) canvas.zoom += 10
        else if (ctrl && key === Qt.Key_Minus) canvas.zoom -= 10
        else if (ctrl && key === Qt.Key_0) canvas.resetZoom()
        else if (key === Qt.Key_PageUp || key === Qt.Key_PageDown) {
            // The core handles workspace navigation for both F3 and Quick View.
            if (ctrl && !shift && hostWindow.workspaceBar.panelTabs.length > 1) return false
            const delta = key === Qt.Key_PageDown ? 1 : -1
            if (grid && !ctrl) canvas.navigate(0, delta * Math.max(1, Math.floor(canvas.height / (27 * canvas.zoom / 100)) - 1), shift)
            else step(delta)
        } else if (key === Qt.Key_Home || key === Qt.Key_End) {
            const last = key === Qt.Key_End
            if (grid) canvas.navigate(last ? 16384 : -16384, ctrl ? (last ? 1048576 : -1048576) : 0, shift)
            else if (ctrl) showIndex(last ? pages - 1 : 0)
            else canvas.scrollTo(0, last ? 1 : 0)
        } else if (key === Qt.Key_Up || key === Qt.Key_Down || key === Qt.Key_Left || key === Qt.Key_Right) {
            const x = key === Qt.Key_Left ? -1 : key === Qt.Key_Right ? 1 : 0
            const y = key === Qt.Key_Up ? -1 : key === Qt.Key_Down ? 1 : 0
            if (grid) canvas.navigate(x, y, shift)
            else if (!canvas.scrollBy(x * 56, y * 56)) step(x + y)
        } else return false
        return true
    }

    onResourceChanged: if (initialized) open()
    Component.onCompleted: {
        initialized = true
        open()
    }
    Component.onDestruction: {
        if (transport && requestId.length) transport.cancel(requestId)
    }

    Connections {
        target: root.transport
        function onOfficeReady(id, data, size) {
            if (id !== root.requestId) return
            root.requestId = ""
            if (root.operation === "count") {
                root.pages = canvas.pageCount(data)
                return
            }
            const n = canvas.appendChunk(data, size)
            if (n < 0) root.fail(qsTr("Incomplete document response"))
            else if (n < size) root.request(root.operation, n)
            else canvas.display(root.operation.split(":")[0], root.grid ? -1 : root.page)
        }
        function onRequestFailed(id, code, message) {
            if (id !== root.requestId) return
            root.requestId = ""
            if (root.operation !== "count") root.fail(message)
        }
    }

    component Caption: Text {
        id: caption
        color: root.hostWindow.textColor
        font.family: root.hostWindow.uiFontFamily
        font.pixelSize: root.hostWindow.uiTextSize(13)
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
        renderType: Text.NativeRendering
        elide: Text.ElideRight
        transform: Translate {
            x: caption.ScenePixelAlignment.offset.x
            y: caption.ScenePixelAlignment.offset.y
        }
    }
    component Tool: Rectangle {
        id: tool
        property string title: ""
        property string glyph: ""
        required property string hint
        property bool selected: false
        signal clicked()
        width: root.px(glyph ? 30 : Math.max(54, Math.min(180, titleLabel.implicitWidth + 18)))
        height: root.px(30)
        y: root.px((parent.height - height) / 2)
        radius: root.px(4)
        color: pointer.pressed ? root.hostWindow.controlPressedBg
             : selected || pointer.containsMouse ? root.hostWindow.controlHoverBg : "transparent"
        opacity: enabled ? 1 : 0.45
        Accessible.role: Accessible.Button
        Accessible.name: hint
        Accessible.onPressAction: clicked()
        Image {
            id: icon
            objectName: tool.objectName + "Icon"
            visible: !!tool.glyph
            width: root.px(16)
            height: width
            x: root.px((tool.width - width) / 2)
            y: root.px((tool.height - height) / 2)
            smooth: false
            source: tool.glyph ? root.hostWindow.lucideIconSource(tool.glyph, 16, root.hostWindow.textColor) : ""
            transform: Translate {
                x: icon.ScenePixelAlignment.offset.x
                y: icon.ScenePixelAlignment.offset.y
            }
        }
        Caption {
            id: titleLabel
            visible: !tool.glyph
            objectName: tool.objectName + "Label"
            anchors.fill: parent
            horizontalAlignment: Text.AlignHCenter
            text: tool.title
            color: tool.selected ? root.hostWindow.activeBorder : root.hostWindow.textColor
        }
        MouseArea {
            id: pointer
            anchors.fill: parent
            hoverEnabled: true
            onClicked: tool.clicked()
        }
        ToolTip.visible: pointer.containsMouse
        ToolTip.delay: 600
        ToolTip.text: hint
    }
    Rectangle {
        id: bar
        readonly property bool compact: root.embedded && width < root.px(370)
        width: root.px(parent.width)
        height: root.px(40)
        color: root.hostWindow.panelPathBg
        clip: true
        Row {
            id: nav
            visible: !root.delimited
            x: root.px(6)
            height: parent.height
            spacing: root.px(2)
            Tool {
                objectName: "officeMode"
                visible: root.workbook
                glyph: root.grid ? "file-text" : "grid-3x3"
                hint: root.grid ? qsTr("Print layout with drawings and charts") : qsTr("Browse cells")
                onClicked: {
                    root.hasContent = false
                    root.grid = !root.grid
                    root.showIndex(root.grid ? root.sheet : root.page)
                }
            }
            Tool {
                objectName: "officePrevious"
                glyph: "chevron-left"
                hint: root.grid ? qsTr("Previous sheet") : qsTr("Previous page")
                enabled: (root.grid ? root.sheet : root.page) > 0
                onClicked: root.step(-1)
            }
            Caption {
                objectName: "officePosition"
                visible: !root.embedded || root.width >= root.px(210)
                height: parent.height
                width: root.px(bar.compact ? 56 : 84)
                horizontalAlignment: Text.AlignHCenter
                text: root.grid ? (root.sheet + 1) + " / " + (root.names.length || "…")
                                : (root.page + 1) + " / " + (root.pages || "…")
            }
            Tool {
                objectName: "officeNext"
                glyph: "chevron-right"
                hint: root.grid ? qsTr("Next sheet") : qsTr("Next page")
                enabled: root.grid ? root.sheet + 1 < root.names.length : root.page + 1 < root.pages
                onClicked: root.step(1)
            }
        }
        Caption {
            objectName: "officeTitle"
            visible: !root.embedded
            x: root.delimited ? root.px(12) : nav.x + nav.width + root.px(12)
            height: parent.height
            width: Math.max(0, commands.x - x - root.px(12))
            text: root.frame.baseName || root.frame.title || ""
            font.weight: Font.DemiBold
        }
        Row {
            id: commands
            x: Math.max(nav.visible ? nav.x + nav.width : 0, parent.width - width - root.px(6))
            height: parent.height
            spacing: root.px(2)
            F4ComboBox {
                id: separator
                objectName: "officeSeparator"
                hostWindow: root.hostWindow
                visible: root.delimited
                y: root.px((parent.height - height) / 2)
                height: root.px(30)
                width: root.px(bar.compact ? 108 : 138)
                Accessible.name: qsTr("Field separator")
                readonly property var keys: ["", "comma", "semicolon", "tab", "pipe"]
                model: [qsTr("Auto"), qsTr("Comma (,)"), qsTr("Semicolon (;)"), qsTr("Tab"), qsTr("Pipe (|)")]
                currentIndex: root.separatorIndex
                displayText: !currentIndex && canvas.separator.length
                    ? qsTr("Auto (%1)").arg(canvas.separator === "\t" ? qsTr("Tab") : canvas.separator)
                    : currentText
                externallyOwnedPopup: true
                popup: null
                onExternalPopupRequested: choices.openFor(separator)
                onActiveFocusChanged: if (activeFocus) root.keyTarget.forceActiveFocus()
                onActivated: index => {
                    if (index === root.separatorIndex) return
                    root.separatorIndex = index
                    root.hasContent = false
                    root.showIndex(0)
                }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: Accessible.name
            }
            Tool {
                objectName: "officeSearch"
                glyph: "search"
                hint: root.grid ? qsTr("Find in sheet") : qsTr("Find on page")
                enabled: canvas.searchable
                onClicked: root.openSearch()
            }
            Tool {
                objectName: "officeCopy"
                glyph: "copy"
                hint: qsTr("Copy selection or page text")
                visible: root.width > root.px(580)
                enabled: canvas.searchable
                onClicked: canvas.copy()
            }
            Tool {
                objectName: "officeMinus"
                visible: !bar.compact
                glyph: "minus"
                hint: qsTr("Zoom out")
                onClicked: canvas.zoom -= 10
            }
            Tool {
                objectName: "officeReset"
                visible: !root.embedded || root.width >= root.px(260)
                title: canvas.zoom + "%"
                hint: root.grid ? qsTr("Reset zoom") : qsTr("Fit page")
                onClicked: canvas.resetZoom()
            }
            Tool {
                objectName: "officePlus"
                visible: !bar.compact
                glyph: "plus"
                hint: qsTr("Zoom in")
                onClicked: canvas.zoom += 10
            }
        }
    }
    Item {
        id: info
        y: bar.height
        width: root.px(parent.width)
        height: root.grid || root.finding ? root.px(34) : 0
        clip: true
        Caption {
            objectName: "officeCellInfo"
            x: root.px(12)
            height: parent.height
            width: parent.width - 2*x
            text: root.partial || (canvas.cellInfo.replace(/\r\n?|\n/g, " ↵ ") + (canvas.moreRows
                ? qsTr("    ·    Loading… %1 rows").arg(canvas.moreRows) : ""))
            visible: !root.finding && root.grid
        }
        Row {
            x: root.px(10)
            height: parent.height
            visible: root.finding
            spacing: root.px(4)
            TextInput {
                id: query
                objectName: "officeFindInput"
                readonly property bool retainsFocusOnShellRefresh: true
                width: root.px(Math.max(40, Math.min(320, root.width - 240)))
                height: parent.height
                verticalAlignment: TextInput.AlignVCenter
                font.family: root.hostWindow.uiFontFamily
                font.pixelSize: root.hostWindow.uiTextSize(14)
                renderType: TextInput.NativeRendering
                color: root.hostWindow.textColor
                selectionColor: root.hostWindow.selectedBg
                selectedTextColor: root.hostWindow.textColor
                clip: true
                selectByMouse: true
                transform: Translate {
                    x: query.ScenePixelAlignment.offset.x
                    y: query.ScenePixelAlignment.offset.y
                }
                onTextEdited: root.search(false)
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Escape) root.closeSearch()
                    else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        root.search(!!(event.modifiers & Qt.ShiftModifier))
                    else return
                    event.accepted = true
                }
            }
            Caption {
                objectName: "officeFindStatus"
                visible: root.width > root.px(310)
                height: parent.height
                width: root.px(100)
                text: !root.found ? qsTr("No matches") : root.grid ? qsTr("In sheet") : qsTr("On page")
            }
            Tool {
                objectName: "officeFindPrevious"
                glyph: "chevron-up"
                hint: qsTr("Previous match")
                onClicked: root.search(true)
            }
            Tool {
                objectName: "officeFindNext"
                glyph: "chevron-down"
                hint: qsTr("Next match")
                onClicked: root.search(false)
            }
            Tool {
                objectName: "officeFindClose"
                glyph: "x"
                hint: qsTr("Close search")
                onClicked: root.closeSearch()
            }
        }
    }
    OfficeCanvas {
        id: canvas
        objectName: "officeCanvas"
        asynchronousPages: root.embedded
        // Resolve translucent theme layers against the same panel as the toolbar.
        sheetBackground: root.color
        sheetText: root.hostWindow.textColor
        sheetHeader: Qt.tint(root.color, root.hostWindow.panelPathBg)
        sheetLine: Qt.tint(root.color, root.hostWindow.separatorColor)
        sheetSelection: Qt.tint(root.color, root.hostWindow.panelSelectionBg)
        sheetActiveHeader: Qt.tint(root.color, root.hostWindow.selectedBg)
        sheetAccent: root.hostWindow.activeBorder
        // The sheet painter already positions strokes and glyphs in device pixels.
        smooth: !root.grid
        y: info.y + info.height
        width: root.px(parent.width)
        height: Math.max(0, root.px(parent.height - y - tabs.height))
        visible: root.hasContent && !root.failure.length
        onViewportChanged: if (root.initialized) viewport.syncFromCanvas()
        transform: Translate {
            x: canvas.ScenePixelAlignment.offset.x
            y: canvas.ScenePixelAlignment.offset.y
        }
        onLoaded: ok => {
            if (!ok) {
                root.fail(qsTr("Cannot display this page or sheet"))
                return
            }
            root.hasContent = true
            root.busy = false
            if (root.startAtBottom) {
                root.startAtBottom = false
                canvas.scrollTo(0, 1)
            }
            if (root.grid) {
                if (root.operation.startsWith("sheet:")) root.names = sheets
                if (moreRows) root.request("more:" + moreRows, 0)
                else if (root.finding && !root.found) root.search(false)
            }
            else if (!root.pages) root.request("count", 0)
        }
    }
    // The grid has frozen bands, so OfficeCanvas owns its physical scroll
    // offset. A shared Flickable drives the same gestures and bars as Markdown.
    Flickable {
        id: viewport
        objectName: "officeScroll"
        anchors.fill: canvas
        visible: canvas.visible
        interactive: false
        boundsBehavior: Flickable.StopAtBounds
        property bool syncing: false
        function syncFromCanvas() {
            if (syncing) return
            syncing = true
            contentWidth = canvas.width / Math.max(1e-9, canvas.xSpan)
            contentHeight = canvas.height / Math.max(1e-9, canvas.ySpan)
            contentX = root.px(canvas.xPosition * contentWidth)
            contentY = root.px(canvas.yPosition * contentHeight)
            syncing = false
        }
        function applyOffset() {
            if (syncing || !contentWidth || !contentHeight) return
            syncing = true
            canvas.scrollTo(contentX / contentWidth, contentY / contentHeight)
            syncing = false
        }
        onContentXChanged: applyOffset()
        onContentYChanged: applyOffset()
        ScrollBar.vertical: F4ScrollBar {
            objectName: "officeVerticalScrollBar"
            hostWindow: root.hostWindow
            visible: size < 1
        }
        ScrollBar.horizontal: F4ScrollBar {
            objectName: "officeHorizontalScrollBar"
            hostWindow: root.hostWindow
            visible: size < 1
        }
    }
    Timer { id: turnDelay; interval: 170 }
    MarkdownScrollInput {
        id: motion
        objectName: "officeScrollInput"
        motionName: "officeWheelMotion"
        anchors.fill: canvas
        enabled: canvas.visible && root.canNavigate
        hostWindow: root.hostWindow
        documentView: viewport
        zoom: canvas.zoom
        paginated: !root.grid && root.pages > 1
        onZoomRequested: value => canvas.zoom = value
        onPageRequested: direction => {
            if (root.busy || turnDelay.running) return
            const next = root.page + direction
            if (next < 0 || next >= root.pages) return
            turnDelay.restart()
            root.showIndex(next, direction < 0)
        }
    }
    Caption {
        objectName: "officeStatus"
        x: root.px(20)
        y: canvas.y
        width: root.px(parent.width - 40)
        height: canvas.height
        visible: !canvas.visible
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: root.failure.length ? root.failure + "\n" + (root.delimited
            ? qsTr("Try a different field separator or press F4 for hex view.")
            : root.grid ? qsTr("Try Pages for the print layout, or F4 for hex view.") : qsTr("Press F4 for hex view."))
            : qsTr("Opening document…")
    }
    Flickable {
        id: tabs
        visible: root.workbook && root.grid && root.names.length > 0
        height: visible ? root.px(36) : 0
        width: parent.width
        y: parent.height - height
        clip: true
        pixelAligned: true
        boundsBehavior: Flickable.StopAtBounds
        contentWidth: sheetRow.width + root.px(16)
        contentHeight: height
        Row {
            id: sheetRow
            x: root.px(8)
            height: tabs.height
            spacing: root.px(3)
            Repeater {
                model: root.workbook ? root.names : []
                Tool {
                    required property int index
                    required property string modelData
                    objectName: "officeTab-" + index
                    title: modelData
                    hint: modelData
                    selected: root.sheet === index
                    onSelectedChanged: if (selected) Qt.callLater(reveal)
                    Component.onCompleted: if (selected) Qt.callLater(reveal)
                    function reveal() {
                        tabs.contentX = root.px(Math.max(0, Math.min(x, Math.max(tabs.contentWidth - tabs.width, 0))))
                    }
                    onClicked: root.showIndex(index)
                }
            }
        }
        onMovementEnded: contentX = root.px(contentX)
    }
    LocalComboDropdown {
        id: choices
        hostWindow: root.hostWindow
        parent: root.hostWindow.contentItem
        z: 100
    }
}
