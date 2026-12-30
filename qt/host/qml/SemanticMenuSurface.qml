pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

// Native menu viewport and chrome. Selection and protocol state stay in the overlay.
Item {
    id: menuSurface
    readonly property var dialogColors: menuOverlay.dialogColors
    required property Item menuOverlay
    readonly property var hostWindow: menuOverlay.hostWindow
    readonly property var menuBar: menuOverlay.menuBar
    property alias surfaceItem: popupSurface
    property alias listItem: popupMenuList
    property alias titleItem: popupMenuTitle
    anchors.fill: parent

    function popupWindowX() { return popupSurface.x }
    function popupWindowY() { return popupSurface.y }
    function popupWindowWidth() { return popupSurface.width }

    function rowWindowY(index) {
        var row = popupMenuList.itemAtIndex(index)
        if (row) {
            var mapped = row.mapToItem(hostWindow.contentItem, 0, 0)
            return mapped.y
        }
        var y = popupSurface.y + popupMenuList.y
                - popupMenuList.contentY
        return y + menuOverlay.heightBeforeIndex(index)
    }

    function nativeTopIndex() {
        if (popupMenuList.count <= 0)
            return 0
        // indexAt() consumes content coordinates, while contentY is the
        // native viewport's current origin. Probe just inside its top edge so
        // separators and section headers participate in the same mapping as
        // ordinary rows.
        var index = popupMenuList.indexAt(
                    hostWindow.snapPx(1),
                    popupMenuList.contentY + hostWindow.snapPx(1))
        if (index >= 0)
            return index
        return Math.max(0, popupMenuList.count - 1)
    }

    function commitNativeScrollTop() {
        const top = nativeTopIndex()
        menuOverlay.semanticTopIndex = top
        popupMenuList.positionViewAtIndex(top, ListView.Beginning)
        if (menuOverlay.localDropdown)
            return
        hostWindow.action({
            "target": menuOverlay.frame.id,
            "action": "menu.scroll",
            "top": top
        }, true)
    }

    MouseArea {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.topMargin: menuOverlay.fromMenuBar ? menuBar.windowBottom() : hostWindow.menuBarHeight
        anchors.bottomMargin: hostWindow.keyBarHeight()
        // Only the root popup owns the chain-wide backdrop. A child Loader is
        // stacked above its parent and also fills the window, so an enabled
        // backdrop here would intercept every pointer event intended for the
        // parent popup. The child's own popup surface remains interactive;
        // clicks elsewhere fall through to this chain's root backdrop.
        enabled: !menuOverlay.hasParentMenu && !menuOverlay.closing
        visible: enabled
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        preventStealing: true
        onClicked: {
            if (menuOverlay.localDropdown)
                menuOverlay.localDropdown.close()
            else
                hostWindow.action({target: menuOverlay.frame.id, action: "menu.closeChain"})
        }
        // Keep the displayed pointer selection until Go acknowledges close.
        // Clearing it on press exposes the older semantic row while IPC runs.
        onWheel: (wheel) => { wheel.accepted = true }
    }

    Rectangle {
        id: popupSurface
        parent: menuSurface.menuOverlay
        width: windowChrome.item ? windowChrome.item.width : menuOverlay.dropdownMode
               ? menuOverlay.dropdownFrameWidth
               : menuOverlay.frame.presentation === "fullWidth" ? hostWindow.snapPx(hostWindow.width)
               : hostWindow.snapPx(menuOverlay.preferredMenuWidth())
        height: windowChrome.item ? windowChrome.item.height : menuOverlay.dropdownMode
                ? menuOverlay.dropdownAnchorRect.height
                  + (menuOverlay.dropdownOpenHeight
                     - menuOverlay.dropdownAnchorRect.height)
                    * menuOverlay.revealProgress
                : hostWindow.snapPx(Math.min(
                    Math.max(0, hostWindow.menuBottom - menuOverlay.popupMinimumY),
                    Math.max(hostWindow.ch + 10,
                             menuOverlay.preferredMenuHeight())))
        x: windowChrome.item ? windowChrome.item.x : menuOverlay.dropdownMode
           ? menuOverlay.dropdownFrameX
           : menuOverlay.frame.presentation === "fullWidth" ? 0
           : hostWindow.snapPx(menuOverlay.preferredPopupX(width))
        y: windowChrome.item ? windowChrome.item.y : menuOverlay.dropdownMode
           ? Math.max(hostWindow.menuTop, menuOverlay.dropdownAnchorRect.y
             + (menuOverlay.dropdownOpenTop
                - menuOverlay.dropdownAnchorRect.y)
               * menuOverlay.revealProgress)
           : hostWindow.snapPx(menuOverlay.preferredPopupY(height))
        objectName: "semanticMenuPopup-"
                    + hostWindow.cleanText(menuOverlay.frame.id)
        visible: !menuOverlay.dropdownMode || (menuOverlay.dropdownPresentationInitialized
                                                && menuOverlay.dropdownOpeningGeometryReady)
        color: menuSurface.dialogColors.dialogHeaderBg
        border.width: menuOverlay.dropdownMode
                      ? hostWindow.separatorWidth : 1
        border.color: menuSurface.dialogColors.controlBorder
        radius: menuOverlay.dropdownMode
                ? 4 + 3 * menuOverlay.revealProgress : 7
        clip: true
        enabled: !menuOverlay.closing
        z: 160

        // Keep clicks on disabled rows and padding inside this level.
        // The backdrop underneath dismisses the entire menu chain.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
        }

        Text {
            id: popupMenuTitle
            objectName: "semanticMenuTitle-"
                        + hostWindow.cleanText(menuOverlay.frame.id)
            visible: menuOverlay.showMenuTitle && !menuOverlay.windowMode
            x: hostWindow.snapPx(12)
            y: hostWindow.snapPx(menuOverlay.menuEdgeInset
                                + (menuOverlay.menuTitleHeight - height) / 2)
            width: Math.max(0, parent.width - 2 * hostWindow.snapPx(12))
            height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
            text: menuOverlay.menuTitleText
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignLeft
            color: hostWindow.textColor
            font.family: hostWindow.font.family
            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(14) : 14)
            font.weight: Font.DemiBold
            elide: Text.ElideMiddle
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(popupMenuTitle, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(popupMenuTitle, hostWindow.contentItem)
            }
        }

        // VMenu owns the editing keys, paste and lock state. Keep the
        // keyboard sink in place even before the first character is typed.
        Loader {
            id: filterBar
            active: menuOverlay.filterActive
            x: menuOverlay.menuEdgeInset
            y: menuOverlay.dropdownMode
               ? menuOverlay.dropdownOpenTop + menuOverlay.menuEdgeInset - popupSurface.y
               : menuOverlay.menuEdgeInset + menuOverlay.menuTitleHeight
            width: Math.max(0, popupSurface.width - 2 * x)
            height: hostWindow.dialogControlHeight
            sourceComponent: Rectangle {
                id: filterField
                readonly property string suffix: "-" + hostWindow.cleanText(menuOverlay.frame.id)
                readonly property bool locked: menuOverlay.frame.filterLocked === true
                readonly property real gap: hostWindow.snapPx(8)
                objectName: "semanticMenuFilter" + suffix
                color: menuSurface.dialogColors.controlPressedBg
                radius: hostWindow.snapPx(4)
                border.width: hostWindow.separatorWidth
                border.color: locked ? menuSurface.dialogColors.controlBorder : menuSurface.dialogColors.dialogAccent
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                }
                HostPixelAlignedImage {
                    id: filterIcon
                    objectName: "semanticMenuFilterIcon" + filterField.suffix
                    hostWindow: menuOverlay.hostWindow
                    x: filterField.gap
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(14)
                    height: width
                    source: hostWindow.lucideIconSource(filterField.locked ? "lock-keyhole" : "list-filter",
                                                       14, menuSurface.dialogColors.dialogAccent)
                    sourceSize: Qt.size(width * hostWindow.dpr, height * hostWindow.dpr)
                }
                Text {
                    id: filterLabel
                    objectName: "semanticMenuFilterLabel" + filterField.suffix
                    text: hostWindow.cleanText(menuOverlay.frame.filterLabel)
                    textFormat: Text.PlainText
                    font: hostWindow.font
                    color: hostWindow.mutedText
                    x: filterIcon.x + filterIcon.width + filterField.gap
                    width: Math.min(hostWindow.capacityPx(implicitWidth), hostWindow.snapPx(parent.width * 0.38))
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(filterLabel, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(filterLabel, hostWindow.contentItem)
                    }
                }
                Text {
                    id: query
                    objectName: "semanticMenuFilterText" + filterField.suffix
                    text: String(menuOverlay.frame.filterText || "")
                    textFormat: Text.PlainText
                    font: hostWindow.font
                    color: hostWindow.textColor
                    x: filterLabel.x + filterLabel.width + filterField.gap
                    width: Math.max(0, parent.width - x - filterField.gap)
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideLeft
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(query, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(query, hostWindow.contentItem)
                    }
                }
                Rectangle {
                    objectName: "semanticMenuFilterCaret" + filterField.suffix
                    visible: !filterField.locked
                    x: query.x + hostWindow.snapPx(Math.min(query.width, query.contentWidth) + 1)
                    height: hostWindow.snapPx(query.font.pixelSize + 2)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.separatorWidth
                    color: menuSurface.dialogColors.dialogAccent
                }
                Text {
                    id: noMatches
                    objectName: "semanticMenuFilterEmpty" + filterField.suffix
                    visible: menuOverlay.effectiveItems.length === 0
                    text: hostWindow.cleanText(menuOverlay.frame.filterEmptyText)
                    textFormat: Text.PlainText
                    font: hostWindow.font
                    color: hostWindow.mutedText
                    x: filterField.gap
                    y: menuOverlay.filterHeight
                    width: Math.max(0, parent.width - 2 * x)
                    height: menuOverlay.effectiveMenuRowHeight
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(noMatches, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(noMatches, hostWindow.contentItem)
                    }
                }
            }
        }

        ListView {
            id: popupMenuList
            objectName: "semanticMenuList-"
                        + hostWindow.cleanText(menuOverlay.frame.id)
            x: menuOverlay.dropdownMode
               ? menuOverlay.dropdownListX : menuOverlay.menuEdgeInset
            y: filterBar.y + menuOverlay.filterHeight
            width: Math.max(1, popupSurface.width
                               - (menuOverlay.dropdownMode
                                  ? menuOverlay.dropdownListX
                                  : menuOverlay.menuEdgeInset))
            height: menuOverlay.dropdownMode
                    ? menuOverlay.dropdownViewportHeight
                    : Math.max(1, popupSurface.height
                               - menuOverlay.menuEdgeInset
                               - menuOverlay.menuTitleHeight
                               - menuOverlay.filterHeight
                               - menuOverlay.menuFooterHeight)
            // The list reaches the popup edge so its attached scrollbar can
            // sit flush right. Delegates retain the visual five-pixel inset.
            anchors.rightMargin: 0
            // A new snapshot of a retained menu can change row contents
            // under a dialog. Keep the viewport and delegates when the row
            // count is unchanged instead of resetting ListView on every Apply.
            readonly property bool revisioned: Number(menuOverlay.frame.itemsRevision) > 0
            model: revisioned ? menuOverlay.effectiveItems.length : menuOverlay.effectiveItems
            reuseItems: historyMenu
            // Flickable's pixelAligned means logical pixels, which is the
            // wrong grid at fractional DPR. History rows use physical pixels.
            pixelAligned: !historyMenu
            readonly property bool historyMenu: menuOverlay.historyMenu
            property bool initialPositionReady: false
            property var locationAnchor: null
            property int historyAnchorIndex: -1
            property real historyAnchorY: 0
            property Item historyAnchorItem: null
            // ListView may round its private scroll position during polish.
            // Keep the entire content on the keyboard anchor until it settles;
            // the viewport and scrollbar themselves must not move.
            contentItem.transform: Translate {
                y: popupMenuList.historyAnchorIndex === menuOverlay.semanticSelectedIndex
                   && popupMenuList.historyAnchorItem
                   ? popupMenuList.contentY - popupMenuList.historyAnchorItem.y
                     + popupMenuList.historyAnchorY : 0
            }
            opacity: historyMenu && !initialPositionReady ? 0 : 1
            clip: true
            // ListView resets currentIndex while installing a model. Keep the
            // visual cursor synchronized explicitly with the authoritative Go
            // menu selection instead of allowing that local reset to win.
            currentIndex: -1
            // Selection is drawn by the semantic delegate. Let only our
            // containment function move the history viewport, not Qt's
            // deferred logical-pixel highlight tracking during polish.
            highlightFollowsCurrentItem: !historyMenu
            boundsBehavior: Flickable.StopAtBounds
            interactive: popupMenuScrollBar.nativeOverflow
            // Keep wheel motion local. menu.scroll also advances the Go cursor.
            DialogWheelScroll {
                viewport: popupMenuList
                hostWindow: menuOverlay.hostWindow
                rowHeight: menuOverlay.effectiveMenuRowHeight
                containAtBounds: true
                onScrolled: popupMenuList.historyAnchorIndex = -1
            }
            transform: Translate {
                y: menuOverlay.dropdownContentShift
            }

            function historyViewportAnchorY(value) {
                // Snap the viewport edge once, before subtracting the large
                // recycled row coordinate. A half-pixel edge otherwise rounds
                // in opposite directions as floating-point subtraction varies.
                const sceneY = mapToItem(hostWindow.contentItem, 0, value).y
                const physicalY = sceneY * hostWindow.dpr
                // Layout arithmetic can produce n + .5 +/- machine epsilon.
                // Keep that tie deterministic while retaining the pixel grid.
                return value + Math.round(physicalY + 1e-7) / hostWindow.dpr - sceneY
            }

            function maintainHistoryAnchor() {
                if (!historyMenu || moving || popupMenuScrollBar.pressed
                        || historyAnchorIndex !== menuOverlay.semanticSelectedIndex)
                    return
                const row = itemAtIndex(historyAnchorIndex)
                if (row && Math.abs(contentY - (row.y - historyAnchorY)) > .001)
                    contentY = row.y - historyAnchorY
            }
            // Recycling can adjust the list origin during polish, after the
            // keyboard containment pass. Preserve its viewport anchor, but
            // relinquish it as soon as the user scrolls independently.
            onContentYChanged: Qt.callLater(maintainHistoryAnchor)
            onMovingChanged: if (moving) historyAnchorIndex = -1

            function syncTopPosition(revealSelection = true, applyTopHint = true) {
                if (menuOverlay.dropdownMode
                        && !menuOverlay.dropdownOpenSettled) {
                    menuOverlay.initializeDropdownPosition()
                    return
                }
                if (count > 0 && !popupMenuScrollBar.pressed) {
                    if (applyTopHint) {
                        historyAnchorIndex = -1
                        positionViewAtIndex(menuOverlay.semanticTopIndex,
                                            ListView.Beginning)
                    }
                    // Console top/viewHeight do not include native title and
                    // row metrics. Use its hint for opening/explicit scrolling,
                    // but preserve the native viewport on keyboard selection.
                    // Reveal the cursor only when it leaves that viewport.
                    // Scroll-only acknowledgements must not pull the user back.
                    if (revealSelection && menuOverlay.semanticSelectedIndex >= 0) {
                        if (historyMenu)
                            forceLayout()
                        const visibleRow = itemAtIndex(menuOverlay.semanticSelectedIndex)
                        if (historyMenu && visibleRow) {
                            // Contain schedules a Flickable fixup that rounds
                            // the viewport again during polish. History rows
                            // already provide exact geometry: move directly.
                            if (visibleRow.y < contentY) {
                                historyAnchorY = historyViewportAnchorY(0)
                                historyAnchorItem = visibleRow
                                contentY = visibleRow.y - historyAnchorY
                                historyAnchorIndex = menuOverlay.semanticSelectedIndex
                            } else if (visibleRow.y + visibleRow.height > contentY + height) {
                                historyAnchorY = historyViewportAnchorY(height - visibleRow.height)
                                historyAnchorItem = visibleRow
                                contentY = visibleRow.y - historyAnchorY
                                historyAnchorIndex = menuOverlay.semanticSelectedIndex
                            } else {
                                historyAnchorIndex = -1
                            }
                            return
                        }
                        if (visibleRow && visibleRow.y >= contentY - .01
                                && visibleRow.y + visibleRow.height <= contentY + height + .01)
                            return
                        positionViewAtIndex(menuOverlay.semanticSelectedIndex,
                                            ListView.Contain)
                        if (historyMenu) {
                            forceLayout()
                        }
                        // Qt's positioning can round contentY to logical
                        // pixels. Round outward so a fractional-DPR last row
                        // is not clipped by the remaining fraction of a pixel.
                        const row = itemAtIndex(menuOverlay.semanticSelectedIndex)
                        // Contain rounds to logical pixels. At 175%, its
                        // leading-edge remainder varies by row, making the
                        // first line jump even after the glyphs are snapped.
                        if (historyMenu && row && Math.abs(row.y - contentY) <= 1.01) {
                            historyAnchorY = historyViewportAnchorY(0)
                            historyAnchorItem = row
                            contentY = row.y - historyAnchorY
                            historyAnchorIndex = menuOverlay.semanticSelectedIndex
                        } else if (historyMenu && row
                                 && Math.abs(row.y + row.height - contentY - height) <= 1.01) {
                            historyAnchorY = historyViewportAnchorY(height - row.height)
                            historyAnchorItem = row
                            contentY = row.y - historyAnchorY
                            historyAnchorIndex = menuOverlay.semanticSelectedIndex
                        } else if (row && row.y + row.height > contentY + height)
                            contentY = Math.ceil((row.y + row.height - height)
                                                * hostWindow.dpr) / hostWindow.dpr
                        else if (row && row.y < contentY)
                            contentY = Math.floor(row.y * hostWindow.dpr) / hostWindow.dpr
                    }
                }
            }

            // Expansion can replace the rows twice (loading, then children).
            // Restore the clicked disclosure instead of the terminal viewport.
            function restoreLocationAnchor() {
                const anchor = locationAnchor
                const index = menuOverlay.semanticSelectedIndex
                const items = menuOverlay.effectiveItems
                const node = items[index]
                const next = items[index + 1]
                if (node?.id !== anchor.id || !next?.id?.startsWith("loading:"))
                    locationAnchor = null
                if (node?.id !== anchor.id)
                    return false
                const expanded = node.details?.expanded === "true"
                const top = menuOverlay.heightBeforeIndex(index)
                const bottom = menuOverlay.heightBeforeIndex(index + (expanded ? 2 : 1))
                // Scroll just enough to expose the first child if needed.
                const offset = Math.max(0, bottom - height, top - anchor.y)
                contentY = originY + hostWindow.snapPx(Math.min(offset,
                    Math.max(0, menuOverlay.menuContentHeight - height)))
                return true
            }

            function prepareInitialPosition() {
                if (!menuOverlay.componentReady || height <= 0)
                    return
                // Realize row geometry before positioning; never expose the
                // default top-of-list viewport while waiting for ListView polish.
                forceLayout()
                menuOverlay.syncListSelection()
                if (!locationAnchor || !restoreLocationAnchor())
                    syncTopPosition()
                initialPositionReady = true
            }

            onHeightChanged: {
                if (!initialPositionReady)
                    Qt.callLater(prepareInitialPosition)
                else
                    Qt.callLater(syncTopPosition)
            }

            Component.onCompleted: {
                Qt.callLater(prepareInitialPosition)
            }
            onModelChanged: {
                initialPositionReady = false
                Qt.callLater(prepareInitialPosition)
            }
            onCountChanged: {
                if (menuOverlay.dropdownMode
                        && !menuOverlay.dropdownOpenSettled)
                    menuOverlay.initializeDropdownPosition()
            }

            delegate: revisioned ? snapshotRow : standardRow
            property Component snapshotRow: SemanticMenuItemDelegate {
                modelData: menuOverlay.effectiveItems[index] ?? ({})
                hostWindow: menuOverlay.hostWindow
                overlayController: menuOverlay
                popupSurfaceItem: popupSurface
                popupList: popupMenuList
                scrollBar: popupMenuScrollBar
            }
            property Component standardRow: SemanticMenuItemDelegate {
                hostWindow: menuOverlay.hostWindow
                overlayController: menuOverlay
                popupSurfaceItem: popupSurface
                popupList: popupMenuList
                scrollBar: popupMenuScrollBar
                // Recycled delegates can move during polish without a change
                // to contentY. Reapply the keyboard anchor in that case too.
                onYChanged: {
                    if (popupMenuList.historyMenu
                            && index === popupMenuList.historyAnchorIndex)
                        Qt.callLater(popupMenuList.maintainHistoryAnchor)
                }
            }

            ScrollBar.vertical: F4ScrollBar {
                id: popupMenuScrollBar
                objectName: "semanticMenuScrollBar-"
                            + hostWindow.cleanText(menuOverlay.frame.id)
                hostWindow: menuOverlay.hostWindow
                thickness: menuOverlay.historyMenu ? 16 : 8
                readonly property bool nativeOverflow:
                    menuOverlay.menuContentHeight
                    > popupMenuList.height
                      + 0.5 / Math.max(1, menuOverlay.hostWindow.dpr)
                policy: nativeOverflow
                        ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                z: 3
                property bool nativeDragActive: false

                onPressedChanged: {
                    if (pressed) {
                        popupMenuList.historyAnchorIndex = -1
                        nativeDragActive = true
                    } else if (nativeDragActive) {
                        nativeDragActive = false
                        menuOverlay.commitNativeScrollTop()
                    }
                }
            }
        }

        HostPixelAlignedImage {
            id: dropdownChevronDown
            hostWindow: menuOverlay.hostWindow
            objectName: "semanticDropdownChevronDown-"
                        + hostWindow.cleanText(menuOverlay.frame.id)
            readonly property url rasterizedIconSource:
                hostWindow.lucideIconSource(
                    "chevron-down", 14, hostWindow.textColor)
            x: menuOverlay.dropdownAnchorIndicatorRect.x - popupSurface.x
            y: menuOverlay.dropdownAnchorIndicatorRect.y - popupSurface.y
            width: menuOverlay.dropdownAnchorIndicatorRect.width
            height: menuOverlay.dropdownAnchorIndicatorRect.height
            source: rasterizedIconSource
            smooth: false
            opacity: 1 - menuOverlay.revealProgress
            visible: menuOverlay.dropdownMode
                     && menuOverlay.dropdownAnchorReady && opacity > 0
            z: 5
        }

        HostPixelAlignedImage {
            id: dropdownChevronUp
            hostWindow: menuOverlay.hostWindow
            objectName: "semanticDropdownChevronUp-"
                        + hostWindow.cleanText(menuOverlay.frame.id)
            readonly property url rasterizedIconSource:
                hostWindow.lucideIconSource(
                    "chevron-up", 14, hostWindow.textColor)
            x: menuOverlay.dropdownAnchorIndicatorRect.x - popupSurface.x
            y: menuOverlay.dropdownAnchorIndicatorRect.y - popupSurface.y
            width: menuOverlay.dropdownAnchorIndicatorRect.width
            height: menuOverlay.dropdownAnchorIndicatorRect.height
            source: rasterizedIconSource
            smooth: false
            opacity: menuOverlay.revealProgress
            visible: menuOverlay.dropdownMode
                     && menuOverlay.dropdownAnchorReady && opacity > 0
            z: 5
        }

        Text {
            id: popupMenuBottomHint
            objectName: "semanticMenuBottomHint-"
                        + hostWindow.cleanText(menuOverlay.frame.id)
            // Center the leaf itself, not the glyphs inside an odd-width text
            // box: both the origin and native glyph translation must be static.
            width: Math.max(0, Math.min(
                parent.width - 2 * hostWindow.snapPx(8),
                Math.ceil(implicitWidth * hostWindow.dpr) / hostWindow.dpr))
            height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
            x: hostWindow.snapPx((parent.width - width) / 2)
            y: hostWindow.snapPx(parent.height - menuOverlay.menuFooterHeight
                                + (menuOverlay.menuFooterHeight - height) / 2)
            text: menuOverlay.footerHint
            textFormat: Text.PlainText
            color: hostWindow.mutedText
            font.pixelSize: (hostWindow ? hostWindow.uiTextSize(11) : 11)
            elide: Text.ElideMiddle
            visible: text !== ""
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(popupMenuBottomHint, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(popupMenuBottomHint, hostWindow.contentItem)
            }
        }

    }

    Loader {
        id: windowChrome
        parent: menuSurface.menuOverlay
        active: menuOverlay.windowMode
        z: 161
        sourceComponent: GenericDialog {
            hostWindow: menuOverlay.hostWindow
            menuBar: menuOverlay.menuBar
            externalBody: true
            frame: Object.assign({}, menuOverlay.frame, {showClose: true, showZoom: true})
            closeAction: "menu.close"
            geometryAction: "menu.geometry"
            geometryLeft: 0
            geometryRight: hostWindow.width
            preferredWidth: menuOverlay.frame.presentation === "fullWidth"
                ? availableWidth : Math.min(availableWidth, menuOverlay.preferredMenuWidth())
            preferredHeight: Math.min(availableHeight, menuOverlay.preferredMenuHeight())
        }
    }
}
