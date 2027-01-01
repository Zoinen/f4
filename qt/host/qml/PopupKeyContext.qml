pragma ComponentBehavior: Bound

import QtQuick

// Menus implemented entirely in Qt own the bar until they close. Bind each
// capability to the same enabled state as the popup's keyboard handler.
QtObject {
    id: context
    required property QtObject popup
    readonly property var window: popup && popup.parent ? popup.parent.Window.window : null
    property bool supportsActivation: false
    property bool activation: false
    property bool space: false
    property bool enabled: true
    property QtObject registeredWindow: null

    readonly property var shortcuts: {
        const actions = []
        if (supportsActivation) {
            actions.push({key: "Enter", label: qsTr("Choose"), icon: "check", qtKey: Qt.Key_Return,
                          disabled: !activation, shortcutHint: space ? qsTr("Space") : ""})
        }
        actions.push({key: "Esc", label: qsTr("Close"), icon: "x", qtKey: Qt.Key_Escape})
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
        if (!popup || !popup.visible || !enabled || action.disabled) return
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
