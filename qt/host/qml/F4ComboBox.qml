pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import QtQuick.Controls.impl

T.ComboBox {
    id: control

    readonly property var dialogColors: dialogColorContext.colors
    DialogColorContext {
        id: dialogColorContext
        control: control
    }

    property ApplicationWindow hostWindow: (control.Window.window as ApplicationWindow) || null
    property bool semanticFocus: false
    // Go owns editing for semantic controls.  Keep this presentation hint
    // separate from Qt Quick Controls' editable property: enabling the latter
    // changes the template's popup/content lifecycle even though this control
    // intentionally projects Go's text and selection state.
    property bool textEditable: false
    property bool externallyOwnedPopup: false
    property real leadingPreviewWidth: 0
    signal externalPopupRequested()

    function snap(val) {
        return hostWindow ? hostWindow.snapPx(val) : Math.round(val)
    }

    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    font: control.hostWindow ? control.hostWindow.font : Qt.font({})
    padding: 0
    implicitHeight: snap(Math.max(30, (contentItem ? contentItem.implicitHeight : 0) + 12))
    implicitWidth: snap(160)
    Layout.preferredHeight: implicitHeight
    Layout.minimumHeight: implicitHeight
    Layout.maximumHeight: implicitHeight

    readonly property string popupObjectNamePrefix: control.objectName

    contentItem: Text {
        id: comboText
        objectName: control.objectName ? (control.objectName + "Text")
                                       : "comboBoxText"
        leftPadding: control.snap(10 + control.leadingPreviewWidth)
        rightPadding: control.snap(30)
        text: control.displayText
        textFormat: Text.PlainText
        color: control.hostWindow
               ? (control.enabled ? control.hostWindow.textColor : control.hostWindow.mutedText)
               : (control.enabled ? "#ffffff" : "#666666")
        font: control.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        transform: Translate {
            x: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetX(
                     comboText, control.hostWindow.contentItem) : 0
            y: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetY(
                     comboText, control.hostWindow.contentItem) : 0
        }

    }

    indicator: Image {
        id: comboIndicator
        objectName: control.objectName ? (control.objectName + "Indicator") : ""
        readonly property url rasterizedIconSource:
            control.hostWindow
            ? control.hostWindow.lucideIconSource(
                "chevron-down", 14,
                control.enabled && control.hovered ? control.hostWindow.textColor : control.hostWindow.mutedText)
            : ""
        x: control.snap(control.width - width - 10)
        y: control.snap((control.height - height) / 2)
        width: control.snap(14)
        height: control.snap(14)
        source: rasterizedIconSource
        smooth: false
        transform: Translate {
            x: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetX(
                     comboIndicator, control.hostWindow.contentItem) : 0
            y: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetY(
                     comboIndicator, control.hostWindow.contentItem) : 0
        }
    }

    background: Rectangle {
        objectName: control.objectName ? (control.objectName + "Background") : ""
        readonly property color testBorderColor: border.color
        radius: control.snap(4)
        color: {
            if (!control.enabled)
                return control.hostWindow ? control.dialogColors.dialogBg : "#18202a"
            if (control.down)
                return control.hostWindow ? control.dialogColors.controlPressedBg : "#334455"
            if (control.hovered)
                return control.hostWindow ? control.dialogColors.controlHoverBg : "#223344"
            return control.hostWindow ? control.dialogColors.controlBg : "#18202a"
        }
        border.width: control.hostWindow ? control.hostWindow.separatorWidth : 1
        border.color: {
            if (control.enabled && (control.semanticFocus || control.visualFocus || control.activeFocus))
                return control.hostWindow ? control.dialogColors.dialogAccent : "#2c7be5"
            return control.hostWindow ? control.dialogColors.controlBorder : "#25303d"
        }
    }

    popup: T.Popup {
        id: choicePopup
        readonly property PopupKeyContext keyContext: PopupKeyContext {
            popup: choicePopup
            enabled: !control.externallyOwnedPopup


            supportsActivation: true
            activation: control.highlightedIndex >= 0
            space: true
        }
        enabled: !control.externallyOwnedPopup
        y: control.snap(control.height + 4)
        width: control.snap(control.width)
        implicitHeight: control.snap(Math.min(contentItem.implicitHeight + topPadding + bottomPadding,
            control.hostWindow ? Math.max(0, control.hostWindow.height - topMargin - bottomMargin) : 240))
        margins: control.snap(6)
        topMargin: control.hostWindow?.menuTop ?? margins
        bottomMargin: control.hostWindow?.menuBottom !== undefined
                      ? control.hostWindow.height - control.hostWindow.menuBottom : margins
        padding: control.snap(4)

        background: Rectangle {
            objectName: control.popupObjectNamePrefix
                       ? (control.popupObjectNamePrefix + "PopupBackground") : ""
            radius: control.snap(5)
            color: control.hostWindow ? control.dialogColors.dialogHeaderBg : "#1c2430"
            border.width: control.hostWindow ? control.hostWindow.separatorWidth : 1
            border.color: control.hostWindow ? control.dialogColors.controlBorder : "#25303d"
        }

        contentItem: ListView {
            readonly property var dialogColors: control.dialogColors
            objectName: control.popupObjectNamePrefix
                       ? (control.popupObjectNamePrefix + "PopupList") : ""
            clip: true
            implicitHeight: control.snap(contentHeight)
            // Keep the DelegateModel attached while the popup is closed. A
            // null-to-DelegateModel swap during open can leave Qt's incubator
            // with only the current row materialized, so a selected item in
            // the middle of the list hides its neighbours. The popup itself
            // remains disabled for Go-owned combos and therefore does not
            // create a visible surface until its owner explicitly opens it.
            model: control.delegateModel
            currentIndex: control.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
            DropdownWheelHandler { viewport: parent }

            ScrollBar.vertical: F4ScrollBar {
                hostWindow: control.hostWindow
                visible: size < 1
                policy: ScrollBar.AsNeeded
                thickness: 6
            }
        }
    }

    delegate: T.ItemDelegate {
        id: itemDelegate
        objectName: control.objectName ? (control.objectName + "Item") : ""
        required property int index
        required property var model
        width: control.snap(control.width - 8)
        height: control.snap(30)
        highlighted: control.highlightedIndex === index
        readonly property var catalogIcon: model && model.details ? model.details : ({})
        readonly property bool hasCatalogIcon: catalogIcon.iconTheme !== undefined

        Loader {
            active: itemDelegate.hasCatalogIcon && !!control.hostWindow
            x: control.snap(6)
            y: control.snap((itemDelegate.height - height) / 2)
            width: control.snap(22)
            height: width
            sourceComponent: HostPixelAlignedImage {
                objectName: control.popupObjectNamePrefix + "PopupItemIcon-" + itemDelegate.index
                hostWindow: control.hostWindow
                visible: source.toString() !== ""
                fillMode: Image.PreserveAspectFit
                sourceSize: Qt.size(Math.round(width * hostWindow.dpr), Math.round(height * hostWindow.dpr))
                source: hostWindow.iconProvider
                        && typeof hostWindow.iconProvider.catalogIconSource === "function"
                    ? hostWindow.iconProvider.catalogIconSource(
                        itemDelegate.catalogIcon.iconTheme, itemDelegate.catalogIcon.iconReference,
                        22, hostWindow.dpr) : ""
            }
        }

        contentItem: Text {
            id: comboPopupText
            objectName: control.popupObjectNamePrefix
                        ? (control.popupObjectNamePrefix + "PopupItemText-"
                           + itemDelegate.index)
                        : "comboBoxPopupItemText-" + itemDelegate.index
            leftPadding: control.snap(itemDelegate.hasCatalogIcon ? 34 : 8)
            text: {
                if (control.textRole !== "")
                    return control.textAt(itemDelegate.index)
                if (itemDelegate.model && itemDelegate.model.name !== undefined)
                    return itemDelegate.model.name
                if (itemDelegate.model && itemDelegate.model.text !== undefined)
                    return itemDelegate.model.text
                // Primitive lists use a Qt model wrapper, not a string row.
                return control.textAt(itemDelegate.index)
            }
            color: control.hostWindow
               ? (control.enabled ? control.hostWindow.textColor : control.hostWindow.mutedText)
               : (control.enabled ? "#ffffff" : "#666666")
            font: control.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            transform: Translate {
                x: control.hostWindow
                   ? control.hostWindow.dialogPixelOffsetX(
                         comboPopupText, control.hostWindow.contentItem) : 0
                y: control.hostWindow
                   ? control.hostWindow.dialogPixelOffsetY(
                         comboPopupText, control.hostWindow.contentItem) : 0
            }
        }

        background: Rectangle {
            radius: control.snap(3)
            color: itemDelegate.highlighted
                   ? (control.hostWindow ? control.dialogColors.selectedBg : "#2c7be5")
                   : itemDelegate.hovered
                     ? (control.hostWindow ? control.dialogColors.controlHoverBg : "#223344") : "transparent"
        }
    }

    MouseArea {
        id: editableCursorArea
        objectName: control.objectName
                    ? (control.objectName + "EditableCursorArea") : ""
        anchors.fill: parent
        z: 10
        enabled: control.textEditable && control.enabled
        acceptedButtons: Qt.NoButton
        hoverEnabled: true
        // Qt's template content is intentionally a projection of Go's
        // semantic model.  This no-button hover area still exposes the
        // correct native text-edit cursor for editable combos without
        // intercepting the click/key path.
        cursorShape: Qt.IBeamCursor
    }

    MouseArea {
        anchors.fill: parent
        z: 20
        enabled: control.externallyOwnedPopup && control.enabled
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        cursorShape: Qt.ArrowCursor
        preventStealing: true
        onClicked: control.externalPopupRequested()
    }

}
