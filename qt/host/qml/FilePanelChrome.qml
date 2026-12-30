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
    required property var panel
    objectName: "panelHeader-" + Number(panel.side || 0)
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: parent.top
    visible: hostWindow.panelPathBarsVisible
    // Covering the panel with Quick View also makes this item invisible.
    // Only the path bar setting should resize the retained gallery.
    height: hostWindow.panelPathBarsVisible ? hostWindow.panelPathRowHeight : 0
    // Keep the panel header color as a translucent foreground over
    // the same chrome surface used by the title bar.
    color: hostWindow.titleBarBg
    z: 2
    readonly property alias sortDirectionIcon: sortDirection
    readonly property bool columnMenuOpen: sortMenu.contextAnchor !== null

    function openSortAt(point) {
        rendererMenu.close()
        sortMenu.contextAnchor = point
        sortMenu.open()
    }

    readonly property string panelContextKey: JSON.stringify([panel.side, panel.id, panel.path])
    onPanelContextKeyChanged: {
        if (sortMenu.opened)
            sortMenu.close()
        if (rendererMenu.opened)
            rendererMenu.close()
    }

    function headerDropTarget(levels) {
        return levels === -2 ? upButton : panelPathControl.dropTargetAtLevel(levels)
    }

    function headerDropHit(point) {
        if (!visible || !enabled || !contains(point)
                || !panelPathArea.contains(panelPathArea.mapFromItem(panelHeader, point)))
            return { valid: false }
        const up = upButton.enabled && upButton.contains(upButton.mapFromItem(panelHeader, point))
        const levels = up ? 1 : panelPathControl.dropLevelsAt(
            panelPathControl.mapFromItem(panelHeader, point))
        return { valid: levels >= 0, dropLevels: levels, onUp: up, path: panel.path }
    }

    function dropdownButtonAt(source, x, y) {
        for (const button of [sortButton, presentationButton]) {
            if (button.visible && button.enabled && button.contains(button.mapFromItem(source, x, y)))
                return button
        }
        return null
    }

    // The outside-click planes cover the buttons while a menu is open, so
    // route their hover through the same overlay coordinates as the popups.
    function switchMenuAt(overlay, x, y) {
        const button = dropdownButtonAt(overlay, x, y)
        if (rendererMenu.opened && button === sortButton) {
            rendererMenu.close()
            sortMenu.open()
        } else if (sortMenu.opened && button === presentationButton) {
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
        y: hostWindow.centerPx(parent.height, height)
        anchors.leftMargin: hostWindow.snapPx(hostWindow.panelTextInset)
        anchors.rightMargin: hostWindow.panelTextInset
        height: hostWindow.snapPx(Math.min(parent.height - 4, 32))
        clip: true

        component NavigationButton: F4Button {
            id: nav
            required property string glyph
            required property string command
            hostWindow: panelHeader.hostWindow
            objectName: command + "-" + Number(panelHeader.panel.side || 0)
            variant: "tool"
            flat: true
            hoverEnabled: enabled
            opacity: enabled ? 1 : 0.25
            padding: 0
            width: height
            height: panelDriveButton.height
            iconSize: panelPathControl.driveIconLogicalSize
            iconSource: hostWindow.lucideIconSource(glyph, iconSize, hostWindow.galleryPathTextColor)
            Accessible.name: toolTipText
            background: Rectangle {
                radius: nav.hostWindow.snapPx(4)
                color: !nav.enabled ? "transparent"
                     : nav.down ? nav.hostWindow.galleryPathItemPressedColor
                     : nav.hovered ? nav.hostWindow.galleryPathHoverColor : "transparent"
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: {
                    const point = nav.mapToItem(nav.hostWindow.contentItem, 0, nav.height)
                    nav.hostWindow.action({
                        "action": "panel.navigationMenu",
                        "side": Number(panelHeader.panel.side || 0),
                        "command": nav.command,
                        "x": Math.round(point.x / nav.hostWindow.cw),
                        "y": Math.ceil(point.y / nav.hostWindow.ch)
                    })
                }
            }
            onClicked: hostWindow.action({
                "action": command, "side": Number(panelHeader.panel.side || 0)
            })
        }

        NavigationButton {
            id: backButton
            command: "panel.historyBack"
            glyph: "arrow-left"
            toolTipText: qsTr("Back")
            enabled: panelHeader.panel.canGoBack === true
        }
        NavigationButton {
            id: forwardButton
            anchors.left: backButton.right
            command: "panel.historyForward"
            glyph: "arrow-right"
            toolTipText: qsTr("Forward")
            enabled: panelHeader.panel.canGoForward === true
        }
        NavigationButton {
            id: upButton
            anchors.left: forwardButton.right
            command: "panel.goUp"
            glyph: "arrow-up"
            toolTipText: qsTr("Parent folder")
            enabled: panelHeader.panel.canGoUp === true
        }

        Rectangle {
            id: navigationSeparator
            // The panel divider straddles the panel edge. Back and Up have
            // identical painted bounds, so their outer padding cancels out.
            readonly property real arrowGap: panelPathArea.anchors.leftMargin
                - hostWindow.snapPx(hostWindow.separatorWidth / 2)
            // Lucide leaves 4 of 24 units beside an arrow and 1 beside the
            // disk. A partially painted pixel doesn't count as empty space.
            readonly property real iconPixels: Math.round(height * hostWindow.dpr)
            readonly property real extraInk: (Math.floor(iconPixels * 4 / 24)
                                             - Math.floor(iconPixels / 24)) / hostWindow.dpr
            readonly property real driveGap: hostWindow.snapPx(arrowGap
                + (upButton.width - panelDriveButton.width) / 2 + extraInk)
            objectName: "panelNavigationSeparator-" + Number(panelHeader.panel.side || 0)
            anchors.left: upButton.right
            anchors.leftMargin: arrowGap
            width: hostWindow.separatorWidth
            height: panelPathControl.driveIconSize
            y: hostWindow.centerPx(parent.height, height)
            color: hostWindow.separatorColor
        }

        ZG.Button {
            id: panelDriveButton
            objectName: "panelDriveButton-" + Number(panel.side || 0)
            anchors.left: navigationSeparator.right
            anchors.leftMargin: navigationSeparator.driveGap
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
            // A retained header can switch workspaces even if both panels
            // point to the same folder. Don't carry an unsubmitted edit over.
            readonly property string ownerPanelId: String(panel.id || "")
            onOwnerPanelIdChanged: updatePathField()
            function requestPathNavigation(path, typed) {
                const action = {
                    "action": "panel.navigatePath",
                    "side": Number(panel.side || 0),
                    "path": String(path)
                }
                if (typed)
                    action.typed = true
                hostWindow.action(action, true)
            }
            navigationHandler: path => panelPathControl.requestPathNavigation(path, false)
            pathInputHandler: path => panelPathControl.requestPathNavigation(path, true)
            onEditModeChanged: {
                // Revealing a file can update only the cursor. Return keyboard
                // input to the active panel even without a full scene refresh.
                if (!editMode)
                    hostWindow.restoreSurfaceFocus()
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

    Rectangle {
        objectName: "panelSortSeparator-" + Number(panel.side || 0)
        x: hostWindow.snapPx(sortButton.x - hostWindow.panelTextInset / 2 - width)
        width: navigationSeparator.width
        height: navigationSeparator.height
        y: panelPathArea.y + navigationSeparator.y
        color: navigationSeparator.color
    }

    ToolButton {
        id: sortButton
        HoverHandler { id: sortButtonHover; cursorShape: Qt.ArrowCursor; blocking: false }
        objectName: "panelSortButton-" + Number(panel.side || 0)
        readonly property bool menuExpanded: sortMenu.opened && !panelHeader.columnMenuOpen
        readonly property real snappedContentWidth:
            hostWindow.snapPx(sortButtonContent.implicitWidth)
        anchors.right: presentationButton.left
        anchors.rightMargin: hostWindow.snapPx(4)
        y: hostWindow.snapPx((parent.height - height) / 2)
        width: snappedContentWidth + hostWindow.snapPx(hostWindow.actionButtonHorizontalMargin) * 2
        height: hostWindow.snapPx(Math.min(parent.height - 4, 28))
        leftPadding: hostWindow.actionButtonHorizontalMargin
        rightPadding: hostWindow.actionButtonHorizontalMargin
        topPadding: 0
        bottomPadding: 0
        hoverEnabled: true
        focusPolicy: Qt.NoFocus

        F4ToolTip {
            hostWindow: panelView.hostWindow
            visible: sortButton.hovered && !sortMenu.visible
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
                id: sortDirection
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
                width: Math.ceil(implicitWidth * hostWindow.dpr) / hostWindow.dpr
                height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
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
            radius: hostWindow.snapPx(5)
            color: sortButton.down
                   ? hostWindow.controlPressedBg
                   : sortButtonHover.hovered || sortButton.menuExpanded
                     ? sortMenu.menuHover : "transparent"
            border.width: sortButton.menuExpanded ? hostWindow.separatorWidth : 0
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
        property int keyboardIndex: -1
        property var contextAnchor: null
        property real anchorTop: 0
        y: Math.max(anchorTop, hostWindow.menuTop)
        height: Math.max(0, Math.min(hostWindow.menuBottom - Math.max(anchorTop, hostWindow.menuTop),
                         sortMenuColumn.implicitHeight + topPadding + bottomPadding))
        margins: hostWindow.snapPx(6)
        topMargin: hostWindow.menuTop
        bottomMargin: hostWindow.height - hostWindow.menuBottom
        objectName: "panelSortMenu-" + Number(panel.side || 0)
        parent: Overlay.overlay
        width: hostWindow.snapPx(Math.max(160, hostWindow.repeaterMaxImplicitWidth(
                                  sortChoiceRepeater)) + leftPadding + rightPadding
                                  + (sortScroll.overflow ? sortScroll.ScrollBar.vertical.width : 0))
        padding: hostWindow.snapPx(6)
        modal: false
        dim: false
        z: 1001
        focus: true
        closePolicy: Popup.CloseOnEscape
                     | Popup.CloseOnPressOutside
                     | Popup.CloseOnPressOutsideParent

        function openFields(row) {
            keyboardIndex = row.index
            if (!sortFields.opened) {
                sortFields.anchorItem = row
                sortFields.open()
            }
        }

        function activate(row) {
            if (row.hasSubmenu) {
                openFields(row)
            } else {
                panelView.chooseSort(row.modelData)
                close()
            }
        }

        function handleKey(event) {
            const row = sortChoiceRepeater.itemAt(keyboardIndex)
            if (event.key === Qt.Key_Escape) {
                close()
            } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                const step = event.key === Qt.Key_Up ? -1 : 1
                const count = sortChoiceRepeater.count
                let next = keyboardIndex < 0 && step < 0 ? 0 : keyboardIndex
                do {
                    next = (next + step + count) % count
                } while (panelView.sortChoices[next].heading)
                keyboardIndex = next
                sortScroll.reveal(sortChoiceRepeater.itemAt(next))
            } else if (row && ((event.key === Qt.Key_Right && row.hasSubmenu)
                              || event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                              || event.key === Qt.Key_Space)) {
                activate(row)
                if (row.hasSubmenu)
                    sortFields.highlightCurrent = true
            } else {
                return
            }
            event.accepted = true
        }

        onAboutToShow: {
            const point = contextAnchor || sortButton.mapToItem(
                            hostWindow.contentItem, sortButton.width,
                            sortButton.height + 3)
            const left = contextAnchor ? point.x : point.x - width
            anchorTop = hostWindow.snapPx(point.y)
            x = hostWindow.snapPx(Math.max(leftMargin, Math.min(
                hostWindow.width - width - rightMargin, left)))
            keyboardIndex = -1
            sortScroll.contentItem.contentY = 0
        }
        onAboutToHide: sortFields.close()
        onClosed: contextAnchor = null

        menuBackground: hostWindow.controlBg
        menuBorder: hostWindow.controlBorder
        menuHover: hostWindow.controlHoverBg

        PanelFieldSubmenu {
            id: sortFields
            sorting: true
            hostWindow: panelHeader.hostWindow
            panelView: panelHeader.panelView
            panel: panelHeader.panel
            parentMenu: sortMenu
            anchorItem: null
        }

        contentItem: DropdownScrollView {
            id: sortScroll
            readonly property bool retainsFocusOnShellRefresh: true
            menuObjectName: sortMenu.objectName
            hostWindow: panelHeader.hostWindow
            contentHeight: sortMenuColumn.implicitHeight
            focus: true
            Keys.priority: Keys.BeforeItem
            Keys.onPressed: event => sortMenu.handleKey(event)

        Column {
            id: sortMenuColumn
            width: hostWindow.snapPx(sortScroll.rowWidth)
            spacing: hostWindow.snapPx(2)

            Repeater {
                id: sortChoiceRepeater
                model: panelView.sortChoices

                delegate: Rectangle {
                    id: sortChoice
                    required property int index
                    required property var modelData
                    readonly property string choiceMode:
                        String(modelData.mode || "")
                    readonly property bool isHeading:
                        modelData.heading === true
                    readonly property bool hasSubmenu: modelData.submenu === true
                    objectName: "panelSortChoice-"
                                + hostWindow.cleanText(modelData.mode)
                                + "-" + Number(panel.side || 0)
                    width: sortMenuColumn.width
                    // Reserve the arrow's width even on inactive choices so
                    // changing the sort key doesn't move the shortcuts.
                    implicitWidth: isHeading
                        ? 20 + sortHeadingLabel.implicitWidth
                        : 10 + sortChoiceLeading.implicitWidth + sortDirection.height
                          + 24 + sortChoiceShortcut.width + 10
                          + (hasSubmenu ? hostWindow.snapPx(20) : 0)
                    height: hostWindow.snapPx(isHeading ? 25 : 31)
                    radius: 5
                    readonly property bool choiceActive: {
                        if (hasSubmenu)
                            return panelView.activeSortFieldIndex >= 0
                        if (isHeading || choiceMode === "file-field-filter")
                            return false
                        return panelView.sortModeName()
                                === hostWindow.cleanText(choiceMode)
                    }
                    readonly property bool directional: choiceActive && choiceMode !== "unsorted"
                    Accessible.role: isHeading ? Accessible.Separator : Accessible.MenuItem
                    Accessible.name: modelData.label + (hasSubmenu ? " " + sortChoiceShortcut.text : "")
                    Accessible.description: directional
                        ? (panelView.sortIsAscending() ? qsTr("Ascending") : qsTr("Descending")) : ""
                    color: !isHeading && sortMenu.keyboardIndex === index
                           ? hostWindow.controlHoverBg : "transparent"

                    Rectangle {
                        id: sortSeparator
                        objectName: "panelSortSeparator-" + index + "-" + Number(panel.side || 0)
                        visible: sortChoice.isHeading && sortChoice.index > 0
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: 1 / hostWindow.dpr
                        color: hostWindow.separatorColor
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(sortSeparator, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(sortSeparator, hostWindow.contentItem)
                        }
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
                        anchors.leftMargin: hostWindow.snapPx(8)
                        anchors.rightMargin: hostWindow.snapPx(8)
                        height: hostWindow.snapPx(20)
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
                        anchors.leftMargin: hostWindow.snapPx(10)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: hostWindow.snapPx(8)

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
                                source: hostWindow.menuCheckSource(14)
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
                            width: hostWindow.snapPx(implicitWidth)
                            height: hostWindow.snapPx(implicitHeight)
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

                    HostPixelAlignedImage {
                        objectName: "panelSortChoiceDirection-" + sortChoice.choiceMode
                                    + "-" + Number(panel.side || 0)
                        hostWindow: panelHeader.hostWindow
                        visible: sortChoice.directional
                        x: hostWindow.snapPx(sortChoiceLeading.x + sortChoiceLeading.width + 5)
                        y: hostWindow.centerPx(parent.height, height)
                        width: height
                        height: sortDirection.height
                        smooth: false
                        source: visible ? sortDirection.source : ""
                    }

                    Text {
                        id: sortChoiceShortcut
                        width: hostWindow.snapPx(Math.min(160, implicitWidth))
                        height: hostWindow.snapPx(implicitHeight)
                        objectName: "panelSortChoiceShortcut-" + sortChoice.modelData.mode + "-" + Number(panel.side || 0)
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(sortChoiceShortcut, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(sortChoiceShortcut, hostWindow.contentItem)
                        }
                        visible: !sortChoice.isHeading
                        anchors.right: parent.right
                        anchors.rightMargin: hostWindow.snapPx(sortChoice.hasSubmenu ? 30 : 10)
                        anchors.verticalCenter: parent.verticalCenter
                        text: sortChoice.hasSubmenu && sortChoice.choiceActive
                              ? panelView.sortModeLabel()
                              : hostWindow.cleanText(sortChoice.modelData.shortcut)
                        elide: Text.ElideRight
                        color: hostWindow.mutedText
                        font.pixelSize: (hostWindow ? hostWindow.uiTextSize(10) : 10)
                        font.family: hostWindow.uiFontFamily
                    }

                    HostPixelAlignedImage {
                        objectName: "panelSortChoiceChevron-" + sortChoice.choiceMode
                                    + "-" + Number(panel.side || 0)
                        hostWindow: panelHeader.hostWindow
                        visible: sortChoice.hasSubmenu
                        anchors.right: parent.right
                        anchors.rightMargin: hostWindow.snapPx(10)
                        y: hostWindow.centerPx(parent.height, height)
                        width: hostWindow.snapPx(12)
                        height: width
                        smooth: false
                        source: visible ? hostWindow.lucideIconSource(
                            "chevron-right", 12, hostWindow.mutedText) : ""
                    }

                    MouseArea {
                        id: sortChoicePointer
                        anchors.fill: parent
                        enabled: !sortChoice.isHeading
                        hoverEnabled: true
                        cursorShape: Qt.ArrowCursor
                        onEntered: {
                            if (sortChoice.hasSubmenu) {
                                sortMenu.openFields(sortChoice)
                            } else {
                                sortFields.close()
                                sortMenu.keyboardIndex = sortChoice.index
                            }
                        }
                        onClicked: sortMenu.activate(sortChoice)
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
        x: hostWindow.snapPx(parent.width - hostWindow.panelTextInset - width)
        y: hostWindow.snapPx((parent.height - height) / 2)
        width: hostWindow.snapPx(presentationButtonContent.implicitWidth)
               + hostWindow.snapPx(hostWindow.actionButtonHorizontalMargin) * 2
        height: hostWindow.snapPx(Math.min(parent.height - 4, 28))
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
            spacing: hostWindow.snapPx(5)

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
            radius: hostWindow.snapPx(5)
            color: presentationButton.down
                   ? hostWindow.controlPressedBg
                   : rendererButtonHover.hovered || rendererMenu.opened
                     ? hostWindow.controlHoverBg : "transparent"
            border.width: rendererMenu.opened ? hostWindow.separatorWidth : 0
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
        hostWindow: panelHeader.hostWindow
        panelView: panelHeader.panelView
        galleryController: panelHeader.galleryController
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
