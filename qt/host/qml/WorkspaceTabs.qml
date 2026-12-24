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
    readonly property var panelTabs: (hostWindow.workspaces || []).filter(tab => !hostWindow.nativeQueueDropdownEnabled || tab.surfaceKind !== "operationsQueue")

    readonly property real availableTabWidth: hostWindow.snapPx(availableWidth)
    property real tabContentWidth: 0
    readonly property bool tabsOverflow: tabContentWidth > availableTabWidth
    readonly property real scrollButtonWidth: tabsOverflow
        ? Math.min(hostWindow.snapPx(26), Math.floor(width * hostWindow.dpr / 3) / hostWindow.dpr)
        : 0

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
              - workspaceFlick.contentX))
        : 0
    readonly property real activeWorkspaceTabRight:
        activeWorkspaceTabSeparatorRevision >= 0
        && activeWorkspaceTab
        ? Math.max(workspaceFlick.x, Math.min(workspaceFlick.x + workspaceFlick.width,
              workspaceFlick.x + activeWorkspaceTab.x + workspaceItemsRow.x
              - workspaceFlick.contentX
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
                    z: current ? 2 : 0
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
                    color: dragSourceHighlighted ? "#245c38" : current
                           ? hostWindow.panelPathBg
                           : workspaceHover.hovered
                             ? hostWindow.controlHoverBg : "transparent"
                    border.width: 0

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
                        height: Math.max(0, parent.height - 12)
                        anchors.left: parent.right
                        anchors.leftMargin:
                            (workspaceItemsRow.spacing - width) / 2
                        anchors.verticalCenter: parent.verticalCenter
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
                    }

                    F4ToolTip {
                        hostWindow: workspaceBar.hostWindow
                        objectName: "workspace-tab-tooltip-"
                                    + workspaceTab.objectName
                        visible: workspaceHover.hovered
                        delay: 500
                        timeout: 5000
                        text: hostWindow.workspaceTabToolTip(
                                  workspaceTab.presentedTab, Qt.platform.os)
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
                        source: hostWindow.lucideIconSource(
                                    workspaceTab.tabIconName, 16,
                                    workspaceTab.labelColor)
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
                        cursorShape: Qt.ArrowCursor
                        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                        onPressed: function(mouse) {
                            if (mouse.button !== Qt.LeftButton)
                                return
                            hostWindow.action({
                                "target": modelData.id,
                                "action": workspaceTab.current
                                          ? "workspace.activatePrevious"
                                          : modelData.action,
                                "index": modelData.index
                            }, true)
                        }
                        onClicked: function(mouse) {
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
