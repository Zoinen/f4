pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import F4QtHost 1.0
import ZoinGallery 1.0 as ZG

F4HostWindow {
    id: root

    width: Math.max(720, Math.ceil(qtShell.initialCols * grid.cellWidth))
    height: Math.max(460, Math.ceil(qtShell.initialRows * grid.cellHeight))
    minimumWidth: 320
    minimumHeight: 240
    topPadding: 0
    leftPadding: 0
    rightPadding: 0
    bottomPadding: 0
    visible: false
    worktreeBranchName: typeof f4WorktreeBranchName === "undefined"
                        ? worktreeBranch : String(f4WorktreeBranchName).trim()
    title: {
        const base = fallbackExplanation !== ""
                     ? "f4 [Using text presentation: "
                       + fallbackExplanation + "]" : "f4"
        return worktreeBranchName === ""
               ? base : base + " [" + worktreeBranchName + "]"
    }

    titleBarItem: shellSurfaces.systemDragAreaItem
    appIconItem: shellSurfaces.appIconButton
    workspaceBarItem: shellSurfaces.workspaceBarItem
    macSystemButtonAreaItem: shellSurfaces.macSystemButtonAreaItem
    galleryViewerLayer: shellSurfaces.galleryViewerLoader
    operationsQueueLayer: shellSurfaces.operationsQueueLoader
    focusTarget: grid
    sceneStoreApi: sceneStore
    interactionControllerApi: interactionController
    shellControllerApi: qtShell
    galleryControllerApi: qtGallery
    iconProvider: qtIcons
    themeEditor: themeColorConfigurator

    readonly property Item titleBar: shellSurfaces.titleBarItem
    readonly property Item semanticMenu: shellSurfaces.menuBar
    readonly property Item appIcon: shellSurfaces.appIconButton
    readonly property Item workspaceBar: shellSurfaces.workspaceBarItem
    readonly property Item macSystemButtonArea:
        shellSurfaces.macSystemButtonAreaItem
    readonly property Item overlayHost: shellSurfaces.overlayController

    property alias workspaceTabsOverride: sceneStore.workspaceTabsOverride
    property alias menuBarOverride: sceneStore.menuBarOverride
    property alias keyBarOverride: sceneStore.keyBarOverride
    property alias toastOverride: sceneStore.toastOverride
    property alias leftPanelPresentationOverride:
        sceneStore.leftPanelPresentationOverride
    property alias rightPanelPresentationOverride:
        sceneStore.rightPanelPresentationOverride
    property alias leftPanelLayoutStateOverride:
        sceneStore.leftPanelLayoutStateOverride
    property alias rightPanelLayoutStateOverride:
        sceneStore.rightPanelLayoutStateOverride
    readonly property alias workspaceTabs: sceneStore.workspaceTabs
    readonly property alias menuBarModel: sceneStore.menuBarModel
    readonly property alias toastModel: sceneStore.toastModel
    readonly property alias workspaces: sceneStore.workspaces
    property alias retainedShellFrame: sceneStore.retainedShellFrame
    property alias retainedDocumentFrame: sceneStore.retainedDocumentFrame
    property alias retainedOperationsQueue: sceneStore.retainedOperationsQueue
    property alias shellPresentationOverrideSet:
        sceneStore.shellPresentationOverrideSet
    property alias shellPresentationOverride:
        sceneStore.shellPresentationOverride
    property alias documentPresentationOverrideSet:
        sceneStore.documentPresentationOverrideSet
    property alias documentPresentationOverride:
        sceneStore.documentPresentationOverride
    property alias documentSurfaceStateOverride:
        sceneStore.documentSurfaceStateOverride
    property alias retainedShellSurfaceCreated:
        sceneStore.retainedShellSurfaceCreated
    property alias retainedDocumentSurfaceCreated:
        sceneStore.retainedDocumentSurfaceCreated
    property alias documentSurfacePrewarmed:
        sceneStore.documentSurfacePrewarmed
    property alias retainedOperationsQueueCreated:
        sceneStore.retainedOperationsQueueCreated
    property alias panelActivationOverride: sceneStore.panelActivationOverride

    property alias leftGalleryPanelHost:
        interactionController.leftGalleryPanelHost
    property alias rightGalleryPanelHost:
        interactionController.rightGalleryPanelHost
    property alias pointerPanelActivationOverride:
        interactionController.pointerPanelActivationOverride
    property alias pointerPanelActivationTimeoutMs:
        interactionController.pointerPanelActivationTimeoutMs
    property alias menuBarPreviewIndex:
        interactionController.menuBarPreviewIndex
    property alias menuPointerMenuIndex:
        interactionController.menuPointerMenuIndex
    property alias menuPointerItemIndex:
        interactionController.menuPointerItemIndex
    property alias menuPointerSentItemIndex:
        interactionController.menuPointerSentItemIndex
    property alias menuPointerFrameId:
        interactionController.menuPointerFrameId
    property alias menuBarOpenedByPointer:
        interactionController.menuBarOpenedByPointer
    property alias menuBarPointerHasSelectedItem:
        interactionController.menuBarPointerHasSelectedItem
    property alias autocompleteMenuId:
        interactionController.autocompleteMenuId
    property alias autocompleteQuery:
        interactionController.autocompleteQuery
    property alias autocompleteItemsSignature:
        interactionController.autocompleteItemsSignature
    property alias autocompleteSelectedIndex:
        interactionController.autocompleteSelectedIndex

    ShellShortcuts {
        hostWindow: root
        galleryController: qtGallery
    }

    ShellSceneStore {
        id: sceneStore
        hostWindow: root
        shellController: qtShell
    }

    ShellInteractionController {
        id: interactionController
        hostWindow: root
        focusTarget: grid
        sceneStore: sceneStore
        shellController: qtShell
        galleryController: qtGallery
        overlayHost: shellSurfaces.overlayController
        galleryViewerLayer: shellSurfaces.galleryViewerLoader
        operationsQueueLayer: shellSurfaces.operationsQueueLoader
    }

    VtuiGridItem {
        id: grid
        objectName: "vtuiGrid"
        anchors.fill: parent
        anchors.topMargin: root.needsFallbackGrid()
                           && root.useMacNativeTitleBar
                           ? root.menuBarHeight : 0
        controller: qtShell
        fontFamily: root.guiMonospaceFontFamily
        fontPixelSize: root.guiMonospaceFontPixelSize
        focus: true
        pointerInputEnabled: root.needsFallbackGrid()
        Keys.onPressed: event => {
            if (shellSurfaces.officeKey(event) || shellSurfaces.markdownKey(event)
                    || shellSurfaces.quickViewKey(event))
                event.accepted = true
        }
        inputMethodForwardingEnabled: root.galleryInputRoutingActive()
        terminalInputEnabled: !root.galleryViewerOwnsKeyboard()
        panelClipboardPasteEnabled: root.isAppScene()
            && root.embeddedPanelsShown
            && !root.embeddedTerminalBusy
            && !root.terminalActive() && !root.hasBlockingOverlay()
            && !root.hasDocumentSurface() && !root.hasOperationsQueueSurface()
            && !root.galleryViewerOwnsKeyboard()
        renderingEnabled: root.needsFallbackGrid()
        z: 0
        opacity: root.needsFallbackGrid() ? 1.0 : 0.0
        visible: true
        Component.onCompleted: forceActiveFocus()
    }

    Connections {
        target: grid
        ignoreUnknownSignals: true
        function onKeyboardActivity() {
            ++root.keyboardActivityRevision
        }
        function onEdgeNavigationAboutToForward(key) {
            shellSurfaces.cancelDocumentWindowIntentForEdgeNavigation()
        }
    }

    nativeSettingsPages: [NativeSettingsPage {
        pageId: "gui"
        title: qsTr("GUI")
        iconName: "app-window"
        content: Component { GuiSettingsPage { hostWindow: root } }
    }, NativeSettingsPage {
        pageId: "theme"
        title: qsTr("Theme creator")
        iconName: "palette"
        content: Component {
            ThemeEditorContent {
                embeddedSettings: true
                hostWindow: root
                themePersistence: typeof qtTheme !== "undefined" ? qtTheme : null
            }
        }
    }, NativeSettingsPage {
        pageId: "gui-fonts"
        title: qsTr("GUI fonts")
        iconName: "file-type"
        content: Component { FontSettingsPage { hostWindow: root } }
    }, NativeSettingsPage {
        pageId: "gallery"
        title: qsTr("Gallery & cache")
        iconName: "images"
        content: Component { GallerySettingsPage { hostWindow: root; settings: qtGallery.settings; quickViewPreferences: qtGallery.quickViewPreferences !== undefined ? qtGallery.quickViewPreferences : null; videoPlaybackAvailable: qtGallery.videoPlaybackAvailable === true } }
    }, NativeSettingsPage {
        pageId: "terminal-colors"
        title: qsTr("Terminal colors")
        iconName: "square-terminal"
        content: Component { TerminalColorsPage { hostWindow: root } }
    }]

    Connections {
        target: root
        function onScreenChanged() { if (qtGallery.settings) qtGallery.settings.updateDisplay(root) }
        function onVisibleChanged() { if (root.visible && qtGallery.settings) qtGallery.settings.updateDisplay(root) }
    }

    ThemeEditor {
        id: themeColorConfigurator
        hostWindow: root
        themePersistence: typeof qtTheme !== "undefined" ? qtTheme : null
        transientParent: root
    }

    ShellSurfaceHost {
        id: shellSurfaces
        anchors.fill: parent
        z: 10
        visible: !root.needsFallbackGrid()
        hostWindow: root
        nativeWindowAgent: root.nativeWindowAgent
        nativeWindowAgentReady: root.windowAgentReady
        focusTarget: grid
        shellController: qtShell
        galleryController: qtGallery
        themeEditor: themeColorConfigurator
        galleryTheme: root.galleryThemePalette
        galleryMetrics: root.galleryPresentationMetrics
        usesQwk: f4UsesQwk
    }
}
