pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import F4QtHost 1.0
import "ViewerKeys.js" as ViewerKeys

Rectangle {
    id: root
    objectName: "markdownSurface"
    required property ApplicationWindow hostWindow
    required property Item keyTarget
    required property var frame
    required property bool split
    property bool embedded: false
    readonly property var transport: embedded && typeof qtOfficeMedia !== "undefined" ? qtOfficeMedia : null
    property string requestId: ""
    property bool sourceReady: false
    property string failure: ""
    readonly property string sourceText: frame.markdownSource || ""
    readonly property string documentKey: frame.documentKey || frame.id || ""
    readonly property color ink: hostWindow.textColor
    readonly property color accent: hostWindow.activeBorder
    readonly property color shade: hostWindow.panelPathBg
    readonly property int baseSize: hostWindow.uiTextSize(16)
    readonly property int textSize: Math.max(10, Math.round(baseSize * zoom / 100))
    readonly property bool canNavigate: visible && !hostWindow.hasBlockingOverlay()
        && !hostWindow.queueDropdownOpen && !hostWindow.hasOperationsQueueSurface()
    readonly property int sourceLine: {
        const update = hostWindow.documentSurfaceStateOverride
        return split && update && update.state && update.state.documentKey === documentKey
            ? update.state.cursorLine : frame.cursorLine || 0
    }
    color: hostWindow.galleryPanelBackgroundColor
    property int zoom: 100
    property bool outlineOpen: !split && width >= 960 && md.headingCount > 1
    property bool finding: false
    property int activeLink: -1
    property int match: -1
    property int resultCount: 0
    property var history: []
    property string loadedKey: ""
    property bool ready: false
    property bool partial: false
    readonly property int currentHeading: {
        if (!ready || !contents.visible) return -1
        return md.headingAt(page.positionAt(0, scroller.contentY - page.y + px(12)))
    }

    function px(n) { return hostWindow.snapPx(n) }
    function scrollTo(y) {
        motion.stop()
        scroller.contentY = px(Math.max(0, Math.min(y, scroller.contentHeight - scroller.height)))
    }
    function reveal(pos, alignTop = false) {
        if (pos < 0) return
        const rect = page.positionToRectangle(pos)
        const y = rect.y + page.y
        if (alignTop || y < scroller.contentY || y + rect.height > scroller.contentY + scroller.height)
            scrollTo(y - (alignTop ? page.y : scroller.height * 0.32))
    }
    function jump(pos) {
        if (pos < 0) return
        history = history.slice(-63).concat([Math.max(0, page.positionAt(0, scroller.contentY))])
        reveal(pos, true)
    }
    function back() {
        if (history.length) {
            const pos = history[history.length - 1]
            history = history.slice(0, -1)
            reveal(pos, true)
        }
    }
    function follow(link) {
        if (link.startsWith("#"))
            jump(md.anchorPosition(link.substring(1)))
        else if (/^(https?:\/\/|mailto:)/i.test(link))
            Qt.openUrlExternally(link)
        else
            hostWindow.action({target: frame.id, action: "markdown.open", documentKey: documentKey, href: link})
    }
    function cycleLink(reverse) {
        const links = md.links
        if (!links.length) return
        const i = activeLink < 0 ? (reverse ? links.length - 1 : 0)
            : (activeLink + (reverse ? -1 : 1) + links.length) % links.length
        page.select(links[i].start, links[i].end)
        activeLink = i
        reveal(links[i].start)
    }
    function setZoom(value) {
        zoom = Math.max(60, Math.min(240, value))
    }
    function showFind(initial = "") {
        finding = true
        if (initial.length)
            query.text = initial
        query.forceActiveFocus()
        if (initial.length) query.cursorPosition = query.length
        else query.selectAll()
    }
    function closeFind() {
        finding = false
        query.text = ""
        page.deselect()
        keyTarget.forceActiveFocus()
    }
    function findAll() {
        resultCount = md.search(query.text)
        match = -1
        if (!resultCount) page.deselect()
        else step(false)
    }
    function step(reverse) {
        const n = resultCount
        if (!n) return
        match = (match + (reverse ? -1 : 1) + n) % n
        const pos = md.matchAt(match)
        page.select(pos, pos + query.length)
        reveal(pos)
    }
    function handleKey(event) {
        if (!canNavigate || (split && !query.activeFocus)) return false
        if (embedded && !ready && !partial) return false
        const k = event.key
        const ctrl = event.modifiers & Qt.ControlModifier
        const shift = !!(event.modifiers & Qt.ShiftModifier)
        const enter = k === Qt.Key_Enter || k === Qt.Key_Return
        if (event.modifiers & (Qt.AltModifier | Qt.MetaModifier)) {
            if (k === Qt.Key_Left && event.modifiers === Qt.AltModifier && history.length) {
                back()
                return true
            }
            return false
        }
        if (motion.scrollingMode && k === Qt.Key_Escape) motion.stop()
        else if (finding && k === Qt.Key_Escape) closeFind()
        else if (finding && (enter || k === Qt.Key_F3 || ViewerKeys.isKeypad5(event))) step(shift)
        else if ((ctrl && k === Qt.Key_F) || k === Qt.Key_F7) showFind()
        else if (ctrl && (k === Qt.Key_Plus || k === Qt.Key_Equal)) setZoom(zoom + 10)
        else if (ctrl && k === Qt.Key_Minus) setZoom(zoom - 10)
        else if (ctrl && k === Qt.Key_0) setZoom(100)
        else if (query.activeFocus && (k === Qt.Key_F4 || k === Qt.Key_F10)) {
            closeFind()
            return false
        }
        else if (query.activeFocus && k !== Qt.Key_PageDown && k !== Qt.Key_PageUp) return false
        else if (ctrl && k === Qt.Key_A) page.selectAll()
        else if (ctrl && (k === Qt.Key_C || k === Qt.Key_Insert)) page.copy()
        else if (k === Qt.Key_Home) scrollTo(0)
        else if (k === Qt.Key_End) scrollTo(scroller.contentHeight)
        else if (ctrl) return false
        else if (k === Qt.Key_Down || k === Qt.Key_Up) scrollTo(scroller.contentY + (k === Qt.Key_Down ? 1 : -1) * textSize * 1.4)
        else if (k === Qt.Key_PageDown || k === Qt.Key_PageUp || k === Qt.Key_Space)
            scrollTo(scroller.contentY + (k === Qt.Key_PageUp || shift ? -1 : 1) * scroller.height * 0.9)
        else if (k === Qt.Key_Tab || k === Qt.Key_Backtab) cycleLink(shift || k === Qt.Key_Backtab)
        else if (enter && md.links.length) {
            if (activeLink < 0) cycleLink(false)
            else follow(md.links[activeLink].href)
        }
        else if (k === Qt.Key_Backspace && history.length) back()
        else if (event.text && event.text.charCodeAt(0) >= 32 && k !== Qt.Key_Delete) showFind(event.text)
        else return false
        return true
    }
    function followCursor() {
        if (ready && split && !finding)
            reveal(md.positionForLine(sourceLine))
    }
    function rebuild() {
        if (!documentKey || !page.textDocument || (embedded && !sourceReady)) return
        motion.stop()
        const same = documentKey === loadedKey
        const start = same ? Math.max(0, page.positionAt(0, scroller.contentY)) : 0
        ready = partial = false
        if (!same) {
            history = []
            if (finding) closeFind()
        }
        activeLink = -1
        placement.position = start
        md.load(page.textDocument, sourceText, frame.localPath || "", page.font,
                   hostWindow.guiMonospaceFontFamily, ink, accent, shade, embedded)
    }
    function finishLayout() {
        md.layout(page.width)
        const same = documentKey === loadedKey
        loadedKey = documentKey
        ready = true
        if (!same && frame.markdownAnchor)
            placement.position = md.anchorPosition(frame.markdownAnchor)
        if (!partial || same) placement.restart()
        else if (finding) findAll()
        partial = false
    }
    function openDocument() {
        if (!embedded) {
            refresh.restart()
            return
        }
        if (transport && requestId) transport.cancel(requestId)
        requestId = ""
        md.resetPreview()
        if (finding) closeFind()
        placement.stop()
        refresh.stop()
        ready = partial = sourceReady = false
        failure = ""
        if (documentKey && transport)
            requestId = transport.officeChunk(documentKey, "markdown", 0)
    }
    Connections {
        target: root.transport
        function onOfficeReady(id, data, size) {
            if (id !== root.requestId) return
            root.requestId = ""
            const n = md.appendChunk(data, size)
            if (n < 0) root.failure = qsTr("Incomplete document response")
            else if (n < size) root.requestId = root.transport.officeChunk(root.documentKey, "markdown", n)
            else {
                root.sourceReady = true
                root.rebuild()
            }
        }
        function onRequestFailed(id, code, message) {
            if (id !== root.requestId) return
            root.requestId = ""
            root.failure = message || qsTr("Unable to display this file")
        }
    }
    Timer {
        id: placement
        interval: 0
        property int position: 0
        onTriggered: {
            root.reveal(Math.max(0, position), true)
            if (root.finding) root.findAll()
            root.followCursor()
        }
    }
    Timer {
        id: refresh
        interval: 0
        onTriggered: root.rebuild()
    }
    property bool initialized: false
    onDocumentKeyChanged: if (initialized) openDocument()
    onSourceTextChanged: refresh.restart()
    onTextSizeChanged: refresh.restart()
    onInkChanged: refresh.restart()
    onShadeChanged: refresh.restart()
    onAccentChanged: refresh.restart()
    onSourceLineChanged: followCursor()
    Component.onCompleted: {
        initialized = true
        openDocument()
    }
    Component.onDestruction: if (transport && requestId) transport.cancel(requestId)

    MarkdownDocument {
        id: md
        objectName: "markdownDocument"
        onFirstBlocksReady: {
            root.partial = true
            root.scrollTo(0)
        }
        onLoaded: root.finishLayout()
    }

    component Tool: Rectangle {
        id: button
        required property string glyph
        required property string hint
        property bool checked: false
        signal clicked()
        objectName: "markdownTool-" + glyph
        width: root.px(30)
        height: width
        y: root.px((parent.height - height) / 2)
        radius: root.px(4)
        color: pointer.pressed ? root.hostWindow.controlPressedBg
             : pointer.containsMouse || checked ? root.hostWindow.controlHoverBg : "transparent"
        opacity: enabled ? 1 : .45
        Accessible.role: Accessible.Button
        Accessible.name: hint
        Accessible.onPressAction: clicked()
        Image {
            id: icon
            objectName: button.objectName + "-icon"
            width: root.px(16)
            height: width
            x: root.px((button.width - width) / 2)
            y: root.px((button.height - height) / 2)
            source: root.hostWindow.lucideIconSource(button.glyph, 16,
                button.checked ? root.accent : root.ink)
            smooth: false
            transform: Translate {
                x: icon.ScenePixelAlignment.offset.x
                y: icon.ScenePixelAlignment.offset.y
            }
        }
        MouseArea {
            id: pointer
            anchors.fill: parent
            hoverEnabled: true
            onClicked: button.clicked()
        }
        ToolTip.visible: pointer.containsMouse
        ToolTip.delay: 550
        ToolTip.text: hint
    }

    component LabelText: Text {
        id: label
        color: root.ink
        textFormat: Text.PlainText
        font.family: root.hostWindow.uiFontFamily
        font.pixelSize: root.hostWindow.uiTextSize(13)
        renderType: Text.NativeRendering
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        transform: Translate {
            x: label.ScenePixelAlignment.offset.x
            y: label.ScenePixelAlignment.offset.y
        }
    }

    Rectangle {
        id: bar
        objectName: "markdownToolbar"
        width: root.width
        height: root.px(Math.max(38, root.hostWindow.ch * 1.25 + root.hostWindow.verticalContentSpacing
                              + root.hostWindow.pathRowExtraHeight))
        color: root.shade
        Row {
            id: leading
            x: root.px(8)
            height: parent.height
            spacing: root.px(3)
            Tool {
                glyph: "panel-left"
                hint: qsTr("Table of contents")
                checked: contents.visible
                visible: md.headingCount > 0 && root.width > root.px(320)
                onClicked: root.outlineOpen = !root.outlineOpen
            }
            Tool {
                glyph: "arrow-left"
                hint: qsTr("Back")
                visible: root.history.length > 0
                onClicked: root.back()
            }
        }
        LabelText {
            objectName: "markdownTitle"
            visible: !root.embedded
            x: leading.x + leading.width + root.px(9)
            width: Math.max(0, actions.x - x - root.px(8))
            height: parent.height
            text: root.frame.baseName || root.frame.title || ""
            font.weight: Font.DemiBold
            elide: Text.ElideMiddle
        }
        Row {
            id: actions
            x: parent.width - width - root.px(8)
            height: parent.height
            spacing: root.px(2)
            Tool {
                glyph: "copy"
                hint: qsTr("Copy selection")
                visible: page.selectionStart !== page.selectionEnd && root.width > root.px(420)
                onClicked: page.copy()
            }
            Tool {
                glyph: "search"
                hint: qsTr("Find in document") + " (Ctrl+F)"
                checked: root.finding
                onClicked: root.finding ? root.closeFind() : root.showFind()
            }
            Tool {
                glyph: "minus"
                hint: qsTr("Zoom out")
                enabled: root.zoom > 60
                onClicked: root.setZoom(root.zoom - 10)
            }
            LabelText {
                objectName: "markdownZoom"
                text: root.zoom + "%"
                horizontalAlignment: Text.AlignHCenter
                width: root.px(50)
                height: parent.height
                color: reset.containsMouse ? root.accent : root.ink
                MouseArea {
                    id: reset
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: root.setZoom(100)
                }
            }
            Tool {
                glyph: "plus"
                hint: qsTr("Zoom in")
                enabled: root.zoom < 240
                onClicked: root.setZoom(root.zoom + 10)
            }
        }
        Rectangle {
            width: parent.width
            height: root.hostWindow.separatorWidth
            y: parent.height - height
            color: root.hostWindow.separatorColor
        }
    }

    Rectangle {
        id: findBar
        objectName: "markdownFindBar"
        visible: root.finding
        y: bar.height
        width: parent.width
        height: visible ? root.px(40) : 0
        color: root.shade
        Rectangle {
            x: root.px(10)
            y: root.px(4)
            height: Math.max(0, parent.height - 2 * y)
            width: Math.max(0, findTools.x - x - root.px(8))
            color: root.hostWindow.controlBg
            border.width: root.hostWindow.separatorWidth
            border.color: query.activeFocus ? root.accent : root.hostWindow.controlBorder
            radius: root.px(4)
            TextInput {
                id: query
                objectName: "markdownSearchInput"
                readonly property bool retainsFocusOnShellRefresh: true
                x: root.px(8)
                width: Math.max(0, count.x - 2 * x)
                height: parent.height
                verticalAlignment: TextInput.AlignVCenter
                clip: true
                font: root.hostWindow.font
                renderType: Text.NativeRendering
                selectByMouse: true
                color: root.ink
                selectionColor: root.hostWindow.selectedBg
                onTextChanged: root.findAll()
                Keys.onPressed: event => {
                    if (root.handleKey(event))
                        event.accepted = true
                    else if (event.key === Qt.Key_F4 || event.key === Qt.Key_F10) {
                        const vk = event.key === Qt.Key_F4 ? 115 : 121
                        root.hostWindow.shellControllerApi.sendKey(vk, 0, true, 0)
                        root.hostWindow.shellControllerApi.sendKey(vk, 0, false, 0)
                        event.accepted = true
                    }
                }
                transform: Translate {
                    x: query.ScenePixelAlignment.offset.x
                    y: query.ScenePixelAlignment.offset.y
                }
            }
            LabelText {
                objectName: "markdownFindPlaceholder"
                x: query.x
                width: query.width
                height: parent.height
                visible: !query.length
                text: qsTr("Find in document")
                color: root.hostWindow.mutedText
            }
            LabelText {
                id: count
                objectName: "markdownMatchCount"
                x: parent.width - width - root.px(8)
                width: root.px(implicitWidth)
                height: parent.height
                color: root.hostWindow.mutedText
                text: query.length ? (root.match + 1) + " / " + root.resultCount : ""
            }
        }
        Row {
            id: findTools
            height: parent.height
            x: parent.width - width - root.px(8)
            Tool {
                glyph: "chevron-up"
                hint: qsTr("Previous match")
                enabled: root.resultCount > 0
                onClicked: root.step(true)
            }
            Tool {
                glyph: "chevron-down"
                hint: qsTr("Next match")
                enabled: root.resultCount > 0
                onClicked: root.step(false)
            }
            Tool {
                glyph: "x"
                hint: qsTr("Close search")
                onClicked: root.closeFind()
            }
        }
    }

    Rectangle {
        id: contents
        objectName: "markdownOutline"
        visible: root.outlineOpen && root.width > root.px(320) && md.headingCount > 0
        y: findBar.y + findBar.height
        height: Math.max(0, root.height - y)
        width: visible ? root.px(Math.min(280, Math.max(148, root.width * 0.236))) : 0
        color: root.hostWindow.titleBarBg
        LabelText {
            objectName: "markdownOutlineCaption"
            x: root.px(17)
            width: Math.max(0, parent.width - 2 * x)
            height: root.px(46)
            font.weight: Font.DemiBold
            text: qsTr("Contents")
            color: root.hostWindow.mutedText
        }
        ListView {
            id: sections
            objectName: "markdownSections"
            y: root.px(46)
            x: root.px(6)
            height: Math.max(0, parent.height - y)
            width: Math.max(0, parent.width - x)
            clip: true
            model: md.headings
            currentIndex: root.currentHeading
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            ScrollBar.vertical: F4ScrollBar { hostWindow: root.hostWindow; visible: size < 1 }
            delegate: Rectangle {
                id: entry
                required property var modelData
                required property int index
                width: Math.max(0, sections.width - root.px(14))
                height: root.px(Math.max(31, label.implicitHeight + 10))
                color: ListView.isCurrentItem ? root.hostWindow.selectedBg
                     : tap.containsMouse ? root.hostWindow.controlHoverBg : "transparent"
                radius: root.px(4)
                LabelText {
                    id: label
                    objectName: "markdownHeading-" + entry.index
                    x: root.px(11 + (entry.modelData.level - 1) * 12)
                    width: Math.max(0, parent.width - x - root.px(6))
                    height: parent.height
                    text: entry.modelData.title
                    font.weight: entry.modelData.level === 1 ? Font.DemiBold : Font.Normal
                }
                MouseArea {
                    id: tap
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: root.jump(entry.modelData.position)
                    ToolTip.visible: containsMouse && label.truncated
                    ToolTip.text: label.text
                    ToolTip.delay: 450
                }
            }
        }
    }

    LabelText {
        objectName: "markdownStatus"
        anchors.fill: parent
        horizontalAlignment: Text.AlignHCenter
        visible: root.embedded && !root.ready && !root.partial
        text: root.failure || qsTr("Opening document…")
    }
    Flickable {
        id: scroller
        visible: !root.embedded || root.ready || root.partial
        objectName: "markdownScroll"
        x: contents.width
        y: contents.y
        width: Math.max(0, root.width - x)
        height: contents.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        contentWidth: Math.max(width, page.x + page.contentWidth + root.px(18))
        contentHeight: Math.max(height, root.px(page.contentHeight + page.y * 2))
        flickableDirection: Flickable.AutoFlickIfNeeded
        acceptedButtons: Qt.NoButton
        ScrollBar.vertical: F4ScrollBar { hostWindow: root.hostWindow; visible: size < 1 }
        ScrollBar.horizontal: F4ScrollBar { hostWindow: root.hostWindow; visible: size < 1 }
        MarkdownTextEdit {
            id: page
            objectName: "markdownText"
            x: root.px((scroller.width - width) / 2)
            y: root.px(24)
            width: root.px(Math.max(1, Math.min(54 * root.textSize, scroller.width - 48)))
            height: root.px(contentHeight)
            readOnly: true
            selectByMouse: true
            activeFocusOnPress: false
            persistentSelection: true
            textFormat: TextEdit.RichText
            wrapMode: TextEdit.Wrap
            renderType: Text.NativeRendering
            color: root.ink
            selectionColor: root.hostWindow.selectedBg
            selectedTextColor: root.ink
            font.family: root.hostWindow.uiFontFamily
            font.pixelSize: root.textSize
            onLinkActivated: link => root.follow(link)
            onWidthChanged: if (root.ready) md.layout(width)
            onSelectionStartChanged: root.activeLink = -1
            transform: Translate {
                x: page.ScenePixelAlignment.offset.x
                y: page.ScenePixelAlignment.offset.y
            }
            HoverHandler {
                cursorShape: page.hoveredLink ? Qt.PointingHandCursor : Qt.IBeamCursor
            }
            TapHandler {
                onTapped: point => {
                    if (!root.split || page.linkAt(point.position.x, point.position.y)) return
                    const pos = page.positionAt(point.position.x, point.position.y)
                    if (pos >= 0)
                        root.hostWindow.action({target: root.frame.id, action: "markdown.line",
                                                line: md.sourceLineAt(pos)})
                }
            }
        }
    }
    MarkdownScrollInput {
        id: motion
        y: scroller.y
        width: root.width
        height: scroller.height
        documentView: scroller
        outlineView: sections
        outlineWidth: contents.width
        hostWindow: root.hostWindow
        zoom: root.zoom
        enabled: root.canNavigate
        onZoomRequested: value => root.setZoom(value)
    }
    Rectangle {
        visible: root.split || contents.visible
        x: contents.width
        y: root.split ? 0 : contents.y
        height: root.height - y
        width: root.hostWindow.separatorWidth
        color: root.hostWindow.separatorColor
    }
}
