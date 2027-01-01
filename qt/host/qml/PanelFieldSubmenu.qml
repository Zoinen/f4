pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Popup {
    id: submenu
    required property ApplicationWindow hostWindow
    required property Item panelView
    required property var panel
    required property Popup parentMenu
    required property Item anchorItem
    required property bool sorting
    readonly property var choices: sorting ? panelView.fieldChoices : panelView.groupChoices
    readonly property int activeIndex: sorting ? panelView.activeSortFieldIndex : panelView.activeGroupIndex
    readonly property string directionIcon: sorting ? panelView.sortDirectionIconName()
                                                   : panelView.groupDirectionIconName()
    readonly property string prefix: sorting ? "panelSortFieldChoice" : "panelGroupChoice"
    // A new directory replaces the descriptor. Only the side and active
    // choice affect the rows of the retained field menus.
    readonly property int panelSide: Number(panel.side || 0)
    objectName: (sorting ? "panelSortFieldSubmenu-" : "panelGroupBySubmenu-") + panelSide
    parent: Overlay.overlay
    popupType: Popup.Item
    width: hostWindow.snapPx(300)
    topMargin: hostWindow.menuTop
    bottomMargin: hostWindow.height - hostWindow.menuBottom
    height: Math.min(hostWindow.menuAvailableHeight,
                     menuColumn.implicitHeight + topPadding + bottomPadding)
    padding: hostWindow.snapPx(6)
    modal: false
    dim: false
    z: 1002
    focus: true
    closePolicy: Popup.CloseOnEscape
                 | Popup.CloseOnPressOutside
                 | Popup.CloseOnPressOutsideParent
    property int currentIndex: -1
    // Scroll to the active choice without painting keyboard focus on mouse open.
    property bool highlightCurrent: false

    background: Rectangle {
        color: parentMenu.background.color
        radius: parentMenu.background.radius
        border.width: parentMenu.background.border.width
        border.color: parentMenu.background.border.color
    }

    function choose(index) {
        const choice = choices[index]
        if (!choice || choice.separator)
            return
        if (sorting)
            panelView.chooseSort({ mode: choice.fieldId })
        else
            panelView.chooseGrouping(choice)
        close()
        parentMenu.close()
    }

    function moveSelection(delta) {
        if (choices.length === 0)
            return
        let next = currentIndex
        for (let i = 0; i < choices.length; ++i) {
            next = (next + delta + choices.length) % choices.length
            if (choices[next].separator !== true) {
                currentIndex = next
                highlightCurrent = true
                menuScroll.reveal(choiceRowRepeater.itemAt(next))
                return
            }
        }
    }

    onAboutToShow: {
        highlightCurrent = false
        currentIndex = activeIndex >= 0 ? activeIndex : choices.findIndex(row => !row.separator)
        const point = anchorItem.mapToItem(parent, 0, 0)
        const menuLeft = parentMenu.contentItem.mapToItem(
                    parent, -parentMenu.leftPadding, 0).x
        const preferredRight = menuLeft + parentMenu.width
        const preferredX = preferredRight + width <= hostWindow.width - 6
                ? preferredRight : menuLeft - width
        x = hostWindow.snapPx(Math.max(6, Math.min(
            hostWindow.width - width - 6, preferredX)))
        y = hostWindow.menuY(point.y - topPadding, height)
        Qt.callLater(function() {
            const row = choiceRowRepeater.itemAt(currentIndex)
            const viewport = menuScroll.contentItem
            if (row)
                viewport.contentY = hostWindow.snapPx(Math.max(0, Math.min(
                    viewport.contentHeight - viewport.height,
                    row.y - (viewport.height - row.height) / 2)))
        })
    }

    function handleKey(event) {
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Left) {
            close()
            event.accepted = true
        } else if (event.key === Qt.Key_Up) {
            moveSelection(-1)
            event.accepted = true
        } else if (event.key === Qt.Key_Down) {
            moveSelection(1)
            event.accepted = true
        } else if (event.key === Qt.Key_Return
                   || event.key === Qt.Key_Enter
                   || event.key === Qt.Key_Space) {
            choose(currentIndex)
            event.accepted = true
        }
    }

    contentItem: DropdownScrollView {
        id: menuScroll
        readonly property bool retainsFocusOnShellRefresh: true
        hostWindow: submenu.hostWindow
        menuObjectName: submenu.objectName
        focus: true
        Keys.priority: Keys.BeforeItem
        Keys.onPressed: event => submenu.handleKey(event)
        contentHeight: menuColumn.implicitHeight

        Column {
            id: menuColumn
            width: hostWindow.snapPx(menuScroll.rowWidth)
            spacing: hostWindow.snapPx(2)

            Repeater {
                id: choiceRowRepeater
                model: submenu.choices

                delegate: Rectangle {
                    id: choiceRow
                    objectName: submenu.prefix + "Row-" + submenu.panelSide + "-" + index
                    required property int index
                    required property var modelData
                    readonly property bool separator:
                        modelData.separator === true
                    readonly property bool active:
                        modelData.special ? panelView.groupChoiceActive(modelData)
                                          : index === submenu.activeIndex
                    readonly property bool directional:
                        active && !modelData.special && modelData.mode !== "None"
                    readonly property bool showSortDirection: submenu.sorting && directional
                    width: menuColumn.width
                    height: hostWindow.snapPx(separator ? 25 : 31)
                    radius: 5
                    Accessible.role: separator
                                     ? Accessible.Separator
                                     : Accessible.MenuItem
                    Accessible.name: choiceRowLabel.text
                    Accessible.description: separator || modelData.special
                                            ? ""
                                            : (submenu.sorting ? qsTr("Sort by ") : qsTr("Group by "))
                                              + hostWindow.cleanText(
                                                    modelData.label)
                                              + (directional
                                                 ? (submenu.directionIcon === "arrow-up"
                                                    ? qsTr(". Ascending. Activate again to reverse.")
                                                    : qsTr(". Descending. Activate again to reverse."))
                                                 : "")
                    color: !separator && submenu.highlightCurrent && submenu.currentIndex === index
                           ? hostWindow.controlHoverBg : "transparent"

                    Rectangle {
                        id: choiceRowSeparator
                        objectName: submenu.prefix + "Separator-"
                                    + submenu.panelSide + "-" + index
                        visible: choiceRow.separator && choiceRow.index > 0
                        anchors.left: parent.left
                        anchors.right: parent.right
                        height: 1 / hostWindow.dpr
                        color: hostWindow.separatorColor
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(choiceRowSeparator, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(choiceRowSeparator, hostWindow.contentItem)
                        }
                    }

                    Image {
                        id: choiceRowIcon
                        visible: !choiceRow.separator
                        objectName: submenu.prefix + "Icon-"
                                    + submenu.panelSide + "-" + index
                        anchors.left: parent.left
                        anchors.leftMargin: hostWindow.snapPx(30)
                        anchors.verticalCenter: parent.verticalCenter
                        width: hostWindow.snapPx(16)
                        height: hostWindow.snapPx(16)
                        smooth: false
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(choiceRowIcon, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(choiceRowIcon, hostWindow.contentItem)
                        }
                        source: hostWindow.lucideIconSource(
                                    hostWindow.cleanText(modelData.icon || "list"),
                                    16,
                                    hostWindow.textColor)
                    }

                    Text {
                        id: choiceRowLabel
                        objectName: submenu.prefix + "Label-"
                                    + submenu.panelSide + "-" + index
                        anchors.left: parent.left
                        anchors.leftMargin: hostWindow.snapPx(choiceRow.separator ? 8 : 54)
                        anchors.right: parent.right
                        anchors.rightMargin: hostWindow.snapPx(8)
                            + (choiceRow.showSortDirection ? fieldDirection.width + hostWindow.snapPx(5) : 0)
                        height: hostWindow.snapPx(implicitHeight)
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.verticalCenterOffset: choiceRow.separator ? hostWindow.snapPx(2) : 0
                        renderType: Text.NativeRendering
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(choiceRowLabel, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(choiceRowLabel, hostWindow.contentItem)
                        }
                        text: hostWindow.cleanText(modelData.label)
                        color: choiceRow.separator ? hostWindow.mutedText : hostWindow.textColor
                        font.pixelSize: hostWindow.uiTextSize(choiceRow.separator ? 10 : 12)
                        font.weight: choiceRow.separator ? Font.DemiBold : Font.Normal
                        elide: Text.ElideRight
                    }

                    HostPixelAlignedImage {
                        id: fieldDirection
                        objectName: submenu.prefix + "Direction-" + submenu.panelSide + "-" + index
                        hostWindow: submenu.hostWindow
                        visible: choiceRow.showSortDirection
                        x: hostWindow.snapPx(choiceRowLabel.x + 5
                            + Math.min(choiceRowLabel.contentWidth, choiceRowLabel.width))
                        y: hostWindow.centerPx(parent.height, height)
                        width: height
                        height: panelView.sortDirectionIcon.height
                        smooth: false
                        source: visible ? panelView.sortDirectionIcon.source : ""
                    }

                    Image {
                        id: choiceRowCheck
                        visible: !choiceRow.separator && choiceRow.active
                        objectName: submenu.prefix + "Check-"
                                    + submenu.panelSide + "-" + index
                        anchors.left: parent.left
                        anchors.leftMargin: hostWindow.snapPx(8)
                        anchors.verticalCenter: parent.verticalCenter
                        width: hostWindow.snapPx(14)
                        height: hostWindow.snapPx(14)
                        smooth: false
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(choiceRowCheck, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(choiceRowCheck, hostWindow.contentItem)
                        }
                        source: !submenu.sorting && choiceRow.directional
                                ? hostWindow.lucideIconSource(submenu.directionIcon, 14, hostWindow.dialogAccent)
                                : hostWindow.menuCheckSource(14)
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: !choiceRow.separator
                        hoverEnabled: true
                        cursorShape: Qt.ArrowCursor
                        onEntered: {
                            submenu.currentIndex = index
                            submenu.highlightCurrent = true
                        }
                        onClicked: submenu.choose(index)
                    }
                }
            }
        }
    }
}
