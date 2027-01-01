pragma ComponentBehavior: Bound
// architecture-check: allow-file-lines - popup modes share one focus, animation and anchor state machine
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl

Item {
    id: menuOverlay

    readonly property var dialogColors: dialogColorContext.colors
    DialogColorContext {
        id: dialogColorContext
        control: menuOverlay
        anchor: menuOverlay.dropdownAnchor
                || menuOverlay.hostWindow.dropdownAnchorForId(menuOverlay.frame.ownerId)
    }
    required property ApplicationWindow hostWindow
    required property Item menuBar
    required property Item semanticLayer
    required property QtObject shellController
    // Local dialog choices use the same anchored menu and transitions as
    // semantic combos, but their draft and activation live entirely in Qt.
    property Item localDropdown: null
    anchors.fill: parent
    property var frame: ({})
    readonly property bool windowMode: frame.presentation === "window" || frame.presentation === "fullWidth"
    property bool closing: false
    property bool componentReady: false
    property real revealProgress: 1
    property int openingSelectedIndex: 0
    property int closingSelectedIndex: 0
    property real closeContentShiftTarget: 0
    property bool dropdownOpenSettled: false
    property bool dropdownPresentationInitialized: false
    readonly property bool dropdownAnimationRunning:
        dropdownOpenAnimation.running || dropdownCloseAnimation.running
    signal closeAnimationFinished()

    readonly property bool dropdownMode:
        hostWindow.cleanText(frame.presentation) === "dropdown"
        && hostWindow.cleanText(frame.ownerId) !== ""
    readonly property var dropdownAnchor: {
        if (localDropdown)
            return localDropdown.control
        const revision = hostWindow.dropdownAnchorRevision
        return revision >= 0 && dropdownMode
                ? hostWindow.dropdownAnchorForId(frame.ownerId) : null
    }
    // Do not paint a guessed chevron while the owning combo is still being
    // incubated.  The guess is often one physical pixel away from the final
    // indicator at 175% DPR, so showing it first creates a visible jump when
    // the anchor registration arrives a turn later.
    property bool dropdownAnchorIndicatorReady: false
    property rect dropdownAnchorIndicatorStableRect: Qt.rect(0, 0, 0, 0)
    property bool dropdownAnchorGeometryReady: false
    property rect dropdownAnchorStableRect: Qt.rect(0, 0, 0, 0)
    readonly property bool dropdownAnchorReady:
        dropdownAnchor !== null && dropdownAnchorIndicatorReady
    // A semantic menu can arrive before its native owner has completed layout.
    // Wait for the mapped rectangle (and the combo's indicator) before showing it.
    readonly property bool dropdownOpeningGeometryReady: dropdownAnchorGeometryReady
        && dropdownAnchor !== null
        && (dropdownAnchor.externallyOwnedPopup !== true || dropdownAnchorIndicatorReady)
    function fallbackDropdownAnchorRect() {
        const fallbackHeight = hostWindow.dialogControlHeight
        return Qt.rect(hostWindow.snapPx(hostWindow.pxX(frame.x)),
                       hostWindow.snapPx(hostWindow.pxY(frame.y)
                                         - fallbackHeight),
                       hostWindow.snapPx(hostWindow.pxW(frame.w)),
                       hostWindow.snapPx(fallbackHeight))
    }
    readonly property rect dropdownAnchorRect: {
        if (dropdownAnchorGeometryReady)
            return dropdownAnchorStableRect
        const anchor = dropdownAnchor
        if (anchor) {
            const mapped = anchor.mapToItem(hostWindow.contentItem, 0, 0)
            return Qt.rect(hostWindow.snapPx(mapped.x),
                           hostWindow.snapPx(mapped.y),
                           hostWindow.snapPx(anchor.width),
                           hostWindow.snapPx(anchor.height))
        }
        return fallbackDropdownAnchorRect()
    }
    // Read the indicator after the combo template has laid it out, then snap
    // its *scene* position once. The stable value is deliberately retained
    // while the native ComboBox template is being reparented (for example
    // when the host window loses activation). During that short interval
    // mapToItem can report (0, 0); publishing that transient result is what
    // makes the expanded chevron jump to the popup's top-left corner.
    readonly property rect dropdownAnchorIndicatorRect: {
        if (dropdownAnchorIndicatorReady)
            return dropdownAnchorIndicatorStableRect
        const size = hostWindow.snapPx(14)
        const rightInset = hostWindow.snapPx(10)
        return Qt.rect(
            hostWindow.snapPx(dropdownAnchorRect.x
                              + hostWindow.snapPx(dropdownAnchorRect.width - size
                                                  - rightInset)),
            hostWindow.snapPx(dropdownAnchorRect.y
                              + (dropdownAnchorRect.height - size) / 2),
            size, size)
    }

    function refreshDropdownAnchorIndicator() {
        // QQuickItem mapping is not stable while the native window is
        // deactivated.  In particular, the ComboBox template can briefly
        // report its indicator at (0, 0) while it is detached from the scene
        // graph.  Keep the last coherent presentation geometry until the
        // window is active again instead of publishing that transient point.
        if (!hostWindow || !hostWindow.active)
            return
        const anchor = dropdownAnchor
        if (!anchor || !anchor.parent || !anchor.visible || !hostWindow.contentItem
                || typeof anchor.mapToItem !== "function")
            return
        const anchorMapped = anchor.mapToItem(hostWindow.contentItem, 0, 0)
        const anchorX = Number(anchorMapped.x)
        const anchorY = Number(anchorMapped.y)
        const anchorWidth = Number(anchor.width)
        const anchorHeight = Number(anchor.height)
        if (!isFinite(anchorX) || !isFinite(anchorY)
                || !isFinite(anchorWidth) || !isFinite(anchorHeight)
                || anchorWidth <= 0 || anchorHeight <= 0)
            return
        const nextAnchor = Qt.rect(hostWindow.snapPx(anchorX),
                                   hostWindow.snapPx(anchorY),
                                   hostWindow.snapPx(anchorWidth),
                                   hostWindow.snapPx(anchorHeight))
        const previousAnchor = dropdownAnchorStableRect
        const anchorChanged = !dropdownAnchorGeometryReady
                || Math.abs(previousAnchor.x - nextAnchor.x) > 0.0001
                || Math.abs(previousAnchor.y - nextAnchor.y) > 0.0001
                || Math.abs(previousAnchor.width - nextAnchor.width) > 0.0001
                || Math.abs(previousAnchor.height - nextAnchor.height) > 0.0001
        if (anchorChanged)
            dropdownAnchorStableRect = nextAnchor
        dropdownAnchorGeometryReady = true

        const indicator = anchor ? anchor.indicator : null
        if (!indicator || !indicator.parent || !hostWindow.contentItem
                || typeof indicator.mapToItem !== "function"
                || Number(indicator.width) <= 0
                || Number(indicator.height) <= 0)
            return
        const mapped = indicator.mapToItem(hostWindow.contentItem, 0, 0)
        const x = Number(mapped.x)
        const y = Number(mapped.y)
        const width = Number(indicator.width)
        const height = Number(indicator.height)
        if (!isFinite(x) || !isFinite(y) || !isFinite(width)
                || !isFinite(height) || width <= 0 || height <= 0)
            return
        // A detached ComboBox can briefly map both the indicator and its
        // owner to (0, 0) while the host window is being deactivated.  That
        // pair is finite and positive, but it is not a usable presentation
        // coordinate.  The indicator is right-aligned by F4ComboBox, so it
        // must remain inside the owner and in its trailing half.  Rejecting
        // impossible mappings keeps the last coherent rect instead of
        // moving the chevron to the popup's top-left corner.
        const tolerance = hostWindow.snapPx(1)
        const insideAnchor = x >= anchorX - tolerance
                && y >= anchorY - tolerance
                && x + width <= anchorX + anchorWidth + tolerance
                && y + height <= anchorY + anchorHeight + tolerance
        const inTrailingHalf = x + width / 2
                >= anchorX + anchorWidth / 2 - tolerance
        if (!insideAnchor || !inTrailingHalf)
            return
        const next = Qt.rect(hostWindow.snapPx(x),
                             hostWindow.snapPx(y),
                             hostWindow.snapPx(width),
                             hostWindow.snapPx(height))
        const previous = dropdownAnchorIndicatorStableRect
        const changed = !dropdownAnchorIndicatorReady
                || Math.abs(previous.x - next.x) > 0.0001
                || Math.abs(previous.y - next.y) > 0.0001
                || Math.abs(previous.width - next.width) > 0.0001
                || Math.abs(previous.height - next.height) > 0.0001
        if (changed)
            dropdownAnchorIndicatorStableRect = next
        dropdownAnchorIndicatorReady = true
    }
    readonly property bool fromMenuBar: frame.menuBarSubmenu === true
    readonly property bool filterActive: frame.filterActive === true
    readonly property real filterHeight: filterActive ? hostWindow.dialogControlHeight + menuEdgeInset : 0
    // The menu bar's optimistic preview always contains the unfiltered rows.
    readonly property bool useBarPreview: fromMenuBar && !filterActive
    // Chrome may acknowledge closure before the command-menu model removes
    // this popup. Do not paint its stale semantic selection in that interval.
    visible: !fromMenuBar || menuBar.menu.active === true
    readonly property bool hasParentMenu:
        hostWindow.cleanText(frame.parentId) !== ""
    readonly property var parentMenu: hasParentMenu
        ? hostWindow.menuOverlayForId(frame.parentId) : null
    readonly property int openChildIndex: {
        if (!frame.id || localDropdown)
            return -1
        const child = hostWindow.overlayFrames().find(item =>
            item.kind === "menu" && item.parentId === frame.id)
        return child ? Number(child.anchorIndex || 0) : -1
    }
    // The icon opens a vertical tree. Only its root is anchored to the
    // title bar. Every child uses the ordinary menu row as its anchor.
    readonly property bool applicationMenu: frame.presentation === "applicationMenu"
        || parentMenu?.applicationMenu === true
    readonly property Item applicationAnchor: applicationMenu && !hasParentMenu
        ? hostWindow.appIconItem : null
    readonly property string menuTitleText:
        hostWindow.cleanText(frame.title).trim()
    readonly property bool showMenuTitle:
        !dropdownMode && !fromMenuBar && !hasParentMenu
        && menuTitleText !== ""
    readonly property real menuTitleHeight: windowMode ? hostWindow.snapPx(44) : showMenuTitle
        ? hostWindow.snapPx(Math.max(hostWindow.ch,
                                    popupMenuTitle.implicitHeight) + 10) : 0
    readonly property int effectiveMenuIndex:
        fromMenuBar && hostWindow.menuBarPreviewIndex >= 0
        ? hostWindow.menuBarPreviewIndex
        : Number(hostWindow.menuBarModel.selected || 0)
    // Keep the model dependency visible to QML.  Looking the item up through
    // hostWindow.menuBarItem() hides the read from the binding engine; when a
    // popup is created in the same turn as the menu-bar update it then keeps a
    // null preview until an unrelated key event (such as Alt) re-evaluates it.
    readonly property var previewMenuItem: {
        if (!useBarPreview)
            return null
        const items = hostWindow.menuBarModel.items || []
        for (var i = 0; i < items.length; ++i) {
            if (Number(items[i].index) === Number(effectiveMenuIndex))
                return items[i]
        }
        return null
    }
    readonly property var effectiveItems:
        previewMenuItem && previewMenuItem.items
        ? previewMenuItem.items : (frame.items || [])
    readonly property bool historyMenu: effectiveItems.length > 0
        && !!effectiveItems[0].details && effectiveItems[0].details.kind === "history"
    readonly property bool previewIsAhead:
        fromMenuBar && previewMenuItem
        && effectiveMenuIndex
           !== Number(hostWindow.menuBarModel.selected || 0)
    // Measure the whole level, including rows outside the ListView viewport.
    // A checkmark and a command icon occupy independent columns.
    readonly property real menuLeadingInset: hostWindow.snapPx(10)
    readonly property real menuSlotWidth: hostWindow.snapPx(22)
    readonly property bool hasCheckColumn: !historyMenu && effectiveItems.some(item =>
        !item.separator && !item.header && (item.checked === true || item.checkable === true))
    readonly property real menuIconInset: menuLeadingInset + (hasCheckColumn ? menuSlotWidth : 0)
    readonly property real menuIconColumnWidth: {
        if (historyMenu) return 0
        let slot = 0
        for (const item of effectiveItems) {
            if (item.separator || item.header) continue
            if (item.details?.iconTheme !== undefined) return hostWindow.snapPx(28)
            if (item.icon || item.details?.icon || isDriveContent(item)) slot = menuSlotWidth
        }
        return slot
    }
    readonly property bool hasLeadingIndicator: hasCheckColumn || menuIconColumnWidth > 0
    readonly property real menuLabelInset: menuIconInset + menuIconColumnWidth
    function commandLabel(item) {
        const label = hostWindow.cleanText(item.text)
        return hasLeadingIndicator ? label.replace(/^\s+/, "") : label
    }

    function isDriveContent(item) {
        const details = item.details
        return !!details && details.iconTheme === undefined && details.kind !== "history"
            && details.kind !== "plugin" && details.kind !== "userMenu" && details.kind !== "windowsLocation"
    }
    readonly property real menuRowHeight:
        hostWindow.snapPx(Math.max(27, hostWindow.ch * 1.02, menuFontMetrics.height + 10))
    FontMetrics { id: menuFontMetrics; font: hostWindow.font }
    readonly property real effectiveMenuRowHeight:
        dropdownMode ? dropdownAnchorRect.height : menuRowHeight
    // Section labels are intentionally separated from the preceding
    // item. They are menu chrome, not rows that need to align with a
    // leading icon or tag dot.
    readonly property real menuHeaderTopPadding: hostWindow.snapPx(6)
    readonly property real menuHeaderHeight:
        hostWindow.snapPx(Math.max(23, hostWindow.ch * 0.9))
        + menuHeaderTopPadding
    readonly property real menuSeparatorHeight: hostWindow.snapPx(11)
    readonly property real menuEdgeInset: hostWindow.snapPx(5)
    readonly property string footerHint: hostWindow.keyBarModel.popup ? "" : hostWindow.cleanText(frame.bottomHint)
    readonly property real menuFooterHeight:
        footerHint !== ""
        ? hostWindow.snapPx(hostWindow.ch) : menuEdgeInset
    readonly property real menuContentHeight: {
        if (filterActive && effectiveItems.length === 0)
            return effectiveMenuRowHeight
        var height = 0
        for (var i = 0; i < effectiveItems.length; ++i)
            height += itemHeightAt(i)
        return height
    }
    // Keep the full list's footprint for placement even if the first query
    // arrives in the same frame as the filter bar.
    property real unfilteredContentHeight: 0
    onMenuContentHeightChanged: {
        if (!frame.filterText)
            unfilteredContentHeight = menuContentHeight
    }
    // Align the rows, including the inset above the child's first item.
    readonly property real submenuTop: parentMenu
        ? hostWindow.snapPx(parentMenu.rowWindowY(Number(frame.anchorIndex || 0)) - popupMenuList.y)
        : hostWindow.menuTop
    readonly property real popupMinimumY: {
        if (fromMenuBar)
            return Math.max(hostWindow.menuTop, menuBar.windowBottom())
        if (parentMenu) {
            // Scroll long menus below the anchor. Only shift up at the bottom
            // edge when there isn't room for even three rows and the chrome.
            const minRowsHeight = Math.min(menuContentHeight, 3 * effectiveMenuRowHeight)
            if (submenuTop + popupMenuList.y + minRowsHeight + menuFooterHeight <= hostWindow.menuBottom)
                return Math.max(hostWindow.menuTop, submenuTop)
        }
        return hostWindow.menuTop
    }
    readonly property real dropdownHeightBeforeSelection:
        heightBeforeIndex(openingSelectedIndex)
    readonly property real dropdownSelectedHeight:
        itemHeightAt(openingSelectedIndex)
    readonly property real dropdownDesiredTop:
        dropdownAnchorRect.y - dropdownHeightBeforeSelection - menuEdgeInset - filterHeight
    readonly property real dropdownDesiredBottom:
        dropdownAnchorRect.y + dropdownSelectedHeight
        + menuContentHeight - dropdownHeightBeforeSelection
        - dropdownSelectedHeight + menuEdgeInset
    readonly property real dropdownOpenTop:
        hostWindow.menuY(dropdownDesiredTop, dropdownAnchorRect.height)
    readonly property real dropdownOpenBottom:
        hostWindow.snapPx(Math.min(hostWindow.menuBottom, dropdownDesiredBottom))
    readonly property real dropdownOpenHeight:
        Math.min(hostWindow.menuAvailableHeight, hostWindow.snapPx(
            Math.max(dropdownAnchorRect.height + filterHeight, dropdownOpenBottom - dropdownOpenTop)))
    readonly property real dropdownViewportHeight:
        hostWindow.snapPx(Math.max(dropdownAnchorRect.height,
                                   dropdownOpenHeight - 2 * menuEdgeInset - filterHeight))
    readonly property real dropdownInitialContentY: {
        const wanted = dropdownOpenTop + menuEdgeInset + filterHeight
                + dropdownHeightBeforeSelection - dropdownAnchorRect.y
        return Math.max(0, Math.min(
            Math.max(0, menuContentHeight - dropdownViewportHeight), wanted))
    }
    readonly property real dropdownContentShift:
        dropdownMode && closing
        ? (1 - revealProgress) * closeContentShiftTarget : 0
    // The list has a presentation inset on both sides of the expanded
    // control.  Keep the selected row exactly the collapsed control's size,
    // then leave one inset visible at the popup's right edge as well.  The
    // frame is moved left by the leading inset so the selected row remains
    // anchored to the collapsed control's screen x.
    readonly property real dropdownFrameWidth:
        hostWindow.snapPx(dropdownAnchorRect.width + 2 * menuEdgeInset)
    readonly property real dropdownFrameX:
        hostWindow.snapPx(dropdownAnchorRect.x - menuEdgeInset)
    readonly property real dropdownListX:
        // Both values are already snapped to the same physical grid.  Taking
        // their difference keeps the first delegate's left edge exactly at
        // the collapsed control's left edge instead of introducing a second
        // rounding error.
        hostWindow.snapPx(dropdownAnchorRect.x - dropdownFrameX)
    property int pointerSelectedIndex: -1
    property bool pointerOverInactiveRow: false
    property int semanticSelectedIndex: 0
    property int semanticTopIndex: 0
    property point pointerSelectionPosition: hostWindow.focusTarget.pointerScreenPosition()
    readonly property int activePointerSelectedIndex:
        useBarPreview
        && hostWindow.menuPointerMenuIndex === effectiveMenuIndex
        ? hostWindow.menuPointerItemIndex : pointerSelectedIndex
    readonly property int visualSelectedIndex:
        pointerOverInactiveRow ? -1 : activePointerSelectedIndex >= 0
        ? activePointerSelectedIndex
        : useBarPreview && hostWindow.menuBarOpenedByPointer
          && !hostWindow.menuBarPointerHasSelectedItem ? -1
        : previewIsAhead ? 0
        : semanticSelectedIndex

    function boundedItemIndex(index) {
        return Math.max(0, Math.min(Math.max(0, effectiveItems.length - 1),
                                    Number(index || 0)))
    }

    function isSectionHeading(item) {
        return item.header === true
            || (item.separator === true && hostWindow.cleanText(item.text).trim() !== "")
    }

    function itemHeight(item) {
        return item.separator && isSectionHeading(item)
             ? hostWindow.snapPx(Math.max(menuSeparatorHeight, menuFontMetrics.height + 10))
               + menuHeaderTopPadding
             : isSectionHeading(item) ? menuHeaderHeight
             : item.separator ? menuSeparatorHeight
             : item.details && item.details.kind !== "history" && item.details.kind !== "userMenu" ? driveRowHeight : effectiveMenuRowHeight
    }

    function itemHeightAt(index) {
        if (index < 0 || index >= effectiveItems.length)
            return effectiveMenuRowHeight
        return itemHeight(effectiveItems[index])
    }

    function heightBeforeIndex(index) {
        const end = Math.max(0, Math.min(effectiveItems.length,
                                         Number(index || 0)))
        var height = 0
        for (var i = 0; i < end; ++i)
            height += itemHeightAt(i)
        return height
    }

    function dropdownRowWindowY(index) {
        const row = popupMenuList.itemAtIndex(index)
        if (row)
            return row.mapToItem(hostWindow.contentItem, 0, 0).y
        return dropdownOpenTop + menuEdgeInset + filterHeight - popupMenuList.contentY
                + heightBeforeIndex(index)
    }

    function initializeDropdownPosition() {
        if (!dropdownMode || popupMenuList.count <= 0)
            return
        popupMenuList.contentY = dropdownInitialContentY
    }

    function beginDropdownOpening() {
        if (!dropdownMode || !dropdownPresentationInitialized)
            return
        dropdownCloseAnimation.stop()
        closeContentShiftTarget = 0
        dropdownOpenSettled = false
        initializeDropdownPosition()
        dropdownOpenAnimation.start()
    }

    function initializeDropdownPresentation() {
        if (!componentReady || !dropdownMode || !dropdownOpeningGeometryReady
                || dropdownPresentationInitialized || closing)
            return
        openingSelectedIndex = boundedItemIndex(
                    Math.max(0, Number(frame.selected || 0)))
        closingSelectedIndex = openingSelectedIndex
        closeContentShiftTarget = 0
        revealProgress = 0
        dropdownOpenSettled = false
        popupMenuList.forceLayout()
        syncListSelection()
        initializeDropdownPosition()
        dropdownPresentationInitialized = true
        beginDropdownOpening()
    }

    function beginDropdownClosing() {
        if (!dropdownMode || !dropdownPresentationInitialized) {
            closeAnimationFinished()
            return
        }
        dropdownOpenAnimation.stop()
        closingSelectedIndex = boundedItemIndex(visualSelectedIndex)
        closeContentShiftTarget = dropdownAnchorRect.y
                - dropdownRowWindowY(closingSelectedIndex)
        dropdownOpenSettled = false
        if (revealProgress <= 0.001) {
            closeAnimationFinished()
            return
        }
        dropdownCloseAnimation.start()
    }

    function syncFrameState() {
        // Pointer-opened children have no command selected yet.
        const selected = Math.max(-1, Number(frame.selected || 0))
        if (semanticSelectedIndex !== selected && activePointerSelectedIndex !== selected)
            pointerOverInactiveRow = false
        semanticSelectedIndex = selected
        semanticTopIndex = Math.max(0, Number(frame.top || 0))
    }

    function syncListSelection() {
        const wanted = historyMenu ? -1 : Math.max(-1, Number(visualSelectedIndex))
        if (popupMenuList.currentIndex !== wanted) {
            const top = popupMenuList.contentY
            popupMenuList.currentIndex = wanted
            popupMenuList.contentY = top
        }
    }

    function applyCommandMenuStates(states) {
        const frameId = String(frame.id || "")
        for (var i = 0; i < states.length; ++i) {
            if (String(states[i].id || "") !== frameId)
                continue
            const selected = Math.max(-1, Number(states[i].selected || 0))
            const selectionChanged = semanticSelectedIndex !== selected
            const topChanged = semanticTopIndex !== Math.max(0,
                Number(states[i].top || 0))
            const pointerAcknowledgement = activePointerSelectedIndex >= 0
                && activePointerSelectedIndex === selected
            // Initial/repeated state echoes are not scroll commands. Replaying
            // the console top here would undo the native containment above.
            if (!selectionChanged && !topChanged)
                return
            if (selectionChanged && !pointerAcknowledgement)
                pointerOverInactiveRow = false
            semanticSelectedIndex = selected
            semanticTopIndex = Math.max(0,
                Number(states[i].top || 0))
            if (!useBarPreview)
                pointerSelectedIndex = -1
            else
                Qt.callLater(reconcilePointerState)
            if (!pointerAcknowledgement)
                Qt.callLater(function() {
                    popupMenuList.syncTopPosition(selectionChanged, !selectionChanged)
                })
            return
        }
    }

    property Item grabbedPointerItem: null
    function clearGrabbedPointer() {
        if (grabbedPointerItem) grabbedPointerItem.cancelSubmenuHover()
        grabbedPointerItem = null
    }
    function handleGrabbedPointer(windowX, windowY, released) {
        if (closing || !visible) return false
        const point = popupMenuList.mapFromItem(hostWindow.contentItem, windowX, windowY)
        if (point.x < 0 || point.x >= popupMenuList.width
                || point.y < 0 || point.y >= popupMenuList.height) {
            clearGrabbedPointer()
            return false
        }
        const index = popupMenuList.indexAt(point.x + popupMenuList.contentX,
                                            point.y + popupMenuList.contentY)
        const item = popupMenuList.itemAtIndex(index)
        if (item !== grabbedPointerItem) {
            clearGrabbedPointer()
            grabbedPointerItem = item
        }
        if (item) {
            item.selectFromGrab()
            if (released) item.activateFromPointer()
        }
        if (released) clearGrabbedPointer()
        return true
    }

    function pointerActuallyMoved(area, mouse) {
        return hostWindow.pointerSelectionMoved(menuOverlay, area, mouse.x, mouse.y)
    }

    function reconcilePointerSelection() {
        if (!useBarPreview || previewIsAhead
                || hostWindow.menuPointerMenuIndex !== effectiveMenuIndex
                || hostWindow.menuPointerItemIndex < 0
                || hostWindow.menuPointerSentItemIndex
                   !== hostWindow.menuPointerItemIndex
                || semanticSelectedIndex
                   !== hostWindow.menuPointerItemIndex)
            return
        // Go now owns exactly the row already painted by QML. Dropping
        // the local override is visually lossless and lets the next
        // keyboard Up/Down scene become authoritative immediately.
        hostWindow.clearMenuPointerSelection()
    }

    function retargetPointerSelection() {
        if (!useBarPreview || previewIsAhead
                || hostWindow.menuPointerMenuIndex !== effectiveMenuIndex
                || hostWindow.menuPointerItemIndex < 0)
            return
        var frameId = String(frame.id || "")
        if (frameId === "" || hostWindow.menuPointerFrameId === frameId)
            return
        // A locally previewed top-level menu can receive pointer input
        // before Go has replaced the old submenu frame. Once the
        // matching frame arrives, retarget the pending row selection
        // instead of sending it with the stale popup id.
        hostWindow.menuPointerFrameId = frameId
        hostWindow.menuPointerSentItemIndex = -1
        hostWindow.scheduleMenuPointerSync()
    }

    function reconcilePointerState() {
        reconcilePointerSelection()
        // An exact acknowledgement clears the local state above. If
        // it was not an acknowledgement, keep the user's hovered row
        // and bind it to the newly materialized submenu frame.
        retargetPointerSelection()
    }

    onFrameChanged: {
        syncFrameState()
        Qt.callLater(syncListSelection)
        if (!useBarPreview)
            pointerSelectedIndex = -1
        else
            Qt.callLater(reconcilePointerState)
        Qt.callLater(refreshDropdownAnchorIndicator)
    }
    onDropdownAnchorChanged: {
        // A new owner must not inherit the previous combo's indicator until
        // its own template has produced a valid scene mapping.
        dropdownAnchorIndicatorReady = false
        dropdownAnchorGeometryReady = false
        Qt.callLater(refreshDropdownAnchorIndicator)
    }
    onDropdownAnchorRectChanged: Qt.callLater(refreshDropdownAnchorIndicator)
    onDropdownOpeningGeometryReadyChanged: {
        if (dropdownOpeningGeometryReady)
            Qt.callLater(initializeDropdownPresentation)
    }
    onDropdownModeChanged: {
        if (dropdownMode) {
            Qt.callLater(refreshDropdownAnchorIndicator)
            Qt.callLater(initializeDropdownPresentation)
            return
        }
        dropdownOpenAnimation.stop()
        dropdownCloseAnimation.stop()
        dropdownPresentationInitialized = false
        dropdownOpenSettled = false
        dropdownAnchorIndicatorReady = false
        dropdownAnchorGeometryReady = false
        revealProgress = 1
    }
    onVisualSelectedIndexChanged: Qt.callLater(syncListSelection)
    onClosingChanged: {
        if (!componentReady || !dropdownMode)
            return
        if (closing)
            beginDropdownClosing()
        else if (dropdownPresentationInitialized)
            beginDropdownOpening()
        else
            Qt.callLater(initializeDropdownPresentation)
    }
    Component.onCompleted: {
        syncFrameState()
        componentReady = true
        Qt.callLater(refreshDropdownAnchorIndicator)
        Qt.callLater(syncListSelection)
        Qt.callLater(reconcilePointerState)
        Qt.callLater(initializeDropdownPresentation)
    }

    Connections {
        target: menuOverlay.dropdownAnchor
        ignoreUnknownSignals: true
        function onIndicatorChanged() {
            Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
        function onXChanged() {
            Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
        function onYChanged() {
            Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
        function onWidthChanged() {
            Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
        function onHeightChanged() {
            Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
        function onVisibleChanged() {
            Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
        function onParentChanged() {
            Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
    }

    Connections {
        target: menuOverlay.hostWindow
        ignoreUnknownSignals: true
        function onActiveChanged() {
            if (menuOverlay.hostWindow.active)
                Qt.callLater(menuOverlay.refreshDropdownAnchorIndicator)
        }
    }

    NumberAnimation {
        id: dropdownOpenAnimation
        target: menuOverlay
        property: "revealProgress"
        to: 1
        duration: 190
        easing.type: Easing.OutCubic
        onFinished: {
            if (!menuOverlay.closing) {
                menuOverlay.revealProgress = 1
                menuOverlay.dropdownOpenSettled = true
            }
        }
    }

    NumberAnimation {
        id: dropdownCloseAnimation
        target: menuOverlay
        property: "revealProgress"
        to: 0
        duration: 150
        easing.type: Easing.InCubic
        onFinished: {
            if (menuOverlay.closing) {
                menuOverlay.revealProgress = 0
                menuOverlay.closeAnimationFinished()
            }
        }
    }

    Connections {
        target: menuOverlay.shellController
        ignoreUnknownSignals: true
        function onCommandMenuStatesChanged(states) {
            menuOverlay.applyCommandMenuStates(states)
        }
    }

    FontMetrics {
        id: popupMenuMetrics
        font: hostWindow.font
    }

    readonly property real driveRowHeight: effectiveMenuRowHeight
    function driveName(details) {
        return String(details.name || "") + (details.label ? " (" + details.label + ")" : "")
            + (details.network ? " — " + details.network : "")
    }
    function isDriveDetails(details) {
        return details && details.isDrive === "true"
    }
    property int captionMetricsRevision: 0
    Repeater {
        id: driveCaptionMetrics
        model: historyMenu ? [] : effectiveItems.filter(item => isDriveDetails(item.details))
        onItemAdded: menuOverlay.captionMetricsRevision++
        onItemRemoved: menuOverlay.captionMetricsRevision++
        delegate: Text {
            required property var modelData
            objectName: "driveCaptionMeasurement-" + Number(modelData.index)
            visible: false
            font: hostWindow.font
            textFormat: Text.StyledText
            text: hostWindow.mnemonicTextWithAccent(menuOverlay.driveName(modelData.details), modelData.hotkey, menuOverlay.dialogColors.dialogAccent)
            readonly property real filesystemWidth: filesystemMeasurement.implicitWidth
            readonly property real capacityWidth: capacityMeasurement.implicitWidth
            Text {
                id: capacityMeasurement
                visible: false
                font: hostWindow.font
                textFormat: Text.StyledText
                text: parent.modelData.details.total
                    ? menuOverlay.driveCapacityText(parent.modelData.details, true) : ""
            }
            Text {
                id: filesystemMeasurement
                visible: false
                font: hostWindow.font
                text: String(parent.modelData.details.filesystem || "")
            }
        }
    }
    readonly property real driveNameWidth: {
        const revision = captionMetricsRevision
        let width = 0
        for (let i = 0; i < driveCaptionMetrics.count; ++i) {
            const item = driveCaptionMetrics.itemAt(i)
            if (item) width = Math.max(width, item.implicitWidth)
        }
        return hostWindow.snapPx(width + 2) + revision * 0
    }
    readonly property real driveFilesystemWidth: {
        const revision = captionMetricsRevision
        let width = 0
        for (let i = 0; i < driveCaptionMetrics.count; ++i) {
            const item = driveCaptionMetrics.itemAt(i)
            if (item) width = Math.max(width, item.filesystemWidth)
        }
        // Measure the same Text layout that renders the column, and round out.
        return Math.ceil(width * hostWindow.dpr) / hostWindow.dpr + revision * 0
    }
    readonly property bool driveHasCapacity: !historyMenu && effectiveItems.some(item => item.details && item.details.total)
    function driveCapacityText(details, styled = false) {
        const format = qsTr("%1 free of %2")
        if (!styled) return format.arg(details.free || "").arg(details.total || "")
        function size(value) {
            return '<font color="' + hostWindow.textColor + '">'
                + hostWindow.richTextEscape(value || "") + '</font>'
        }
        return hostWindow.richTextEscape(format).arg(size(details.free)).arg(size(details.total))
    }
    readonly property real driveCapacityTextWidth: {
        const revision = captionMetricsRevision
        let width = 0
        for (let i = 0; i < driveCaptionMetrics.count; ++i) {
            const item = driveCaptionMetrics.itemAt(i)
            if (item) width = Math.max(width, item.capacityWidth)
        }
        return Math.ceil(width * hostWindow.dpr) / hostWindow.dpr + revision * 0
    }
    readonly property real driveCapacityWidth: driveHasCapacity
        ? hostWindow.snapPx(108) + driveCapacityTextWidth : 0

    readonly property bool pluginMenu: effectiveItems.length > 0 && effectiveItems[0].details?.kind === "plugin"
    readonly property real pluginBindingWidth: {
        if (!pluginMenu) return 0
        let width = popupMenuMetrics.advanceWidth("W")
        for (const item of effectiveItems)
            width = Math.max(width, popupMenuMetrics.advanceWidth(item.details?.binding || ""))
        return hostWindow.snapPx(width + 8)
    }

    readonly property bool userMenu: effectiveItems.some(item => item.details?.kind === "userMenu")
    readonly property real userBindingWidth: {
        if (!userMenu) return 0
        let width = popupMenuMetrics.advanceWidth("W")
        for (const item of effectiveItems) {
            if (item.details?.kind === "userMenu")
                width = Math.max(width, popupMenuMetrics.advanceWidth(item.details.binding))
        }
        return Math.ceil(width * hostWindow.dpr) / hostWindow.dpr + hostWindow.snapPx(4)
    }

    function preferredMenuWidth() {
        if (effectiveItems.some(item => item.details?.kind === "windowsLocation")) {
            // Size the cascade from its roots. A long child must not move
            // the disclosure under the pointer to the other side of Drives.
            let width = 240
            for (const item of effectiveItems) {
                if (item.details?.kind === "windowsLocation" && Number(item.details.depth) === 0)
                    width = Math.max(width, menuLabelInset + hostWindow.snapPx(16)
                        + popupMenuMetrics.advanceWidth(item.details.name)
                        + hostWindow.snapPx(44) + 2 * menuEdgeInset)
            }
            return Math.min(hostWindow.width - 12, width)
        }
        if (userMenu) {
            let width = Math.max(150, hostWindow.pxW(frame.w))
            for (const item of effectiveItems) {
                if (item.details?.kind === "userMenu")
                    width = Math.max(width, menuLabelInset + userBindingWidth
                        + popupMenuMetrics.advanceWidth(item.details.name)
                        + hostWindow.snapPx(32) + 2 * menuEdgeInset)
            }
            return Math.min(hostWindow.width - 8, width)
        }
        if (pluginMenu) {
            let width = 150
            for (const item of effectiveItems)
                width = Math.max(width, menuLabelInset + pluginBindingWidth
                    + popupMenuMetrics.advanceWidth(item.details?.name || "")
                    + hostWindow.snapPx(24) + 2 * menuEdgeInset)
            return Math.min(hostWindow.width - 12, width)
        }
        if (!historyMenu && effectiveItems.some(item => item.details !== undefined && item.details.kind !== "history")) {
            let preferred = menuLabelInset + hostWindow.snapPx(16 + 16 + 12) + driveNameWidth + driveCapacityWidth + driveFilesystemWidth + 2 * menuEdgeInset
            for (const item of effectiveItems) {
                if (!isDriveDetails(item.details)) preferred = Math.max(preferred, popupMenuMetrics.advanceWidth(
                    item.details ? driveName(item.details) : String(item.text || ""))
                    + menuLabelInset + hostWindow.snapPx(24) + 2 * menuEdgeInset)
            }
            return Math.min(hostWindow.width - 12, preferred)
        }

        const useFrameWidth = !applicationMenu && (!fromMenuBar || !previewMenuItem)
        if (useFrameWidth && !hasLeadingIndicator)
            return Math.min(hostWindow.width - 8, Math.max(150, hostWindow.pxW(frame.w)))
        var preferred = useFrameWidth ? Math.max(150, hostWindow.pxW(frame.w)) : 150
        for (var i = 0; i < effectiveItems.length; ++i) {
            var item = effectiveItems[i]
            const leading = isSectionHeading(item) ? menuLeadingInset : menuLabelInset
            var width = leading + popupMenuMetrics.advanceWidth(commandLabel(item))
                        + 2 * menuEdgeInset + hostWindow.snapPx(12)
            if (item.hasSubmenu)
                width += hostWindow.snapPx(18)
            if (hostWindow.cleanText(item.shortcut) !== "")
                width += popupMenuMetrics.advanceWidth(
                             hostWindow.cleanText(item.shortcut)) + 24
            preferred = Math.max(preferred, width)
        }
        return Math.min(hostWindow.width - (useFrameWidth ? 8 : 12), preferred)
    }

    function preferredMenuHeight() {
        return menuContentHeight + menuEdgeInset + menuTitleHeight + filterHeight
               + menuFooterHeight
    }

    readonly property var popupSurface: menuSurface.surfaceItem
    readonly property var popupMenuList: menuSurface.listItem
    readonly property var popupMenuTitle: menuSurface.titleItem
    function popupWindowX() { return menuSurface.popupWindowX() }
    function popupWindowY() { return menuSurface.popupWindowY() }
    function popupWindowWidth() { return menuSurface.popupWindowWidth() }
    function rowWindowY(index) { return menuSurface.rowWindowY(index) }
    function nativeTopIndex() { return menuSurface.nativeTopIndex() }
    function commitNativeScrollTop() { menuSurface.commitNativeScrollTop() }

    function preferredPopupX(popupWidth) {
        if (parentMenu) {
            var right = parentMenu.popupWindowX()
                        + parentMenu.popupWindowWidth() - 1
            if (right + popupWidth > hostWindow.width - 4)
                right = parentMenu.popupWindowX() - popupWidth + 1
            return Math.max(4, Math.min(hostWindow.width - popupWidth - 4,
                                        right))
        }
        if (previewMenuItem)
            return menuBar.itemWindowX(effectiveMenuIndex)
        if (applicationAnchor)
            return applicationAnchor.mapToItem(semanticLayer, 0, 0).x
        return Math.max(4, Math.min(hostWindow.width - popupWidth - 4,
                                    frame.sceneX ?? hostWindow.pxX(frame.x)))
    }

    function preferredPopupY(popupHeight) {
        // A standalone menu pushed up by the bottom edge should shrink
        // below the filter, without moving the field as matches disappear.
        if (filterActive && !parentMenu && !fromMenuBar)
            popupHeight += Math.max(0, unfilteredContentHeight - menuContentHeight)
        var desired = parentMenu ? submenuTop
                : fromMenuBar ? menuBar.windowBottom()
                : applicationAnchor ? applicationAnchor.mapToItem(semanticLayer, 0, applicationAnchor.height).y
                              : (frame.sceneY ?? hostWindow.pxY(frame.y))
        return Math.max(popupMinimumY, hostWindow.menuY(desired, popupHeight))
    }

    SemanticMenuSurface {
        id: menuSurface
        menuOverlay: menuOverlay
    }
}
