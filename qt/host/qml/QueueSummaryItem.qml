pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T

T.AbstractButton {
    id: tab
    required property OperationsQueueController controller
    required property string statusName
    required property bool condensed
    required property bool iconsOnly
    readonly property ApplicationWindow hostWindow: controller.hostWindow
    readonly property bool all: statusName === "all"
    readonly property int count: controller.counts[statusName] || 0
    readonly property string lucideName: all ? "list" : controller.stateIconName(statusName)
    readonly property bool selected: controller.filterKey === statusName
    readonly property real gap: hostWindow.snapPx(6)
    readonly property real paddingX: hostWindow.snapPx(iconsOnly ? 6 : condensed ? 7 : 12)
    readonly property real iconExtent: hostWindow.snapPx(15)
    readonly property real labelWidth: hostWindow.capacityPx(label.implicitWidth)
    readonly property real numberWidth: hostWindow.capacityPx(counter.implicitWidth)
    readonly property real labeledWidth: 2 * hostWindow.snapPx(12)
        + (all ? 0 : iconExtent + gap) + labelWidth + gap + numberWidth
    readonly property real condensedWidth: 2 * hostWindow.snapPx(7)
        + (all ? labelWidth : iconExtent) + gap + numberWidth

    objectName: "operationsQueueSummary-" + statusName
    visible: all || count > 0 || selected
    width: paddingX * 2 + (icon.visible ? iconExtent : 0)
           + (label.visible ? labelWidth : 0) + (icon.visible && label.visible ? gap : 0)
           + (counter.visible ? gap + numberWidth : 0)
    height: parent.height
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.role: Accessible.PageTab
    Accessible.selected: selected
    Accessible.name: text + " (" + count + ")"
    onClicked: controller.chooseFilter(statusName)

    background: Rectangle {
        color: tab.hovered ? tab.hostWindow.controlHoverBg : "transparent"
        radius: tab.hostWindow.snapPx(4)
        border.width: tab.visualFocus ? tab.hostWindow.separatorWidth : 0
        border.color: tab.controller.liveColor
        Rectangle {
            objectName: tab.objectName + "Indicator"
            visible: tab.selected
            color: tab.controller.liveColor
            width: parent.width
            height: tab.hostWindow.snapPx(2)
            y: parent.height - height
        }
    }

    contentItem: Item {
        HostPixelAlignedImage {
            id: icon
            objectName: tab.objectName + "IconLabel"
            hostWindow: tab.hostWindow
            visible: !tab.all || tab.iconsOnly
            x: tab.paddingX
            y: hostWindow.centerPx(parent.height, height)
            width: tab.iconExtent
            height: width
            sourceSize: Qt.size(15, 15)
            source: hostWindow.lucideIconSource(tab.lucideName, 15,
                tab.all ? hostWindow.chromeText : tab.controller.stateColor(tab.statusName))
        }
        QueueLabel {
            id: label
            objectName: tab.objectName + "Label"
            hostWindow: tab.hostWindow
            visible: !tab.condensed || (tab.all && !tab.iconsOnly)
            x: tab.paddingX + (icon.visible ? tab.iconExtent + tab.gap : 0)
            width: tab.labelWidth
            height: parent.height
            text: tab.text
            color: tab.selected ? hostWindow.textColor : hostWindow.chromeText
            font.weight: Font.Medium
        }
        QueueLabel {
            id: counter
            objectName: tab.objectName + "Text"
            hostWindow: tab.hostWindow
            visible: !tab.iconsOnly
            x: parent.width - width - tab.paddingX
            width: tab.numberWidth
            height: parent.height
            text: String(tab.count)
            color: tab.selected ? tab.controller.liveColor : hostWindow.mutedText
            font.weight: Font.DemiBold
        }
    }

    HoverHandler { cursorShape: Qt.PointingHandCursor }
    F4ToolTip {
        hostWindow: tab.hostWindow
        visible: tab.hovered && tab.condensed
        text: tab.Accessible.name
    }
}
