pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

// The full-window input surface also owns the native gallery drag interlock.
// GenericDialog provides the same move, resize, maximize and close behavior
// for both panel editors. Construct the body only while the editor is open.
Popup {
    id: editor
    required property ApplicationWindow hostWindow
    required property Item panelItem
    required property var panel
    required property string title
    required property string dialogName
    required property Component bodyComponent
    readonly property int side: Number(panel.side || 0)
    readonly property string panelId: String(panel.id || "")
    readonly property string panelPath: String(panel.path || "")
    readonly property PopupKeyContext keyContext: PopupKeyContext { popup: editor }

    parent: Overlay.overlay
    y: hostWindow.menuTop
    width: hostWindow.width
    height: hostWindow.menuAvailableHeight
    padding: 0
    z: 1002
    focus: true
    dim: false
    closePolicy: Popup.CloseOnEscape
    onPanelIdChanged: if (visible) close()
    onPanelPathChanged: if (visible) close()
    // Release delegates before their inherited dialog palette is destroyed.
    onAboutToHide: if (dialogLoader.item) dialogLoader.item.contentComponent = null
    Connections {
        target: editor.panelItem
        function onVisibleChanged() {
            if (!editor.panelItem.visible && editor.visible)
                editor.close()
        }
    }
    onClosed: {
        if (panelItem.visible && panelItem.panelIsActive && !hostWindow.hasBlockingOverlay())
            (panelItem.galleryHost() || panelItem.focusTarget).forceActiveFocus()
    }
    background: Item {}
    contentItem: Item {
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: wheel => wheel.accepted = true
        }
        Loader {
            id: dialogLoader
            active: editor.visible
            focus: true
            // GenericDialog computes drag and resize bounds in window coordinates.
            y: -editor.y
            sourceComponent: GenericDialog {
                objectName: editor.dialogName
                hostWindow: editor.hostWindow
                menuBar: null
                frame: ({title: editor.title, showClose: true, showZoom: true})
                closeAction: ""
                onLocalCloseRequested: editor.close()
                minimumDialogHeight: Math.min(availableHeight, hostWindow.snapPx(260))
                contentComponent: editor.bodyComponent
            }
        }
    }
}
