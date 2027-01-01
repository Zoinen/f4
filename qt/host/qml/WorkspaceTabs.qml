pragma ComponentBehavior: Bound

import QtQuick
import ZoinGallery.PixelGrid 1.0 as Grid
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import ZoinGallery 1.0 as ZG

Item {
    id: workspaceBar
    required property ApplicationWindow hostWindow
    required property real availableWidth
    required property QtObject nativeWindowAgent
    required property bool nativeWindowAgentReady
    required property bool usesQwk
    objectName: "workspaceBar"
    anchors.bottom: parent.bottom
    width: visible ? Math.min(availableTabWidth, tabContentWidth) : 0
    height: parent.height
    visible: hostWindow.workspaceTabs.visible === true
    z: 2
    property string dragSourceWorkspace: ""
    readonly property bool tabMenuVisible: tabMenu.active
    WorkspaceTabToolTip {
        id: tabTip
        hostWindow: workspaceBar.hostWindow
        blocked: !workspaceBar.visible || !hostWindow.active || workspaceBar.tabMenuVisible
                 || reorder.pressed >= 0 || reorder.active || workspaceFlick.moving
                 || workspaceBar.dragSourceWorkspace !== ""
    }
    Loader {
        id: tabMenu
        active: false
        sourceComponent: WorkspaceTabMenu {
            hostWindow: workspaceBar.hostWindow
            onClosed: tabMenu.active = false
        }
    }
    readonly property var panelTabs: (hostWindow.workspaces || []).filter(tab => !hostWindow.nativeQueueDropdownEnabled || tab.surfaceKind !== "operationsQueue")

    readonly property var groupPalette: [
        "#76b9ef", "#eda865", "#58cbb0", "#b19af0",
        "#ef8082", "#dbcf71", "#db8cc8", "#98c975"
    ]
    property var groupColors: ({})
    // Titles, selection and progress change frequently. Only membership
    // changes should allocate or release colors.
    readonly property string groupSignature: panelTabs.map(tab => tab.groupId || "").join("|")
    onGroupSignatureChanged: updateGroupColors()

    function updateGroupColors() {
        const counts = new Map()
        for (const tab of panelTabs) {
            if (tab.groupId)
                counts.set(tab.groupId, (counts.get(tab.groupId) || 0) + 1)
        }
        const next = {}
        const used = new Set()
        const pending = []
        counts.forEach((count, id) => {
            if (count < 2)
                return
            if (groupColors[id]) {
                next[id] = groupColors[id]
                used.add(next[id])
            } else {
                pending.push(id)
            }
        })
        const free = groupPalette.filter(color => !used.has(color))
        let hue = 0
        for (const id of pending) {
            if (free.length) {
                next[id] = free.shift()
            } else {
                // Spread overflow colors around the wheel without reusing a live color.
                do {
                    hue = (hue + 0.61803398875) % 1
                    next[id] = Qt.hsla(hue, 0.54, 0.61, 1).toString()
                } while (used.has(next[id]))
            }
            used.add(next[id])
        }
        groupColors = next
    }

    readonly property real availableTabWidth: hostWindow.snapPx(availableWidth)
    property real tabContentWidth: 0
    readonly property bool tabsOverflow: tabContentWidth > availableTabWidth
    readonly property real scrollButtonWidth: tabsOverflow
        ? Math.min(hostWindow.snapPx(26), Math.floor(width * hostWindow.dpr / 3) / hostWindow.dpr)
        : 0

    // Keep the Row in its original order until drop. Hit testing uses the
    // untransformed slots so a long tab cannot push itself back and forth.
    QtObject {
        id: reorder
        property int pressed: -1
        property int first: -1
        property int last: -1
        property int anchor: -1
        property bool active: false
        property bool settling: false
        property bool animateNeighbors: false
        property real dropOffset: 0
        property bool detach: false
        property real pointerX: 0
        property real startX: 0
        property real blockWidth: 0
        readonly property real contentX: pointerX - workspaceFlick.x + workspaceFlick.contentX
        readonly property string signature: workspaceBar.workspaceTabModelSignature(workspaceBar.panelTabs)
                                           + ":" + workspaceBar.groupSignature
        onSignatureChanged: {
            tabTip.dismiss()
            cancel()
        }

        function boundary(index, direction) {
            const tabs = workspaceBar.panelTabs
            const group = tabs[index]?.groupId
            while (group && tabs[index + direction]?.groupId === group)
                index += direction
            return index
        }

        function begin(index, x, modifiers) {
            if (settling)
                return
            workspaceFlick.cancelFlick()
            pressed = index
            pointerX = x
            startX = contentX
            // Qt maps Command on macOS to ControlModifier.
            detach = !!(modifiers & Qt.ControlModifier)
            first = detach ? index : boundary(index, -1)
            last = detach ? index : boundary(index, 1)
            const right = workspaceTabsRepeater.itemAt(last)
            blockWidth = right.x + right.width - workspaceTabsRepeater.itemAt(first).x
                         + workspaceItemsRow.spacing
        }

        function move(x) {
            if (pressed < 0 || settling)
                return
            pointerX = x
            if (!active && Math.abs(contentX - startX) < Qt.styleHints.startDragDistance)
                return
            active = true
            animateNeighbors = true
            let nextAnchor = -1
            for (let i = 0; i < workspaceTabsRepeater.count; ++i) {
                const tab = workspaceTabsRepeater.itemAt(i)
                if (contentX > tab.x + tab.width + workspaceItemsRow.spacing / 2
                        && i + 1 < workspaceTabsRepeater.count)
                    continue
                if (i < first)
                    nextAnchor = boundary(i, -1)
                else if (i > last)
                    nextAnchor = boundary(i, 1)
                break
            }
            anchor = nextAnchor
        }

        function offset(index) {
            if (!active)
                return 0
            if (index >= first && index <= last)
                return settling ? dropOffset : hostWindow.snapPx(contentX - startX)
            if (anchor >= 0 && index >= anchor && index < first)
                return blockWidth
            if (index <= anchor && index > last)
                return -blockWidth
            return 0
        }

        function cancel() {
            landing.stop()
            resetPreview.stop()
            // Disable behaviors before clearing offsets on the model swap.
            animateNeighbors = false
            active = false
            settling = false
            pressed = -1
            anchor = -1
        }

        function finish(index, inside) {
            if (pressed !== index || settling)
                return
            const tab = workspaceBar.panelTabs[index]
            if (!active) {
                cancel()
                if (inside)
                    activate(tab)
                return
            }
            const edge = workspaceTabsRepeater.itemAt(anchor)
            const left = workspaceTabsRepeater.itemAt(first)
            const right = workspaceTabsRepeater.itemAt(last)
            dropOffset = offset(index)
            settling = true
            landing.to = !edge ? 0 : anchor < first ? edge.x - left.x
                         : edge.x + edge.width - right.x - right.width
            landing.start()
        }

        function commit() {
            if (anchor < 0) {
                cancel()
                return
            }
            // Hold the final positions until the new order replaces the preview.
            resetPreview.start()
            hostWindow.action({action: "workspace.move", target: workspaceBar.panelTabs[pressed].id,
                               anchor: workspaceBar.panelTabs[anchor].id,
                               after: anchor > last, detach}, true)
        }

        function activate(tab) {
            hostWindow.action({target: tab.id, index: tab.index,
                action: tab.active ? "workspace.activatePrevious" : tab.action}, true)
        }
    }

    NumberAnimation {
        id: landing
        target: reorder
        property: "dropOffset"
        duration: 160
        easing.type: Easing.OutCubic
        onFinished: reorder.commit()
    }

    Timer {
        id: resetPreview
        interval: 750
        onTriggered: reorder.cancel()
    }

    Timer {
        interval: 25
        repeat: true
        running: reorder.active && !reorder.settling && workspaceBar.tabsOverflow
        onTriggered: {
            const x = reorder.pointerX - workspaceFlick.x
            const direction = x < 20 ? -1 : x > workspaceFlick.width - 20 ? 1 : 0
            if (direction) {
                workspaceFlick.scrollTo(workspaceFlick.scrollPosition + direction * 12)
                reorder.move(reorder.pointerX)
            }
        }
    }

    function beginWorkspaceDrag() {
        dragSourceWorkspace = ""
        for (var i = 0; i < workspaceBar.panelTabs.length; ++i) {
            var tab = workspaceBar.panelTabs[i]
            if (tab.active === true && tab.surfaceKind === "panels") {
                dragSourceWorkspace = String(tab.id)
                break
            }
        }
    }

    property Item activeWorkspaceTab: null
    onActiveWorkspaceTabChanged: tabTip.dismiss()
    property int activeWorkspaceTabSeparatorRevision: 0
    property bool activeWorkspaceTabUpdatePending: false
    property string wheelNavigationModelSignature: ""
    property int wheelNavigationIndex: -1
    property int wheelNavigationAuthoritativeIndex: -1

    Component.onCompleted: {
        if (typeof qtGallery !== "undefined"
                && typeof qtGallery.registerDragWorkspaceBar === "function")
            qtGallery.registerDragWorkspaceBar(workspaceBar)
    }

    function dragWorkspaceHit(x, y) {
        if (hostWindow.hasBlockingOverlay() || x < workspaceFlick.x
                || x >= workspaceFlick.x + workspaceFlick.width)
            return ({})
        for (var i = 0; i < workspaceTabsRepeater.count; ++i) {
            var tab = workspaceTabsRepeater.itemAt(i)
            if (!tab || !tab.visible || tab.modelData.surfaceKind !== "panels")
                continue
            var p = tab.mapFromItem(workspaceBar, x, y)
            if (p.x >= 0 && p.y >= 0 && p.x < tab.width && p.y < tab.height)
                return { target: String(tab.modelData.id), active: tab.current }
        }
        return ({})
    }

    function registerNativeHitTargets() {
        if (!usesQwk || !nativeWindowAgentReady)
            return
        for (var i = 0; i < workspaceTabsRepeater.count; ++i) {
            var item = workspaceTabsRepeater.itemAt(i)
            if (item)
                item.registerNativeHitTarget()
        }
        workspaceNew.registerNativeHitTarget()
        scrollLeft.registerNativeHitTarget()
        scrollRight.registerNativeHitTarget()
    }

    onNativeWindowAgentReadyChanged: registerNativeHitTargets()

    function workspaceTabModelSignature(tabs) {
        var parts = []
        for (var i = 0; i < tabs.length; ++i) {
            var tab = tabs[i] || ({})
            parts.push(hostWindow.cleanText(tab.id))
        }
        return parts.join("\u001f")
    }

    function authoritativeWorkspaceIndex(tabs) {
        for (var i = 0; i < tabs.length; ++i) {
            if (tabs[i] && tabs[i].active === true)
                return i
        }
        return 0
    }

    function activateAdjacentWorkspaceTab(direction) {
        var tabs = workspaceBar.panelTabs || []
        if (tabs.length < 2)
            return false

        var authoritativeIndex = authoritativeWorkspaceIndex(tabs)
        var signature = workspaceTabModelSignature(tabs)
        if (signature !== wheelNavigationModelSignature
                || wheelNavigationIndex < 0
                || wheelNavigationIndex >= tabs.length
                || authoritativeIndex
                   !== wheelNavigationAuthoritativeIndex) {
            wheelNavigationModelSignature = signature
            wheelNavigationIndex = authoritativeIndex
            wheelNavigationAuthoritativeIndex = authoritativeIndex
        }

        var nextIndex = wheelNavigationIndex + direction
        if (nextIndex < 0 || nextIndex >= tabs.length)
            return true
        wheelNavigationIndex = nextIndex

        var tab = tabs[nextIndex] || ({})
        hostWindow.action({
            "target": hostWindow.cleanText(tab.id),
            "action": hostWindow.cleanText(tab.action)
                      || "workspace.activate",
            "index": nextIndex
        }, true)
        return true
    }

    function refreshActiveWorkspaceTabGeometry() {
        ++activeWorkspaceTabSeparatorRevision
    }

    function updateActiveWorkspaceTabNow() {
        let nextTab = null
        let contentWidth = 0
        let count = 0
        for (let i = 0; i < workspaceTabsRepeater.count; ++i) {
            const tab = workspaceTabsRepeater.itemAt(i)
            if (!tab)
                continue
            contentWidth += tab.width
            ++count
            if (tab.current)
                nextTab = tab
        }
        if (workspaceNew.visible) {
            contentWidth += workspaceNew.width
            ++count
        }
        tabContentWidth = hostWindow.snapPx(contentWidth
            + Math.max(0, count - 1) * workspaceItemsRow.spacing)
        if (activeWorkspaceTab !== nextTab) {
            activeWorkspaceTab = nextTab
            workspaceItemsRow.forceLayout()
            workspaceFlick.revealCurrentWorkspace()
        }
        refreshActiveWorkspaceTabGeometry()
    }

    function updateActiveWorkspaceTab() {
        if (activeWorkspaceTabUpdatePending)
            return
        activeWorkspaceTabUpdatePending = true
        Qt.callLater(function() {
            activeWorkspaceTabUpdatePending = false
            workspaceBar.updateActiveWorkspaceTabNow()
        })
    }

    readonly property real activeWorkspaceTabLeft:
        activeWorkspaceTabSeparatorRevision >= 0
        && activeWorkspaceTab
        ? Math.max(workspaceFlick.x, Math.min(workspaceFlick.x + workspaceFlick.width,
              workspaceFlick.x + activeWorkspaceTab.x + workspaceItemsRow.x
              + activeWorkspaceTab.reorderOffset - workspaceFlick.contentX))
        : 0
    readonly property real activeWorkspaceTabRight:
        activeWorkspaceTabSeparatorRevision >= 0
        && activeWorkspaceTab
        ? Math.max(workspaceFlick.x, Math.min(workspaceFlick.x + workspaceFlick.width,
              workspaceFlick.x + activeWorkspaceTab.x + workspaceItemsRow.x
              + activeWorkspaceTab.reorderOffset - workspaceFlick.contentX
              + activeWorkspaceTab.width))
        : 0

    onXChanged: refreshActiveWorkspaceTabGeometry()
    onWidthChanged: refreshActiveWorkspaceTabGeometry()

    MouseArea {
        id: workspaceTabWheelArea
        objectName: "workspaceTabWheelArea"
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        hoverEnabled: false
        preventStealing: false
        enabled: workspaceBar.visible
        onWheel: (wheel) => {
            var delta = Number(wheel.angleDelta.y)
            if (delta === 0)
                delta = Number(wheel.pixelDelta.y)
            if (!(delta > 0 || delta < 0))
                return
            tabTip.dismiss()
            // Wheel up selects the previous tab; wheel down selects
            // the next one, with the same wraparound as Ctrl+Tab.
            wheel.accepted = workspaceBar.activateAdjacentWorkspaceTab(
                delta > 0 ? -1 : 1)
        }
    }

    component TabScrollButton: F4Button {
        id: scrollButton
        required property int direction
        hostWindow: workspaceBar.hostWindow
        variant: "tool"
        flat: true
        readonly property bool canScroll: workspaceBar.scrollButtonWidth > 0
            && (direction < 0 ? workspaceFlick.scrollPosition > 0
                              : workspaceFlick.scrollPosition < workspaceFlick.maximumX)
        width: canScroll ? workspaceBar.scrollButtonWidth : 0
        height: hostWindow.snapPx(Math.min(workspaceBar.height, 36))
        y: hostWindow.snapPx(workspaceBar.height - height)
        visible: canScroll
        enabled: canScroll
        iconSize: 16
        toolTipText: direction < 0 ? qsTr("Scroll tabs left") : qsTr("Scroll tabs right")
        iconSource: hostWindow.lucideIconSource(direction < 0 ? "chevron-left" : "chevron-right",
                                                iconSize, hostWindow.chromeText)
        padding: 0
        contentItem: Item {}
        HostPixelAlignedImage {
            hostWindow: workspaceBar.hostWindow
            objectName: scrollButton.objectName + "Icon"
            z: 1
            width: hostWindow.snapPx(scrollButton.iconSize)
            height: width
            fillMode: Image.PreserveAspectFit
            x: hostWindow.centerPx(scrollButton.width, width)
            y: hostWindow.centerPx(scrollButton.height, height)
            sourceSize: Qt.size(Math.round(width * hostWindow.dpr), Math.round(height * hostWindow.dpr))
            smooth: false
            source: scrollButton.iconSource
        }
        onClicked: workspaceFlick.scrollTo(workspaceFlick.scrollPosition
            + direction * workspaceFlick.interiorWidth * 0.8)

        property bool nativeHitTargetRegistered: false
        function registerNativeHitTarget() {
            if (nativeHitTargetRegistered || !workspaceBar.usesQwk
                    || !workspaceBar.nativeWindowAgentReady)
                return
            workspaceBar.nativeWindowAgent.setHitTestVisible(scrollButton)
            nativeHitTargetRegistered = true
        }
        Component.onCompleted: registerNativeHitTarget()
    }

    TabScrollButton {
        id: scrollLeft
        objectName: "workspaceScrollLeft"
        direction: -1
    }
    TabScrollButton {
        id: scrollRight
        objectName: "workspaceScrollRight"
        direction: 1
        x: workspaceBar.width - width
    }

    Flickable {
        id: workspaceFlick
        objectName: "workspaceTabViewport"
        x: scrollLeft.width
        width: Math.max(0, workspaceBar.width - x - scrollRight.width)
        height: workspaceBar.height
        contentWidth: workspaceBar.tabContentWidth
        contentHeight: height
        property real scrollPosition: 0
        property bool scrollCommitPending: false
        readonly property real interiorWidth: workspaceBar.width - 2 * workspaceBar.scrollButtonWidth
        // At the right edge only the left arrow takes space.
        readonly property real maximumX: workspaceBar.tabsOverflow
            ? contentWidth - workspaceBar.width + workspaceBar.scrollButtonWidth : 0
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.HorizontalFlick
        pixelAligned: !workspaceBar.tabsOverflow
        clip: true

        function applyScrollPosition() {
            contentX = scrollPosition
            scrollCommitPending = false
        }

        function scrollTo(position) {
            scrollCommitPending = true
            cancelFlick()
            scrollPosition = Math.max(0, Math.min(maximumX, hostWindow.snapPx(position)))
            Qt.callLater(applyScrollPosition)
        }

        function clampScrollPosition() {
            if (scrollPosition > maximumX)
                scrollTo(maximumX)
        }

        function revealCurrentWorkspace() {
            clampScrollPosition()
            const tab = workspaceBar.activeWorkspaceTab
            if (!tab || width <= 0)
                return
            const left = tab.x + workspaceItemsRow.x
            const right = left + tab.width
            if (left < scrollPosition || tab.width > width)
                scrollTo(left)
            else if (right > scrollPosition + width)
                scrollTo(right - interiorWidth)
        }

        onMovementEnded: {
            if (scrollCommitPending || dragging || flicking)
                return
            scrollTo(contentX)
        }
        onContentXChanged: workspaceBar.refreshActiveWorkspaceTabGeometry()
        onMaximumXChanged: Qt.callLater(clampScrollPosition)

        Row {
            id: workspaceItemsRow
            width: workspaceBar.tabContentWidth
            height: parent.height
            spacing: hostWindow.snapPx(4)
            // Share the snapped divider edge even when hover hides its stroke.
            readonly property real dividerOffset: hostWindow.snapPx(
                (spacing - hostWindow.separatorWidth) / 2)
            onSpacingChanged: workspaceBar.updateActiveWorkspaceTab()

            Repeater {
                id: workspaceTabsRepeater
                // Keep delegates alive while viewer titles and zoom change.
                model: workspaceBar.panelTabs.length
                onItemAdded: workspaceBar.updateActiveWorkspaceTab()
                onItemRemoved: workspaceBar.updateActiveWorkspaceTab()

                delegate: Rectangle {
                    id: workspaceTab
                    required property int index
                    readonly property var modelData: workspaceBar.panelTabs[index] || ({})
                    readonly property var presentedTab: hostWindow.presentedWorkspaceTab(modelData)
                    readonly property bool current: modelData.active === true
                    readonly property bool closeEnabled:
                        hostWindow.workspaceTabCanClose(modelData)
                    readonly property string tabIconName:
                        hostWindow.workspaceTabIconName(presentedTab)
                    readonly property string lucideName: tabIconName
                    readonly property color labelColor:
                        hostWindow.workspaceTabTextColor(current)
                    readonly property int labelWeight:
                        hostWindow.workspaceTabFontWeight()
                    readonly property bool hoverActive:
                        workspaceHover.hovered
                    objectName: String(modelData.id || ("workspace-tab-" + index))
                    width: hostWindow.preferredWorkspaceTabWidth(
                                workspaceLabel.implicitWidth)
                    y: parent.height - height
                    height: hostWindow.snapPx(36)
                    readonly property bool moving: reorder.active
                        && index >= reorder.first && index <= reorder.last
                    property real reorderOffset: reorder.offset(index)
                    Behavior on reorderOffset {
                        enabled: reorder.animateNeighbors && !workspaceTab.moving
                        NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
                    }
                    transform: Translate { x: workspaceTab.reorderOffset }
                    z: moving ? 4 : current ? 2 : 0
                    radius: 6
                    topLeftRadius: 6
                    topRightRadius: 6
                    bottomLeftRadius: 0
                    bottomRightRadius: 0
                    antialiasing: true
                    smooth: true
                    readonly property bool dragSourceHighlighted:
                        !current && workspaceBar.dragSourceWorkspace !== ""
                        && workspaceBar.dragSourceWorkspace === String(modelData.id)
                    color: moving ? Qt.tint(Qt.alpha(hostWindow.titleBarBg, 1), hostWindow.panelPathBg)
                           : dragSourceHighlighted ? "#245c38" : current
                           ? hostWindow.panelPathBg
                           : workspaceHover.hovered
                             ? hostWindow.controlHoverBg : "transparent"
                    border.width: 0

                    Shape {
                        id: groupStripe
                        objectName: workspaceTab.objectName + "-groupStripe"
                        readonly property string groupId: workspaceTab.modelData.groupId || ""
                        readonly property bool joinsLeft: groupId !== ""
                            && workspaceBar.panelTabs[workspaceTab.index - 1]?.groupId === groupId
                        readonly property bool joinsRight: groupId !== ""
                            && workspaceBar.panelTabs[workspaceTab.index + 1]?.groupId === groupId
                        readonly property real gap: hostWindow.separatorWidth
                        readonly property real rightEdge: workspaceTab.width + (joinsRight
                            ? workspaceItemsRow.spacing : workspaceItemsRow.dividerOffset - gap)
                        x: joinsLeft ? 0 : workspaceTab.index === 0 ? gap
                           : workspaceItemsRow.dividerOffset + 2 * gap - workspaceItemsRow.spacing
                        width: Math.max(0, rightEdge - x)
                        height: hostWindow.snapPx(2)
                        y: -hostWindow.snapPx((workspaceTab.y + height) / 2)
                        readonly property color color: workspaceBar.groupColors[groupId] || "transparent"
                        visible: !!workspaceBar.groupColors[groupId] && workspaceTab.y >= height
                                 && !(workspaceTab.moving && reorder.detach)
                        // Rectangle rounds half-point widths in the software renderer.
                        ShapePath {
                            strokeColor: "transparent"
                            strokeWidth: -1
                            fillColor: groupStripe.color
                            PathRectangle {
                                width: groupStripe.width
                                height: groupStripe.height
                            }
                        }
                    }

                    // The active tab joins the panel below: its
                    // native background keeps the upper corners,
                    // while its outline is deliberately open at
                    // the bottom.
                    Shape {
                        id: workspaceTabBorder
                        anchors.fill: parent
                        visible: workspaceTab.current
                        z: 1
                        antialiasing: true
                        smooth: true
                        preferredRendererType: Shape.CurveRenderer
                        readonly property real borderHalf:
                            hostWindow.separatorWidth / 2
                        readonly property real borderRadius:
                            6 - borderHalf
                        readonly property real borderCurveFactor:
                            borderRadius * 0.5522848

                        ShapePath {
                            strokeColor: hostWindow.separatorColor
                            strokeWidth: hostWindow.separatorWidth
                            fillColor: "transparent"
                            capStyle: ShapePath.FlatCap
                            joinStyle: ShapePath.RoundJoin
                            startX: workspaceTabBorder.borderHalf
                            startY: workspaceTab.height

                            PathLine {
                                x: workspaceTabBorder.borderHalf
                                y: 6
                            }
                            PathCubic {
                                control1X: workspaceTabBorder.borderHalf
                                control1Y: 6
                                             - workspaceTabBorder.borderCurveFactor
                                control2X: 6
                                             - workspaceTabBorder.borderCurveFactor
                                control2Y: workspaceTabBorder.borderHalf
                                x: 6
                                y: workspaceTabBorder.borderHalf
                            }
                            PathLine {
                                x: workspaceTab.width - 6
                                y: workspaceTabBorder.borderHalf
                            }
                            PathCubic {
                                control1X: workspaceTab.width - 6
                                             + workspaceTabBorder.borderCurveFactor
                                control1Y: workspaceTabBorder.borderHalf
                                control2X: workspaceTab.width
                                             - workspaceTabBorder.borderHalf
                                control2Y: 6
                                             - workspaceTabBorder.borderCurveFactor
                                x: workspaceTab.width
                                   - workspaceTabBorder.borderHalf
                                y: 6
                            }
                            PathLine {
                                x: workspaceTab.width
                                   - workspaceTabBorder.borderHalf
                                y: workspaceTab.height
                            }
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: hostWindow.separatorWidth
                        color: hostWindow.separatorColor
                        visible: !workspaceTab.current
                        z: 1
                        antialiasing: false
                    }

                    // Keep the divider in the existing spacing:
                    // this child is painted outside the tab but
                    // never participates in the Row geometry.
                    Rectangle {
                        objectName: workspaceTab.objectName + "-divider"
                        width: hostWindow.separatorWidth
                        height: hostWindow.snapPx(Math.max(0, parent.height - 12))
                        x: workspaceTab.width + workspaceItemsRow.dividerOffset
                        y: hostWindow.snapPx((parent.height - height) / 2)
                        color: hostWindow.separatorColor
                        visible: !workspaceTab.current
                                 && !workspaceTab.hoverActive
                                 && (index + 1 < workspaceTabsRepeater.count
                                     ? (workspaceTabsRepeater.itemAt(index + 1)
                                        && !workspaceTabsRepeater.itemAt(
                                               index + 1).hoverActive
                                        && !workspaceTabsRepeater.itemAt(
                                               index + 1).current)
                                     : (workspaceNew.visible && !newHover.hovered))
                        z: 2
                    }

                    onCurrentChanged:
                        workspaceBar.updateActiveWorkspaceTab()
                    onWidthChanged:
                        workspaceBar.updateActiveWorkspaceTab()

                    function registerNativeHitTarget() {
                        if (workspaceTab.nativeHitTargetRegistered
                                || !workspaceBar.usesQwk
                                || !workspaceBar.nativeWindowAgentReady)
                            return
                        workspaceBar.nativeWindowAgent.setHitTestVisible(
                                    workspaceTabMouseArea)
                        workspaceTab.nativeHitTargetRegistered = true
                    }

                    property bool nativeHitTargetRegistered: false

                    Component.onCompleted: {
                        workspaceBar.updateActiveWorkspaceTab()
                        registerNativeHitTarget()
                    }

                    HoverHandler {
                        id: workspaceHover
                        parent: workspaceTabMouseArea
                        onHoveredChanged: {
                            if (hovered && !point.pressedButtons)
                                tabTip.enterTab(workspaceTab)
                            else
                                tabTip.leaveTab(workspaceTab)
                        }
                    }

                    HostPixelAlignedImage {
                        hostWindow: workspaceBar.hostWindow
                        id: workspaceIcon
                        objectName: "workspace-tab-icon-"
                                    + hostWindow.cleanText(modelData.id)
                        anchors.left: parent.left
                        anchors.leftMargin: hostWindow.snapPx(10)
                        y: hostWindow.snapPx((parent.height - height) / 2)
                        width: hostWindow.snapPx(16)
                        height: hostWindow.snapPx(16)
                        alignmentRevision: workspaceTab.x
                                           + workspaceTab.y
                                           + workspaceTab.width
                                           + workspaceTab.height
                        smooth: false
                        source: hostWindow.workspaceIconSource(workspaceTab.modelData.customIcon, 16,
                                                               workspaceTab.labelColor, workspaceTab.tabIconName)
                        sourceSize: Qt.size(16, 16)
                    }

                    Grid.PixelGridScope {
                        id: workspaceLabel
                        objectName: "workspace-tab-label-"
                                    + workspaceTab.objectName
                        anchors.left: workspaceIcon.right
                        anchors.leftMargin: hostWindow.snapPx(7)
                        anchors.right: parent.right
                        anchors.rightMargin: hostWindow.snapPx(8)
                        y: hostWindow.snapPx((parent.height - height) / 2)
                        height: hostWindow.snapPx(
                                    Math.max(
                                        workspaceNumber.implicitHeight,
                                        workspaceTitle.implicitHeight))
                        implicitWidth: workspaceNumber.width
                                       + (workspaceTitle.text === ""
                                          ? 0 : hostWindow.snapPx(5))
                                       + workspaceTitle.implicitWidth

                        Text {
                            id: workspaceTitle
                            objectName: "workspace-tab-title-"
                                        + workspaceTab.objectName
                            anchors.left: parent.left
                            anchors.right: workspaceNumber.left
                            anchors.rightMargin: text === "" ? 0 : hostWindow.snapPx(5)
                            height: hostWindow.snapPx(implicitHeight)
                            y: hostWindow.snapPx((parent.height - height) / 2)
                            text: hostWindow.cleanText(workspaceTab.presentedTab.text)
                            textFormat: Text.PlainText
                            color: workspaceTab.labelColor
                            // Active state is conveyed only by text
                            // brightness; changing weight makes tabs
                            // shift visually and breaks typographic
                            // consistency across the title bar.
                            font.weight: workspaceTab.labelWeight
                            font.family: hostWindow.uiFontFamily
                            font.pixelSize: hostWindow.semanticTextFontPixelSize
                            elide: Text.ElideMiddle
                        }

                        Text {
                            id: workspaceNumber
                            width: hostWindow.snapPx(Math.max(14, implicitWidth))
                            height: hostWindow.snapPx(implicitHeight)
                            visible: !workspaceClose.visible
                            horizontalAlignment: Text.AlignHCenter
                            objectName: "workspace-tab-number-"
                                        + workspaceTab.objectName
                            anchors.right: parent.right
                            y: hostWindow.snapPx((parent.height - height) / 2)
                            text: Number(modelData.number || 0) > 0
                                  ? String(modelData.number) : ""
                            color: hostWindow.workspaceTabNumberColor()
                            opacity: workspaceTab.current ? 0.9 : 0.76
                            font.weight: workspaceTab.labelWeight
                            font.family: hostWindow.uiFontFamily
                            font.pixelSize: hostWindow.semanticTextFontPixelSize
                        }
                    }

                    Rectangle {
                        id: workspaceAttention
                        objectName: "workspace-tab-attention-" + workspaceTab.objectName
                        z: 2
                        x: hostWindow.snapPx(workspaceIcon.x + workspaceIcon.width - width / 2)
                        y: hostWindow.snapPx(workspaceIcon.y - height / 2)
                        width: hostWindow.snapPx(6)
                        height: hostWindow.snapPx(6)
                        radius: width / 2
                        color: hostWindow.dialogAccent
                        visible: modelData.attention === true
                    }

                    HostPixelAlignedImage {
                        hostWindow: workspaceBar.hostWindow
                        id: workspaceClose
                        objectName: "workspace-close-"
                                    + hostWindow.cleanText(modelData.id)
                        z: 2
                        x: workspaceLabel.x + workspaceNumber.x
                           + hostWindow.snapPx((workspaceNumber.width - width) / 2)
                        y: hostWindow.snapPx((parent.height - height) / 2)
                        width: hostWindow.snapPx(14)
                        height: hostWindow.snapPx(14)
                        alignmentRevision: workspaceTab.x
                                           + workspaceTab.y
                                           + workspaceTab.width
                                           + workspaceTab.height
                        smooth: false
                        source: hostWindow.lucideIconSource(
                                    "x", 14,
                                    closeMouse.containsMouse
                                    ? "#ffffff" : workspaceTab.labelColor)
                        visible: workspaceTab.current && workspaceTab.closeEnabled

                        Rectangle {
                            objectName: "workspace-close-highlight-"
                                        + hostWindow.cleanText(modelData.id)
                            anchors.fill: parent
                            z: -1
                            radius: hostWindow.snapPx(2)
                            color: hostWindow.dialogAccent
                            visible: closeMouse.containsMouse
                        }

                        MouseArea {
                            id: closeMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.ArrowCursor
                            onPressed: tabTip.dismiss()
                            onClicked: function(mouse) {
                                mouse.accepted = true
                                hostWindow.action({
                                    "target": modelData.id,
                                    "action": modelData.closeAction,
                                    "index": modelData.index
                                }, true)
                            }
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.leftMargin: 6
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 2
                        objectName: "workspace-tab-indicator-" + workspaceTab.index
                        readonly property bool selectedImage: workspaceTab.current
                            && workspaceTab.presentedTab.viewedFileSelected === true
                        width: Math.max(0, parent.width - 12)
                               * Math.max(0, Math.min(100,
                                   selectedImage ? 100 : Number(modelData.progress))) / 100
                        height: 2
                        radius: 1
                        color: selectedImage ? "#e5bd58" : hostWindow.dialogAccent
                        visible: selectedImage || Number(modelData.progress) >= 0
                    }

                    MouseArea {
                        id: workspaceTabMouseArea
                        objectName: "workspace-tab-hit-" + workspaceTab.objectName
                        anchors.fill: parent
                        anchors.topMargin: -workspaceTab.y
                        cursorShape: workspaceTab.moving ? Qt.ClosedHandCursor : Qt.ArrowCursor
                        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                        preventStealing: true
                        onPressed: function(mouse) {
                            tabTip.dismiss()
                            if (mouse.button !== Qt.LeftButton)
                                return
                            if (workspaceBar.panelTabs.length === 1)
                                reorder.activate(workspaceTab.modelData)
                            else
                                reorder.begin(workspaceTab.index, mapToItem(workspaceBar, mouse.x, mouse.y).x,
                                              mouse.modifiers)
                        }
                        onPositionChanged: function(mouse) {
                            if (reorder.pressed === workspaceTab.index)
                                reorder.move(mapToItem(workspaceBar, mouse.x, mouse.y).x)
                        }
                        onReleased: function(mouse) {
                            if (mouse.button === Qt.LeftButton)
                                reorder.finish(workspaceTab.index, contains(Qt.point(mouse.x, mouse.y)))
                        }
                        onCanceled: reorder.cancel()
                        onClicked: function(mouse) {
                            if (mouse.button === Qt.RightButton) {
                                tabMenu.active = true
                                tabMenu.item.showFor(workspaceTab.modelData,
                                    mapToItem(hostWindow.contentItem, mouse.x, mouse.y).x)
                                return
                            }
                            if (mouse.button !== Qt.MiddleButton
                                    || !workspaceTab.closeEnabled)
                                return
                            hostWindow.action({
                                "target": modelData.id,
                                "action": modelData.closeAction,
                                "index": modelData.index
                            }, true)
                        }
                    }
                }
            }

            Rectangle {
                id: workspaceNew
                readonly property bool qwkHitTestRegistered:
                    !usesQwk || workspaceNewHitTestRegistered
                property bool workspaceNewHitTestRegistered: false
                objectName: hostWindow.cleanText(hostWindow.workspaceTabs.newTab
                                           ? hostWindow.workspaceTabs.newTab.id : "workspace-new")
                width: visible ? hostWindow.snapPx(30) : 0
                y: parent.height - height
                height: hostWindow.snapPx(36)
                radius: 0
                topLeftRadius: 6
                topRightRadius: 6
                bottomLeftRadius: 0
                bottomRightRadius: 0
                antialiasing: true
                smooth: true
                color: newHover.hovered ? hostWindow.controlHoverBg : "transparent"
                visible: !!hostWindow.workspaceTabs.newTab
                         && hostWindow.workspaceTabs.newTab.visible === true

                function registerNativeHitTarget() {
                    if (workspaceNewHitTestRegistered
                            || !workspaceBar.usesQwk
                            || !workspaceBar.nativeWindowAgentReady)
                        return
                    workspaceBar.nativeWindowAgent.setHitTestVisible(
                                workspaceNewMouseArea)
                    workspaceNewHitTestRegistered = true
                }

                Component.onCompleted: {
                    registerNativeHitTarget()
                    workspaceBar.updateActiveWorkspaceTab()
                }
                onWidthChanged: workspaceBar.updateActiveWorkspaceTab()

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: hostWindow.separatorWidth
                    color: hostWindow.separatorColor
                    z: 1
                    antialiasing: false
                }

                HostPixelAlignedImage {
                    hostWindow: workspaceBar.hostWindow
                    objectName: "workspaceNewIcon"
                    x: hostWindow.snapPx((parent.width - width) / 2)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(16)
                    height: hostWindow.snapPx(16)
                    alignmentRevision: workspaceNew.x
                                       + workspaceNew.y
                                       + workspaceNew.width
                                       + workspaceNew.height
                    smooth: false
                    source: hostWindow.lucideIconSource(
                                "plus", 16, hostWindow.chromeText)
                }
                HoverHandler { id: newHover; parent: workspaceNewMouseArea }
                MouseArea {
                    id: workspaceNewMouseArea
                    objectName: "workspaceNewHitArea"
                    anchors.fill: parent
                    anchors.topMargin: -workspaceNew.y
                    cursorShape: Qt.ArrowCursor
                    onClicked: hostWindow.action({
                        "target": hostWindow.workspaceTabs.newTab.id,
                        "action": hostWindow.workspaceTabs.newTab.action
                    }, true)
                }
            }

        }
    }

    Rectangle {
        id: workspaceTabSeparatorLeft
        objectName: "workspaceTabSeparatorLeft"
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        width: workspaceBar.activeWorkspaceTabLeft
        height: hostWindow.separatorWidth
        color: hostWindow.separatorColor
        visible: workspaceBar.visible
                 && workspaceBar.activeWorkspaceTab !== null
        z: -1
        antialiasing: false
    }

    Rectangle {
        id: workspaceTabSeparatorRight
        objectName: "workspaceTabSeparatorRight"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        width: Math.max(0, parent.width
                           - workspaceBar.activeWorkspaceTabRight)
        height: hostWindow.separatorWidth
        color: hostWindow.separatorColor
        visible: workspaceBar.visible
                 && workspaceBar.activeWorkspaceTab !== null
        z: -1
        antialiasing: false
    }
}
