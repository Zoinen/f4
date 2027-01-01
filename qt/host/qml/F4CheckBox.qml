pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T

T.CheckBox {
    id: control

    readonly property var dialogColors: dialogColorContext.colors
    DialogColorContext {
        id: dialogColorContext
        control: control
    }

    property ApplicationWindow hostWindow: (control.Window.window as ApplicationWindow) || null
    property bool semanticFocus: false
    property bool fitFocusFrameToLabel: false
    property string mnemonicHotkey: ""
    property string leadingIconName: ""
    readonly property real leadingIconInset: leadingIconName ? leadingIcon.width + spacing : 0
    readonly property bool focusHighlighted:
        control.enabled
        && (control.semanticFocus || control.visualFocus || control.activeFocus)

    function snap(val) {
        return hostWindow ? hostWindow.snapPx(val) : Math.round(val)
    }

    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    font: control.hostWindow ? control.hostWindow.font : Qt.font({})
    spacing: snap(9)
    leftPadding: 0
    implicitHeight: snap(25)

    background: Rectangle {
        id: focusFrame
        objectName: control.objectName ? (control.objectName + "FocusFrame")
                                       : "checkBoxFocusFrame"
        readonly property color testBorderColor: border.color
        readonly property real testBorderWidth: border.width
        // Derive the ring from the indicator, not the row: fractional-DPR
        // centering can otherwise split its vertical space into unequal pixels.
        readonly property real indicatorGap: control.snap(2)
        x: control.indicator.x - indicatorGap
        y: control.indicator.y - indicatorGap
        width: control.fitFocusFrameToLabel
            ? control.snap(Math.min(control.width,
                checkBoxText.x + checkBoxText.leftPadding + checkBoxText.contentWidth)) + 2 * indicatorGap
            : control.snap(control.width) + indicatorGap
        height: control.indicator.height + 2 * indicatorGap
        color: "transparent"
        radius: control.snap(4)
        border.width: control.focusHighlighted
                      ? (control.hostWindow
                         ? control.hostWindow.separatorWidth : 1)
                      : 0
        border.color: control.focusHighlighted
                      ? (control.hostWindow
                         ? control.dialogColors.dialogAccent : "#2c7be5")
                      : (control.hostWindow
                         ? control.dialogColors.controlBorder : "#25303d")
        transform: Translate {
            x: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetX(
                     focusFrame, control.hostWindow.contentItem) : 0
            y: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetY(
                     focusFrame, control.hostWindow.contentItem) : 0
        }

        Behavior on border.color { ColorAnimation { duration: 90 } }
    }

    indicator: Rectangle {
        objectName: control.objectName ? (control.objectName + "Indicator")
                                       : "checkBoxIndicator"
        readonly property color testBorderColor: border.color
        x: 0
        anchors.verticalCenter: parent.verticalCenter
        width: control.snap(18)
        height: control.snap(18)
        radius: control.snap(3)
        transform: Translate {
            x: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetX(
                     control.indicator, control.hostWindow.contentItem) : 0
            y: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetY(
                     control.indicator, control.hostWindow.contentItem) : 0
        }
        color: {
            if (control.checked)
                return control.hostWindow ? control.dialogColors.dialogAccent : "#2c7be5"
            if (control.down)
                return control.hostWindow ? control.dialogColors.controlPressedBg : "#334455"
            if (control.hovered)
                return control.hostWindow ? control.dialogColors.controlHoverBg : "#223344"
            return control.hostWindow ? control.dialogColors.controlBg : "#18202a"
        }
        border.width: control.hostWindow ? control.hostWindow.separatorWidth : 1
        border.color: {
            if (control.checked || control.semanticFocus)
                return control.hostWindow ? control.dialogColors.dialogAccent : "#2c7be5"
            return control.hostWindow ? control.dialogColors.controlBorder : "#25303d"
        }

        HostPixelAlignedImage {
            id: checkMark
            objectName: control.objectName ? (control.objectName + "CheckMark")
                                           : "checkBoxCheckMark"
            readonly property real opticalVerticalOffset:
                control.hostWindow
                ? 1 / Math.max(1, control.hostWindow.iconDevicePixelRatio) : 1
            hostWindow: control.hostWindow
            x: control.snap((parent.width - width) / 2)
            y: control.snap((parent.height - height) / 2 + opticalVerticalOffset)
            width: control.snap(12)
            height: control.snap(12)
            sourceSize: Qt.size(12, 12)
            source: control.hostWindow
                    ? control.hostWindow.lucideIconSource(
                          "check", 12, control.dialogColors.dialogBg) : ""
            visible: control.checkState === Qt.Checked
            smooth: false
            mipmap: false
        }

        Rectangle {
            id: partialMark
            objectName: control.objectName ? (control.objectName + "PartialMark")
                                           : "checkBoxPartialMark"
            anchors.centerIn: parent
            width: control.snap(9)
            height: control.snap(2)
            radius: control.snap(1)
            visible: control.tristate
                     && control.checkState === Qt.PartiallyChecked
            color: control.hostWindow ? control.dialogColors.dialogBg : "#0e1318"
            transform: Translate {
                x: control.hostWindow
                   ? control.hostWindow.dialogPixelOffsetX(
                         partialMark, control.hostWindow.contentItem) : 0
                y: control.hostWindow
                   ? control.hostWindow.dialogPixelOffsetY(
                         partialMark, control.hostWindow.contentItem) : 0
            }
        }

        Behavior on color { ColorAnimation { duration: 90 } }
        Behavior on border.color { ColorAnimation { duration: 90 } }
    }

    Loader {
        id: leadingIcon
        active: control.leadingIconName !== "" && control.hostWindow !== null
        x: control.indicator.width + control.spacing
        y: active ? control.hostWindow.centerPx(control.height, height) : 0
        width: control.snap(16)
        height: width
        sourceComponent: HostPixelAlignedImage {
            objectName: control.objectName + "LeadingIcon"
            hostWindow: control.hostWindow
            source: hostWindow.lucideIconSource(control.leadingIconName, 16, checkBoxText.color)
            // Qt scales this logical request before calling the image provider.
            sourceSize: Qt.size(16, 16)
            opacity: checkBoxText.opacity
            smooth: false
        }
    }

    contentItem: Text {
        id: checkBoxText
        objectName: control.objectName ? (control.objectName + "Text")
                                       : "checkBoxText"
        leftPadding: control.indicator.width + control.spacing + control.leadingIconInset
        text: control.hostWindow
              ? control.hostWindow.mnemonicTextWithAccent(control.text, control.mnemonicHotkey, control.dialogColors.dialogAccent)
              : control.text
        textFormat: Text.StyledText
        color: {
            if (!control.enabled)
                return control.hostWindow ? control.hostWindow.mutedText : "#666666"
            return control.hostWindow ? control.hostWindow.textColor : "#ffffff"
        }
        opacity: control.enabled ? 1.0 : 0.55
        font: control.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        transform: Translate {
            x: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetX(
                     checkBoxText, control.hostWindow.contentItem) : 0
            y: control.hostWindow
               ? control.hostWindow.dialogPixelOffsetY(
                     checkBoxText, control.hostWindow.contentItem) : 0
        }
    }
}
