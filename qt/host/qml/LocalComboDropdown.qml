pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

// Place one loader above the dialog in window coordinates. Only the open
// combo needs the semantic menu, no matter how many editable rows there are.
Loader {
    id: dropdown
    required property ApplicationWindow hostWindow
    property F4ComboBox control: null
    property var menuFrame: ({})
    property int acceptedIndex: -1
    width: hostWindow.width
    height: hostWindow.height
    active: control !== null
    visible: active
    focus: active
    onLoaded: item.forceActiveFocus()

    readonly property PopupKeyContext keyContext: PopupKeyContext {
        popup: dropdown
        supportsActivation: true
        activation: dropdown.active && !dropdown.item?.closing
        space: true
    }

    function openFor(combo) {
        if (active || !combo.enabled || !combo.count)
            return
        const items = []
        for (let i = 0; i < combo.count; ++i)
            items.push({index: i, text: combo.textAt(i)})
        menuFrame = {id: combo.objectName, ownerId: combo.objectName, presentation: "dropdown",
                     selected: combo.currentIndex, items: items}
        acceptedIndex = -1
        control = combo
    }

    function choose(index) {
        if (!item || item.closing)
            return
        acceptedIndex = index
        item.closing = true
    }

    function close() { choose(-1) }

    function finish() {
        const owner = control
        control = null
        if (owner && owner.visible) {
            owner.forceActiveFocus()
            // Changing the comparison can resize the combo. Keep its geometry
            // unchanged until the menu has folded back into the anchor.
            if (acceptedIndex >= 0)
                owner.activated(acceptedIndex)
        }
    }

    sourceComponent: SemanticMenuPopup {
        id: menu
        hostWindow: dropdown.hostWindow
        menuBar: null
        semanticLayer: dropdown
        shellController: null
        localDropdown: dropdown
        frame: dropdown.menuFrame
        onCloseAnimationFinished: dropdown.finish()

        Keys.onPressed: event => {
            event.accepted = true
            if (closing)
                return
            let next = visualSelectedIndex
            switch (event.key) {
            case Qt.Key_Escape:
            case Qt.Key_Tab:
            case Qt.Key_Backtab:
                dropdown.close()
                return
            case Qt.Key_Enter:
            case Qt.Key_Return:
            case Qt.Key_Space:
                dropdown.choose(next)
                return
            case Qt.Key_Home: next = 0; break
            case Qt.Key_End: next = effectiveItems.length - 1; break
            case Qt.Key_Up: --next; break
            case Qt.Key_Down: ++next; break
            default: return
            }
            pointerSelectedIndex = -1
            semanticSelectedIndex = boundedItemIndex(next)
            syncListSelection()
            popupMenuList.positionViewAtIndex(semanticSelectedIndex, ListView.Contain)
        }
    }
}
