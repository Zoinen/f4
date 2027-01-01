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
    property var localFunctionKey: null
    objectName: "keyBar"
    color: hostWindow.fBarBg
    visible: keyBar.visible !== false && keyBar.items !== undefined

    readonly property var popupActions: {
        if (!keyBar.popup)
            return []
        // Older peers send numbered slots and a separate shortcut list.
        return (keyBar.items || []).concat(keyBar.shortcuts || [])
            .filter(item => item && (item.label || item.text))
    }
    // A native menu can be anchored to an ordinary F-key button. Retain that
    // delegate while the local popup temporarily paints its own actions.
    readonly property var ordinaryItems: {
        const bar = hostWindow.localPopupKeyContext && hostWindow.sceneStoreApi
                    ? hostWindow.sceneStoreApi.keyBarModel : keyBar
        return bar && !bar.popup ? (bar.items || []) : []
    }

    function slotEdge(index: int): real {
        return hostWindow.snapPx(index * width / 12)
    }

    function slotWidth(index: int): real {
        return slotEdge(index + 1) - slotEdge(index)
    }

    readonly property bool galleryVisible: !!hostWindow.galleryControllerApi?.viewerVisible
    property QtObject reopenSession: null
    onGalleryVisibleChanged: {
        if (!galleryVisible && reopenSession)
            Qt.callLater(reopenGallery)
    }

    function reopenGallery() {
        const session = reopenSession
        reopenSession = null
        if (!session || !hostWindow.nativeTwoPanelSurfaceActive || hostWindow.queueDropdownOpen)
            return
        const panel = hostWindow.galleryPanelHost(hostWindow.effectiveActivePanelSide())
        if (panel && panel.visible && panel.session === session)
            panel.tryOpenViewerFromKeyBar()
    }

    function sendFunctionKey(index, modifiers) {
        if (localFunctionKey && localFunctionKey(index, modifiers))
            return true
        // The F-bar fades back in before the gallery releases input. Never
        // dispatch a console F3 in that gap. Coalesce clicks until teardown.
        if (index === 2 && modifiers === 0 && galleryVisible
                && hostWindow.nativeTwoPanelSurfaceVisible && !hostWindow.queueDropdownOpen
                && !hostWindow.hasBlockingOverlay()) {
            if (hostWindow.galleryViewerLayer?.item?.item?.closing)
                reopenSession = hostWindow.galleryControllerApi.viewerSession
            return true
        }
        if (index === 2 && modifiers === 0 && hostWindow.nativeTwoPanelSurfaceActive
                && !hostWindow.queueDropdownOpen) {
            reopenSession = null
            const panel = hostWindow.galleryPanelHost(hostWindow.effectiveActivePanelSide())
            if (panel && panel.visible && typeof panel.tryOpenViewerFromKeyBar === "function"
                    && panel.tryOpenViewerFromKeyBar())
                return true
        }
        const vk = 0x70 + index
        shellController.sendKey(vk, 0, true, modifiers)
        shellController.sendKey(vk, 0, false, modifiers)
        return false
    }

    function sendPopupKey(item) {
        if (item.disabled) return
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
        const document = hostWindow.currentDocumentFrame()
        const modes = functionIndex === 3 && document?.kind === "viewer"
                && !hostWindow.hasBlockingOverlay() ? document.viewerModes || [] : []
        const rows = []
        const bindings = [item].concat(alternatives)
        for (const choice of modes) {
            const current = choice.id === document.mode
            const bound = bindings.find(binding => !binding.disabled
                    && (binding.label || binding.text) === choice.text && binding.icon === choice.icon)
            rows.push({
                mode: choice.id,
                target: document.id,
                text: choice.text,
                icon: current ? "check" : choice.icon,
                shortcut: bound ? hostWindow.keyBarModifierShortcut(
                    functionKey, bound.modifier || activeModifier) : ""
            })
        }
        // vtui accepts several modifier variants of the same document
        // command (notably F9). Show the command once in the context menu.
        const distinct = document ? [item].concat(modes) : null
        for (var i = 0; i < alternatives.length; ++i) {
            const alternative = alternatives[i] || ({})
            const modifier = hostWindow.cleanText(alternative.modifier)
                    .trim().toLowerCase()
            const text = hostWindow.cleanText(alternative.text)
            if (text === "" || modifier === activeModifier)
                continue
            if (distinct) {
                if (distinct.some(other => other.text === alternative.text
                                  && other.icon === alternative.icon
                                  && !!other.disabled === !!alternative.disabled))
                    continue
                distinct.push(alternative)
            }
            rows.push({
                "text": text,
                "icon": hostWindow.cleanText(alternative.icon),
                "disabled": alternative.disabled === true,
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
        visible: keyBarRoot.keyBar.popup === true
        width: parent.width
        height: parent.height
        contentWidth: shortcutButtons.width
        contentHeight: height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        pixelAligned: false
        readonly property string chords: keyBarRoot.popupActions.map(item => item.key).join("|")
        onChordsChanged: contentX = 0
        function snapOffset(offset) {
            contentX = hostWindow.snapPx(Math.max(0, Math.min(contentWidth - width, offset)))
        }
        onMovementEnded: snapOffset(contentX)
        ScrollBar.horizontal: F4ScrollBar {
            objectName: "popup-key-scrollbar"
            hostWindow: keyBarRoot.hostWindow
            thickness: 5
            visible: shortcutStrip.contentWidth > shortcutStrip.width
            policy: ScrollBar.AlwaysOn
            onPressedChanged: if (!pressed) shortcutStrip.snapOffset(shortcutStrip.contentX)
        }
        Row {
            id: shortcutButtons
            y: hostWindow.snapPx(hostWindow.actionBarVerticalMargin)
            height: parent.height - 2 * y
            Repeater {
                model: keyBarRoot.popupActions.length
                delegate: KeyBarActionButton {
                    id: popupButton
                    required property int index
                    readonly property var hint: keyBarRoot.popupActions[index] || ({})
                    hostWindow: keyBarRoot.hostWindow
                    objectName: "popup-key-action-" + index
                    labelObjectName: "popup-key-label-" + index
                    shortcutObjectName: "popup-key-shortcut-" + index
                    iconObjectName: "popup-key-icon-" + index
                    separatorObjectName: "popup-key-separator-" + index
                    width: Math.max(naturalWidth, keyBarRoot.slotWidth(index % 12))
                    height: shortcutButtons.height
                    enabled: !hint.disabled
                    clickable: !!(hint.qtKey || hint.vk || hint.ch)
                    label: hostWindow.cleanText(hint.label || hint.text)
                    labelFormat: Text.PlainText
                    shortcut: hostWindow.cleanText(hint.shortcut || hint.key)
                    iconName: hostWindow.cleanText(hint.icon)
                    separatorVisible: index + 1 < keyBarRoot.popupActions.length
                    F4ToolTip {
                        hostWindow: keyBarRoot.hostWindow
                        mainTextObjectName: "popup-shortcut-tip-text-" + popupButton.index
                        text: popupButton.hint.shortcutHint || ""
                        visible: popupButton.hovered && text.length > 0
                        y: -height
                    }
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.LeftButton)
                            keyBarRoot.sendPopupKey(hint)
                        else if (mouse.button === Qt.RightButton && hint.key === "F4"
                                 && hostWindow.currentDocumentFrame()?.mode === "markdown")
                            keyBarRoot.openAlternativeMenu(popupButton, hint, hint.key, 3)
                    }
                }
            }
        }
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                const delta = event.pixelDelta.x || event.pixelDelta.y || event.angleDelta.x / 3 || event.angleDelta.y / 3
                shortcutStrip.snapOffset(shortcutStrip.contentX - delta)
                event.accepted = true
            }
        }
    }

    Item {
        visible: !keyBarRoot.keyBar.popup
        anchors.fill: parent
        anchors.topMargin: hostWindow.snapPx(hostWindow.actionBarVerticalMargin)
        anchors.bottomMargin: hostWindow.snapPx(hostWindow.actionBarVerticalMargin)
        Repeater {
            model: keyBarRoot.ordinaryItems.length
            delegate: KeyBarActionButton {
                id: actionButton
                required property int index
                readonly property var modelData: keyBarRoot.ordinaryItems[index] || ({})
                readonly property string functionKey: hostWindow.cleanText(modelData.key) !== ""
                    ? hostWindow.cleanText(modelData.key) : "F" + String(index + 1)
                readonly property int functionIndex: hostWindow.keyBarFunctionIndex({ "key": functionKey }, index)
                hostWindow: keyBarRoot.hostWindow
                objectName: "key-bar-action-" + (functionIndex + 1)
                labelObjectName: "key-bar-label-" + (functionIndex + 1)
                shortcutObjectName: "key-bar-shortcut-" + (functionIndex + 1)
                iconObjectName: "key-bar-icon-" + (functionIndex + 1)
                separatorObjectName: "key-bar-separator-" + (functionIndex + 1)
                x: keyBarRoot.slotEdge(index)
                width: keyBarRoot.slotWidth(index)
                height: parent.height
                label: hostWindow.mnemonicText(modelData.text, modelData.hotkey)
                opacity: modelData.disabled === true ? 0.5 : 1
                shortcut: hostWindow.cleanText(modelData.shortcut) || functionKey
                iconName: hostWindow.cleanText(modelData.icon)
                separatorVisible: index + 1 < keyBarRoot.ordinaryItems.length
                highlighted: keyBarAlternativeMenu.opened && keyBarAlternativeMenu.functionIndex === functionIndex
                F4ToolTip {
                    hostWindow: keyBarRoot.hostWindow
                    mainTextObjectName: "key-bar-tip-text-" + (actionButton.functionIndex + 1)
                    text: hostWindow.cleanText(actionButton.modelData.text)
                    visible: actionButton.hovered && actionButton.labelTruncated
                             && text.length > 0 && !keyBarAlternativeMenu.opened
                    y: -height
                }
                onClicked: function(mouse) {
                    if (mouse.button === Qt.RightButton) {
                        keyBarRoot.openAlternativeMenu(actionButton, modelData, functionKey, functionIndex)
                        return
                    }
                    // Keep right-click available for other, enabled bindings.
                    if (modelData.disabled === true)
                        return
                    const keyNumber = Number(functionKey.replace(/^F/i, ""))
                    const clickedIndex = !isNaN(keyNumber) && keyNumber >= 1 && keyNumber <= 24
                        ? keyNumber - 1 : functionIndex
                    const mods = hostWindow.vtuiKeyModifiers(mouse.modifiers)
                    if (!keyBarRoot.sendFunctionKey(clickedIndex, mods))
                        focusTarget.forceActiveFocus()
                }
            }
        }
    }

    Popup {
        id: keyBarAlternativeMenu
        // This menu belongs to the F-bar. Registering a PopupKeyContext
        // would replace the very buttons that anchor it.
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

        width: hostWindow.snapPx(Math.min(hostWindow.width - hostWindow.snapPx(12), preferredWidth()))
        implicitHeight: menuItems.length * menuRowHeight
                         + topPadding + bottomPadding
        topMargin: hostWindow.menuTop
        bottomMargin: hostWindow.height - hostWindow.menuBottom
        height: Math.min(hostWindow.menuAvailableHeight,
                         Math.max(menuRowHeight + topPadding + bottomPadding,
                                  implicitHeight))
        padding: hostWindow.snapPx(6)
        modal: false
        dim: false
        focus: true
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
            x = hostWindow.snapPx(Math.max(hostWindow.snapPx(6), Math.min(
                hostWindow.width - width - hostWindow.snapPx(6),
                point.x - width / 2)))
            y = hostWindow.menuY(point.y - height - hostWindow.snapPx(4), height)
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
            clip: true
            model: keyBarAlternativeMenu.menuItems
            boundsBehavior: Flickable.StopAtBounds

            delegate: Rectangle {
                id: keyBarAlternativeRow
                required property var modelData
                readonly property string rowId: modelData.mode || hostWindow.cleanText(modelData.modifier)
                enabled: modelData.disabled !== true
                opacity: enabled ? 1 : 0.5
                objectName: "keyBarAlternative-" + rowId
                width: keyBarAlternativeList.width
                height: keyBarAlternativeMenu.menuRowHeight
                radius: hostWindow.snapPx(5)
                color: keyBarAlternativeMouse.containsMouse
                       ? hostWindow.controlHoverBg : "transparent"

                Item {
                    id: keyBarAlternativeIconSlot
                    anchors.left: parent.left
                    anchors.leftMargin: hostWindow.snapPx(8)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(18)
                    height: hostWindow.snapPx(18)

                    HostPixelAlignedImage {
                        hostWindow: keyBarRoot.hostWindow
                        objectName: "keyBarAlternativeIcon-" + keyBarAlternativeRow.rowId
                        anchors.centerIn: parent
                        width: hostWindow.snapPx(16)
                        height: hostWindow.snapPx(16)
                        visible: hostWindow.cleanText(modelData.icon) !== ""
                        smooth: false
                        mipmap: false
                        source: keyBarAlternativeRow.modelData.icon === "check"
                                ? hostWindow.menuCheckSource(16, !keyBarAlternativeRow.enabled)
                                : hostWindow.lucideIconSource(
                                      hostWindow.cleanText(keyBarAlternativeRow.modelData.icon), 16,
                                      keyBarAlternativeMouse.containsMouse
                                      ? hostWindow.textColor : hostWindow.chromeText)
                    }
                }

                Text {
                    id: keyBarAlternativeLabel
                    objectName: "keyBarAlternativeLabel-" + keyBarAlternativeRow.rowId
                    anchors.left: keyBarAlternativeIconSlot.right
                    anchors.right: keyBarAlternativeShortcut.left
                    anchors.leftMargin: hostWindow.snapPx(8)
                    anchors.rightMargin: hostWindow.snapPx(12)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    text: hostWindow.cleanText(keyBarAlternativeRow.modelData.text)
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(keyBarAlternativeLabel, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(keyBarAlternativeLabel, hostWindow.contentItem)
                    }
                    color: hostWindow.textColor
                    font.family: hostWindow.uiFontFamily
                    font.pixelSize: (hostWindow ? hostWindow.uiTextSize(12) : 12)
                    elide: Text.ElideRight
                }

                Text {
                    id: keyBarAlternativeShortcut
                    objectName: "keyBarAlternativeShortcut-" + keyBarAlternativeRow.rowId
                    anchors.right: parent.right
                    anchors.rightMargin: hostWindow.snapPx(10)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(implicitWidth)
                    text: hostWindow.cleanText(keyBarAlternativeRow.modelData.shortcut)
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(keyBarAlternativeShortcut, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(keyBarAlternativeShortcut, hostWindow.contentItem)
                    }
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
                        if (keyBarAlternativeRow.modelData.mode) {
                            const choice = keyBarAlternativeRow.modelData
                            keyBarAlternativeMenu.close()
                            hostWindow.action({action: "viewer.setMode", target: choice.target, mode: choice.mode})
                            return
                        }
                        const keyNumber = Number(
                            keyBarAlternativeMenu.functionKey
                                .replace(/^F/i, ""))
                        const clickedIndex = !isNaN(keyNumber)
                                && keyNumber >= 1 && keyNumber <= 24
                                ? keyNumber - 1
                                : keyBarAlternativeMenu.functionIndex
                        const modifiers = hostWindow.keyBarModifierFlags(
                            modelData.modifier)
                        keyBarAlternativeMenu.close()
                        keyBarRoot.sendFunctionKey(clickedIndex, modifiers)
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
