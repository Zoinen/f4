pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import ZoinGallery 1.0 as ZG
import ZoinGallery.PixelGrid 1.0 as Grid

ZG.GalleryDropdownPopup {
    id: menu
    required property ApplicationWindow hostWindow
    objectName: "workspaceTabMenu"
    parent: Overlay.overlay
    menuBackground: hostWindow.controlBg
    menuBorder: hostWindow.controlBorder
    menuHover: hostWindow.controlHoverBg
    modal: true
    focus: true
    z: 1001
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    property var tab: ({})
    property real anchorX: 0
    property string page: "menu"
    property int choice: -1
    readonly property bool picking: page === "icons"
    readonly property real gap: hostWindow.snapPx(8)
    readonly property real row: hostWindow.snapPx(Math.max(32, hostWindow.dialogControlHeight))
    readonly property real cell: hostWindow.snapPx(40)
    readonly property var catalog: hostWindow.workspaceIcons
    padding: gap
    margins: gap
    topMargin: hostWindow.titleBarBottom
    width: hostWindow.snapPx(Math.min(hostWindow.width - 2 * gap,
             page === "menu" ? 192 : picking ? 390 : 320))
    height: hostWindow.snapPx(Math.min(Math.max(0, hostWindow.menuBottom - topMargin),
              page === "menu" ? 2 * row + 2 * gap
              : 3 * row + 4 * gap + (picking ? 6 * cell : 0)))
    x: hostWindow.snapPx(Math.max(gap, Math.min(anchorX, hostWindow.width - width - gap)))
    y: topMargin

    function showFor(target, position) {
        tab = target
        anchorX = position
        choice = -1
        page = "menu"
        open()
        body.forceActiveFocus()
    }

    function edit(index) {
        page = index === 0 ? "rename" : "icons"
        field.text = picking ? "" : String(tab.customName || tab.text || "")
        field.forceActiveFocus()
        field.selectAll()
        if (picking) {
            grid.currentIndex = Math.max(0, catalog.indexOf(tab.customIcon))
            grid.positionViewAtIndex(grid.currentIndex, GridView.Contain)
        }
    }

    function apply(value) {
        hostWindow.action({target: tab.id, action: picking ? "workspace.setIcon" : "workspace.rename",
                           value: value}, true)
        close()
    }

    component Caption: Text {
        id: caption
        font: menu.hostWindow.font
        color: menu.hostWindow.textColor
        elide: Text.ElideRight
        textFormat: Text.PlainText
        height: menu.hostWindow.snapPx(implicitHeight)
        y: menu.hostWindow.centerPx(parent.height, height)
        transform: Translate {
            x: menu.hostWindow.dialogPixelOffsetX(caption, menu.hostWindow.contentItem)
            y: menu.hostWindow.dialogPixelOffsetY(caption, menu.hostWindow.contentItem)
        }
    }

    contentItem: Grid.PixelGridScope {
        id: body
        objectName: "workspaceTabMenuBody"
        readonly property bool retainsFocusOnShellRefresh: true
        focus: true
        Keys.onPressed: event => {
            if (menu.page === "menu") {
                if (event.key === Qt.Key_Down || event.key === Qt.Key_Up)
                    menu.choice = menu.choice < 0 ? (event.key === Qt.Key_Down ? 0 : 1) : 1 - menu.choice
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    menu.edit(Math.max(0, menu.choice))
                else return
            } else if (menu.picking && event.key === Qt.Key_Down) {
                grid.forceActiveFocus()
            } else return
            event.accepted = true
        }

        Repeater {
            model: menu.page === "menu" ? [qsTr("Rename tab…"), qsTr("Choose icon…")] : []
            delegate: Rectangle {
                id: option
                required property int index
                required property string modelData
                objectName: "tabMenuOption" + index
                width: body.width
                height: menu.row
                y: index * height
                radius: 5
                color: menu.choice === index ? menu.menuHover : "transparent"
                HostPixelAlignedImage {
                    objectName: option.objectName + "Icon"
                    hostWindow: menu.hostWindow
                    width: menu.hostWindow.snapPx(16)
                    height: width
                    x: menu.gap
                    y: menu.hostWindow.centerPx(parent.height, height)
                    source: menu.hostWindow.lucideIconSource(option.index ? "palette" : "pencil", 16)
                }
                Caption {
                    objectName: option.objectName + "Label"
                    x: menu.hostWindow.snapPx(34)
                    width: parent.width - x
                    text: option.modelData
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    onEntered: menu.choice = option.index
                    onClicked: menu.edit(option.index)
                }
            }
        }

        Item {
            visible: menu.page !== "menu"
            width: parent.width
            height: menu.row
            Caption {
                objectName: "tabMenuHeading"
                x: menu.gap
                width: parent.width - x - reset.width
                text: menu.picking ? qsTr("Choose tab icon") : qsTr("Rename tab")
                font.bold: true
            }
            F4Button {
                id: reset
                hostWindow: menu.hostWindow
                objectName: "tabMenuReset"
                x: parent.width - width
                height: menu.row
                text: qsTr("Use default")
                variant: "flat"
                enabled: Boolean(menu.picking ? menu.tab.customIcon : menu.tab.customName)
                onClicked: menu.apply("")
            }
        }
        F4TextField {
            id: field
            hostWindow: menu.hostWindow
            objectName: "tabMenuField"
            visible: menu.page !== "menu"
            y: menu.row + menu.gap
            width: parent.width
            height: menu.row
            placeholderText: menu.picking ? qsTr("Search Lucide and file icons") : qsTr("Tab name")
            leadingIconSource: menu.picking ? menu.hostWindow.lucideIconSource("search", 16) : ""
            onAccepted: {
                if (!menu.picking) menu.apply(text.trim())
                else if (grid.currentItem) menu.apply(grid.currentItem.modelData)
            }
            onTextEdited: if (menu.picking) {
                grid.currentIndex = grid.count ? 0 : -1
                grid.positionViewAtBeginning()
            }
        }
        GridView {
            id: grid
            objectName: "tabIconGrid"
            visible: menu.picking
            clip: true
            y: field.y + field.height + menu.gap
            height: Math.max(0, body.height - y - menu.row)
            width: parent.width
            cellWidth: menu.cell
            cellHeight: menu.cell
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: true
            Keys.onReturnPressed: if (currentItem) menu.apply(currentItem.modelData)
            Keys.onEnterPressed: if (currentItem) menu.apply(currentItem.modelData)
            ScrollBar.vertical: F4ScrollBar {
                objectName: "tabIconScroll"
                hostWindow: menu.hostWindow
                policy: ScrollBar.AsNeeded
                thickness: 12
            }
            model: {
                if (!menu.visible || !menu.picking) return []
                const words = field.text.trim().toLowerCase().split(/\s+/)
                return menu.catalog.filter(ref => words.every(word => ref.includes(word)))
            }
            delegate: Rectangle {
                id: tile
                required property string modelData
                required property int index
                objectName: "tabIconTile-" + modelData
                width: menu.cell
                height: width
                radius: 5
                color: GridView.isCurrentItem ? menu.menuHover : "transparent"
                border.color: modelData === menu.tab.customIcon ? menu.hostWindow.dialogAccent : "transparent"
                HostPixelAlignedImage {
                    hostWindow: menu.hostWindow
                    objectName: "tabIconImage-" + tile.modelData
                    width: menu.hostWindow.snapPx(22)
                    height: width
                    x: menu.hostWindow.centerPx(parent.width, width)
                    y: menu.hostWindow.centerPx(parent.height, height)
                    sourceSize: Qt.size(22, 22)
                    source: menu.hostWindow.workspaceIconSource(tile.modelData, 22, menu.hostWindow.chromeText, "file")
                    smooth: false
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    onPositionChanged: grid.currentIndex = tile.index
                    onClicked: menu.apply(tile.modelData)
                }
            }
        }
        Item {
            visible: menu.page !== "menu"
            width: parent.width
            height: menu.row
            y: body.height - height
            Caption {
                objectName: "tabIconDescription"
                visible: menu.picking
                x: menu.gap
                width: parent.width - x - cancel.width
                text: !grid.currentItem ? qsTr("No matching icons")
                    : grid.currentItem.modelData.replace("file:", qsTr("File") + "  /  ")
                                                .replace("lucide:", "Lucide  /  ")
            }
            F4Button {
                id: cancel
                hostWindow: menu.hostWindow
                objectName: "tabMenuCancel"
                text: qsTr("Cancel")
                x: (menu.picking ? parent.width : save.x - menu.gap) - width
                height: menu.row
                onClicked: menu.close()
            }
            F4Button {
                id: save
                hostWindow: menu.hostWindow
                objectName: "tabMenuSave"
                visible: !menu.picking
                variant: "accent"
                text: qsTr("Save")
                x: parent.width - width
                height: menu.row
                onClicked: menu.apply(field.text.trim())
            }
        }
    }
}
