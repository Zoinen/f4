pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import QtQuick.Controls.impl
import QtQuick.Layouts
import ZoinGallery 1.0 as ZG

Rectangle {
    id: panelHeader
    readonly property bool retainsFocusOnShellRefresh: true
    required property ApplicationWindow hostWindow
    required property Item panelView
    required property QtObject galleryController
    required property Item focusTarget
    required property var panel
    objectName: "panelHeader-" + Number(panel.side || 0)
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: parent.top
    visible: hostWindow.panelPathBarsVisible
    height: visible ? hostWindow.panelPathRowHeight : 0
    // Keep the panel header color as a translucent foreground over
    // the same chrome surface used by the title bar.
    color: hostWindow.titleBarBg
    z: 2

    // The outside-click planes cover the buttons while a menu is open, so
    // route their hover through the same overlay coordinates as the popups.
    function switchMenuAt(overlay, x, y) {
        const over = function(button) {
            const position = button.mapFromItem(overlay, x, y)
            return button.visible && button.enabled
                    && position.x >= 0 && position.x < button.width
                    && position.y >= 0 && position.y < button.height
        }
        if (rendererMenu.opened && over(sortButton)) {
            rendererMenu.close()
            sortMenu.open()
        } else if (sortMenu.opened && over(presentationButton)) {
            sortMenu.close()
            rendererMenu.open()
        }
    }

    Rectangle {
        id: panelHeaderPanelBackground
        objectName: "panelHeaderPanelBackground-"
                    + Number(panel.side || 0)
        anchors.fill: parent
        color: hostWindow.panelPathBg
        z: 0
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: hostWindow.separatorWidth
        color: hostWindow.separatorColor
    }

    Item {
        id: panelPathArea
        anchors.left: parent.left
        anchors.right: sortButton.left
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: hostWindow.panelTextInset
        anchors.rightMargin: hostWindow.panelTextInset
        height: Math.min(parent.height - 4, 32)
        clip: true

        ZG.Button {
            id: panelDriveButton
            objectName: "panelDriveButton-" + Number(panel.side || 0)
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: hostWindow.snapPx(24)
            leftPadding: 0
            topPadding: 0
            rightPadding: 0
            bottomPadding: 0
            focusPolicy: Qt.NoFocus
            hoverEnabled: true

            contentItem: Item {
                HostPixelAlignedImage {
                hostWindow: panelView.hostWindow
                    id: panelDriveButtonIcon
                    objectName: "panelDriveButtonIcon-"
                                + Number(panel.side || 0)
                    anchors.centerIn: parent
                    width: panelPathControl.driveIconSize
                    height: panelPathControl.driveIconSize
                    smooth: false
                    mipmap: false
                    alignmentRevision: panelDriveButton.x
                                       + panelDriveButton.y
                                       + panelDriveButton.width
                                       + panelDriveButton.height
                                       + panelPathArea.width
                                       + panelPathArea.height
                    source: panel.pathIcon ? hostWindow.semanticMenuIconSource(String(panel.pathIcon), 18, hostWindow.galleryPathTextColor)
                            : panelPathControl.currentDriveIconSource
                }
            }

            background: Rectangle {
                radius: 4
                color: panelDriveButton.down
                       ? hostWindow.galleryPathItemPressedColor
                       : panelDriveButton.hovered
                         ? hostWindow.galleryPathHoverColor : "transparent"
            }

            onClicked: hostWindow.action({
                "action": "panel.driveMenu",
                "side": Number(panel.side || 0)
            })
        }

        ZG.PathControl {
            id: panelPathControl
            textContextMenuHandler: (field, point) => {
                pathEditMenu.editor = field
                pathEditMenu.openAt(field, point)
            }
            objectName: "panelPathTitle-" + Number(panel.side || 0)
            anchors.left: panelDriveButton.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            anchors.rightMargin: panelView.loadingIndicatorVisible ? 18 : 0
            backgroundOnHoverOnly: true
            // Keep the drive-to-breadcrumb gap inside the hover/click area.
            leadingInset: hostWindow.snapPx(4)
            showDriveIcon: false
            // Remote panels can expose a Windows-native path even
            // when the Qt host itself is running on another OS.
            windowsPathSeparators:
                Qt.platform.os === "windows"
                || String(panel.path || "").indexOf("\\") >= 0
            breadcrumbFontPixelSize: hostWindow.semanticTextFontPixelSize
            breadcrumbFontFamily: hostWindow.uiFontFamily
            compactBreadcrumbs: hostWindow.compactBreadcrumbs
            pathBackgroundColor: hostWindow.galleryPathBackgroundColor
            pathSurfaceColor: Qt.tint(Qt.tint(hostWindow.titleBarBg,
                                              hostWindow.panelPathBg),
                                      hostWindow.galleryPathBackgroundColor)
            pathTextColor: hostWindow.galleryPathTextColor
            pathHoveredColor: hostWindow.galleryPathItemHoverColor
            pathItemHoveredColor: hostWindow.galleryPathItemHoverColor
            pathItemPressedColor: hostWindow.galleryPathItemPressedColor
            devicePixelRatio: hostWindow.iconDevicePixelRatio
            alignmentRevision: panelView.x + panelView.y
                               + panelView.width + panelView.height
                               + hostWindow.panelSplitRatio
            breadcrumbSeparatorIconSource:
                hostWindow.lucideIconSource(
                    "chevron-right", 12,
                    Qt.rgba(hostWindow.galleryPathTextColor.r,
                            hostWindow.galleryPathTextColor.g,
                            hostWindow.galleryPathTextColor.b,
                            hostWindow.galleryPathTextColor.a * 0.5))
            localDriveIconSource:
                hostWindow.lucideIconSource(
                    "hard-drive", 18, hostWindow.galleryPathTextColor)
            networkDriveIconSource:
                hostWindow.lucideIconSource(
                    "network", 18, hostWindow.galleryPathTextColor)
            text: hostWindow.cleanText(panel.title || panel.path)
            navigationPath: String(panel.path || "")
            rootBreadcrumbLabel: {
                const prefix = panelPathControl.uriPrefix(navigationPath).toLowerCase()
                if (prefix === "android://")
                    return "Android"
                if (prefix === "ios://")
                    return "iOS"
                if (prefix === "ai://")
                    return "AI"
                if (prefix === "net://")
                    return "Network"
                return ""
            }
            function requestPathNavigation(path, typed) {
                const action = {
                    "action": "panel.navigatePath",
                    "side": Number(panel.side || 0),
                    "path": String(path)
                }
                if (typed)
                    action.typed = true
                hostWindow.action(action)
            }
            navigationHandler: path => panelPathControl.requestPathNavigation(path, false)
            pathInputHandler: path => panelPathControl.requestPathNavigation(path, true)
            onEditModeChanged: {
                if (!editMode)
                    focusTarget.forceActiveFocus()
            }
        }

        Text {
            id: panelLoadingIndicator
            objectName: "panelLoadingIndicator-"
                        + Number(panel.side || 0)
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: panelView.loadingIndicatorVisible
            text: panelView.loadingIndicatorFrames[
                      panelView.loadingIndicatorFrame]
            color: hostWindow.mutedText
            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(13) : 13)
            font.family: hostWindow.uiFontFamily
        }
    }

    ToolButton {
        id: sortButton
        HoverHandler { id: sortButtonHover; cursorShape: Qt.ArrowCursor; blocking: false }
        objectName: "panelSortButton-" + Number(panel.side || 0)
        readonly property real snappedContentWidth:
            hostWindow.snapPx(sortButtonContent.implicitWidth)
        anchors.right: presentationButton.left
        anchors.rightMargin: hostWindow.snapPx(4)
        y: hostWindow.snapPx((parent.height - height) / 2)
        width: snappedContentWidth
               + hostWindow.actionButtonHorizontalMargin * 2
        height: hostWindow.snapPx(Math.min(parent.height - 4, 28))
        leftPadding: hostWindow.actionButtonHorizontalMargin
        rightPadding: hostWindow.actionButtonHorizontalMargin
        topPadding: 0
        bottomPadding: 0
        hoverEnabled: true
        focusPolicy: Qt.NoFocus

        F4ToolTip {
            hostWindow: panelView.hostWindow
            visible: sortButton.hovered && !sortMenu.opened
            delay: 500
            timeout: 5000
            text: panelView.sortModeName() === "unsorted"
                  ? "Sorting: Unsorted"
                  : "Sort by " + panelView.sortModeLabel()
                    + (panelView.sortIsAscending()
                       ? " · Ascending" : " · Descending")
        }

        contentItem: Row {
            id: sortButtonContent
            objectName: "panelSortButtonContent-"
                        + Number(panel.side || 0)
            x: hostWindow.snapPx((parent.width - width) / 2)
            y: hostWindow.snapPx((parent.height - height) / 2)
            width: sortButton.snappedContentWidth
            height: hostWindow.snapPx(implicitHeight)
            spacing: hostWindow.snapPx(5)
            property real alignmentRevision:
                sortButton.x + sortButton.y
                + sortButton.width + sortButton.height
            transform: Translate {
                id: sortButtonContentPixelTranslation
                x: hostWindow.iconPixelOffsetX(sortButtonContent)
                y: hostWindow.iconPixelOffsetY(sortButtonContent)
            }

            HostPixelAlignedImage {
                hostWindow: panelView.hostWindow
                objectName: "panelSortDirectionIcon-"
                            + Number(panel.side || 0)
                readonly property string lucideName:
                    panelView.sortDirectionIconName()
                visible: panelView.sortModeName() !== "unsorted"
                width: visible ? hostWindow.snapPx(14) : 0
                height: hostWindow.snapPx(14)
                alignmentRevision: sortButton.x + sortButton.y
                                   + sortButton.width + sortButton.height
                                   + sortButtonContent.x
                                   + sortButtonContent.y
                                   + sortButtonContentPixelTranslation.x
                                   + sortButtonContentPixelTranslation.y
                y: hostWindow.snapPx((parent.height - height) / 2)
                smooth: false
                source: hostWindow.lucideIconSource(
                            lucideName, 14,
                            sortButton.enabled
                            ? hostWindow.chromeText : hostWindow.mutedText)
            }

            Text {
                id: sortButtonLabel
                objectName: "panelSortLabel-"
                            + Number(panel.side || 0)
                y: hostWindow.snapPx((parent.height - height) / 2)
                text: panelView.sortModeLabel()
                color: sortButton.enabled
                       ? hostWindow.chromeText : hostWindow.mutedText
                font.pixelSize: (hostWindow ? hostWindow.uiTextSize(12) : 12)
                font.family: hostWindow.uiFontFamily
            }

            HostPixelAlignedImage {
                hostWindow: panelView.hostWindow
                objectName: "panelSortChevron-"
                            + Number(panel.side || 0)
                width: hostWindow.snapPx(11)
                height: hostWindow.snapPx(11)
                alignmentRevision: sortButton.x + sortButton.y
                                   + sortButton.width + sortButton.height
                                   + sortButtonContent.x
                                   + sortButtonContent.y
                                   + sortButtonContentPixelTranslation.x
                                   + sortButtonContentPixelTranslation.y
                y: hostWindow.snapPx((parent.height - height) / 2)
                smooth: false
                source: hostWindow.lucideIconSource(
                            "chevron-down", 11,
                            sortButton.enabled
                            ? hostWindow.chromeText : hostWindow.mutedText)
            }
        }

        background: Rectangle {
            radius: 5
            color: sortButton.down
                   ? hostWindow.controlPressedBg
                   : sortButtonHover.hovered || sortMenu.opened
                     ? sortMenu.menuHover : "transparent"
            border.width: sortMenu.opened ? 1 : 0
            border.color: hostWindow.panelSelectionBorder
        }

        onClicked: {
            if (sortMenu.opened) {
                sortMenu.close()
                return
            }
            rendererMenu.close()
            sortMenu.open()
        }
    }

    ZG.GalleryDropdownPopup {
        id: sortMenu
        readonly property PopupKeyContext keyContext: PopupKeyContext {
            popup: sortMenu
        }
        height: Math.min(hostWindow.height - hostWindow.snapPx(12),
                         sortMenuColumn.implicitHeight + topPadding + bottomPadding)
        margins: hostWindow.snapPx(6)
        objectName: "panelSortMenu-" + Number(panel.side || 0)
        parent: Overlay.overlay
        width: Math.max(160, hostWindow.repeaterMaxImplicitWidth(
                                  sortChoiceRepeater))
               + leftPadding + rightPadding
        padding: 6
        modal: false
        dim: false
        z: 1001
        focus: false
        closePolicy: Popup.CloseOnEscape
                     | Popup.CloseOnPressOutside
                     | Popup.CloseOnPressOutsideParent

        onAboutToShow: {
            const point = sortButton.mapToItem(
                            hostWindow.contentItem, sortButton.width,
                            sortButton.height + 3)
            x = Math.max(6, Math.min(hostWindow.width - width - 6,
                                    point.x - width))
            y = Math.max(6, Math.min(hostWindow.height - height - 6,
                                    point.y))
        }
        onClosed: Qt.callLater(function() {
            if (rendererMenu.visible || !panelView.panelIsActive || galleryController.viewerVisible
                    || hostWindow.hasBlockingOverlay()
                    || hostWindow.needsFallbackGrid()
                    || hostWindow.hasDocumentSurface()
                    || hostWindow.hasOperationsQueueSurface())
                return
            const galleryHost = panelView.galleryHost()
            if (galleryHost)
                galleryHost.forceActiveFocus()
            else
                focusTarget.forceActiveFocus()
        })

        menuBackground: hostWindow.controlBg
        menuBorder: hostWindow.controlBorder
        menuHover: hostWindow.controlHoverBg

        contentItem: DropdownScrollView {
            id: sortScroll
            menuObjectName: sortMenu.objectName
            hostWindow: panelHeader.hostWindow
            contentHeight: sortMenuColumn.implicitHeight

        Column {
            id: sortMenuColumn
            width: sortScroll.rowWidth
            spacing: 2

            Repeater {
                id: sortChoiceRepeater
                model: panelView.sortChoices

                delegate: Rectangle {
                    id: sortChoice
                    required property var modelData
                    readonly property string choiceMode:
                        String(modelData.mode || "")
                    readonly property bool isHeading:
                        modelData.heading === true
                    objectName: "panelSortChoice-"
                                + hostWindow.cleanText(modelData.mode)
                                + "-" + Number(panel.side || 0)
                    width: sortMenuColumn.width
                    // Content determines the menu's width (see
                    // sortMenu.contentWidth below); this row must
                    // never be narrower than what it needs.
                    implicitWidth: isHeading
                        ? 20 + sortHeadingLabel.implicitWidth
                        : 10 + sortChoiceLeading.implicitWidth
                          + 24 + sortChoiceShortcut.implicitWidth + 10
                    height: isHeading ? 25 : 31
                    radius: 5
                    readonly property bool choiceActive: {
                        if (isHeading)
                            return false
                        if (choiceMode === "groups")
                            return panel.useSortGroups === true
                        if (choiceMode === "group-none")
                            return panel.groupBy !== "FileField"
                        if (choiceMode === "group-reverse")
                            return panel.groupReverse === true
                        if (choiceMode.startsWith("group:"))
                            return panel.groupBy === "FileField"
                                    && panel.groupFileField
                                       === choiceMode.slice("group:".length)
                        if (choiceMode === "file-field-columns"
                                || choiceMode === "file-field-filter")
                            return false
                        return panelView.sortModeName()
                                === hostWindow.cleanText(choiceMode)
                    }
                    HoverHandler { id: sortHover; blocking: false }
                    color: !isHeading && sortHover.hovered
                           ? hostWindow.controlHoverBg : "transparent"

                    Rectangle {
                        visible: sortChoice.isHeading && sortChoice.index > 0
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: 1
                        color: hostWindow.separatorColor
                    }

                    Text {
                        id: sortHeadingLabel
                        objectName: "panelSortHeading-"
                                    + hostWindow.cleanText(modelData.label)
                                    + "-" + Number(panel.side || 0)
                        visible: sortChoice.isHeading
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        height: 20
                        text: hostWindow.cleanText(modelData.label)
                        color: hostWindow.mutedText
                        font.pixelSize: (hostWindow ? hostWindow.uiTextSize(10) : 10)
                        font.family: hostWindow.uiFontFamily
                        font.weight: Font.DemiBold
                        verticalAlignment: Text.AlignVCenter
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(
                                   sortHeadingLabel, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(
                                   sortHeadingLabel, hostWindow.contentItem)
                        }
                    }

                    Row {
                        id: sortChoiceLeading
                        visible: !sortChoice.isHeading
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8

                        // Always reserves its slot so the icon/label
                        // stay aligned across rows regardless of
                        // whether this particular row is the active
                        // choice.
                        Item {
                            width: hostWindow.snapPx(14)
                            height: hostWindow.snapPx(14)
                            anchors.verticalCenter: parent.verticalCenter

                            HostPixelAlignedImage {
                hostWindow: panelView.hostWindow
                                objectName: "panelSortChoiceCheck-"
                                            + hostWindow.cleanText(
                                                  sortChoice.modelData.mode)
                                            + "-" + Number(panel.side || 0)
                                anchors.fill: parent
                                alignmentRevision: sortMenu.x + sortMenu.y
                                                   + sortMenu.width
                                                   + sortMenu.height
                                visible: sortChoice.choiceActive
                                smooth: false
                                source: hostWindow.lucideIconSource(
                                            "check", 14,
                                            hostWindow.dialogAccent)
                            }
                        }

                        HostPixelAlignedImage {
                hostWindow: panelView.hostWindow
                            objectName: "panelSortChoiceIcon-"
                                        + hostWindow.cleanText(
                                              sortChoice.modelData.mode)
                                        + "-" + Number(panel.side || 0)
                            width: hostWindow.snapPx(16)
                            height: hostWindow.snapPx(16)
                            alignmentRevision: sortMenu.x + sortMenu.y
                                               + sortMenu.width
                                               + sortMenu.height
                            anchors.verticalCenter: parent.verticalCenter
                            smooth: false
                            source: hostWindow.lucideIconSource(
                                             hostWindow.cleanText(
                                                 sortChoice.modelData.icon),
                                             16, hostWindow.textColor)
                        }

                        Text {
                            id: sortChoiceLabel
                            transform: Translate {
                                x: hostWindow.dialogPixelOffsetX(sortChoiceLabel, hostWindow.contentItem)
                                y: hostWindow.dialogPixelOffsetY(sortChoiceLabel, hostWindow.contentItem)
                            }
                            objectName: "panelSortChoiceLabel-"
                                        + hostWindow.cleanText(
                                              sortChoice.modelData.mode)
                                        + "-" + Number(panel.side || 0)
                            anchors.verticalCenter: parent.verticalCenter
                            text: hostWindow.cleanText(sortChoice.modelData.label)
                            color: hostWindow.textColor
                            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(12) : 12)
                            font.family: hostWindow.uiFontFamily
                        }
                    }

                    Text {
                        id: sortChoiceShortcut
                        objectName: "panelSortChoiceShortcut-" + sortChoice.modelData.mode + "-" + Number(panel.side || 0)
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(sortChoiceShortcut, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(sortChoiceShortcut, hostWindow.contentItem)
                        }
                        visible: !sortChoice.isHeading
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: hostWindow.cleanText(
                                  sortChoice.modelData.shortcut)
                        color: hostWindow.mutedText
                        font.pixelSize: (hostWindow ? hostWindow.uiTextSize(10) : 10)
                        font.family: hostWindow.uiFontFamily
                    }

                    MouseArea {
                        id: sortChoicePointer
                        anchors.fill: parent
                        enabled: !sortChoice.isHeading
                        hoverEnabled: true
                        cursorShape: Qt.ArrowCursor
                        onClicked: {
                            panelView.chooseSort(sortChoice.modelData)
                            sortMenu.close()
                        }
                    }
                }
            }
        }
    }

    }

    ToolButton {
        id: presentationButton
        HoverHandler { id: rendererButtonHover; cursorShape: Qt.ArrowCursor; blocking: false }
        objectName: "panelRendererButton-" + Number(panel.side || 0)
        anchors.right: parent.right
        anchors.rightMargin: hostWindow.panelTextInset
        anchors.verticalCenter: parent.verticalCenter
        width: presentationButtonContent.implicitWidth
               + hostWindow.actionButtonHorizontalMargin * 2
        height: Math.min(parent.height - 4, 28)
        leftPadding: hostWindow.actionButtonHorizontalMargin
        rightPadding: hostWindow.actionButtonHorizontalMargin
        topPadding: 0
        bottomPadding: 0
        hoverEnabled: true
        focusPolicy: Qt.NoFocus
        // Once the renderer popup is open its contents are the
        // active explanation.  Keeping the delayed button tooltip
        // alive above the popup creates a detached black label that
        // overlaps the menu and obscures the first interaction.
        F4ToolTip {
            hostWindow: panelView.hostWindow
            objectName: "panelRendererToolTip-"
                        + Number(panel.side || 0)
            visible: presentationButton.hovered
                     && !rendererMenu.opened
            delay: 500
            timeout: 5000
            text: "Panel view mode"
        }

        contentItem: Row {
            id: presentationButtonContent
            objectName: "panelRendererButtonContent-"
                        + Number(panel.side || 0)
            anchors.centerIn: parent
            spacing: 5

            HostPixelAlignedImage {
                hostWindow: panelView.hostWindow
                objectName: "panelRendererButtonIcon-"
                            + Number(panel.side || 0)
                readonly property string lucideName:
                    panelView.rendererButtonIconName()
                width: hostWindow.snapPx(16)
                height: hostWindow.snapPx(16)
                alignmentRevision: presentationButton.x
                                   + presentationButton.y
                                   + presentationButton.width
                                   + presentationButton.height
                                   + presentationButtonContent.x
                                   + presentationButtonContent.y
                y: hostWindow.snapPx((parent.height - height) / 2)
                smooth: false
                source: hostWindow.lucideIconSource(
                            lucideName, 16, hostWindow.chromeText)
            }

            HostPixelAlignedImage {
                hostWindow: panelView.hostWindow
                objectName: "panelRendererButtonChevron-"
                            + Number(panel.side || 0)
                readonly property string lucideName: "chevron-down"
                width: hostWindow.snapPx(11)
                height: hostWindow.snapPx(11)
                alignmentRevision: presentationButton.x
                                   + presentationButton.y
                                   + presentationButton.width
                                   + presentationButton.height
                                   + presentationButtonContent.x
                                   + presentationButtonContent.y
                y: hostWindow.snapPx((parent.height - height) / 2)
                smooth: false
                source: hostWindow.lucideIconSource(
                            lucideName, 11, hostWindow.chromeText)
            }
        }

        background: Rectangle {
            radius: 5
            color: presentationButton.down
                   ? hostWindow.controlPressedBg
                   : rendererButtonHover.hovered || rendererMenu.opened
                     ? hostWindow.controlHoverBg : "transparent"
            border.width: rendererMenu.opened ? 1 : 0
            border.color: hostWindow.panelSelectionBorder
        }

        onClicked: {
            if (rendererMenu.opened) {
                rendererMenu.close()
                return
            }
            sortMenu.close()
            rendererMenu.open()
        }
    }

    TextEditContextMenu {
        id: pathEditMenu
        objectName: "pathEditMenu-" + Number(panel.side || 0)
        hostWindow: panelHeader.hostWindow
    }

    readonly property bool panelMenuVisible: rendererMenu.visible || sortMenu.visible

    PanelRendererMenu {
        id: rendererMenu
        siblingMenuVisible: sortMenu.visible
        hostWindow: panelHeader.hostWindow
        panelView: panelHeader.panelView
        galleryController: panelHeader.galleryController
        focusTarget: panelHeader.focusTarget
        anchorItem: presentationButton
        panel: panelHeader.panel
    }

    MouseArea {
        // Popup.CloseOnPressOutside is not delivered reliably when a
        // non-windowed popup is parented to Overlay.overlay above the
        // persistent panel/grid pointer layers. Put a transparent
        // dismiss plane immediately below the popup instead: popup
        // contents still receive their input, every outside press is
        // consumed here and cannot also move the file-panel cursor.
        parent: Overlay.overlay
        anchors.fill: parent
        visible: rendererMenu.opened
        enabled: visible
        hoverEnabled: true
        onPositionChanged: mouse => panelHeader.switchMenuAt(parent, mouse.x, mouse.y)
        z: 1000
        acceptedButtons: Qt.LeftButton | Qt.RightButton
                         | Qt.MiddleButton
        onPressed: rendererMenu.close()
    }

    MouseArea {
        parent: Overlay.overlay
        anchors.fill: parent
        visible: sortMenu.opened
        enabled: visible
        hoverEnabled: true
        onPositionChanged: mouse => panelHeader.switchMenuAt(parent, mouse.x, mouse.y)
        z: 1000
        acceptedButtons: Qt.LeftButton | Qt.RightButton
                         | Qt.MiddleButton
        onPressed: sortMenu.close()
    }

}
