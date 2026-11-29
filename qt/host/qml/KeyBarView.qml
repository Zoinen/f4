pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import QtQuick.Controls.impl

Rectangle {
    id: keyBarRoot
    required property ApplicationWindow hostWindow
    required property QtObject shellController
    required property Item focusTarget
    required property var keyBar
    objectName: "keyBar"
    color: hostWindow.fBarBg
    visible: keyBar.visible !== false && keyBar.items !== undefined

    readonly property var shortcuts: keyBar.popup ? (keyBar.shortcuts || []) : []
    readonly property real rowHeight: shortcuts.length ? height / 2 : height

    function sendPopupKey(item) {
        if (item.qtKey && hostWindow.localPopupKeyContext) {
            hostWindow.localPopupKeyContext.activate(item)
            return
        }
        if (!item.vk && !item.ch)
            return
        shellController.sendKey(item.vk || 0, item.ch || 0, true, item.mods || 0)
        shellController.sendKey(item.vk || 0, item.ch || 0, false, item.mods || 0)
    }

    function openAlternativeMenu(anchorItem, item, functionKey,
                                 functionIndex) {
        const alternatives = item && item.alternatives
                ? item.alternatives : []
        const activeModifier = hostWindow.cleanText(keyBar.modifier || "normal")
                .trim().toLowerCase()
        var rows = []
        for (var i = 0; i < alternatives.length; ++i) {
            const alternative = alternatives[i] || ({})
            const modifier = hostWindow.cleanText(alternative.modifier)
                    .trim().toLowerCase()
            const text = hostWindow.cleanText(alternative.text)
            if (text === "" || modifier === activeModifier)
                continue
            rows.push({
                "text": text,
                "icon": hostWindow.cleanText(alternative.icon),
                "modifier": modifier,
                "shortcut": hostWindow.keyBarModifierShortcut(
                                 functionKey, modifier)
            })
        }
        if (rows.length === 0)
            return false
        if (keyBarAlternativeMenu.opened)
            keyBarAlternativeMenu.close()
        keyBarAlternativeMenu.anchorItem = anchorItem
        keyBarAlternativeMenu.functionKey = functionKey
        keyBarAlternativeMenu.functionIndex = functionIndex
        keyBarAlternativeMenu.menuItems = rows
        keyBarAlternativeMenu.open()
        return true
    }

    // This is application chrome, not panel/document content. Keeping the
    // separator in the shared F-bar makes panels, viewer and editor end at
    // one identical boundary.
    Rectangle {
        objectName: "keyBarTopSeparator"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: hostWindow.separatorWidth
        color: hostWindow.separatorColor
        antialiasing: false
        z: 2
    }

    Flickable {
        id: shortcutStrip
        objectName: "popup-key-row"
        visible: keyBarRoot.shortcuts.length > 0
        width: parent.width
        height: keyBarRoot.rowHeight
        contentWidth: shortcutButtons.width
        contentHeight: height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        pixelAligned: false
        onMovementEnded: contentX = hostWindow.snapPx(contentX)
        Row {
            id: shortcutButtons
            y: hostWindow.snapPx(hostWindow.actionBarVerticalMargin)
            height: parent.height - 2 * y
            Repeater {
                model: keyBarRoot.shortcuts.length
                delegate: KeyBarActionButton {
                    required property int index
                    readonly property var hint: keyBarRoot.shortcuts[index] || ({})
                    hostWindow: keyBarRoot.hostWindow
                    objectName: "popup-key-action-" + index
                    labelObjectName: "popup-key-label-" + index
                    shortcutObjectName: "popup-key-shortcut-" + index
                    iconObjectName: "popup-key-icon-" + index
                    separatorObjectName: "popup-key-separator-" + index
                    width: naturalWidth
                    height: shortcutButtons.height
                    clickable: !!(hint.qtKey || hint.vk || hint.ch)
                    label: hostWindow.cleanText(hint.label)
                    labelFormat: Text.PlainText
                    shortcut: hostWindow.cleanText(hint.shortcut || hint.key)
                    iconName: hostWindow.cleanText(hint.icon)
                    separatorVisible: index + 1 < keyBarRoot.shortcuts.length
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.LeftButton)
                            keyBarRoot.sendPopupKey(hint)
                    }
                }
            }
        }
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                const delta = event.pixelDelta.x || event.pixelDelta.y || event.angleDelta.x / 3 || event.angleDelta.y / 3
                shortcutStrip.contentX = hostWindow.snapPx(Math.max(0, Math.min(
                    shortcutStrip.contentWidth - shortcutStrip.width, shortcutStrip.contentX - delta)))
                event.accepted = true
            }
        }
    }

    Item {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: keyBarRoot.rowHeight - 2 * hostWindow.snapPx(hostWindow.actionBarVerticalMargin)
        anchors.bottomMargin: hostWindow.snapPx(hostWindow.actionBarVerticalMargin)
        Repeater {
            model: (keyBar.items || []).length
            delegate: KeyBarActionButton {
                id: actionButton
                required property int index
                readonly property var modelData: (keyBarRoot.keyBar.items || [])[index] || ({})
                readonly property string functionKey: hostWindow.cleanText(modelData.key) !== ""
                    ? hostWindow.cleanText(modelData.key) : "F" + String(index + 1)
                readonly property int functionIndex: hostWindow.keyBarFunctionIndex({ "key": functionKey }, index)
                hostWindow: keyBarRoot.hostWindow
                objectName: "key-bar-action-" + (functionIndex + 1)
                labelObjectName: "key-bar-label-" + (functionIndex + 1)
                shortcutObjectName: "key-bar-shortcut-" + (functionIndex + 1)
                iconObjectName: "key-bar-icon-" + (functionIndex + 1)
                separatorObjectName: "key-bar-separator-" + (functionIndex + 1)
                x: hostWindow.snapPx(index * parent.width / 12)
                width: hostWindow.snapPx((index + 1) * parent.width / 12) - x
                height: parent.height
                label: hostWindow.mnemonicText(modelData.text, modelData.hotkey)
                horizontalPadding: keyBarRoot.keyBar.popup ? 3 : hostWindow.actionButtonHorizontalMargin
                contentSpacing: keyBarRoot.keyBar.popup ? 3 : 7
                visible: !keyBarRoot.keyBar.popup || label !== ""
                shortcut: hostWindow.cleanText(modelData.shortcut) || functionKey
                iconName: hostWindow.cleanText(modelData.icon)
                separatorVisible: index < (keyBarRoot.keyBar.items || []).length - 1
                highlighted: keyBarAlternativeMenu.opened && keyBarAlternativeMenu.functionIndex === functionIndex
                onClicked: function(mouse) {
                    if (keyBarRoot.keyBar.popup) {
                        if (mouse.button === Qt.LeftButton)
                            keyBarRoot.sendPopupKey(modelData)
                        return
                    }
                    if (mouse.button === Qt.RightButton) {
                        keyBarRoot.openAlternativeMenu(actionButton, modelData, functionKey, functionIndex)
                        return
                    }
                    const keyNumber = Number(functionKey.replace(/^F/i, ""))
                    const clickedIndex = !isNaN(keyNumber) && keyNumber >= 1 && keyNumber <= 24
                        ? keyNumber - 1 : functionIndex
                    const vk = 0x70 + clickedIndex
                    const mods = hostWindow.vtuiKeyModifiers(mouse.modifiers)
                    shellController.sendKey(vk, 0, true, mods)
                    shellController.sendKey(vk, 0, false, mods)
                    focusTarget.forceActiveFocus()
                }
            }
        }
    }

    Popup {
        id: keyBarAlternativeMenu
        property PopupKeyContext keyContext: PopupKeyContext { popup: keyBarAlternativeMenu }
        objectName: "keyBarAlternativeMenu"
        parent: Overlay.overlay
        property var anchorItem: null
        property string functionKey: ""
        property int functionIndex: -1
        property var menuItems: []
        readonly property real menuRowHeight: hostWindow.snapPx(31)

        function preferredWidth() {
            var widestLabel = 0
            var widestShortcut = 0
            for (var i = 0; i < menuItems.length; ++i) {
                const item = menuItems[i] || ({})
                widestLabel = Math.max(widestLabel,
                    keyBarAlternativeFontMetrics.advanceWidth(
                        hostWindow.cleanText(item.text)))
                widestShortcut = Math.max(widestShortcut,
                    keyBarAlternativeFontMetrics.advanceWidth(
                        hostWindow.cleanText(item.shortcut)))
            }
            return Math.max(hostWindow.snapPx(220),
                            hostWindow.snapPx(62) + widestLabel
                            + widestShortcut)
        }

        width: Math.min(hostWindow.width - hostWindow.snapPx(12), preferredWidth())
        implicitHeight: menuItems.length * menuRowHeight
                         + topPadding + bottomPadding
        height: Math.min(hostWindow.height - hostWindow.snapPx(12),
                         Math.max(menuRowHeight + topPadding + bottomPadding,
                                  implicitHeight))
        padding: hostWindow.snapPx(6)
        modal: false
        dim: false
        focus: false
        z: 1001
        closePolicy: Popup.CloseOnEscape
                     | Popup.CloseOnPressOutside
                     | Popup.CloseOnPressOutsideParent

        onAboutToShow: {
            if (!anchorItem) {
                close()
                return
            }
            const point = anchorItem.mapToItem(
                hostWindow.contentItem, anchorItem.width / 2, 0)
            x = Math.max(hostWindow.snapPx(6), Math.min(
                hostWindow.width - width - hostWindow.snapPx(6),
                point.x - width / 2))
            var popupY = point.y - height - hostWindow.snapPx(4)
            if (popupY < hostWindow.snapPx(6))
                popupY = point.y + anchorItem.height + hostWindow.snapPx(4)
            y = Math.max(hostWindow.snapPx(6), Math.min(
                hostWindow.height - height - hostWindow.snapPx(6), popupY))
        }

        onClosed: {
            anchorItem = null
            functionKey = ""
            functionIndex = -1
            menuItems = []
        }

        background: Rectangle {
            color: hostWindow.dialogHeaderBg
            radius: hostWindow.snapPx(8)
            border.width: hostWindow.separatorWidth
            border.color: hostWindow.controlBorder
        }

        FontMetrics {
            id: keyBarAlternativeFontMetrics
            font.family: hostWindow.uiFontFamily
            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(12) : 12)
        }

        contentItem: ListView {
            id: keyBarAlternativeList
            objectName: "keyBarAlternativeList"
            anchors.fill: parent
            clip: true
            model: keyBarAlternativeMenu.menuItems
            boundsBehavior: Flickable.StopAtBounds

            delegate: Rectangle {
                id: keyBarAlternativeRow
                required property var modelData
                objectName: "keyBarAlternative-"
                            + hostWindow.cleanText(modelData.modifier)
                width: keyBarAlternativeList.width
                height: keyBarAlternativeMenu.menuRowHeight
                radius: hostWindow.snapPx(5)
                color: keyBarAlternativeMouse.containsMouse
                       ? hostWindow.controlHoverBg : "transparent"

                Item {
                    id: keyBarAlternativeIconSlot
                    anchors.left: parent.left
                    anchors.leftMargin: hostWindow.snapPx(8)
                    anchors.verticalCenter: parent.verticalCenter
                    width: hostWindow.snapPx(18)
                    height: hostWindow.snapPx(18)

                    HostPixelAlignedImage {
                    hostWindow: keyBarRoot.hostWindow
                        objectName: "keyBarAlternativeIcon-"
                                    + hostWindow.cleanText(modelData.modifier)
                        anchors.centerIn: parent
                        width: hostWindow.snapPx(16)
                        height: hostWindow.snapPx(16)
                        visible: hostWindow.cleanText(modelData.icon) !== ""
                        smooth: false
                        mipmap: false
                        source: hostWindow.lucideIconSource(
                                    hostWindow.cleanText(modelData.icon), 16,
                                    keyBarAlternativeMouse.containsMouse
                                    ? hostWindow.textColor : hostWindow.chromeText)
                    }
                }

                Text {
                    id: keyBarAlternativeLabel
                    objectName: "keyBarAlternativeLabel-"
                                + hostWindow.cleanText(modelData.modifier)
                    anchors.left: keyBarAlternativeIconSlot.right
                    anchors.right: keyBarAlternativeShortcut.left
                    anchors.leftMargin: hostWindow.snapPx(8)
                    anchors.rightMargin: hostWindow.snapPx(12)
                    anchors.verticalCenter: parent.verticalCenter
                    text: hostWindow.cleanText(modelData.text)
                    color: hostWindow.textColor
                    font.family: hostWindow.uiFontFamily
                    font.pixelSize: (hostWindow ? hostWindow.uiTextSize(12) : 12)
                    elide: Text.ElideRight
                }

                Text {
                    id: keyBarAlternativeShortcut
                    objectName: "keyBarAlternativeShortcut-"
                                + hostWindow.cleanText(modelData.modifier)
                    anchors.right: parent.right
                    anchors.rightMargin: hostWindow.snapPx(10)
                    anchors.verticalCenter: parent.verticalCenter
                    text: hostWindow.cleanText(modelData.shortcut)
                    color: hostWindow.mutedText
                    font.family: hostWindow.uiFontFamily
                    font.pixelSize: (hostWindow ? hostWindow.uiTextSize(11) : 11)
                }

                MouseArea {
                    id: keyBarAlternativeMouse
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    onClicked: {
                        const keyNumber = Number(
                            keyBarAlternativeMenu.functionKey
                                .replace(/^F/i, ""))
                        const clickedIndex = !isNaN(keyNumber)
                                && keyNumber >= 1 && keyNumber <= 24
                                ? keyNumber - 1
                                : keyBarAlternativeMenu.functionIndex
                        const vk = 0x70 + clickedIndex
                        const modifiers = hostWindow.keyBarModifierFlags(
                            modelData.modifier)
                        shellController.sendKey(vk, 0, true, modifiers)
                        shellController.sendKey(vk, 0, false, modifiers)
                        keyBarAlternativeMenu.close()
                    }
                }
            }
        }
    }

    MouseArea {
        // Popup.CloseOnPressOutside is not delivered reliably when a
        // non-windowed popup is parented to Overlay.overlay above the
        // persistent panel/grid pointer layers. Keep the dismiss plane
        // immediately below the popup so outside presses always close it
        // without moving the file-panel cursor underneath.
        parent: Overlay.overlay
        anchors.fill: parent
        visible: keyBarAlternativeMenu.opened
        enabled: visible
        z: 1000
        acceptedButtons: Qt.LeftButton | Qt.RightButton
                         | Qt.MiddleButton
        onPressed: keyBarAlternativeMenu.close()
    }
}
