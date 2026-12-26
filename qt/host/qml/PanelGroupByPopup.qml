pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Popup {
    id: groupByPopup
    readonly property PopupKeyContext keyContext: PopupKeyContext {
        popup: groupByPopup

        supportsActivation: true
        activation: groupByPopup.currentIndex >= 0
        space: true

    }
    required property ApplicationWindow hostWindow
    required property Item panelView
    required property var panel
    required property Popup parentMenu
    required property Item anchorItem
    objectName: "panelGroupBySubmenu-" + Number(panel.side || 0)
    parent: Overlay.overlay
    popupType: Popup.Item
    width: hostWindow.snapPx(300)
    topMargin: hostWindow.menuTop
    bottomMargin: hostWindow.height - hostWindow.menuBottom
    height: Math.min(hostWindow.menuAvailableHeight,
                     groupByColumn.implicitHeight + topPadding + bottomPadding)
    padding: hostWindow.snapPx(6)
    modal: false
    dim: false
    z: 1002
    focus: true
    closePolicy: Popup.CloseOnEscape
                 | Popup.CloseOnPressOutside
                 | Popup.CloseOnPressOutsideParent
    property int currentIndex: -1

    background: Rectangle {
        color: parentMenu.background.color
        radius: parentMenu.background.radius
        border.width: parentMenu.background.border.width
        border.color: parentMenu.background.border.color
    }

    function moveSelection(delta) {
        const choices = panelView.groupChoices
        if (choices.length === 0)
            return
        let next = currentIndex
        for (let i = 0; i < choices.length; ++i) {
            next = (next + delta + choices.length) % choices.length
            if (choices[next].separator !== true) {
                currentIndex = next
                groupByScroll.reveal(groupChoiceRepeater.itemAt(next))
                return
            }
        }
    }

    onAboutToShow: {
        currentIndex = Math.max(0, panelView.activeGroupIndex)
        const point = anchorItem.mapToItem(parent, 0, 0)
        const menuLeft = parentMenu.contentItem.mapToItem(
                    parent, -parentMenu.leftPadding, 0).x
        const preferredRight = menuLeft + parentMenu.width
        const preferredX = preferredRight + width <= hostWindow.width - 6
                ? preferredRight : menuLeft - width
        x = hostWindow.snapPx(Math.max(6, Math.min(
            hostWindow.width - width - 6, preferredX)))
        y = hostWindow.menuY(point.y - topPadding, height)
        Qt.callLater(forceActiveFocus)
        Qt.callLater(function() {
            const row = groupChoiceRepeater.itemAt(currentIndex)
            const viewport = groupByScroll.contentItem
            if (row)
                viewport.contentY = hostWindow.snapPx(Math.max(0, Math.min(
                    viewport.contentHeight - viewport.height,
                    row.y - (viewport.height - row.height) / 2)))
        })
    }
    onClosed: {
        if (parentMenu.opened)
            Qt.callLater(parentMenu.forceActiveFocus)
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
            if (currentIndex >= 0) {
                panelView.chooseGrouping(
                            panelView.groupChoices[currentIndex])
                close()
                parentMenu.close()
            }
            event.accepted = true
        }
    }

    contentItem: DropdownScrollView {
        id: groupByScroll
        hostWindow: groupByPopup.hostWindow
        menuObjectName: groupByPopup.objectName
        focus: true
        Keys.priority: Keys.BeforeItem
        Keys.onPressed: event => groupByPopup.handleKey(event)
        contentHeight: groupByColumn.implicitHeight

        Column {
            id: groupByColumn
            width: hostWindow.snapPx(groupByScroll.rowWidth)
            spacing: hostWindow.snapPx(2)

            Repeater {
                id: groupChoiceRepeater
                model: panelView.groupChoices

                delegate: Rectangle {
                    id: groupChoice
                    objectName: "panelGroupChoiceRow-" + Number(panel.side || 0) + "-" + index
                    required property int index
                    required property var modelData
                    readonly property bool separator:
                        modelData.separator === true
                    readonly property bool active:
                        panelView.groupChoiceActive(modelData)
                    readonly property bool directional:
                        active && !modelData.special && modelData.mode !== "None"
                    width: groupByColumn.width
                    height: separator ? hostWindow.snapPx(25) : parentMenu.menuItemHeight
                    radius: 5
                    Accessible.role: separator
                                     ? Accessible.Separator
                                     : Accessible.MenuItem
                    Accessible.name: groupChoiceLabel.text
                    Accessible.description: separator || modelData.special
                                            ? ""
                                            : qsTr("Group by ")
                                              + hostWindow.cleanText(
                                                    modelData.label)
                                              + (directional
                                                 ? (panelView.groupDirectionIconName() === "arrow-up"
                                                    ? qsTr(". Ascending. Activate again to reverse.")
                                                    : qsTr(". Descending. Activate again to reverse."))
                                                 : "")
                    color: separator ? "transparent"
                           : (groupByPopup.currentIndex === index)
                             ? hostWindow.controlHoverBg : "transparent"

                    Rectangle {
                        id: groupChoiceSeparator
                        objectName: "panelGroupChoiceSeparator-"
                                    + Number(panel.side || 0) + "-" + index
                        visible: groupChoice.separator
                        anchors.left: parent.left
                        anchors.right: parent.right
                        height: 1 / hostWindow.dpr
                        color: hostWindow.separatorColor
                        transform: Translate {
                            x: parentMenu.pixelOffset(groupChoiceSeparator, true)
                            y: parentMenu.pixelOffset(groupChoiceSeparator, false)
                        }
                    }

                    Image {
                        id: groupChoiceIcon
                        visible: !groupChoice.separator
                        objectName: "panelGroupChoiceIcon-"
                                    + Number(panel.side || 0) + "-" + index
                        anchors.left: parent.left
                        anchors.leftMargin: hostWindow.snapPx(30)
                        anchors.verticalCenter: parent.verticalCenter
                        width: hostWindow.snapPx(16)
                        height: hostWindow.snapPx(16)
                        smooth: false
                        transform: Translate {
                            x: parentMenu.pixelOffset(groupChoiceIcon, true)
                            y: parentMenu.pixelOffset(groupChoiceIcon, false)
                        }
                        source: hostWindow.lucideIconSource(
                                    hostWindow.cleanText(modelData.icon || "list"),
                                    16,
                                    hostWindow.textColor)
                    }

                    Text {
                        id: groupChoiceLabel
                        objectName: "panelGroupChoiceLabel-"
                                    + Number(panel.side || 0) + "-" + index
                        anchors.left: parent.left
                        anchors.leftMargin: hostWindow.snapPx(groupChoice.separator ? 8 : 54)
                        anchors.right: parent.right
                        anchors.rightMargin: hostWindow.snapPx(8)
                        height: hostWindow.snapPx(implicitHeight)
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.verticalCenterOffset: groupChoice.separator ? hostWindow.snapPx(2) : 0
                        renderType: Text.NativeRendering
                        transform: Translate {
                            x: parentMenu.pixelOffset(groupChoiceLabel, true)
                            y: parentMenu.pixelOffset(groupChoiceLabel, false)
                        }
                        text: hostWindow.cleanText(modelData.label)
                        color: groupChoice.separator ? hostWindow.mutedText : hostWindow.textColor
                        font.pixelSize: hostWindow.uiTextSize(groupChoice.separator ? 10 : 12)
                        font.weight: groupChoice.separator ? Font.DemiBold : Font.Normal
                        elide: Text.ElideRight
                    }

                    Image {
                        id: groupChoiceCheck
                        visible: !groupChoice.separator && groupChoice.active
                        objectName: "panelGroupChoiceCheck-"
                                    + Number(panel.side || 0) + "-" + index
                        anchors.left: parent.left
                        anchors.leftMargin: hostWindow.snapPx(8)
                        anchors.verticalCenter: parent.verticalCenter
                        width: hostWindow.snapPx(14)
                        height: hostWindow.snapPx(14)
                        smooth: false
                        transform: Translate {
                            x: parentMenu.pixelOffset(groupChoiceCheck, true)
                            y: parentMenu.pixelOffset(groupChoiceCheck, false)
                        }
                        source: hostWindow.lucideIconSource(
                                    groupChoice.directional ? panelView.groupDirectionIconName() : "check",
                                    14, hostWindow.dialogAccent)
                    }

                    MouseArea {
                        id: groupChoicePointer
                        anchors.fill: parent
                        enabled: !groupChoice.separator
                        hoverEnabled: true
                        cursorShape: Qt.ArrowCursor
                        onEntered: groupByPopup.currentIndex = index
                        onClicked: {
                            panelView.chooseGrouping(modelData)
                            groupByPopup.close()
                            parentMenu.close()
                        }
                    }
                }
            }
        }
    }
}
