pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import QtQuick.Layouts
import "ViewerKeys.js" as ViewerKeys

Rectangle {
    id: quickRoot
    required property ApplicationWindow hostWindow
    required property Item keyTarget
    required property Item menuBar
    property var galleryController: null
    required property var quickView
    readonly property bool nativeMedia: quickView.imageRenderer === "gallery"
        && (previewKind === "image" || previewKind === "video")
    readonly property int side: Number(quickView.side || 0)
    readonly property var documentFrame:
        quickView.surface || ({})
    readonly property string previewKind:
        hostWindow.cleanText(quickView.previewKind).toLowerCase()
    readonly property bool showsDocument:
        previewKind === "text" || previewKind === "binary"
        || previewKind === "hex" || previewKind === "provider"
        || previewKind === "document"
        || (previewKind === "" && documentFrame.rows !== undefined)
    readonly property bool formatted: previewKind === "office" || previewKind === "markdown"
    readonly property bool fileHeader: formatted || previewKind === "text" || previewKind === "hex"
                                      || previewKind === "binary" || previewKind === "loading"
                                      || previewKind === "pending"
    // Older cores also provide console rows for text previews.
    readonly property var effectiveHeaderRows:
        fileHeader ? [] : quickView.headerRows || []
    readonly property var directoryRows: {
        if (documentFrame.windowRows !== undefined)
            return documentFrame.windowRows || []
        return documentFrame.rows || []
    }

    function handleKey(event) {
        if (!visible || !quickView.active || !formatted || !reader.item) return false
        // Tab still switches panels. F3 expands the selected file via the core.
        if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab
                || event.key === Qt.Key_F3 || ViewerKeys.isKeypad5(event)) return false
        return reader.item.handleKey(event)
    }

    objectName: "quickViewPanel-" + side
    x: hostWindow.nativePanelX(side)
    y: hostWindow.snapPx(hostWindow.menuBarHeight)
    width: hostWindow.snapPx(hostWindow.nativePanelWidth(side))
    height: hostWindow.nativePanelHeight(side, hostWindow.menuBarHeight)
    color: "transparent"
    border.width: 0
    clip: true
    z: 3

    Rectangle {
        id: quickTitle
        objectName: "quickViewTitle-" + quickRoot.side
        visible: !quickRoot.nativeMedia
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: hostWindow.panelPathRowHeight
        readonly property bool usesPanelBackground: quickRoot.fileHeader
                                                    || quickRoot.previewKind === "directory"
        color: usesPanelBackground ? hostWindow.titleBarBg : "transparent"
        readonly property real inset: hostWindow.snapPx(quickRoot.fileHeader
                                                       ? hostWindow.panelTextInset : 8)

        // Match FilePanelChrome's translucent path tint over the title bar.
        Rectangle {
            objectName: "quickViewTitleBackground-" + quickRoot.side
            anchors.fill: parent
            visible: quickTitle.usesPanelBackground
            color: quickRoot.hostWindow.panelPathBg
        }

        DocumentFileIcon {
            id: quickIcon
            hostWindow: quickRoot.hostWindow
            frame: quickRoot.documentFrame
            fileName: quickRoot.hostWindow.cleanText(quickRoot.quickView.name)
            showIcon: quickRoot.fileHeader
            prefix: "quickViewHeader" + quickRoot.side
            anchors.left: parent.left
            anchors.leftMargin: quickTitle.inset
            anchors.verticalCenter: parent.verticalCenter
        }

        Text {
            id: quickName
            objectName: "quickViewTitleText-" + quickRoot.side
            anchors.left: quickIcon.visible ? quickIcon.right : parent.left
            anchors.leftMargin: quickIcon.visible ? quickRoot.hostWindow.snapPx(7) : quickTitle.inset
            anchors.right: quickSize.visible ? quickSize.left : parent.right
            anchors.rightMargin: quickTitle.inset
            height: parent.height
            text: hostWindow.cleanText(quickRoot.fileHeader
                                       ? quickRoot.quickView.name : quickRoot.quickView.title)
            textFormat: Text.PlainText
            renderType: hostWindow.fontRenderType
            color: quickRoot.quickView.active === true
                   ? hostWindow.activeBorder : hostWindow.textColor
            font.family: hostWindow.uiFontFamily
            font.pixelSize: hostWindow.semanticTextFontPixelSize
            font.bold: !quickRoot.fileHeader
            horizontalAlignment: quickRoot.fileHeader ? Text.AlignLeft : Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideMiddle
            transform: Translate {
                x: quickRoot.hostWindow.dialogPixelOffsetX(quickName, quickRoot.hostWindow.contentItem)
                y: quickRoot.hostWindow.dialogPixelOffsetY(quickName, quickRoot.hostWindow.contentItem)
            }
        }

        Text {
            id: quickSize
            objectName: "quickViewSizeText-" + quickRoot.side
            visible: quickRoot.fileHeader && text !== ""
            anchors.right: parent.right
            anchors.rightMargin: quickTitle.inset
            // Reserve the native font's overhang before snapping the right edge.
            width: hostWindow.snapPx(Math.min(Math.ceil(implicitWidth) + 2, parent.width * 0.45))
            height: parent.height
            text: hostWindow.cleanText(quickRoot.quickView.sizeText)
            textFormat: Text.PlainText
            renderType: hostWindow.fontRenderType
            color: hostWindow.mutedText
            font.family: hostWindow.uiFontFamily
            font.pixelSize: hostWindow.semanticTextFontPixelSize
            horizontalAlignment: Text.AlignRight
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideLeft
            transform: Translate {
                x: quickRoot.hostWindow.dialogPixelOffsetX(quickSize, quickRoot.hostWindow.contentItem)
                y: quickRoot.hostWindow.dialogPixelOffsetY(quickSize, quickRoot.hostWindow.contentItem)
            }
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: hostWindow.separatorWidth
            color: hostWindow.separatorColor
        }
    }

    Item {
        id: quickHeader
        visible: !quickRoot.nativeMedia
        objectName: "quickViewHeader-" + quickRoot.side
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: quickTitle.bottom
        height: Math.min(4, quickRoot.effectiveHeaderRows.length)
                * Math.max(20, hostWindow.ch)
        clip: true

        Repeater {
            model: quickRoot.effectiveHeaderRows
            delegate: ConsoleRunRow {
                required property int index
                required property var modelData
                hostWindow: quickRoot.hostWindow
                x: 0
                y: index * Math.max(20, hostWindow.ch)
                width: quickHeader.width
                height: Math.max(20, hostWindow.ch)
                runs: modelData.runs || []
                fallbackText: hostWindow.rowText(modelData)
            }
        }
    }

    Item {
        id: quickContent
        visible: !quickRoot.nativeMedia
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: quickHeader.bottom
        anchors.bottom: quickFooter.top
        clip: true

        Loader {
            id: reader
            objectName: "quickViewReader-" + quickRoot.side
            anchors.fill: parent
            // Dropping the frame releases the document. Keep the Office
            // controls across Ctrl+Q toggles, just like the text surface.
            property string mode: ""
            function syncMode() {
                if (quickRoot.previewKind === "pending"
                        || (!quickRoot.quickView.id && mode === "office")) return
                mode = quickRoot.formatted ? quickRoot.previewKind : ""
            }
            Component.onCompleted: syncMode()
            Connections {
                target: quickRoot
                function onPreviewKindChanged() { reader.syncMode() }
            }
            visible: quickRoot.formatted
            sourceComponent: mode === "office" ? office : mode === "markdown" ? markdown : null
        }
        Component {
            id: office
            OfficeSurface {
                embedded: true
                hostWindow: quickRoot.hostWindow
                keyTarget: quickRoot.keyTarget
                frame: quickRoot.quickView.previewKind === "office" ? quickRoot.quickView.surface || ({}) : ({})
            }
        }
        Component {
            id: markdown
            MarkdownSurface {
                embedded: true
                split: false
                hostWindow: quickRoot.hostWindow
                keyTarget: quickRoot.keyTarget
                frame: quickRoot.quickView.previewKind === "markdown" ? quickRoot.quickView.surface || ({}) : ({})
            }
        }

        DocumentSurface {
            id: quickDocument
            hostWindow: quickRoot.hostWindow
            menuBar: quickRoot.menuBar
            // Directory, media and loading frames have their own bodies.
            // Never lay out their rows in the retained document list.
            frame: quickRoot.showsDocument ? quickRoot.documentFrame : ({})
            embedded: true
            interactionActive: quickRoot.visible
                               && quickRoot.showsDocument
            surfaceObjectName: "quickViewDocumentSurface-"
                               + quickRoot.side
            anchors.fill: parent
            visible: quickRoot.showsDocument
        }

        ListView {
            id: quickDirectoryList
            objectName: "quickViewDirectoryList-" + quickRoot.side
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            visible: quickRoot.previewKind === "directory"
            model: quickRoot.directoryRows
            clip: true
            spacing: 1
            interactive: visible
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true

            delegate: ConsoleRunRow {
                required property var modelData
                hostWindow: quickRoot.hostWindow
                width: ListView.view.width
                height: Math.max(20, hostWindow.ch)
                runs: modelData.runs || []
                fallbackText: hostWindow.rowText(modelData)
            }
        }

        Image {
            id: quickImage
            objectName: "quickViewImage-" + quickRoot.side
            anchors.fill: parent
            anchors.margins: 10
            visible: quickRoot.previewKind === "image"
            source: hostWindow.cleanText(quickRoot.quickView.imageSource)
            sourceSize.width: Number(quickRoot.quickView.imageWidth || 0)
            sourceSize.height: Number(quickRoot.quickView.imageHeight || 0)
            asynchronous: true
            cache: true
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
        }

        Text {
            id: quickLoading
            objectName: "quickViewLoading-" + quickRoot.side
            anchors.centerIn: parent
            width: hostWindow.snapPx(Math.max(0, parent.width - 24))
            height: hostWindow.snapPx(implicitHeight)
            visible: quickRoot.previewKind === "loading"
                     || (quickRoot.previewKind === "image"
                         && quickRoot.quickView.loading === true)
            text: hostWindow.cleanText(quickRoot.quickView.label) !== ""
                  ? hostWindow.cleanText(quickRoot.quickView.label)
                  : "Loading…"
            color: hostWindow.mutedText
            textFormat: Text.PlainText
            renderType: hostWindow.fontRenderType
            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(13) : 13)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            transform: Translate {
                x: quickRoot.hostWindow.dialogPixelOffsetX(quickLoading, quickRoot.hostWindow.contentItem)
                y: quickRoot.hostWindow.dialogPixelOffsetY(quickLoading, quickRoot.hostWindow.contentItem)
            }
        }

        Text {
            objectName: "quickViewError-" + quickRoot.side
            anchors.centerIn: parent
            width: Math.max(0, parent.width - 24)
            visible: quickRoot.previewKind === "error"
                     && quickRoot.effectiveHeaderRows.length < 4
                     && hostWindow.cleanText(quickRoot.quickView.error) !== ""
            text: hostWindow.cleanText(quickRoot.quickView.error)
            color: hostWindow.textColor
            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(13) : 13)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }
    }

    Rectangle {
        id: quickFooter
        visible: !quickRoot.nativeMedia && !quickRoot.formatted
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: quickRoot.formatted ? 0 : hostWindow.snapPx(Math.max(24, hostWindow.ch * 1.15))
        color: "transparent"

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: hostWindow.separatorWidth
            color: hostWindow.separatorColor
        }

        Text {
            id: quickViewFooterText
            objectName: "quickViewFooterText-" + side
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(quickViewFooterText, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(quickViewFooterText, hostWindow.contentItem)
            }
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            text: hostWindow.cleanText(quickRoot.documentFrame.loadError
                                       || quickRoot.quickView.bottomHint)
            textFormat: Text.PlainText
            renderType: hostWindow.fontRenderType
            color: hostWindow.mutedText
            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(11) : 11)
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideMiddle
        }
    }

    TapHandler {
        enabled: !quickRoot.nativeMedia
        acceptedButtons: Qt.LeftButton
        gesturePolicy: TapHandler.DragThreshold
        onPressedChanged: if (pressed && quickRoot.formatted && !quickRoot.quickView.active)
            hostWindow.action({action: "panel.activate", side: quickRoot.side})
        onTapped: if (!quickRoot.formatted) hostWindow.action({
            "action": "panel.activate",
            "side": quickRoot.side
        })
    }
}
