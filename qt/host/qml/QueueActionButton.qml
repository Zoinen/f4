pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

F4Button {
    id: button
    required property string iconName
    property color iconColor: hostWindow.textColor
    readonly property bool f4Themed: true
    readonly property bool iconOnly: text === ""

    focusPolicy: Qt.StrongFocus
    variant: iconOnly ? "tool" : "standard"
    iconSize: iconOnly ? 17 : 16
    iconSource: hostWindow.lucideIconSource(iconName, iconSize,
                                            enabled ? iconColor : hostWindow.mutedText)
    cornerRadius: snap(6)
    height: snap(Math.max(32, hostWindow.dialogControlHeight))
    width: iconOnly ? height : implicitWidth
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
