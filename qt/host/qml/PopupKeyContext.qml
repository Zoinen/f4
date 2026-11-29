pragma ComponentBehavior: Bound

import QtQuick

// Menus implemented entirely in Qt own the bar until they close. Bind each
// capability to the same enabled state as the popup's keyboard handler.
QtObject {
    id: context
    required property QtObject popup
    readonly property var window: popup && popup.parent ? popup.parent.Window.window : null
    property bool navigation: false
    property bool ends: false
    property bool activation: false
    property bool space: false
    property bool right: false
    property bool left: false
    property bool mirrored: false
    property bool enabled: true
    property QtObject registeredWindow: null

    readonly property var shortcuts: {
        const actions = []
        function add(key, label, icon, qtKey, modifiers) {
            actions.push({key: key, label: label, icon: icon, qtKey: qtKey, modifiers: modifiers || 0})
        }
        if (activation) {
            add("Enter", qsTr("Choose"), "check", Qt.Key_Return)
            if (space) actions[0].shortcutHint = qsTr("Space")
        }
        add("Esc", qsTr("Close"), "x", Qt.Key_Escape)
        if (navigation) {
            add("↑", qsTr("Previous"), "arrow-up", Qt.Key_Up)
            add("↓", qsTr("Next"), "arrow-down", Qt.Key_Down)
        }
        if (ends) {
            add("Home", qsTr("First"), "chevron-first", Qt.Key_Home)
            add("End", qsTr("Last"), "chevron-last", Qt.Key_End)
        }
        if (left) add(mirrored ? "→" : "←", qsTr("Back"), mirrored ? "arrow-right" : "arrow-left", mirrored ? Qt.Key_Right : Qt.Key_Left)
        if (right) add(mirrored ? "←" : "→", qsTr("Open submenu"), mirrored ? "arrow-left" : "arrow-right", mirrored ? Qt.Key_Left : Qt.Key_Right)
        if (space && !activation) add("Space", qsTr("Activate"), "circle-check", Qt.Key_Space)
        return actions
    }
    function sync() {
        const target = enabled && popup && popup.visible ? window : null
        if (registeredWindow === target)
            return
        if (registeredWindow)
            registeredWindow.setPopupKeyContext(context, false)
        registeredWindow = null
        if (target && typeof target.setPopupKeyContext === "function") {
            target.setPopupKeyContext(context, true)
            registeredWindow = target
        }
    }
    function activate(action) {
        if (!popup || !popup.visible || !enabled) return
        if (action.qtKey === Qt.Key_Escape)
            popup.close()
        else
            window.shellControllerApi.sendLocalPopupKey(window, action.qtKey, action.modifiers || 0)
    }
    property Connections visibility: Connections {
        target: context.popup
        function onVisibleChanged() { context.sync() }
    }
    onEnabledChanged: sync()
    onWindowChanged: sync()
    Component.onCompleted: sync()
    Component.onDestruction: if (registeredWindow) registeredWindow.setPopupKeyContext(context, false)
}
