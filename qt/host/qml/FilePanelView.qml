pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import QtQuick.Layouts
import ZoinGallery 1.0 as ZG

Rectangle {
    id: panelRoot
    objectName: "filePanel-" + Number(panel.side || 0)
    required property ApplicationWindow hostWindow
    required property QtObject galleryController
    required property Item focusTarget
    required property Item menuBar
    required property ZG.GalleryThemePalette galleryTheme
    required property ZG.GalleryPresentationMetrics galleryMetrics
    required property var panel
    property bool panelMenusVisible: false
    readonly property bool panelMenuVisible: panelHeader.panelMenuVisible
    property var layoutState: null
    readonly property bool layoutStateMatchesPanel:
        layoutState !== null
        && String(layoutState.id || "") === String(panel.id || "")
        && Number(layoutState.catalogRevision || 0)
           === Number(panel.catalogRevision || 0)
    readonly property string effectiveGalleryLayoutMode:
        hostWindow.cleanText(layoutStateMatchesPanel
                       && layoutState.galleryLayoutMode !== undefined
                       ? layoutState.galleryLayoutMode
                       : panel.galleryLayoutMode)
    readonly property int effectiveGalleryColumnCount:
        Number(layoutStateMatchesPanel
               && layoutState.galleryColumnCount !== undefined
               ? layoutState.galleryColumnCount
               : panel.galleryColumnCount) || 2
    readonly property bool backendLoading: panel.loading === true
    property bool loadingIndicatorVisible: false
    property int loadingIndicatorFrame: 0
    readonly property bool loadingIndicatorPulseRunning:
        loadingIndicatorPulse.running
    readonly property bool loadingIndicatorDelayRunning:
        loadingIndicatorDelay.running
    readonly property bool loadingIndicatorActive:
        backendLoading && visible && hostWindow.active
        && hostWindow.nativeTwoPanelSurfaceActive
    readonly property var loadingIndicatorFrames: [
        "⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"
    ]
    property bool nativeLayout: hostWindow.isAppScene()
    property real topChromeOffset: nativeLayout ? 0 : ((panel.y || 0) <= 0 ? hostWindow.menuBarHeight : 0)
    readonly property bool panelIsActive:
        hostWindow.panelIsEffectivelyActive(panel)
    MouseArea {
        anchors.fill: parent
        z: 100
        objectName: "panelCommandFocusReturn-" + Number(panelRoot.panel.side || 0)
        enabled: panelRoot.visible
                 && hostWindow.commandLineFrame().ownsNavigation === true
                 && !hostWindow.hasBlockingOverlay()
                 && !panelRoot.viewerVisible
        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
        // Return command focus before chrome or renderer controls handle the
        // same press. Reject our grab so their click/drag semantics survive.
        onPressed: mouse => {
            mouse.accepted = false
            // Opening a panel dropdown is observational until a choice is made.
            if (mouse.button === Qt.LeftButton && panelHeader.dropdownButtonAt(
                    panelRoot, mouse.x, mouse.y))
                return
            if (mouse.button === Qt.RightButton && columnHeader.visible
                    && columnHeader.contains(columnHeader.mapFromItem(panelRoot, mouse.x, mouse.y)))
                return
            hostWindow.action({action: "panel.activate", side: Number(panelRoot.panel.side || 0)}, true)
        }
        onWheel: wheel => { wheel.accepted = false }
    }
    readonly property bool viewerVisible: galleryController.viewerVisible === true
    property var registeredGalleryPanelHost: null
    readonly property var rendererChoices: [
        { "label": "Columns · 2", "layoutMode": "columns", "columnCount": 2, "icon": "columns-2", "shortcut": "Ctrl+1" },
        { "label": "Columns · 3", "layoutMode": "columns", "columnCount": 3, "icon": "columns-3", "shortcut": "Ctrl+2" },
        { "label": "Details", "layoutMode": "details", "icon": "list", "shortcut": "Ctrl+3" },
        { "label": "Icons", "layoutMode": "icons", "icon": "images", "shortcut": "Ctrl+5" },
        { "label": "Grid", "layoutMode": "grid", "icon": "grid-3x3", "shortcut": "Ctrl+6" },
        { "label": "Masonry", "layoutMode": "masonry", "icon": "layout-dashboard", "shortcut": "Ctrl+7" },
        { "heading": true, "label": "Layout" },
        { "label": "Wide panel", "wideToggle": true, "icon": "panel-left", "shortcut": "Ctrl+4" },
        { "label": "Columns…", "mode": "file-field-columns", "icon": "columns-3", "shortcut": "" }
    ]
    readonly property var sortChoices: fileFieldTools.sortChoices
    readonly property var fieldChoices: fileFieldTools.fieldChoices
    readonly property int activeSortFieldIndex: {
        const mode = sortModeName()
        return fieldChoices.findIndex(choice => choice.fieldId === mode)
    }
    readonly property var groupChoices: [
        { "label": qsTr("Off"), "mode": "None", "icon": "list" },
        { "separator": true, "label": qsTr("General") },
        { "label": qsTr("Name"), "mode": "Name", "icon": "arrow-down-a-z" },
        { "label": qsTr("Extension"), "mode": "Extension", "icon": "file-type" },
        { "label": qsTr("Object kind"), "mode": "Kind", "icon": "blocks" },
        { "label": qsTr("Size"), "mode": "Size", "icon": "arrow-down-wide-narrow" },
        { "label": qsTr("Size on disk"), "mode": "PhysicalSize", "icon": "hard-drive" },
        { "separator": true, "label": qsTr("Dates") },
        { "label": qsTr("Modification time"), "mode": "Modified", "icon": "file-clock" },
        { "label": qsTr("Access time"), "mode": "Accessed", "icon": "clock-3" },
        { "label": qsTr("Creation / metadata change time"), "mode": "Changed", "icon": "calendar-plus" },
        { "separator": true, "label": qsTr("Attributes") },
        { "label": qsTr("Owner"), "mode": "Owner", "icon": "user-round" },
        { "label": qsTr("Owner group"), "mode": "OwnerGroup", "icon": "users-round" },
        { "label": qsTr("Unix permissions"), "mode": "Permissions", "icon": "file-lock" },
        { "label": qsTr("Windows attributes"), "mode": "Attributes", "icon": "list-checks" },
        { "label": qsTr("VFS type / mode"), "mode": "ModeText", "icon": "binary" },
        { "label": qsTr("Hidden"), "mode": "Hidden", "icon": "eye-off" },
        { "label": qsTr("Executable"), "mode": "Executable", "icon": "square-terminal" },
        ...fieldChoices,
        { "separator": true, "label": qsTr("Options") },
        { "label": qsTr("Separate folders"), "special": "folders", "icon": "folder" },
        { "label": qsTr("Use file group priorities"), "special": "sortGroups", "icon": "list-tree" },
        { "label": qsTr("Size thresholds…"), "special": "thresholds", "icon": "settings-2" }
    ]

    function rendererChoiceEnabled(choice) {
        if (!choice || choice.heading === true)
            return false
        if (choice.wideToggle === true)
            return true
        return galleryController.available
    }

    function rendererChoiceActive(choice) {
        if (!choice || choice.heading === true)
            return false
        if (choice.wideToggle === true)
            return hostWindow.widePanelSide() === Number(panel.side || 0)
        if (effectiveGalleryLayoutMode !== choice.layoutMode)
            return false
        return choice.layoutMode !== "columns"
                || effectiveGalleryColumnCount
                   === Number(choice.columnCount || 2)
    }

    function rendererButtonIconName() {
        for (var i = 0; i < rendererChoices.length; ++i) {
            const choice = rendererChoices[i]
            if (choice.wideToggle !== true
                    && rendererChoiceActive(choice))
                return hostWindow.cleanText(choice.icon)
        }
        return "layout-dashboard"
    }

    function sortModeName() {
        const mode = hostWindow.cleanText(panel.sortModeName).toLowerCase()
        return mode !== "" ? mode : "name"
    }

    function sortModeLabel() {
        return fileFieldTools.sortModeLabel(sortModeName())
    }

    function openFileFieldColumns() {
        fileFieldTools.openFileFieldColumns()
    }

    function openFileFieldFilter() {
        fileFieldTools.openFileFieldFilter()
    }

    function sortIsAscending() {
        if (typeof panel.sortAscending === "boolean")
            return panel.sortAscending
        const mode = sortModeName()
        const reversed = panel.sortReverse === true
        return mode === "time" || mode === "size"
                ? reversed : !reversed
    }

    property string lastSortDirectionDiagnostic: ""
    onPanelChanged: {
        if (typeof panel.sortAscending !== "boolean")
            return
        const mode = sortModeName()
        const legacyAscending = mode === "time" || mode === "size"
                ? panel.sortReverse === true : panel.sortReverse !== true
        if (legacyAscending === panel.sortAscending)
            return
        const state = mode + ":" + panel.sortReverse + ":" + panel.sortAscending
        if (state !== lastSortDirectionDiagnostic) {
            console.debug("[FIX:sort-direction] panel", panel.side,
                          "mode", mode, "reverse", panel.sortReverse,
                          "ascending", panel.sortAscending)
            lastSortDirectionDiagnostic = state
        }
    }

    function sortDirectionIconName() {
        return sortIsAscending() ? "arrow-up" : "arrow-down"
    }

    function chooseSort(choice) {
        if (choice.mode === "file-field-filter") {
            fileFieldTools.openFileFieldFilter()
            return
        }

        hostWindow.action({
            "action": "panel.sort",
            "side": panel.side,
            "mode": choice.mode
        })
    }

    function groupModeName() {
        const mode = hostWindow.cleanText(panel.groupBy)
        return mode !== "" ? mode : "None"
    }

    readonly property int activeGroupIndex: groupChoices.findIndex(
            choice => choice.mode && groupChoiceActive(choice))

    function groupModeLabel() {
        if (activeGroupIndex >= 0)
            return groupChoices[activeGroupIndex].label
        return groupModeName() === "FileField"
                ? String(panel.groupFileField || qsTr("File field")) : groupModeName()
    }

    function groupChoiceActive(choice) {
        if (!choice || choice.separator === true)
            return false
        if (choice.special === "folders")
            return panel.groupFoldersSeparately === true
        if (choice.special === "sortGroups")
            return panel.useSortGroups === true
        return choice.mode === groupModeName()
                && (choice.mode !== "FileField" || choice.fieldId === panel.groupFileField)
    }

    function groupDirectionIconName() {
        const mode = groupModeName()
        // Date groups are newest-first by default; size and other ranks ascend.
        const newestFirst = mode === "Modified" || mode === "Accessed" || mode === "Changed"
        const ascending = newestFirst ? panel.groupReverse === true : panel.groupReverse !== true
        return ascending ? "arrow-up" : "arrow-down"
    }

    function thumbnailsEnabled() {
        const preferences = galleryController.panelPreferences
        const values = preferences ? preferences.values : null
        const key = Number(panel.side || 0) === 0
                ? "leftThumbnailsEnabled" : "rightThumbnailsEnabled"
        return !values || values[key] !== false
    }

    function toggleThumbnails() {
        return galleryController.setPanelThumbnailsEnabled(
                    Number(panel.side || 0), !thumbnailsEnabled())
    }

    function chooseGrouping(choice) {
        if (!choice || choice.separator === true)
            return
        if (choice.special === "sortGroups") {
            hostWindow.action({ "action": "panel.sortGroups", "side": panel.side,
                                "enabled": panel.useSortGroups !== true })
            return
        }
        if (choice.special === "thresholds") {
            hostWindow.action({ "action": "panel.groupSettings",
                                "side": panel.side,
                                "panelId": panel.id,
                                "path": panel.path,
                                "catalogRevision": panel.catalogRevision }, true)
            return
        }
        const mode = choice.special ? groupModeName()
                                    : String(choice.mode || "None")
        const reverse = !choice.special && mode !== "None" && groupChoiceActive(choice)
                ? panel.groupReverse !== true : panel.groupReverse === true
        if (choice.mode === "FileField") {
            hostWindow.action({ "action": "panel.fileFields.group", "side": panel.side,
                                "panelId": panel.id, "path": panel.path,
                                "catalogRevision": panel.catalogRevision,
                                "fieldId": choice.fieldId, "reverse": reverse }, true)
            return
        }
        const folders = choice.special === "folders"
                ? panel.groupFoldersSeparately !== true
                : panel.groupFoldersSeparately === true
        hostWindow.action({ "action": "panel.setGrouping", "side": panel.side,
                            "panelId": panel.id, "path": panel.path,
                            "catalogRevision": panel.catalogRevision,
                            "mode": mode, "reverse": reverse,
                            "foldersSeparately": folders }, true)
    }

    function chooseRenderer(choice) {
        if (!rendererChoiceEnabled(choice))
            return
        if (choice.mode === "file-field-columns") {
            fileFieldTools.openFileFieldColumns()
            return
        }
        if (choice.wideToggle === true) {
            hostWindow.action({
                "action": "panel.setWide",
                "side": panel.side,
                "enabled": hostWindow.widePanelSide()
                           !== Number(panel.side || 0)
            }, true)
        } else {
            galleryController.requestGalleryLayout(
                        panel.side, choice.layoutMode,
                        Number(choice.columnCount || 0))
        }
    }

    function galleryHost() {
        return galleryPanelContent.item
    }

    function updateRegisteredGalleryPanelHost() {
        var nextHost = galleryPanelContent.item
        if (registeredGalleryPanelHost
                && registeredGalleryPanelHost !== nextHost) {
            hostWindow.clearGalleryPanelHost(panel.side,
                                       registeredGalleryPanelHost)
        }
        registeredGalleryPanelHost = nextHost
        if (nextHost) {
            hostWindow.setGalleryPanelHost(panel.side, nextHost)
            if (typeof nextHost.registerDragPanel === "function")
                nextHost.registerDragPanel()
        }
    }

    readonly property real nativeSplitPosition: hostWindow.nativePanelSplitPosition()

    function synchronizeLoadingIndicator() {
        if (loadingIndicatorActive) {
            loadingIndicatorDelay.restart()
            return
        }
        loadingIndicatorDelay.stop()
        loadingIndicatorPulse.stop()
        loadingIndicatorVisible = false
        loadingIndicatorFrame = 0
    }

    onLoadingIndicatorActiveChanged: synchronizeLoadingIndicator()
    Component.onCompleted: synchronizeLoadingIndicator()

    Timer {
        id: loadingIndicatorDelay
        interval: 120
        repeat: false
        onTriggered: {
            if (!panelRoot.loadingIndicatorActive)
                return
            panelRoot.loadingIndicatorFrame = 0
            panelRoot.loadingIndicatorVisible = true
            loadingIndicatorPulse.restart()
        }
    }

    Timer {
        id: loadingIndicatorPulse
        interval: 100
        repeat: true
        onTriggered: {
            if (!panelRoot.loadingIndicatorActive) {
                panelRoot.synchronizeLoadingIndicator()
                return
            }
            panelRoot.loadingIndicatorFrame =
                    (panelRoot.loadingIndicatorFrame + 1)
                    % panelRoot.loadingIndicatorFrames.length
        }
    }

    x: nativeLayout
       ? hostWindow.nativePanelX(Number(panel.side || 0))
       : hostWindow.pxX(panel.x)
    y: nativeLayout ? hostWindow.menuBarHeight : hostWindow.pxY(panel.y) + topChromeOffset
    width: nativeLayout
           ? hostWindow.nativePanelWidth(Number(panel.side || 0))
           : hostWindow.pxW(panel.w)
    height: nativeLayout ? hostWindow.nativePanelHeight(Number(panel.side || 0), hostWindow.menuBarHeight) : Math.max(1, hostWindow.pxH(panel.h) - topChromeOffset)
    color: "transparent"
    border.width: 0
    clip: true

    readonly property alias dropHeader: panelHeader
    readonly property alias sortDirectionIcon: panelHeader.sortDirectionIcon
    FilePanelChrome {
        id: panelHeader
        hostWindow: panelRoot.hostWindow
        panelView: panelRoot
        galleryController: panelRoot.galleryController
        panel: panelRoot.panel
    }

    Rectangle {
        id: columnHeader
        objectName: "panelColumnHeader-" + Number(panel.side || 0)
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: panelHeader.bottom
        readonly property bool showsGalleryDetails:
            galleryPanelContent.item
            && typeof galleryPanelContent.item.appliedPresentationMode
                    !== "undefined"
            && String(galleryPanelContent.item.appliedPresentationMode)
                    === "details"
        height: showsGalleryDetails
                ? hostWindow.snapPx(Math.max(22, hostWindow.ch, hostWindow.typography.panelLineHeight)
                                    + hostWindow.verticalContentSpacing) : 0
        visible: showsGalleryDetails
        color: "transparent"
        z: 2

        readonly property var columns:
            galleryPanelContent.item
            && typeof galleryPanelContent.item.appliedColumnSchema
                    !== "undefined"
            ? (galleryPanelContent.item.appliedColumnSchema || []) : []
        readonly property real totalColumnWidth: {
            var total = 0
            for (var i = 0; i < columns.length; ++i)
                total += Math.max(1, Number(columns[i].width || 1))
            return Math.max(1, total)
        }

        function columnX(index) {
            const gallery = galleryPanelContent.item
                    ? galleryPanelContent.item.galleryPanel : null
            if (gallery && gallery.galleryLayout) {
                const layout = gallery.galleryLayout
                return layout.mapToItem(columnHeader,
                    layout.paddingLeft
                    + gallery.fileFieldPresentationHelper.detailsColumnX(index), 0).x
            }
            var before = 0
            for (var i = 0; i < index; ++i)
                before += Math.max(1, Number(columns[i].width || 1))
            var contentWidth = Math.max(1, width
                                        - hostWindow.panelContentSpacing * 2)
            const local = hostWindow.panelContentSpacing
                    + Math.round(contentWidth * before / totalColumnWidth)
            const scene = columnHeader.mapToItem(
                              hostWindow.contentItem, local, 0)
            const snapped = hostWindow.snapPx(scene.x)
            return columnHeader.mapFromItem(
                        hostWindow.contentItem, snapped, scene.y).x
        }

        function columnWidth(index) {
            var start = columnX(index)
            return index === columns.length - 1
                    ? columnX(columns.length) - start
                    : columnX(index + 1) - start
        }

        Repeater {
            id: headerCells
            model: columnHeader.columns

            delegate: Rectangle {
                id: columnHeaderCell
                required property int index
                required property var modelData
                readonly property real inset: hostWindow.snapPx(hostWindow.panelColumnPadding)
                readonly property real iconGap: hostWindow.snapPx(5)
                readonly property bool sorted: modelData.sortable === true
                    && modelData.sortMode === panelRoot.sortModeName()
                x: columnHeader.columnX(index)
                width: columnHeader.columnWidth(index)
                height: columnHeader.height
                readonly property bool highlighted: headerContext.pressed || panelHeader.columnMenuOpen
                    ? headerContext.pressedColumn === index : columnMouse.containsMouse
                color: highlighted && modelData.sortable ? hostWindow.controlHoverBg : "transparent"

                Behavior on color { ColorAnimation { duration: 70 } }

                Text {
                    id: columnHeaderTitle
                    font.family: hostWindow.typography.effectivePanelFamily
                    objectName: "panelColumnHeaderText-" + index
                                + "-" + Number(panel.side || 0)
                    anchors.fill: parent
                    anchors.leftMargin: columnHeaderCell.inset
                    anchors.rightMargin: columnHeaderCell.inset + (columnSortIcon.visible
                        ? columnSortIcon.width + columnHeaderCell.iconGap : 0)
                    text: hostWindow.cleanText(modelData.title)
                    color: modelData.sortable
                           ? hostWindow.chromeText : hostWindow.mutedText
                    font.pixelSize: hostWindow.typography.effectivePanelSize
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: modelData.alignment === "right"
                                         ? Text.AlignRight
                                         : Text.AlignLeft
                    elide: Text.ElideRight
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(
                               columnHeaderTitle, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(
                               columnHeaderTitle, hostWindow.contentItem)
                    }
                }

                HostPixelAlignedImage {
                    id: columnSortIcon
                    objectName: "panelColumnSortIcon-" + index + "-" + Number(panel.side || 0)
                    hostWindow: panelRoot.hostWindow
                    // The toolbar collapses its width when the path bar is hidden.
                    width: height
                    height: panelRoot.sortDirectionIcon.height
                    visible: columnHeaderCell.sorted
                             && parent.width >= 2 * columnHeaderCell.inset + width + columnHeaderCell.iconGap
                    x: hostWindow.snapPx(columnHeaderTitle.x + columnHeaderCell.iconGap
                        + (modelData.alignment === "right" ? columnHeaderTitle.width
                           : Math.min(columnHeaderTitle.contentWidth, columnHeaderTitle.width)))
                    y: hostWindow.centerPx(parent.height, height)
                    source: visible ? panelRoot.sortDirectionIcon.source : ""
                }

                Rectangle {
                    anchors.right: parent.right
                    objectName: "panelHeaderVerticalSeparator-" + index + "-" + Number(panel.side || 0)
                    width: hostWindow.snapPx(1)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    height: hostWindow.snapPx(Math.max(1, parent.height
                                     - (hostWindow.headerVerticalSeparatorSpacing
                                        ? hostWindow.columnSeparatorVerticalMargin * 2 : 0)))
                    color: hostWindow.separatorColor
                    opacity: index < columnHeader.columns.length - 1
                             ? 0.65 : 0
                }

                MouseArea {
                    id: columnMouse
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    enabled: modelData.sortable === true
                    cursorShape: enabled ? Qt.PointingHandCursor
                                         : Qt.ArrowCursor
                    onClicked: panelRoot.chooseSort({ mode: modelData.sortMode })
                }
            }
        }

        // Sort is available across the header, including unsortable cells and dividers.
        MouseArea {
            id: headerContext
            property int pressedColumn: -1
            anchors.fill: parent
            z: 11
            acceptedButtons: Qt.RightButton
            // The popup takes hover away from the header. Keep the original
            // column highlighted even if the pointer moves into a submenu.
            onPressed: mouse => {
                pressedColumn = columnHeader.columns.findIndex((_, index) => {
                    const cell = headerCells.itemAt(index)
                    return cell && mouse.x >= cell.x && mouse.x < cell.x + cell.width
                })
            }
            onClicked: mouse => panelHeader.openSortAt(
                mapToItem(hostWindow.contentItem, mouse.x, mouse.y))
        }

        Repeater {
            model: Math.max(0, columnHeader.columns.length - 1)
            delegate: MouseArea {
                id: columnResizeHandle
                required property int index
                objectName: "panelColumnResizeHandle-" + index + "-" + Number(panel.side || 0)
                readonly property var gallery: galleryPanelContent.item
                    ? galleryPanelContent.item.galleryPanel : null
                property real pointerStartX: 0
                property var widthsAtPress: []
                property var previewColumns: []
                x: columnHeader.columnX(index + 1) - hostWindow.snapPx(4)
                width: hostWindow.snapPx(8)
                height: columnHeader.height
                z: 10
                acceptedButtons: Qt.LeftButton
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SplitHCursor
                onPressed: mouse => {
                    if (!gallery) {
                        mouse.accepted = false
                        return
                    }
                    pointerStartX = mapToItem(columnHeader, mouse.x, mouse.y).x
                    widthsAtPress = gallery.detailsHeader.columns.map(column =>
                        Math.max(1, Number(column.width || 1)))
                    previewColumns = []
                    mouse.accepted = true
                }
                onPositionChanged: mouse => {
                    if (!(mouse.buttons & Qt.LeftButton) || !gallery
                            || widthsAtPress.length !== columnHeader.columns.length)
                        return
                    const delta = hostWindow.snapPx(
                        mapToItem(columnHeader, mouse.x, mouse.y).x - pointerStartX)
                    if (Math.abs(delta) < 0.01)
                        return
                    const columns = gallery.detailsHeader.resizedColumnsForDrag(widthsAtPress, index, delta)
                    if (columns.length !== widthsAtPress.length)
                        return
                    previewColumns = columns
                    gallery.previewColumnSchema(columns)
                }
                onReleased: mouse => {
                    if (gallery && previewColumns.length > 0)
                        gallery.columnResizeRequested(previewColumns)
                    widthsAtPress = []
                    previewColumns = []
                    mouse.accepted = true
                }
                onCanceled: {
                    widthsAtPress = []
                    previewColumns = []
                }
            }
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            objectName: "panelHeaderHorizontalSeparator-" + Number(panel.side || 0)
            anchors.leftMargin: hostWindow.headerHorizontalSeparatorSpacing
                                ? hostWindow.columnSeparatorVerticalMargin : 0
            anchors.rightMargin: anchors.leftMargin
            height: hostWindow.snapPx(1)
            color: hostWindow.separatorColor
            opacity: 0.7
        }
    }

    Repeater {
        model: hostWindow.showColumnSeparators && columnHeader.visible
                ? Math.max(0, columnHeader.columns.length - 1) : 0
        delegate: Rectangle {
            required property int index
            objectName: "panelColumnSeparator-" + index + "-" + Number(panel.side || 0)
            x: columnHeader.x + columnHeader.columnX(index + 1) - width
            readonly property real inset: hostWindow.columnSeparatorSpacing
                                          ? hostWindow.columnSeparatorVerticalMargin : 0
            y: galleryPanelContent.y + inset
            width: hostWindow.separatorWidth
            height: Math.max(0, galleryPanelContent.height
                             - inset * 2)
            color: hostWindow.separatorColor
            opacity: 0.65
            z: 2
        }
    }

    RetainedGalleryPanelContent {
        id: galleryPanelContent
        panelSurface: panelRoot
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: panelHeader.height + columnHeader.height
        anchors.bottom: parent.bottom
        z: 1
    }

    Connections {
        target: galleryPanelContent.item
        ignoreUnknownSignals: true
        function onPointerActivationPreviewRequested(side) {
            hostWindow.beginPointerPanelActivation(side)
        }
    }

    Rectangle {
        id: rendererFailure
        objectName: "panelRendererFailure-" + Number(panel.side || 0)
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: hostWindow.panelContentSpacing
        anchors.rightMargin: hostWindow.panelContentSpacing
        anchors.top: parent.top
        anchors.topMargin: panelHeader.height + columnHeader.height
        anchors.bottom: parent.bottom
        z: 2
        visible: panelRoot.visible
                 && (!galleryController.available
                     || galleryPanelContent.status === Loader.Error)
        color: "transparent"

        Column {
            anchors.centerIn: parent
            width: hostWindow.snapPx(Math.min(parent.width - 32, 420))
            spacing: hostWindow.snapPx(8)

            HostPixelAlignedImage {
                objectName: "panelUnavailableIcon-" + Number(panelRoot.panel.side || 0)
                hostWindow: panelRoot.hostWindow
                anchors.horizontalCenter: parent.horizontalCenter
                width: hostWindow.snapPx(24)
                height: width
                source: hostWindow.lucideIconSource("triangle-alert", 24, hostWindow.activeBorder)
            }

            Text {
                id: unavailableLabel
                objectName: "panelUnavailableText-" + Number(panelRoot.panel.side || 0)
                width: parent.width
                height: hostWindow.capacityPx(implicitHeight)
                transform: Translate {
                    x: hostWindow.dialogPixelOffsetX(unavailableLabel, hostWindow.contentItem)
                    y: hostWindow.dialogPixelOffsetY(unavailableLabel, hostWindow.contentItem)
                }
                text: galleryController.available
                      ? "The unified panel renderer could not be loaded."
                      : "The unified panel renderer is unavailable in this build."
                color: hostWindow.textColor
                font.pixelSize: (hostWindow ? hostWindow.uiTextSize(13) : 13)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
        }
    }

    onPanelIsActiveChanged: {
        if (!visible || !panelIsActive || galleryController.viewerVisible
                || hostWindow.hasBlockingOverlay() || hostWindow.needsFallbackGrid()
                || hostWindow.hasDocumentSurface()
                || hostWindow.hasOperationsQueueSurface())
            return
        if (galleryPanelContent.item)
            galleryPanelContent.item.forceActiveFocus()
        else
            focusTarget.forceActiveFocus()
    }

    onViewerVisibleChanged: {
        if (viewerVisible || hostWindow.hasBlockingOverlay()
                || hostWindow.needsFallbackGrid()
                || hostWindow.hasDocumentSurface()
                || hostWindow.hasOperationsQueueSurface())
            return
        if (panelRoot.visible && panelRoot.panelIsActive
                && galleryPanelContent.item) {
            galleryPanelContent.item.forceActiveFocus()
        } else if (panelRoot.visible && panelRoot.panelIsActive) {
            focusTarget.forceActiveFocus()
        }
    }

    PanelFastFindOverlay {
        panelSurface: panelRoot
        statusOverlay: status
    }

    FileFieldToolsOverlay {
        id: fileFieldTools
        hostWindow: panelRoot.hostWindow
        panelItem: panelRoot
        panel: panelRoot.panel
    }

    PanelStatusOverlay {
        id: status
        objectName: "panelStatus-" + Number(panel.side || 0)
        hostWindow: panelRoot.hostWindow
        panel: panelRoot.panel
        branchParentPath: galleryPanelContent.item?.branchParentPath || ""
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: hostWindow.snapPx(8)
        width: Math.min(implicitWidth, Math.max(1, parent.width - 2 * anchors.margins))
        height: implicitHeight
        z: 3
    }
}
