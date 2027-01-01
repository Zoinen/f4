pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Text {
    id: label
    required property ApplicationWindow hostWindow

    font.family: hostWindow.uiFontFamily
    font.pixelSize: hostWindow.uiTextSize(13)
    textFormat: Text.PlainText
    color: hostWindow.textColor
    elide: Text.ElideRight
    maximumLineCount: 1
    verticalAlignment: Text.AlignVCenter
    transform: Translate {
        x: label.hostWindow.dialogPixelOffsetX(label, label.hostWindow.contentItem)
        y: label.hostWindow.dialogPixelOffsetY(label, label.hostWindow.contentItem)
    }
}
