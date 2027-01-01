pragma ComponentBehavior: Bound
// architecture-check: allow-file-lines - the host root keeps shared window, scene and native-surface ownership in one composition boundary

import QtQuick
import QtQuick.Controls
import F4QtHost 1.0
import ZoinGallery 1.0 as ZG
import QWindowKit 1.0

ApplicationWindow {
    id: host
    property alias terminalPalette: terminalPaletteState
    TerminalPaletteModel {
        id: terminalPaletteState
        persistence: typeof qtTheme !== "undefined" ? qtTheme : null
    }

    property Item titleBarItem: null
    property Item appIconItem: null
    property Item workspaceBarItem: null
    property Item macSystemButtonAreaItem: null
    property string worktreeBranchName: ""
    property Item galleryViewerLayer: null
    property Item operationsQueueLayer: null
    readonly property bool nativeQueueDropdownEnabled:
        sceneStoreApi !== null && sceneStoreApi.chromeState.presentation !== "text"
    onNativeQueueDropdownEnabledChanged: {
        if (!nativeQueueDropdownEnabled) queueDropdownOpen = false
    }
    property bool queueDropdownOpen: false
    function toggleQueueDropdown() {
        if (!nativeQueueDropdownEnabled) return
        queueDropdownOpen = !queueDropdownOpen
        if (queueDropdownOpen) action({action: "queue.ensure"}, true)
    }
    // Every hover-selection surface owns one baseline, shared by all its rows.
    function pointerSelectionMoved(surface, area, x, y) {
        if (!focusTarget.pointerEventIsCurrent(area, x, y))
            return false
        const point = focusTarget.pointerScreenPosition()
        const moved = point.x !== surface.pointerSelectionPosition.x
                   || point.y !== surface.pointerSelectionPosition.y
        surface.pointerSelectionPosition = point
        return moved
    }

    property Item focusTarget: null
    property var sceneStoreApi: null
    property var interactionControllerApi: null
    property var shellControllerApi: null
    property var galleryControllerApi: null
    property var iconProvider: null
    property Window themeEditor: null

    readonly property alias nativeWindowAgent: windowAgent
    readonly property alias themePaletteObject: themePalette

    property bool isQWKLegacy: false
    property bool windowAgentReady: false
    property bool workspaceBarHitTestRegistered: false
    property int macWindowEffectApplyAttempts: 0
    property int keyboardActivityRevision: 0
    property var dropdownAnchorItems: ({})
    property int dropdownAnchorRevision: 0

    readonly property string configuredGuiFontFamily:
        typeof f4GuiFontFamily !== "undefined"
        ? String(f4GuiFontFamily).trim() : ""
    readonly property string defaultUiFontFamily:
        (typeof f4SystemUiFontFamily !== "undefined"
           && String(f4SystemUiFontFamily).trim().length > 0
           ? String(f4SystemUiFontFamily).trim() : "sans-serif")
    readonly property string defaultMonospaceFontFamily: {
        if (configuredGuiFontFamily.length > 0)
            return configuredGuiFontFamily
        if (typeof f4SystemMonospaceFontFamily !== "undefined") {
            const systemFamily = String(f4SystemMonospaceFontFamily).trim()
            if (systemFamily.length > 0)
                return systemFamily
        }
        return "monospace"
    }
    readonly property int defaultMonospaceFontPixelSize:
        typographySettings.defaultUiSize
    readonly property alias typography: typographySettings
    readonly property string uiFontFamily: typographySettings.effectiveUiFamily
    readonly property string guiMonospaceFontFamily: typographySettings.effectiveMonoFamily
    readonly property int guiMonospaceFontPixelSize: typographySettings.effectiveMonoSize
    font.family: uiFontFamily
    font.pixelSize: typographySettings.uiSize
    onFontChanged: {
        if (typeof qtTextRendering !== "undefined" && qtTextRendering
                && typeof qtTextRendering.setInterfaceFont === "function")
            qtTextRendering.setInterfaceFont(font)
    }
    function uiTextSize(baseSize) { return Math.round(baseSize * typographySettings.uiSize / 13) }
    HostTypography {
        id: typographySettings
        defaultUiFamily: host.defaultUiFontFamily
        defaultUiSize: Qt.platform.os === "osx"
                       && typeof f4SystemUiFontPixelSize !== "undefined"
                       && Number(f4SystemUiFontPixelSize) > 0
                       ? Number(f4SystemUiFontPixelSize) : 13
        defaultMonoFamily: host.defaultMonospaceFontFamily
        defaultMonoSize: host.defaultMonospaceFontPixelSize
        platformMonoFamily: typeof f4SystemMonospaceFontFamily !== "undefined"
                            ? String(f4SystemMonospaceFontFamily) : "monospace"
    }
    readonly property string worktreeBranch:
        typeof f4WorktreeBranch !== "undefined"
        ? String(f4WorktreeBranch) : ""

    readonly property bool useSystemTransparentWindowBackground: false
    readonly property bool supportsTransparentWindowBackground:
        useSystemTransparentWindowBackground && f4UsesQwk
        && (Qt.platform.os === "windows" || Qt.platform.os === "osx")
    readonly property bool useTransparentWindowBackground:
        supportsTransparentWindowBackground && !isQWKLegacy
    readonly property bool useMacNativeTitleBar:
        f4UsesQwk && Qt.platform.os === "osx"
    readonly property string macWindowGlassEffect:
        useMacNativeTitleBar ? "regular" : "none"
    readonly property string macWindowFallbackBlurEffect:
        useMacNativeTitleBar ? "dark" : "none"
    readonly property int macTitleBarLeftPadding:
        useMacNativeTitleBar && visibility !== Window.FullScreen && macSystemButtonAreaItem
        // QWK centers the native buttons on QRect::center (inclusive right edge).
        // Mirror the window's left edge around that center for equal outer gaps.
        ? 2 * Math.floor(macSystemButtonAreaItem.x + (macSystemButtonAreaItem.width - 1) / 2) : 0
    readonly property int macSystemButtonAreaLeftMargin: panelTextInset
    readonly property real titleBarContentVerticalOffset: 1

    property alias windowBackgroundColor: themePalette.windowBackgroundColor
    readonly property var pixelGrid: contentItem ? contentItem.ScenePixelAlignment.grid : null
    readonly property real dpr: pixelGrid ? pixelGrid.dpr : (screen ? screen.devicePixelRatio : 1.0)
    readonly property int fontRenderType:
        typeof qtTextRendering !== "undefined" && qtTextRendering
        ? qtTextRendering.renderType : Text.NativeRendering
    readonly property var fontRenderTypeOptions:
        typeof qtTextRendering !== "undefined" && qtTextRendering
        ? qtTextRendering.options : [
            { value: Text.QtRendering, name: "QtRendering",
              description: "Qt distance-field rendering" },
            { value: Text.NativeRendering, name: "NativeRendering",
              description: "Native platform text rasterization" }
        ]
    readonly property string fontRenderTypeName:
        typeof qtTextRendering !== "undefined" && qtTextRendering
        ? qtTextRendering.renderTypeName
        : String(fontRenderTypeOption(fontRenderType).name || "NativeRendering")
    readonly property string fontRenderTypeDescription:
        String(fontRenderTypeOption(fontRenderType).description || "")

    property string mouseWheelMode: "gui"
    readonly property var mouseWheelModeOptions: [
        { value: "console", name: "F4 console",
          description: "Send wheel and middle-button events to the F4 panel" },
        { value: "gui", name: "GUI scrolling",
          description: "Smoothly scroll the panel and use middle-button auto-scroll" }
    ]
    readonly property string mouseWheelModeName:
        String(mouseWheelModeOption(mouseWheelMode).name || "GUI scrolling")
    readonly property string mouseWheelModeDescription:
        String(mouseWheelModeOption(mouseWheelMode).description || "")

    readonly property var iconSetOptions: [
        { value: "lucide", name: "Lucide",
          description: "Use bundled Lucide outline icons" },
        { value: "system", name: "Native",
          description: "Use native platform file icons" },
        { value: "zoin", name: "Zoin",
          description: "Use colored file and folder icons with Lucide interface icons" }
    ]
    readonly property string iconSetName:
        iconProvider && iconProvider.name !== undefined
        ? String(iconProvider.name) : "zoin"
    readonly property string iconSetDescription:
        String(iconSetOption(iconSetName).description || "")

    readonly property real physicalSeparatorPixels:
        Math.max(1, Math.round(dpr))
    readonly property real separatorWidth: physicalSeparatorPixels / dpr
    property real cw: focusTarget ? Math.max(8, focusTarget.cellWidth) : 8
    property real ch: focusTarget ? Math.max(17, focusTarget.cellHeight) : 17
    // Permanent title-bar reservation, independent of the transient F9 row.
    readonly property bool titleBarHidden: workspaceTabs.hidden === true
    readonly property real menuBarHeight: titleBarHidden ? 0 : snapPx(42)
    // The native caption owns pointer events even above Overlay.overlay.
    // When the tabs are hidden the smaller system drag strip still owns them.
    readonly property real titleBarBottom: snapPx(titleBarItem
        ? (titleBarItem.visible ? titleBarItem.y + titleBarItem.height : 0) : menuBarHeight)
    readonly property real menuTop: snapPx(titleBarBottom + 4)
    readonly property real menuBottom: snapPx(height - keyBarHeight() - 6)
    readonly property real menuAvailableHeight: Math.max(0, menuBottom - menuTop)
    function menuY(anchorY, popupHeight) {
        return snapPx(Math.max(menuTop, Math.min(menuBottom - popupHeight, anchorY)))
    }
    readonly property bool panelPathBarsVisible: shellFrame().hidePanelPathBar !== true
    readonly property real panelPathRowHeight: snapPx(Math.max(25, ch * 1.25, typographySettings.uiLineHeight)
        + verticalContentSpacing + pathRowExtraHeight)
    readonly property real workspaceTabMinWidth: 92
    readonly property real workspaceTabMaxWidth: 280
    readonly property real contentSpacing: 16
    readonly property real panelContentSpacing: 8
    readonly property real panelTextInset: 16
    readonly property real panelRowInnerSpacing:
        panelTextInset - panelContentSpacing
    readonly property real verticalContentSpacing: 8
    readonly property real pathRowExtraHeight: 4
    readonly property real columnSeparatorVerticalMargin: snapPx(6)
    readonly property real commandLineLeftMargin: panelTextInset
    readonly property real commandLineVerticalMargin: 8
    readonly property real semanticTextFontPixelSize: typographySettings.uiSize
    readonly property real actionBarVerticalMargin: 3
    readonly property real actionSeparatorVerticalMargin: 5
    readonly property real actionButtonHorizontalMargin: 8
    readonly property real menuItemHorizontalPadding: 14
    readonly property real dialogControlHeight: snapPx(Math.max(
        32, dialogControlFontMetrics.height + 12))

    FontMetrics {
        id: dialogControlFontMetrics
        font: host.font
    }
    TextMetrics { id: dialogKeyLetter; font: host.font; text: "W" }
    TextMetrics { id: dialogKeyDigit; font: host.font; text: "0" }

    property alias panelPathBg: themePalette.panelPathBg
    property alias commandLineBg: themePalette.commandLineBg
    property alias activeBorder: themePalette.activeBorder
    property alias textColor: themePalette.textColor
    property alias mutedText: themePalette.mutedText
    property alias selectedBg: themePalette.selectedBg
    property alias panelSelectionBg: themePalette.panelSelectionBg
    property alias panelSelectionBorder: themePalette.panelSelectionBorder
    property alias titleBarBg: themePalette.titleBarBg
    property alias fBarBg: themePalette.fBarBg
    property alias chromeText: themePalette.chromeText
    property alias dialogBg: themePalette.dialogBg
    property alias dialogHeaderBg: themePalette.dialogHeaderBg
    property alias controlBg: themePalette.controlBg
    property alias controlHoverBg: themePalette.controlHoverBg
    readonly property color inputHoverBg: themePalette.inputHoverBg
    property alias controlPressedBg: themePalette.controlPressedBg
    property alias controlBorder: themePalette.controlBorder
    readonly property color tooltipBg: themePalette.tooltipBg
    readonly property color tooltipBorder: themePalette.tooltipBorder
    property alias separatorColor: themePalette.separatorColor
    property alias separatorHoverColor: themePalette.separatorHoverColor
    property alias separatorActiveColor: themePalette.separatorActiveColor
    property alias dialogAccent: themePalette.dialogAccent
    property alias galleryPanelBackgroundColor:
        themePalette.galleryPanelBackgroundColor
    property alias galleryAlternateRowColor: themePalette.galleryAlternateRowColor
    property alias galleryViewerBackgroundColor:
        themePalette.galleryViewerBackgroundColor
    property alias galleryTextColor: themePalette.galleryTextColor
    property alias galleryMutedTextColor: themePalette.galleryMutedTextColor
    property alias galleryFileTextColor: themePalette.galleryFileTextColor
    property alias galleryFolderTextColor: themePalette.galleryFolderTextColor
    property alias galleryNeutralFileTextColors:
        themePalette.galleryNeutralFileTextColors
    property alias galleryShowSelectionBorders:
        themePalette.galleryShowSelectionBorders
    property alias commandLineGraphicalCursor: themePalette.commandLineGraphicalCursor
    property alias compactBreadcrumbs: themePalette.compactBreadcrumbs
    property alias alternatingRowColors: themePalette.alternatingRowColors
    property alias showColumnSeparators: themePalette.showColumnSeparators
    property alias showTerminalCommandSeparators: themePalette.showTerminalCommandSeparators
    property alias galleryDebugLayoutZones: themePalette.galleryDebugLayoutZones
    property alias headerVerticalSeparatorSpacing: themePalette.headerVerticalSeparatorSpacing
    property alias headerHorizontalSeparatorSpacing: themePalette.headerHorizontalSeparatorSpacing
    property alias columnSeparatorSpacing: themePalette.columnSeparatorSpacing
    property alias panelColumnPadding: themePalette.panelColumnPadding
    property alias galleryCellHorizontalPadding: themePalette.galleryCellHorizontalPadding
    property alias galleryCellVerticalPadding: themePalette.galleryCellVerticalPadding
    property alias galleryCellCaptionSpacing: themePalette.galleryCellCaptionSpacing
    property alias galleryQuickSearchMatchColor:
        themePalette.galleryQuickSearchMatchColor
    property alias galleryDirectoryTextColor:
        themePalette.galleryDirectoryTextColor
    property alias galleryCursorColor: themePalette.galleryCursorColor
    property alias galleryCursorBackgroundColor:
        themePalette.galleryCursorBackgroundColor
    property alias galleryCursorBorderColor:
        themePalette.galleryCursorBorderColor
    property alias galleryCardCursorBorderColor:
        themePalette.galleryCardCursorBorderColor
    property alias gallerySelectionColor: themePalette.gallerySelectionColor
    property alias galleryMarkedBackgroundColor:
        themePalette.galleryMarkedBackgroundColor
    property alias galleryMarkedTextColor: themePalette.galleryMarkedTextColor
    property alias galleryItemBackgroundColor:
        themePalette.galleryItemBackgroundColor
    property alias galleryDirectoryBackgroundColor:
        themePalette.galleryDirectoryBackgroundColor
    property alias galleryItemHoverColor: themePalette.galleryItemHoverColor
    property alias galleryLabelBackgroundColor:
        themePalette.galleryLabelBackgroundColor
    property alias galleryPreviewBackdropColor:
        themePalette.galleryPreviewBackdropColor
    property alias gallerySeparatorColor: themePalette.gallerySeparatorColor
    property alias galleryHeaderTextColor: themePalette.galleryHeaderTextColor
    property alias galleryControlHoverColor:
        themePalette.galleryControlHoverColor
    property alias galleryScrollBarHandleColor:
        themePalette.galleryScrollBarHandleColor
    property alias galleryScrollBarBackgroundHoverColor:
        themePalette.galleryScrollBarBackgroundHoverColor
    property alias galleryScrollBarHoverColor:
        themePalette.galleryScrollBarHoverColor
    property alias galleryScrollBarPressedColor:
        themePalette.galleryScrollBarPressedColor
    property alias galleryScrollBarTrackHoverColor:
        themePalette.galleryScrollBarTrackHoverColor
    property alias galleryPathBackgroundColor:
        themePalette.galleryPathBackgroundColor
    property alias galleryPathTextColor: themePalette.galleryPathTextColor
    property alias galleryPathHoverColor: themePalette.galleryPathHoverColor
    property alias galleryPathItemHoverColor:
        themePalette.galleryPathItemHoverColor
    property alias galleryPathItemPressedColor:
        themePalette.galleryPathItemPressedColor

    // A scale change on the same screen must invalidate the icon URLs too.
    readonly property real iconDevicePixelRatio: dpr
    readonly property string fallbackExplanation:
        sceneStoreApi ? sceneStoreApi.semanticFallbackReason() : ""
    property real panelSplitRatio: presentationUtilities.semanticPanelSplitRatio
    readonly property real panelMinimumWidth:
        Math.max(180, Math.min(280, cw * 22))
    readonly property bool nativeTwoPanelSurfaceActive:
        isAppScene() && !needsFallbackGrid() && !hasBlockingOverlay()
        && !hasDocumentSurface() && !hasOperationsQueueSurface()
        && galleryControllerApi && !galleryControllerApi.viewerVisible
        && !terminalActive()
    readonly property bool nativeTwoPanelSurfaceVisible:
        isAppScene() && !needsFallbackGrid() && !hasDocumentSurface()
        && !hasOperationsQueueSurface() && galleryControllerApi
        && !terminalActive()
    readonly property real galleryViewerProgress: {
        const surfaceLoader = galleryViewerLayer ? galleryViewerLayer.item : null
        const viewerHost = surfaceLoader && surfaceLoader.item
                ? surfaceLoader.item : null
        return viewerHost
                ? Math.max(0, Math.min(1,
                           Number(viewerHost.surfaceProgress || 0))) : 0
    }
    readonly property string galleryViewerTabTitle: {
        if (!galleryControllerApi || !galleryControllerApi.viewerVisible)
            return ""
        const loader = galleryViewerLayer ? galleryViewerLayer.item : null
        const viewerHost = loader ? loader.item : null
        return viewerHost ? String(viewerHost.tabTitle || "") : ""
    }
    readonly property bool galleryViewerFileSelected: {
        if (!galleryControllerApi || !galleryControllerApi.viewerVisible)
            return false
        const loader = galleryViewerLayer ? galleryViewerLayer.item : null
        const viewerHost = loader ? loader.item : null
        return viewerHost ? Boolean(viewerHost.viewedFileSelected) : false
    }

    function presentedWorkspaceTab(tab) {
        if (!tab || tab.active !== true || galleryViewerTabTitle === ""
                || (tab.surfaceKind && tab.surfaceKind !== "panels"))
            return tab
        return Object.assign({}, tab, {
            text: tab.customName || galleryViewerTabTitle,
            tooltipPrimary: galleryViewerTabTitle,
            viewedFileSelected: galleryViewerFileSelected,
            surfaceKind: "imageViewer"
        })
    }
    readonly property real normalSurfaceOpacity:
        hasDocumentSurface() || hasOperationsQueueSurface()
        ? 1 : 1 - galleryViewerProgress

    readonly property ZG.GalleryThemePalette galleryThemePalette:
        themePalette.galleryTheme
    readonly property ZG.GalleryPresentationMetrics galleryPresentationMetrics:
        themePalette.galleryMetrics
    readonly property int themeSchemaVersion: themePalette.schemaVersion
    readonly property var themeColorDefinitions: themePalette.colorDefinitions

    color: useTransparentWindowBackground ? "transparent"
                                          : windowBackgroundColor

    function fontRenderTypeOption(value) { return preferenceController.fontRenderTypeOption(value) }
    function mouseWheelModeOption(value) { return preferenceController.mouseWheelModeOption(value) }
    function iconSetOption(value) { return preferenceController.iconSetOption(value) }
    function setMouseWheelMode(value) { return preferenceController.setMouseWheelMode(value) }
    function setIconSet(value) { return preferenceController.setIconSet(value) }

    HostPreferenceController {
        id: preferenceController
        hostWindow: host
    }

    property list<NativeSettingsPage> nativeSettingsPages: []
    property string requestedNativeSettingsPage: ""
    signal nativeSettingsPageRequested(string pageId)
    function showApplicationSettings() {
        requestedNativeSettingsPage = "gui"
        nativeSettingsPageRequested("gui")
        action({target: "app", action: "settings.open"}, true)
    }

    function snapPx(value) {
        return presentationUtilities.snapPx(value)
    }
    function capacityPx(value) {
        const ratio = dpr
        return pixelGrid ? pixelGrid.capacity(value) : Math.ceil(value * ratio) / ratio
    }
    function centerPx(outer, inner) {
        const ratio = dpr
        return pixelGrid ? pixelGrid.center(outer, inner)
                         : Math.floor((Math.round(outer * ratio) - Math.round(inner * ratio)) / 2) / ratio
    }
    function dialogPixelOffsetX(item, target) {
        return presentationUtilities.dialogPixelOffsetX(item, target)
    }
    function dialogPixelOffsetY(item, target) {
        return presentationUtilities.dialogPixelOffsetY(item, target)
    }
    function iconPixelOffsetX(item) {
        return presentationUtilities.iconPixelOffsetX(item)
    }
    function iconPixelOffsetY(item) {
        return presentationUtilities.iconPixelOffsetY(item)
    }

    function mergePanelLayoutState(currentState, delta) {
        return sceneStoreApi.mergePanelLayoutState(currentState, delta)
    }
    function commandLineFrame() { return sceneStoreApi.commandLineFrame() }
    function isAppScene() { return sceneStoreApi.isAppScene() }
    function currentOperationsQueue() {
        return sceneStoreApi.currentOperationsQueue()
    }
    function operationsQueueFrame() { return sceneStoreApi.operationsQueueFrame() }
    function hasOperationsQueueSurface() {
        return sceneStoreApi && sceneStoreApi.hasOperationsQueueSurface()
    }
    function currentShellFrame() { return sceneStoreApi.currentShellFrame() }
    readonly property var documentFrame:
        sceneStoreApi ? sceneStoreApi.documentFrame : null
    function currentDocumentFrame() { return sceneStoreApi.currentDocumentFrame() }
    function captureRetainedSurfaces() {
        if (sceneStoreApi)
            sceneStoreApi.captureRetainedSurfaces()
    }
    function workspaceTabCanClose(tab) {
        return sceneStoreApi.workspaceTabCanClose(tab)
    }
    function frames() { return sceneStoreApi.frames() }
    function overlayFrames() { return sceneStoreApi ? sceneStoreApi.overlayFrameList : [] }
    function hasBlockingOverlay() {
        return sceneStoreApi && sceneStoreApi.hasBlockingOverlay()
    }
    function shellFrame() { return sceneStoreApi ? sceneStoreApi.shellFrame() : ({}) }
    readonly property var embeddedTerminalFrame: sceneStoreApi ? sceneStoreApi.terminalFrame : ({})
    readonly property bool embeddedTerminalShown: sceneStoreApi && sceneStoreApi.terminalShown
    readonly property bool embeddedPanelsShown: !sceneStoreApi || sceneStoreApi.panelsShown
    readonly property bool embeddedTerminalBusy: sceneStoreApi && sceneStoreApi.terminalBusy
    function quickViewForSide(side) { return sceneStoreApi.quickViewForSide(side) }
    function infoPanelForSide(side) { return sceneStoreApi.infoPanelForSide(side) }
    function panelSideCovered(side) { return sceneStoreApi.panelSideCovered(side) }
    function activeSurface() { return sceneStoreApi.activeSurface() }
    function isDocumentSurface(frame) { return sceneStoreApi.isDocumentSurface(frame) }
    function hasDocumentSurface() {
        return sceneStoreApi && sceneStoreApi.hasDocumentSurface()
    }
    function terminalActive() {
        return sceneStoreApi && sceneStoreApi.terminalActive()
    }
    function hasStandaloneDocumentSurface() {
        return sceneStoreApi && sceneStoreApi.hasStandaloneDocumentSurface()
    }
    function firstFrame(kind) { return sceneStoreApi.firstFrame(kind) }
    function topFrame() { return sceneStoreApi.topFrame() }
    function needsFallbackGrid() {
        return sceneStoreApi ? sceneStoreApi.needsFallbackGrid() : true
    }
    function fallbackReasonForNode(node) {
        return sceneStoreApi.fallbackReasonForNode(node)
    }
    function semanticFallbackReason() {
        return sceneStoreApi ? sceneStoreApi.semanticFallbackReason() : ""
    }
    function containsFallback(node) { return sceneStoreApi.containsFallback(node) }

    function activeAutocompleteFrame() {
        return interactionControllerApi.activeAutocompleteFrame()
    }
    function autocompleteSignature(frame) {
        return interactionControllerApi.autocompleteSignature(frame)
    }
    function syncAutocompleteSelection() {
        interactionControllerApi.syncAutocompleteSelection()
    }
    function navigateAutocomplete(delta) {
        interactionControllerApi.navigateAutocomplete(delta)
    }
    function autocompleteSelectedText() {
        return interactionControllerApi.autocompleteSelectedText()
    }
    function submitAutocomplete() { interactionControllerApi.submitAutocomplete() }
    function completeAutocomplete() { interactionControllerApi.completeAutocomplete() }
    function clearMenuPointerSelection() {
        interactionControllerApi.clearMenuPointerSelection()
    }
    function menuBarItem(index) { return interactionControllerApi.menuBarItem(index) }
    function setGalleryPanelHost(side, panelHost) {
        interactionControllerApi.setGalleryPanelHost(side, panelHost)
    }
    function clearGalleryPanelHost(side, panelHost) {
        interactionControllerApi.clearGalleryPanelHost(side, panelHost)
    }
    function galleryPanelHost(side) {
        return interactionControllerApi.galleryPanelHost(side)
    }
    function activeOperationsQueueView() {
        return interactionControllerApi.activeOperationsQueueView()
    }
    function navigateOperationsQueue(command) {
        return interactionControllerApi.navigateOperationsQueue(command)
    }
    function activateOperationsQueueSelection() {
        return interactionControllerApi.activateOperationsQueueSelection()
    }
    function operationsQueueShortcutCanActivate() {
        return interactionControllerApi.operationsQueueShortcutCanActivate()
    }
    function menuOverlayForId(menuId) {
        return interactionControllerApi.menuOverlayForId(menuId)
    }
    function registerDropdownAnchor(ownerId, item) {
        const key = cleanText(ownerId)
        if (key === "" || !item || dropdownAnchorItems[key] === item)
            return
        const next = Object.assign({}, dropdownAnchorItems)
        next[key] = item
        dropdownAnchorItems = next
        dropdownAnchorRevision += 1
    }
    function unregisterDropdownAnchor(ownerId, item) {
        const key = cleanText(ownerId)
        if (key === "" || dropdownAnchorItems[key] !== item)
            return
        const next = Object.assign({}, dropdownAnchorItems)
        delete next[key]
        dropdownAnchorItems = next
        dropdownAnchorRevision += 1
    }
    function dropdownAnchorForId(ownerId) {
        const revision = dropdownAnchorRevision
        const key = cleanText(ownerId)
        return revision >= 0 && key !== "" && dropdownAnchorItems[key]
                ? dropdownAnchorItems[key] : null
    }
    function createDialogOverlay(frame) {
        return interactionControllerApi.createDialogOverlay(frame)
    }
    function scheduleMenuPointerSync() {
        interactionControllerApi.scheduleMenuPointerSync()
    }
    function activePanelHasGalleryHost() {
        return interactionControllerApi.activePanelHasGalleryHost()
    }
    function effectiveActivePanelSide() {
        return interactionControllerApi.effectiveActivePanelSide()
    }
    function panelIsEffectivelyActive(panel) {
        return interactionControllerApi.panelIsEffectivelyActive(panel)
    }
    function beginPointerPanelActivation(side) {
        interactionControllerApi.beginPointerPanelActivation(side)
    }
    function finishPointerPanelActivation() {
        interactionControllerApi.finishPointerPanelActivation()
    }
    function galleryInputRoutingActive() {
        return interactionControllerApi.galleryInputRoutingActive()
    }
    function galleryViewerOwnsKeyboard() {
        return interactionControllerApi.galleryViewerOwnsKeyboard()
    }
    function restoreSurfaceFocus() {
        interactionControllerApi.restoreSurfaceFocus()
    }

    property var localPopupKeyContexts: []
    readonly property var localPopupKeyContext: localPopupKeyContexts.length
        ? localPopupKeyContexts[localPopupKeyContexts.length - 1] : null
    function setPopupKeyContext(context, visible) {
        const index = localPopupKeyContexts.indexOf(context)
        if (visible && index < 0)
            localPopupKeyContexts = localPopupKeyContexts.concat([context])
        else if (!visible && index >= 0)
            localPopupKeyContexts = localPopupKeyContexts.filter(item => item !== context)
    }
    readonly property var keyBarModel: {
        const base = sceneStoreApi ? sceneStoreApi.keyBarModel : ({})
        if (!localPopupKeyContext || !base || base.visible === false || !base.items)
            return base || ({})
        return {visible: true, popup: true, items: localPopupKeyContext.shortcuts}
    }
    function keyBarHeight() {
        const bar = keyBarModel
        if (!bar || bar.visible === false || Object.keys(bar).length === 0)
            return 0
        return snapPx(Math.max(ch, typographySettings.uiLineHeight)
                      + commandLineVerticalMargin * 2 + separatorWidth * 2)
    }
    readonly property real commandLineRowHeight: snapPx(embeddedTerminalShown ? ch * typography.terminalFontScale : ch)
    property real commandLineContentHeight: 0
    property real panelCommandLineReveal: commandLineFrame().visible !== false ? 1 : 0
    readonly property real commandLineReveal: embeddedTerminalShown
        ? (commandLineFrame().visible !== false ? 1 : 0) : panelCommandLineReveal
    readonly property var commandLineRevealRequest: ({
        visible: commandLineFrame().visible !== false,
        autoHide: commandLineFrame().autoHide === true,
        panels: embeddedPanelsShown && !embeddedTerminalShown
    })
    property var previousCommandLineRevealRequest: null
    // Shell and command-line bindings can settle separately in the same patch.
    // Coalesce them before deciding whether this is a focus or surface change.
    onCommandLineRevealRequestChanged: Qt.callLater(updateCommandLineReveal)
    function updateCommandLineReveal() {
        const next = commandLineRevealRequest
        const previous = previousCommandLineRevealRequest
        if (!next.panels)
            return
        if (previous && previous.visible === next.visible
                && previous.autoHide === next.autoHide && previous.panels === next.panels)
            return
        previousCommandLineRevealRequest = next
        commandLineRevealAnimation.stop()
        const target = next.visible ? 1 : 0
        if (previous && previous.autoHide && next.autoHide
                && previous.panels && next.panels) {
            commandLineRevealAnimation.from = panelCommandLineReveal
            commandLineRevealAnimation.to = target
            commandLineRevealAnimation.start()
        } else {
            panelCommandLineReveal = target
        }
    }
    NumberAnimation {
        id: commandLineRevealAnimation
        target: host
        property: "panelCommandLineReveal"
        duration: 130
        easing.type: Easing.OutCubic
    }
    function commandLineHeight(shell) {
        return commandLineHeightForReveal(commandLineReveal)
    }
    function commandLineHeightForReveal(reveal) {
        return commandLineFrame() ? snapPx((snapPx(Math.max(commandLineRowHeight, commandLineContentHeight))
                  + commandLineVerticalMargin * 2 + separatorWidth * 2) * reveal) : 0
    }

    function pxX(value) { return presentationUtilities.pxX(value) }
    function pxY(value) { return presentationUtilities.pxY(value) }
    function pxW(value) { return presentationUtilities.pxW(value) }
    function pxH(value) { return presentationUtilities.pxH(value) }
    function isCompactDialogEdit(widget) {
        return widget.kind === "edit" && widget.w >= 1 && widget.w <= 3
    }
    function dialogWidgetVisualWidth(widget) {
        const cells = Number(widget.w || 1)
        const width = pxW(cells)
        if (!isCompactDialogEdit(widget))
            return width
        // Hotkeys range from one letter to F24. Reserve a wide letter, any
        // digits, both F4TextField margins and the caret even while empty.
        const advance = dialogKeyLetter.advanceWidth + (cells - 1) * dialogKeyDigit.advanceWidth
        return Math.max(width, 2 * snapPx(8) + capacityPx(advance + 2))
    }
    function dialogWidgetUsesControlHeight(widget) {
        if (!widget)
            return false
        const kind = String(widget.kind || "")
        return kind === "button" || kind === "edit" || kind === "comboBox"
    }
    function dialogWidgetSemanticHeight(widget) {
        return Math.max(22, pxH(Number(widget && widget.h || 1)))
    }
    function dialogWidgetVisualHeight(widget) {
        const semanticHeight = dialogWidgetSemanticHeight(widget)
        if (widget && widget.layoutRole === "association-buttons")
            return snapPx(28)
        if (widget && widget.colorMatrixCell === true)
            return Math.max(semanticHeight, snapPx(40))
        return dialogWidgetUsesControlHeight(widget)
                ? Math.max(semanticHeight, dialogControlHeight)
                : semanticHeight
    }
    function dialogWidgetVisualTop(relativeRow, widget) {
        const semanticTop = pxY(relativeRow)
        const semanticHeight = dialogWidgetSemanticHeight(widget)
        const visualHeight = dialogWidgetVisualHeight(widget)
        return snapPx(semanticTop + (semanticHeight - visualHeight) / 2)
    }
    function nativePanelSplitPosition() {
        return presentationUtilities.nativePanelSplitPosition()
    }
    function widePanelSide() { return presentationUtilities.widePanelSide() }
    function panelSideVisible(side) {
        return presentationUtilities.panelSideVisible(side)
    }
    function nativePanelX(side) { return presentationUtilities.nativePanelX(side) }
    function panelBottomInset(side) { return presentationUtilities.panelBottomInset(side) }
    function nativePanelHeight(side, topInset) {
        return presentationUtilities.nativePanelHeight(side, topInset)
    }
    function nativePanelWidth(side) {
        return presentationUtilities.nativePanelWidth(side)
    }
    function cleanText(value) { return presentationUtilities.cleanText(value) }
    function repeaterMaxImplicitWidth(repeater) {
        return presentationUtilities.repeaterMaxImplicitWidth(repeater)
    }
    function resolvedIconSource(name, logicalSize) {
        return presentationUtilities.resolvedIconSource(name, logicalSize)
    }
    function fileIconSource(localPath, fileName, directory, logicalSize,
                            version) {
        return presentationUtilities.fileIconSource(
                    localPath, fileName, directory, logicalSize, version)
    }
    function lucideIconSource(name, size, tint) {
        return presentationUtilities.lucideIconSource(name, size, tint)
    }
    function chromeIconSource(name, size) {
        return iconProvider && typeof iconProvider.rasterizedChromeSource === "function"
                ? iconProvider.rasterizedChromeSource(name, size, iconDevicePixelRatio) : ""
    }
    function menuCheckSource(size, disabled = false) {
        return presentationUtilities.lucideIconSource(
                    "check", size, disabled ? mutedText : textColor, 1.5)
    }
    function semanticMenuIconSource(name, size, tint) {
        return presentationUtilities.semanticMenuIconSource(name, size, tint)
    }
    readonly property var workspaceIcons: iconProvider && iconProvider.workspaceIcons
        ? iconProvider.workspaceIcons() : []
    function workspaceIconSource(ref, size, tint, fallback) {
        if (ref && workspaceIcons.indexOf(ref) >= 0) {
            if (ref.startsWith("file:"))
                return iconProvider.compactFileArtworkSource(
                    "qrc:/F4QtHost/icons/zoin/" + ref.slice(5) + ".svg", size, iconDevicePixelRatio)
            return lucideIconSource(ref.slice(7), size, tint)
        }
        return lucideIconSource(fallback, size, tint)
    }
    function workspaceTabIconName(tab) {
        return presentationUtilities.workspaceTabIconName(tab)
    }
    function workspaceTabLabel(tab) {
        return presentationUtilities.workspaceTabLabel(tab)
    }
    function workspaceTabTextColor(active) {
        return presentationUtilities.workspaceTabTextColor(active)
    }
    function workspaceTabNumberColor() {
        return presentationUtilities.workspaceTabNumberColor()
    }
    function workspaceTabShortcut(tab, platformName) {
        return presentationUtilities.workspaceTabShortcut(tab, platformName)
    }
    function workspaceTabToolTip(tab, platformName) {
        return presentationUtilities.workspaceTabToolTip(tab, platformName)
    }
    function workspaceTabFontWeight() {
        return presentationUtilities.workspaceTabFontWeight()
    }
    function vtuiKeyModifiers(modifiers) {
        return presentationUtilities.vtuiKeyModifiers(modifiers)
    }
    function keyBarFunctionIndex(item, fallbackIndex) {
        return presentationUtilities.keyBarFunctionIndex(item, fallbackIndex)
    }
    function keyBarModifierShortcut(functionKey, modifier) {
        return presentationUtilities.keyBarModifierShortcut(functionKey,
                                                             modifier)
    }
    function keyBarModifierFlags(modifier) {
        return presentationUtilities.keyBarModifierFlags(modifier)
    }
    function preferredWorkspaceTabWidth(titleWidth) {
        return presentationUtilities.preferredWorkspaceTabWidth(
                    titleWidth)
    }
    function richTextEscape(value) {
        return presentationUtilities.richTextEscape(value)
    }
    function mnemonicText(value, hotkey) {
        return presentationUtilities.mnemonicText(value, hotkey)
    }
    function mnemonicTextWithAccent(value, hotkey, accentColor) {
        return presentationUtilities.mnemonicText(value, hotkey, accentColor)
    }
    function runsText(runs) { return presentationUtilities.runsText(runs) }
    function rowText(row) { return presentationUtilities.rowText(row) }

    function action(intent, preserveFocus) {
        interactionControllerApi.action(intent, preserveFocus)
    }

    function setFontRenderType(value) {
        return themePalette.setFontRenderType(value)
    }
    function loadThemeFromPersistence() {
        return themePalette.loadFromPersistence()
    }
    function loadThemeColorsFromPersistence() { return themePalette.loadFromPersistence(true) }
    function saveThemeToPersistence() {
        return themePalette.saveToPersistence()
    }
    function resetThemeToDefaults() { themePalette.resetToDefaults() }
    function resetThemeColorsToDefaults() { themePalette.resetToDefaults(true) }
    function formatColorHex(colorValue) {
        return themePalette.formatColorHex(colorValue)
    }
    function toggleFullscreen() {
        if (visibility === Window.FullScreen)
            showNormal()
        else
            showFullScreen()
    }

    function applyPlatformWindowEffects() {
        windowEffects.applyPlatformWindowEffects()
    }

    Component.onCompleted: {
        updateCommandLineReveal()
        ZG.Style.isDarkTheme = true
        loadThemeFromPersistence()
        captureRetainedSurfaces()
        windowEffects.initialize()
    }

    onClosing: {
        if (shellControllerApi)
            shellControllerApi.sendQuit()
    }

    WindowAgent {
        id: windowAgent
    }

    HostWindowEffects {
        id: windowEffects
        hostWindow: host
        windowAgent: host.nativeWindowAgent
        usesQwk: f4UsesQwk
    }

    HostPresentationUtilities {
        id: presentationUtilities
        hostWindow: host
        iconProvider: host.iconProvider
    }

    HostThemePalette {
        id: themePalette
        hostWindow: host
        persistence: typeof qtTheme !== "undefined" ? qtTheme : null
        textRendering:
            typeof qtTextRendering !== "undefined" ? qtTextRendering : null
    }
}
