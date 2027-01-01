pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Item {
    id: tree
    required property ApplicationWindow hostWindow
    required property var panel
    readonly property string treeId: panel.id || ""
    readonly property int side: panel.side ?? 0
    readonly property var rows: panel.rows || []
    readonly property int cursor: panel.cursor ?? -1
    readonly property string cursorPath: panel.rows?.[panel.cursor]?.path || ""
    readonly property real gap: hostWindow.snapPx(6)
    readonly property real iconSize: hostWindow.snapPx(16)
    readonly property real rowHeight: hostWindow.snapPx(Math.max(24, hostWindow.uiTextSize(13) + 10))
    readonly property int branchDuration: 160

    x: hostWindow.nativePanelX(side)
    y: hostWindow.menuBarHeight
    width: hostWindow.nativePanelWidth(side)
    height: hostWindow.nativePanelHeight(side, y)
    clip: true

    function choose(path, toggle) {
        hostWindow.action({action: toggle ? "tree.toggle" : "tree.select",
                           target: hostWindow.shellFrame().id, treeId, side, path}, toggle)
    }

    // An expansion splices one contiguous run after its parent. Keep the
    // delegates on both sides alive, including the one under the pointer.
    ListModel {
        id: branches
        property var previous: []
        property Item closingRow: null
        property real openingFrom: 0

        function updateRow(oldIndex, newIndex) {
            const old = previous[oldIndex]
            const next = tree.rows[newIndex]
            if (old.expanded !== next.expanded || old.expandable !== next.expandable
                    || old.name !== next.name || old.depth !== next.depth)
                set(oldIndex, next)
        }

        function reconcile() {
            if (previous === tree.rows)
                return
            let first = 0
            let oldEnd = previous.length
            let newEnd = tree.rows.length
            while (first < oldEnd && first < newEnd && previous[first].path === tree.rows[first].path) {
                updateRow(first, first)
                ++first
            }
            while (oldEnd > first && newEnd > first
                    && previous[oldEnd - 1].path === tree.rows[newEnd - 1].path)
                updateRow(--oldEnd, --newEnd)
            if (oldEnd > first) {
                closingRow = list.itemAtIndex(first)
                remove(first, oldEnd - first)
            }
            if (newEnd > first) {
                // Reopening during removal creates fresh delegates. Sample the
                // outgoing branch before insert() discards its moving clip.
                openingFrom = closingRow && closingRow.path === tree.rows[first].path
                              ? closingRow.reveal : 0
                closingRow = null
                insert(first, tree.rows.slice(first, newEnd))
            }
            previous = tree.rows
        }
    }

    onRowsChanged: if (branches) branches.reconcile()
    // Inserting rows above the selection changes its index but not its path.
    onCursorPathChanged: Qt.callLater(list.revealCursor)
    onTreeIdChanged: {
        // A tab switch can reuse the same Loader and visible row range.
        if (viewportTimer && treeId) {
            viewportTimer.start()
            Qt.callLater(list.revealCursor)
        }
    }
    Component.onCompleted: {
        branches.reconcile()
        Qt.callLater(list.revealCursor)
        viewportTimer.start()
    }

    Timer {
        id: viewportTimer
        interval: 35
        onTriggered: {
            if (tree.visible && tree.treeId && list.height > 0)
                tree.hostWindow.action({action: "tree.viewport", target: tree.hostWindow.shellFrame().id,
                                        treeId: tree.treeId, side: tree.side,
                                        first: list.firstRow, count: list.pageSize}, true)
        }
    }

    component Caption: Text {
        id: caption
        color: tree.hostWindow.textColor
        font.pixelSize: tree.hostWindow.uiTextSize(13)
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        y: tree.hostWindow.centerPx(parent.height, height)
        transform: Translate {
            x: tree.hostWindow.dialogPixelOffsetX(caption, tree.hostWindow.contentItem)
            y: tree.hostWindow.dialogPixelOffsetY(caption, tree.hostWindow.contentItem)
        }
    }

    Rectangle {
        id: header
        objectName: "treeHeader-" + tree.side
        width: tree.width
        height: tree.hostWindow.panelPathRowHeight
        color: tree.hostWindow.titleBarBg

        // Match FilePanelChrome's translucent path tint over the title bar.
        Rectangle {
            objectName: "treeHeaderBackground-" + tree.side
            anchors.fill: parent
            color: tree.hostWindow.panelPathBg
        }

        Rectangle {
            objectName: "treeHeaderSeparator-" + tree.side
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: tree.hostWindow.separatorWidth
            color: tree.hostWindow.separatorColor
        }

        Caption {
            id: title
            objectName: "treeTitle-" + tree.side
            x: tree.gap * 2
            width: tree.hostWindow.snapPx(Math.min(implicitWidth + 1, parent.width / 3))
            text: tree.panel.title || ""
            font.bold: true
        }
        Caption {
            objectName: "treePath-" + tree.side
            x: tree.hostWindow.snapPx(title.x + title.width + tree.gap * 2)
            width: Math.max(0, parent.width - x - tree.gap * 2)
            text: tree.cursorPath
            color: tree.hostWindow.mutedText
        }
    }

    ListView {
        id: list
        objectName: "treeRows-" + tree.side
        y: header.height
        width: tree.width
        height: Math.max(0, tree.height - y)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: branches
        currentIndex: -1
        keyNavigationEnabled: false
        readonly property int firstRow: Math.max(0, Math.floor((contentY - originY) / tree.rowHeight) - 5)
        readonly property int pageSize: Math.ceil(height / tree.rowHeight) + 11
        onFirstRowChanged: viewportTimer.start()
        onPageSizeChanged: viewportTimer.start()
        onVisibleChanged: if (visible) viewportTimer.start()
        onMovementEnded: contentY = tree.hostWindow.snapPx(contentY)

        function revealCursor() {
            if (tree.cursor < 0 || tree.cursor >= count)
                return
            const top = originY + tree.cursor * tree.rowHeight
            if (top < contentY || top + tree.rowHeight > contentY + height)
                positionViewAtIndex(tree.cursor, ListView.Contain)
        }

        // Clip the whole branch at the moving sibling's edge. Qt reports
        // removed rows in reverse order, so use the smaller endpoint.
        component BranchSlide: Transition {
            id: slide
            required property bool opening
            readonly property int count: ViewTransition.targetIndexes.length
            readonly property int offset: count ? ViewTransition.index
                - Math.min(ViewTransition.targetIndexes[0], ViewTransition.targetIndexes[count - 1]) : 0
            SequentialAnimation {
                PropertyAction { property: "branchSize"; value: slide.count }
                PropertyAction { property: "branchOffset"; value: slide.offset }
                NumberAnimation {
                    property: "reveal"
                    from: slide.opening ? branches.openingFrom : slide.ViewTransition.item?.reveal ?? 1
                    to: slide.opening ? 1 : 0
                    duration: tree.branchDuration
                    easing.type: Easing.InOutCubic
                }
            }
        }
        add: BranchSlide { opening: true }
        remove: BranchSlide { opening: false }
        displaced: Transition {
            NumberAnimation { property: "y"; duration: tree.branchDuration; easing.type: Easing.InOutCubic }
        }
        ScrollBar.vertical: F4ScrollBar {
            id: bar
            hostWindow: tree.hostWindow
            objectName: "treeScrollBar-" + tree.side
        }

        delegate: Item {
            id: row
            required property int index
            required property string path
            required property string name
            required property int depth
            required property bool expanded
            required property bool expandable
            readonly property string suffix: tree.side + "-" + index
            readonly property real indent: Math.min(depth * tree.iconSize,
                                                     tree.hostWindow.snapPx(width / 2))
            property int branchSize: 1
            property int branchOffset: 0
            property real reveal: 1
            objectName: "treeRow-" + suffix
            x: tree.gap
            width: Math.max(0, list.width - bar.width - tree.gap * 2)
            height: tree.rowHeight

            Rectangle {
                id: surface
                readonly property bool arrowHovered: mouse.containsMouse && mouse.onArrow(mouse.mouseX)
                width: row.width
                height: row.height * Math.max(0, Math.min(1, row.reveal * row.branchSize - row.branchOffset))
                clip: height < row.height
                radius: tree.hostWindow.snapPx(4)
                color: tree.cursor === row.index
                       ? (tree.panel.active ? tree.hostWindow.panelSelectionBg : tree.hostWindow.controlHoverBg)
                       : mouse.containsMouse ? tree.hostWindow.galleryItemHoverColor : "transparent"

                HostPixelAlignedImage {
                    id: arrow
                    hostWindow: tree.hostWindow
                    objectName: "treeArrow-" + row.suffix
                    x: row.indent + tree.gap
                    y: tree.hostWindow.centerPx(row.height, height)
                    width: tree.iconSize
                    height: width
                    visible: row.expandable
                    // Use the correctly oriented raster at both resting positions.
                    property real angle: row.expanded ? 90 : 0
                    Behavior on angle {
                        NumberAnimation { duration: tree.branchDuration; easing.type: Easing.OutCubic }
                    }
                    rotation: angle - (row.expanded ? 90 : 0)
                    source: visible ? tree.hostWindow.lucideIconSource(
                                          row.expanded ? "chevron-down" : "chevron-right",
                                          16, surface.arrowHovered ? tree.hostWindow.textColor : tree.hostWindow.mutedText) : ""
                }
                HostPixelAlignedImage {
                    id: folder
                    hostWindow: tree.hostWindow
                    objectName: "treeFolder-" + row.suffix
                    x: arrow.x + arrow.width + tree.gap
                    y: tree.hostWindow.centerPx(row.height, height)
                    width: tree.iconSize
                    height: width
                    fillMode: Image.PreserveAspectFit
                    readonly property url artwork: hostWindow.fileIconSource(
                        row.path, row.name, true, 16, 0)
                    source: artwork.toString() !== "" ? artwork
                        : hostWindow.lucideIconSource("folder", 16, hostWindow.mutedText)
                }
                Caption {
                    objectName: "treeLabel-" + row.suffix
                    x: folder.x + folder.width + tree.gap
                    y: tree.hostWindow.centerPx(row.height, height)
                    width: Math.max(0, row.width - x - tree.gap)
                    text: row.name
                    color: tree.hostWindow.galleryFolderTextColor
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: surface.arrowHovered ? Qt.PointingHandCursor : Qt.ArrowCursor
                    function onArrow(px) {
                        return row.expandable && px >= row.indent && px < folder.x
                    }
                    onClicked: event => tree.choose(row.path, onArrow(event.x))
                    // Qt reports the second rapid click here instead of onClicked.
                    // The row is already selected, but the arrow must toggle again.
                    onDoubleClicked: event => {
                        if (onArrow(event.x))
                            tree.choose(row.path, true)
                    }
                }
            }
        }
    }
}
