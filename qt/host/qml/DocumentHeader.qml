pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Rectangle {
    id: documentHeader

    required property ApplicationWindow hostWindow
    required property var documentRoot

    objectName: documentRoot.surfaceObjectName === "documentSurface"
                ? "documentHeader"
                : documentRoot.surfaceObjectName + "Header"
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: parent.top
    anchors.topMargin: documentRoot.surfaceMenuInset
    height: documentRoot.documentHeaderHeight
    visible: documentRoot.showsConsoleTopBar
    color: hostWindow.titleBarBg
    z: 2

    Rectangle {
        id: documentHeaderBackground
        objectName: "documentHeaderBackground"
        anchors.fill: parent
        color: documentHeader.hostWindow.panelPathBg
        z: 0
    }

    Rectangle {
        id: documentHeaderSeparator
        objectName: "documentHeaderSeparator"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: documentHeader.hostWindow.separatorWidth
        color: documentHeader.hostWindow.separatorColor
    }

    readonly property alias fileIcon: documentHeaderIcon
    DocumentFileIcon {
        id: documentHeaderIcon
        hostWindow: documentHeader.hostWindow
        frame: documentHeader.documentRoot.presentationFrame
        fileName: documentHeader.documentRoot.documentFileName
        showIcon: documentHeader.documentRoot.showsConsoleTopBar
        prefix: documentHeader.objectName
        anchors.left: parent.left
        anchors.leftMargin: documentHeader.hostWindow.panelTextInset
        anchors.verticalCenter: parent.verticalCenter
        z: 1
    }

    Text {
        id: documentHeaderRight
        objectName: documentHeader.documentRoot.surfaceObjectName
                    === "documentSurface"
                    ? "documentHeaderRight"
                    : documentHeader.documentRoot.surfaceObjectName
                      + "HeaderRight"
        anchors.right: parent.right
        anchors.rightMargin: documentHeader.hostWindow.panelTextInset
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(implicitWidth,
                        Math.max(0, parent.width
                                - 2 * documentHeader.hostWindow.panelTextInset))
        text: documentHeader.documentRoot.topBarRightText
        textFormat: Text.PlainText
        renderType: documentHeader.hostWindow.fontRenderType
        color: documentHeader.hostWindow.galleryPathTextColor
        font.family: documentHeader.hostWindow.uiFontFamily
        font.pixelSize: documentHeader.hostWindow.semanticTextFontPixelSize
        horizontalAlignment: Text.AlignRight
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideLeft
        transform: Translate {
            x: documentHeader.documentRoot.pixelOffsetX(documentHeaderRight)
            y: documentHeader.documentRoot.pixelOffsetY(documentHeaderRight)
        }
    }

    TextInput {
        id: documentHeaderLeft
        objectName: documentHeader.documentRoot.surfaceObjectName
                    === "documentSurface"
                    ? "documentHeaderLeft"
                    : documentHeader.documentRoot.surfaceObjectName
                      + "HeaderLeft"
        anchors.left: documentHeaderIcon.visible
                      ? documentHeaderIcon.right : parent.left
        anchors.right: documentHeaderRight.left
        anchors.leftMargin: documentHeaderIcon.visible
                            ? documentHeader.hostWindow.snapPx(7)
                            : documentHeader.hostWindow.panelTextInset
        anchors.rightMargin: documentHeader.hostWindow.panelTextInset
        anchors.verticalCenter: parent.verticalCenter
        text: documentHeader.documentRoot.topBarLeftText
        readOnly: true
        selectByMouse: true
        persistentSelection: true
        cursorVisible: false
        clip: true
        property bool retainsFocusOnShellRefresh: true
        selectionColor: documentHeader.hostWindow.selectedBg
        selectedTextColor: documentHeader.hostWindow.textColor
        renderType: documentHeader.hostWindow.fontRenderType
        color: documentHeader.hostWindow.galleryPathTextColor
        font.family: documentHeader.hostWindow.uiFontFamily
        font.pixelSize: documentHeader.hostWindow.semanticTextFontPixelSize
        verticalAlignment: Text.AlignVCenter
        onTextChanged: {
            deselect()
            cursorPosition = 0
            if (activeFocus)
                documentHeader.hostWindow.focusTarget.forceActiveFocus()
        }
        onActiveFocusChanged: if (!activeFocus) {
            deselect()
            cursorPosition = 0
        }
        Keys.onEscapePressed: event => {
            documentHeader.hostWindow.focusTarget.forceActiveFocus()
            event.accepted = true
        }
        HoverHandler { cursorShape: Qt.IBeamCursor }
        transform: Translate {
            x: documentHeader.documentRoot.pixelOffsetX(documentHeaderLeft)
            y: documentHeader.documentRoot.pixelOffsetY(documentHeaderLeft)
        }
    }
}
