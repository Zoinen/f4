pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

F4ToolTip {
    id: card
    objectName: "workspaceTabToolTip"
    required property bool blocked
    property Item targetTab: null
    property real anchorX: 0

    parent: Overlay.overlay
    margins: snap(6)
    x: snap(Math.max(margins, Math.min(anchorX, parent.width - width - margins)))
    y: hostWindow.titleBarBottom
    text: targetTab ? hostWindow.workspaceTabToolTip(targetTab.presentedTab, Qt.platform.os) : ""
    delay: 0
    timeout: -1
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    // Chromium's horizontal tab hover delay, in logical pixels. Full-width
    // tabs already show more of their title, so they get an extra half second.
    function showDelay(tabWidth: real): int {
        const pinned = 64
        const standard = 256
        const width = Math.max(pinned, Math.min(standard, Math.round(tabWidth)))
        if (width === standard)
            return 1300
        return 300 + Math.round(500 * Math.log(1 + width - pinned) / Math.log(1 + standard - pinned))
    }

    function enterTab(tab: Item) {
        if (blocked)
            return
        pending.stop()
        targetTab = tab
        anchorX = tab.mapToItem(parent, 0, 0).x
        if (visible || quickReturn.running) {
            quickReturn.stop()
            fade.stop()
            opacity = 1
            if (!visible)
                open()
        } else {
            pending.interval = showDelay(tab.width)
            pending.start()
        }
    }

    function leaveTab(tab: Item) {
        if (targetTab !== tab)
            return
        pending.stop()
        if (!visible) {
            targetTab = null
            return
        }
        // Only a card the user actually saw enables instant re-entry.
        quickReturn.restart()
        animateOpacity(0, 150)
    }

    function dismiss() {
        pending.stop()
        quickReturn.stop()
        fade.stop()
        close()
        targetTab = null
    }

    function animateOpacity(value: real, duration: int) {
        fade.stop()
        fade.to = value
        fade.duration = duration
        fade.start()
    }

    onBlockedChanged: if (blocked) dismiss()
    onTargetTabChanged: if (!targetTab && visible) close()
    onClosed: targetTab = null

    Connections {
        target: card.hostWindow
        enabled: card.targetTab !== null || quickReturn.running
        function onKeyboardActivityRevisionChanged() { card.dismiss() }
    }
    Timer {
        id: pending
        onTriggered: {
            if (card.blocked || !card.targetTab?.hoverActive || !card.text)
                return
            card.opacity = 0
            card.open()
            card.animateOpacity(1, 200)
        }
    }
    Timer {
        id: quickReturn
        interval: 300
    }
    NumberAnimation {
        id: fade
        target: card
        property: "opacity"
        onFinished: if (to === 0) card.close()
    }
    Behavior on anchorX {
        enabled: card.visible
        NumberAnimation { duration: 200; easing.type: Easing.OutCubic }
    }
}
