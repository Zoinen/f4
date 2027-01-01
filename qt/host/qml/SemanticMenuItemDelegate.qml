pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

Rectangle {
    id: menuItem
    readonly property var dialogColors: overlayController.dialogColors
    required property ApplicationWindow hostWindow
    required property Item overlayController
    required property Item popupSurfaceItem
    required property Item popupList
    required property var scrollBar
    required property var modelData
    // ListView selects a visible row. Commands still address the original
    // item, including when the filter hides everything above this row.
    required property int index
    readonly property bool sectionHeading: overlayController.isSectionHeading(modelData)
    readonly property real separatorTopPadding: modelData.separator && sectionHeading
        ? overlayController.menuHeaderTopPadding : 0
    readonly property bool userMenuSubmenu: modelData.details?.kind === "userMenu"
        && modelData.details.submenu === "true"
    readonly property bool showsSubmenuChevron: modelData.hasSubmenu === true || userMenuSubmenu
    readonly property bool userMenuRow: modelData.details?.kind === "userMenu"
    readonly property bool pluginRow: modelData.details?.kind === "plugin"
    readonly property bool locationRow: modelData.details?.kind === "windowsLocation"
    readonly property bool locationExpandable: locationRow && modelData.details.expanded !== undefined
    readonly property bool locationPinned: locationRow && modelData.details.pinned === "true"
    // Reserve the disclosure slot on leaves as well. Limit indentation so that
    // deep folders still have room for the name and the pin.
    readonly property real locationInset: locationRow ? hostWindow.snapPx(
        16 + Math.min(Math.max(0, width - 150), 16 * Number(modelData.details.depth || 0))) : 0
    readonly property bool namedRow: pluginRow || userMenuRow || locationRow
    readonly property bool historyRow: !!modelData.details && modelData.details.kind === "history"
    readonly property bool driveContentRow: overlayController.isDriveContent(modelData)
    readonly property bool catalogIconRow: !!modelData.details && modelData.details.iconTheme !== undefined
    readonly property var dropdownTextLayout: overlayController.dropdownMode
        && overlayController.dropdownAnchor
        ? overlayController.dropdownAnchor.contentItem : null
    readonly property string rowSuffix: hostWindow.cleanText(overlayController.frame?.id) + "-" + Number(modelData.index)
    objectName: "semanticMenuItem-" + rowSuffix
    width: overlayController.dropdownMode
           ? overlayController.dropdownAnchorRect.width
           : ListView.view.width - overlayController.menuEdgeInset
    height: overlayController.itemHeight(modelData)
    radius: 4
    // Cached local fitting is independent of the shared scrolling root.
    transform: Translate {
        x: overlayController.historyMenu
           ? hostWindow.dialogPixelOffsetX(menuItem, hostWindow.contentItem) : 0
        y: overlayController.historyMenu
           ? hostWindow.dialogPixelOffsetY(menuItem, hostWindow.contentItem) : 0
    }
    color: menuItem.index === overlayController.visualSelectedIndex
           && !modelData.separator
           && modelData.header !== true
           ? menuItem.dialogColors.selectedBg : "transparent"

    Item {
        id: historyContent
        visible: menuItem.historyRow
        readonly property var details: menuItem.modelData.details || ({})
        readonly property bool commandColumns: details.columns === "command"
        readonly property bool columns: commandColumns || details.columns === "dated"
        readonly property font dateFont: {
            const value = Qt.font(hostWindow.font)
            value.family = hostWindow.guiMonospaceFontFamily
            return value
        }
        readonly property real gap: hostWindow.snapPx(16)
        readonly property real dateWidth: columns ? hostWindow.snapPx(Math.min(width * .28, dateMetrics.advanceWidth + 4)) : 0
        readonly property real pathWidth: commandColumns ? hostWindow.snapPx(width * .32) : 0
        readonly property real primaryWidth: Math.max(0, width - pathWidth - dateWidth - (columns ? gap : 0) - (commandColumns ? gap : 0))
        x: overlayController.menuLabelInset
        width: hostWindow.snapPx(Math.max(0, menuItem.width - x
            - Math.max(12, scrollBar.visible ? scrollBar.width + hostWindow.snapPx(4) : 0)))
        height: menuItem.height
        TextMetrics { id: dateMetrics; font: historyContent.dateFont; text: "2000-00-00 00:00:00" }
        function escapeText(text) {
            return text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                .replace(/>/g, "&gt;").replace(/"/g, "&quot;").replace(/ /g, "&nbsp;")
        }
        function markedText(key) {
            const mask = String(details[key + "Matches"] || "")
            const value = String(details[key] || "")
            // Unfiltered navigation needs only one colored span, even for long commands.
            if (!mask && commandColumns && key === "primary") {
                const space = value.indexOf(" ")
                const end = space < 0 ? value.length : space
                return '<font color="#75d977">' + escapeText(value.slice(0, end))
                    + '</font>' + escapeText(value.slice(end))
            }
            const letters = Array.from(value)
            const space = letters.indexOf(" ")
            const prefixEnd = commandColumns && key === "primary" ? (space < 0 ? letters.length : space) : 0
            return letters.map((letter, i) => {
                const escaped = escapeText(letter)
                const color = mask[i] === "1" ? menuItem.dialogColors.dialogAccent : i < prefixEnd ? "#75d977" : ""
                return color ? '<font color="' + color + '">' + escaped + '</font>' : escaped
            }).join("")
        }
        Repeater {
            model: !menuItem.historyRow ? [] : historyContent.commandColumns ? ["primary", "path", "date"]
                : historyContent.columns ? ["primary", "date"] : ["primary"]
            delegate: Text {
                id: historyText
                required property string modelData
                objectName: "semanticHistory-" + hostWindow.cleanText(overlayController.frame.id)
                    + "-" + Number(menuItem.modelData.index) + "-" + modelData
                x: modelData === "primary" ? 0 : modelData === "path"
                    ? historyContent.primaryWidth + historyContent.gap : historyContent.width - historyContent.dateWidth
                y: hostWindow.snapPx((historyContent.height - height) / 2)
                width: modelData === "primary" ? historyContent.primaryWidth
                    : modelData === "path" ? historyContent.pathWidth : historyContent.dateWidth
                height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
                readonly property bool hasMatches: !!historyContent.details[modelData + "Matches"]
                readonly property bool styled: hasMatches || (historyContent.commandColumns && modelData === "primary")
                text: styled ? historyContent.markedText(modelData)
                    : String(historyContent.details[modelData] || "")
                textFormat: styled ? Text.StyledText : Text.PlainText
                font: modelData === "date" ? historyContent.dateFont : hostWindow.font
                color: modelData === "primary" ? hostWindow.textColor : hostWindow.mutedText
                horizontalAlignment: modelData === "date" ? Text.AlignRight : Text.AlignLeft
                elide: modelData === "path" ? Text.ElideMiddle : Text.ElideRight
                transform: Translate {
                    x: hostWindow.dialogPixelOffsetX(historyText, hostWindow.contentItem)
                    y: hostWindow.dialogPixelOffsetY(historyText, hostWindow.contentItem)
                }
            }
        }
    }

    // Plain separators need only the rules. Skip the text metrics, images
    // and shortcut controls when constructing a long context menu.
    Repeater {
        model: menuItem.modelData.separator === true ? 2 : 0
        delegate: Shape {
            id: separatorRule
            required property int index
            objectName: "semanticMenuSeparator-" + menuItem.rowSuffix + "-" + index
            readonly property real inset: hostWindow.snapPx(8)
            readonly property real captionEnd: (commandContent.item?.captionEnd ?? 0) + inset
            width: hostWindow.snapPx(Math.max(0, menuItem.sectionHeading
                ? index === 0 ? 0 : parent.width - inset - captionEnd
                : parent.width / 2 - inset))
            x: index === 0 ? inset : parent.width - inset - width
            y: hostWindow.snapPx(menuItem.separatorTopPadding
                + (parent.height - menuItem.separatorTopPadding - height) / 2)
            height: 1 / hostWindow.dpr
            readonly property color color: menuItem.dialogColors.separatorColor
            opacity: 0.68
            // The software renderer rounds Rectangle to a whole logical
            // pixel. Keep the fractional height of a single physical pixel.
            ShapePath {
                strokeWidth: -1
                fillColor: separatorRule.color
                PathRectangle {
                    width: separatorRule.width
                    height: separatorRule.height
                }
            }
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(separatorRule, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(separatorRule, hostWindow.contentItem)
            }
        }
    }

    Loader {
        id: commandContent
        active: !menuItem.historyRow && (!menuItem.modelData.separator || menuItem.sectionHeading)
        anchors.fill: parent
        sourceComponent: Item {
            width: menuItem.width
            height: menuItem.height
            readonly property real captionEnd: menuItem.sectionHeading
                ? menuItemText.x + Math.min(menuItemText.implicitWidth, width - hostWindow.snapPx(32)) : 0
    Loader {
        active: menuItem.catalogIconRow
        x: menuItem.overlayController.menuIconInset
        y: hostWindow.snapPx((menuItem.height - height) / 2)
        width: hostWindow.snapPx(22)
        height: width
        sourceComponent: HostPixelAlignedImage {
            hostWindow: menuItem.hostWindow
            objectName: menuItem.objectName + "CatalogIcon"
            visible: source.toString() !== ""
            fillMode: Image.PreserveAspectFit
            source: hostWindow.iconProvider
                    && typeof hostWindow.iconProvider.catalogIconSource === "function"
                ? hostWindow.iconProvider.catalogIconSource(
                    menuItem.modelData.details.iconTheme, menuItem.modelData.details.iconReference,
                    22, hostWindow.dpr) : ""
        }
    }

    Loader {
        active: menuItem.pluginRow || (menuItem.userMenuRow && !!menuItem.modelData.details.binding)
        x: menuItem.overlayController.menuLabelInset
        y: menuItemText.y
        sourceComponent: Text {
            id: leadingBinding
            objectName: menuItem.userMenuRow ? menuItem.objectName + "UserBinding"
                        : "semanticPluginBinding-" + hostWindow.cleanText(overlayController.frame.id)
                          + "-" + Number(menuItem.modelData.index)
            text: menuItem.modelData.details?.binding || ""
            textFormat: Text.PlainText
            font: menuItemText.font
            height: menuItemText.height
            verticalAlignment: Text.AlignVCenter
            color: menuItem.modelData.disabled ? hostWindow.mutedText : menuItem.dialogColors.dialogAccent
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(leadingBinding, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(leadingBinding, hostWindow.contentItem)
            }
        }
    }

    SemanticMenuPanelMarker {
        id: panelMarker
        objectName: "semanticMenuItemPanelMarker-" + menuItem.rowSuffix
        hostWindow: menuItem.hostWindow
        categoryId: menuItem.overlayController.applicationAnchor ? (menuItem.modelData.id || "") : ""
        x: hostWindow.snapPx(3)
    }

    TextMetrics {
        id: menuLabelMetrics
        font: menuItemText.font
        // Center the capitals in every command row. A checkmark, icon or
        // descender must not change the baseline of the menu or its shortcuts.
        text: menuItem.sectionHeading ? "Ag" : "H"
        readonly property real rowBaseline: (menuItem.height + menuItem.separatorTopPadding
                                            - tightBoundingRect.height) / 2 - tightBoundingRect.y
    }
    Text {
        id: menuItemText
        objectName: "semanticMenuItemText-" + menuItem.rowSuffix
        anchors.left: parent.left
        anchors.right: overlayController.dropdownMode || modelData.separator ? parent.right : shortcut.left
        anchors.rightMargin: menuItem.dropdownTextLayout
            ? parent.width - menuItem.dropdownTextLayout.x
              - menuItem.dropdownTextLayout.width
            : modelData.separator ? hostWindow.snapPx(10) : 0
        readonly property bool centeredLabel: !overlayController.dropdownMode
            && (!menuItem.sectionHeading || modelData.separator === true)
        anchors.top: centeredLabel ? undefined : parent.top
        anchors.bottom: centeredLabel ? undefined : parent.bottom
        height: hostWindow.snapPx(implicitHeight)
        y: hostWindow.snapPx(menuLabelMetrics.rowBaseline - baselineOffset)
        anchors.topMargin: menuItem.dropdownTextLayout
                           ? menuItem.dropdownTextLayout.y
                           : menuItem.sectionHeading
                           ? overlayController.menuHeaderTopPadding
                           : 0
        // Match the collapsed ComboBox's Text layout exactly. Moving the
        // padding into an anchor margin changes Qt's glyph raster origin at
        // fractional DPR even when the two mapped origins compare equal.
        anchors.bottomMargin: menuItem.dropdownTextLayout
            ? parent.height - menuItem.dropdownTextLayout.y
              - menuItem.dropdownTextLayout.height : 0
        leftPadding: menuItem.dropdownTextLayout ? menuItem.dropdownTextLayout.leftPadding
                    : overlayController.dropdownMode ? overlayController.menuIconColumnWidth : 0
        rightPadding: menuItem.dropdownTextLayout ? menuItem.dropdownTextLayout.rightPadding : 0
        anchors.leftMargin: menuItem.dropdownTextLayout ? menuItem.dropdownTextLayout.x
                            : overlayController.dropdownMode ? 0
                            : menuItem.sectionHeading
                            ? hostWindow.snapPx(12) - overlayController.menuEdgeInset
                            : overlayController.menuLabelInset + (menuItem.pluginRow
                                ? overlayController.pluginBindingWidth
                                : menuItem.userMenuRow ? overlayController.userBindingWidth : menuItem.locationInset)
        verticalAlignment: Text.AlignVCenter
        horizontalAlignment: Text.AlignLeft
        text: {
            const item = menuItem.modelData
            if (menuItem.namedRow) return item.details.name
            if (menuItem.historyRow) return ""
            const label = menuItem.overlayController.commandLabel(item)
            if (menuItem.overlayController.dropdownMode)
                return label
            return menuItem.hostWindow.mnemonicTextWithAccent(label, item.hotkey, menuItem.dialogColors.dialogAccent)
        }
        textFormat: overlayController.dropdownMode || menuItem.namedRow ? Text.PlainText : Text.StyledText
        color: modelData.disabled || menuItem.sectionHeading
               ? hostWindow.mutedText : hostWindow.textColor
        font: {
            if (menuItem.dropdownTextLayout)
                return menuItem.dropdownTextLayout.font
            // Clone the value: mutating a QML font reference changes its owner.
            var defaultFont = Qt.font(hostWindow.font)
            defaultFont.bold = menuItem.sectionHeading || panelMarker.current
            return defaultFont
        }
        visible: (!modelData.separator || menuItem.sectionHeading) && (!modelData.details || menuItem.catalogIconRow || menuItem.namedRow)
        elide: Text.ElideRight
        transform: Translate {
            x: hostWindow.dialogPixelOffsetX(
                   menuItemText, hostWindow.contentItem)
            y: hostWindow.dialogPixelOffsetY(
                   menuItemText, hostWindow.contentItem)
        }
    }

    Loader {
        active: menuItem.driveContentRow
        sourceComponent: Item {
        id: driveContent
        visible: menuItem.driveContentRow
        readonly property var details: menuItem.modelData.details || ({})
        readonly property real gap: hostWindow.snapPx(12)
        readonly property real captionGap: hostWindow.snapPx(16)
        readonly property real nameX: overlayController.menuLabelInset
        readonly property real fsWidth: overlayController.driveFilesystemWidth
        readonly property real fsX: hostWindow.snapPx(menuItem.width - 16 - fsWidth)
        readonly property real columnNameWidth: hostWindow.snapPx(Math.min(overlayController.driveNameWidth,
            Math.max(0, fsX - nameX - captionGap - gap - Math.min(overlayController.driveCapacityWidth, hostWindow.snapPx(220)))))
        readonly property real capacityX: nameX + columnNameWidth + captionGap
        readonly property real capacityWidth: hostWindow.snapPx(Math.max(0, fsX - (fsWidth > 0 ? gap : 0) - capacityX))
        readonly property real capacityTextWidth: hostWindow.snapPx(Math.min(overlayController.driveCapacityTextWidth, capacityWidth * 0.8))
        readonly property real barGap: hostWindow.snapPx(Math.min(8, capacityWidth * 0.05))
        readonly property real barX: capacityX
        readonly property real barWidth: hostWindow.snapPx(Math.max(0, capacityWidth - capacityTextWidth - barGap))
        readonly property real nameWidth: overlayController.isDriveDetails(details)
            ? columnNameWidth : hostWindow.snapPx(Math.max(0, menuItem.width - nameX - 16))
        readonly property bool capacityKnown: details.usedFraction !== undefined && isFinite(Number(details.usedFraction))
        width: menuItem.width
        height: menuItem.height

        Repeater {
            model: ["name", "capacity", "filesystem"]
            delegate: Text {
                id: driveText
                required property string modelData
                objectName: "semanticMenuDetail-" + hostWindow.cleanText(overlayController.frame.id)
                            + "-" + Number(menuItem.modelData.index) + "-" + modelData
                readonly property bool capacity: modelData === "capacity"
                x: modelData === "filesystem" ? driveContent.fsX
                   : capacity ? driveContent.barX + driveContent.barWidth + driveContent.barGap
                   : driveContent.nameX
                y: hostWindow.snapPx(menuLabelMetrics.rowBaseline - baselineOffset)
                width: modelData === "filesystem" ? driveContent.fsWidth
                       : capacity ? driveContent.capacityTextWidth : driveContent.nameWidth
                text: modelData === "name" ? hostWindow.mnemonicTextWithAccent(overlayController.driveName(driveContent.details), menuItem.modelData.hotkey, menuItem.dialogColors.dialogAccent)
                      : capacity ? overlayController.driveCapacityText(driveContent.details, true)
                      : String(driveContent.details[modelData] || "")
                textFormat: modelData === "name" || capacity ? Text.StyledText : Text.PlainText
                horizontalAlignment: Text.AlignLeft
                font: hostWindow.font
                color: modelData === "name" ? hostWindow.textColor : hostWindow.mutedText
                elide: Text.ElideMiddle
                visible: capacity ? !!driveContent.details.total : text !== ""
                transform: Translate {
                    x: hostWindow.dialogPixelOffsetX(driveText, hostWindow.contentItem)
                    y: hostWindow.dialogPixelOffsetY(driveText, hostWindow.contentItem)
                }
            }
        }
        Rectangle {
            id: capacityTrack
            objectName: "semanticMenuCapacity-" + hostWindow.cleanText(overlayController.frame.id) + "-" + Number(menuItem.modelData.index)
            x: driveContent.barX
            y: hostWindow.centerPx(driveContent.height, height)
            width: driveContent.barWidth
            height: hostWindow.snapPx(5)
            radius: height / 2
            color: menuItem.dialogColors.separatorColor
            visible: driveContent.capacityKnown
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(capacityTrack, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(capacityTrack, hostWindow.contentItem)
            }
            Rectangle {
                objectName: capacityTrack.objectName + "-used"
                width: hostWindow.snapPx(parent.width * Math.max(0, Math.min(1, Number(driveContent.details.usedFraction || 0))))
                height: parent.height
                radius: parent.radius
                color: menuItem.dialogColors.dialogAccent
            }
        }
    }

    }

    HostPixelAlignedImage {
        id: menuItemCheck
        objectName: "semanticMenuItemCheck-" + menuItem.rowSuffix
        hostWindow: menuItem.hostWindow
        visible: modelData.checked === true && !modelData.separator && modelData.header !== true
        x: menuItem.overlayController.menuLeadingInset
        y: hostWindow.centerPx(parent.height, height)
        width: hostWindow.snapPx(15)
        height: width
        source: visible ? hostWindow.menuCheckSource(15, modelData.disabled) : ""
    }

    HostPixelAlignedImage {
        hostWindow: menuItem.hostWindow
        id: leadingMenuIcon
        objectName: "semanticMenuItemIcon-" + menuItem.rowSuffix
        readonly property string semanticIconName:
            menuItem.driveContentRow ? String(modelData.details.icon || "hard-drive")
            : hostWindow.cleanText(modelData.icon)
        readonly property bool shellBitmap: semanticIconName.startsWith("shell-rgba:")
        readonly property url semanticIconSource:
            semanticIconName === ""
            || semanticIconName === "tag-dot" ? ""
            : hostWindow.semanticMenuIconSource(
                  semanticIconName, 15,
                  semanticIconColor)
        readonly property color semanticIconColor:
            modelData.disabled ? hostWindow.mutedText
            : hostWindow.cleanText(modelData.iconColor) !== ""
              ? hostWindow.cleanText(modelData.iconColor)
              : hostWindow.textColor
        x: menuItem.overlayController.menuIconInset + menuItem.locationInset
        y: hostWindow.snapPx((parent.height - height) / 2)
        width: hostWindow.snapPx(15)
        height: hostWindow.snapPx(15)
        visible: !modelData.separator
                 && modelData.header !== true
                 && semanticIconName !== "tag-dot"
                 && semanticIconName !== ""
        source: semanticIconSource
        color: shellBitmap ? "transparent" : semanticIconColor
        opacity: shellBitmap && modelData.disabled ? 0.5 : 1
    }

    Rectangle {
        id: menuItemColor
        objectName: "semanticMenuItemColor-" + menuItem.rowSuffix
        x: leadingMenuIcon.x + hostWindow.centerPx(leadingMenuIcon.width, width)
        y: hostWindow.snapPx((parent.height - height) / 2)
        width: hostWindow.snapPx(10)
        height: width
        radius: width / 2
        color: hostWindow.cleanText(modelData.iconColor) !== ""
               ? hostWindow.cleanText(modelData.iconColor)
               : hostWindow.textColor
        transform: Translate {
            x: hostWindow.iconPixelOffsetX(menuItemColor)
            y: hostWindow.iconPixelOffsetY(menuItemColor)
        }
        visible: !modelData.separator
                 && modelData.header !== true
                 && hostWindow.cleanText(modelData.icon) === "tag-dot"
    }

    HostPixelAlignedImage {
        id: menuItemChevron
        hostWindow: menuItem.hostWindow
        objectName: "semanticMenuItemChevron-" + menuItem.rowSuffix
        x: menuItem.locationExpandable ? leadingMenuIcon.x - 2 * menuItem.overlayController.menuLeadingInset : hostWindow.snapPx(
               parent.width - width - 9
               - (scrollBar?.visible
                  ? scrollBar.width : 0))
        y: hostWindow.snapPx((parent.height - height) / 2)
        width: hostWindow.snapPx(15)
        height: width
        fillMode: Image.PreserveAspectFit
        source: visible ? hostWindow.lucideIconSource(
                    menuItem.locationExpandable && modelData.details.expanded === "true" ? "chevron-down" : "chevron-right", 15,
                    modelData.disabled ? hostWindow.mutedText : hostWindow.textColor) : ""
        visible: !modelData.separator
                 && modelData.header !== true
                 && (menuItem.showsSubmenuChevron || menuItem.locationExpandable)
    }

    Loader {
        active: menuItem.locationPinned
        width: hostWindow.snapPx(14)
        height: width
        x: hostWindow.snapPx(parent.width - width - 9 - (scrollBar?.visible ? scrollBar.width : 0))
        y: hostWindow.centerPx(parent.height, height)
        sourceComponent: HostPixelAlignedImage {
            hostWindow: menuItem.hostWindow
            objectName: "semanticMenuItemPin-" + menuItem.rowSuffix
            source: hostWindow.lucideIconSource("pin", 14, hostWindow.mutedText)
        }
    }

    Text {
        id: shortcut
        objectName: "semanticMenuItemShortcut-" + menuItem.rowSuffix
        anchors.right: parent.right
        y: menuItemText.centeredLabel
           ? hostWindow.snapPx(menuLabelMetrics.rowBaseline - baselineOffset)
           : hostWindow.centerPx(parent.height, height)
        anchors.rightMargin: hostWindow.snapPx(
            (menuItem.showsSubmenuChevron || menuItem.locationPinned ? 28 : 10)
            + (overlayController.dropdownMode ? 26 : 0)
            + (scrollBar?.visible
               ? scrollBar.width : 0))
        width: hostWindow.snapPx(implicitWidth)
        height: hostWindow.snapPx(implicitHeight)
        text: menuItem.userMenuSubmenu || menuItem.locationRow ? "" : hostWindow.cleanText(modelData.shortcut)
        color: hostWindow.mutedText
        font: menuItemText.font
        visible: !modelData.separator
                 && modelData.header !== true
        transform: Translate {
            x: hostWindow.dialogPixelOffsetX(shortcut, hostWindow.contentItem)
            y: hostWindow.dialogPixelOffsetY(shortcut, hostWindow.contentItem)
        }
    }

        }
    }

    // Both ordinary clicks and a gesture captured by the menu bar use the
    // same semantic selection/activation path.
    function selectFromGrab() {
        if (itemMouse.enabled) itemMouse.selectFromPointer()
        else overlayController.pointerOverInactiveRow = true
    }
    function cancelSubmenuHover() {
        submenuHoverTimer.stop()
    }
    function openPointerSubmenu() {
        submenuHoverTimer.stop()
        if (overlayController.openChildIndex === menuItem.index
                && overlayController.visualSelectedIndex === menuItem.index)
            return
        if (overlayController.useBarPreview)
            hostWindow.clearMenuPointerSelection()
        else
            overlayController.pointerSelectedIndex = menuItem.index
        hostWindow.action({"target": overlayController.frame.id,
            "action": "menu.openSubmenu", "index": modelData.index}, true)
    }
    function activateFromPointer() {
        if (!itemMouse.enabled) return
        submenuHoverTimer.stop()
        if (overlayController.localDropdown) {
            overlayController.localDropdown.choose(modelData.index)
            return
        }
        if (modelData.hasSubmenu === true) {
            openPointerSubmenu()
            return
        }
        if (overlayController.fromMenuBar) {
            hostWindow.action({"action": "menuBar.itemActivate",
                "menuIndex": overlayController.effectiveMenuIndex,
                "index": modelData.index}, true)
        } else {
            hostWindow.action({"target": overlayController.frame.id,
                "action": "menu.activate", "index": modelData.index}, true)
        }
        if (!overlayController.fromMenuBar) {
            hostWindow.menuBarPreviewIndex = -1
            hostWindow.clearMenuPointerSelection()
        }
    }

    Timer {
        id: submenuHoverTimer
        interval: 180
        repeat: false
        onTriggered: {
            if (itemMouse.enabled && modelData.hasSubmenu === true
                    && overlayController.visualSelectedIndex === menuItem.index
                    && overlayController.openChildIndex < 0)
                menuItem.openPointerSubmenu()
        }
    }

    MouseArea {
        id: itemMouse
        anchors.fill: parent
        hoverEnabled: true
        enabled: !modelData.separator
                 && modelData.header !== true
                 && !modelData.disabled
        function selectFromPointer() {
            overlayController.pointerOverInactiveRow = false
            if (modelData.hasSubmenu === true) {
                // Only the initial hover needs a delay. Opening a sibling also
                // selects its parent, so a separate select would close the
                // current branch before its replacement is ready.
                if (overlayController.openChildIndex >= 0) {
                    if (overlayController.activePointerSelectedIndex !== menuItem.index)
                        menuItem.openPointerSubmenu()
                    return
                }
                if (!submenuHoverTimer.running)
                    submenuHoverTimer.start()
            }
            if (overlayController.useBarPreview) {
                hostWindow.menuBarPointerHasSelectedItem = true
                if (hostWindow.menuPointerItemIndex < 0
                        && !overlayController.previewIsAhead
                        && overlayController.semanticSelectedIndex
                           === modelData.index)
                    return
                if (hostWindow.menuPointerMenuIndex
                        === overlayController.effectiveMenuIndex
                        && hostWindow.menuPointerItemIndex
                           === modelData.index)
                    return
                hostWindow.menuPointerMenuIndex
                        = overlayController.effectiveMenuIndex
                hostWindow.menuPointerItemIndex = modelData.index
                hostWindow.menuPointerFrameId
                        = String(overlayController.frame.id || "")
                hostWindow.scheduleMenuPointerSync()
            } else {
                if (overlayController.pointerSelectedIndex === menuItem.index)
                    return
                overlayController.pointerSelectedIndex = menuItem.index
                if (overlayController.localDropdown)
                    return
                hostWindow.action({
                    "target": overlayController.frame.id,
                    "action": "menu.select",
                    "index": modelData.index
                }, true)
            }
        }
        // Delegate creation and ListView scrolling both
        // produce local position changes under a stationary
        // cursor. Only movement in window coordinates is
        // allowed to take selection ownership.
        onPositionChanged: (mouse) => {
            if (containsMouse
                    && overlayController.pointerActuallyMoved(
                        itemMouse, mouse)) {
                selectFromPointer()
            }
        }
        onExited: submenuHoverTimer.stop()
        onPressed: {
            if (overlayController.dropdownMode)
                selectFromPointer()
        }
        onClicked: (mouse) => {
            if (menuItem.locationExpandable && mouse.x >= menuItem.locationInset - hostWindow.snapPx(16)
                    && mouse.x < menuItem.locationInset + hostWindow.snapPx(10)) {
                popupList.locationAnchor = { id: modelData.id, y: menuItem.y - popupList.contentY }
                hostWindow.action({"target": overlayController.frame.id, "action": "menu.toggleLocation",
                    "index": modelData.index, "uri": modelData.id}, true)
                return
            }
            menuItem.activateFromPointer()
        }
    }

    HoverHandler {
        enabled: !itemMouse.enabled
        target: null
        onPointChanged: clearInactiveRow()
        onHoveredChanged: clearInactiveRow()
        function clearInactiveRow() {
            if (hovered && overlayController.pointerActuallyMoved(parent, point.position)) {
                overlayController.pointerOverInactiveRow = true
                submenuHoverTimer.stop()
            }
        }
    }
}
