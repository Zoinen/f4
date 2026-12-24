pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Item {
    id: controller

    required property ApplicationWindow hostWindow
    required property Item focusTarget
    required property var sceneStore
    required property var shellController
    required property var galleryController

    property var overlayHost: null
    property var galleryViewerLayer: null
    property var operationsQueueLayer: null

    property var leftGalleryPanelHost: null
    property var rightGalleryPanelHost: null

    property int pointerPanelActivationOverride: -1
    property int pointerPanelActivationTimeoutMs: 6000

    property int menuBarPreviewIndex: -1
    property int menuPointerMenuIndex: -1
    property int menuPointerItemIndex: -1
    property int menuPointerSentItemIndex: -1
    property string menuPointerFrameId: ""
    property bool menuBarOpenedByPointer: false
    property bool menuBarPointerHasSelectedItem: false

    property string autocompleteMenuId: ""
    property string autocompleteQuery: ""
    property string autocompleteItemsSignature: ""
    property int autocompleteSelectedIndex: -1
    property var commandPreviewText: null
    property bool syncingAutocomplete: false
    onAutocompleteSelectedIndexChanged: {
        if (!syncingAutocomplete && autocompleteSelectedIndex >= 0)
            submitAutocompleteAction("command.preview")
    }

    visible: false
    width: 0
    height: 0

    function cleanText(value) {
        return value === undefined || value === null ? "" : String(value)
    }

    function action(intent, preserveFocus) {
        shellController.sendUiAction(intent)
        if (preserveFocus !== true)
            focusTarget.forceActiveFocus()
    }

    function activeAutocompleteFrame() {
        const menus = sceneStore.overlayState.commandMenus || []
        for (let index = menus.length - 1; index >= 0; --index) {
            if (menus[index].role === "autocomplete")
                return menus[index]
        }
        return null
    }

    function autocompleteSignature(frame) {
        const items = frame && frame.items ? frame.items : []
        const parts = []
        for (let index = 0; index < items.length; ++index)
            parts.push(cleanText(items[index].text))
        return parts.join("\u001f")
    }

    function syncAutocompleteSelection() {
        const frame = activeAutocompleteFrame()
        if (!frame) {
            commandPreviewText = null
            autocompleteMenuId = ""
            autocompleteQuery = ""
            autocompleteItemsSignature = ""
            autocompleteSelectedIndex = -1
            return
        }
        const id = cleanText(frame.id)
        const query = cleanText(frame.query)
        const signature = autocompleteSignature(frame)
        if (id !== autocompleteMenuId || query !== autocompleteQuery
                || signature !== autocompleteItemsSignature) {
            commandPreviewText = null
            autocompleteMenuId = id
            autocompleteQuery = query
            autocompleteItemsSignature = signature
            syncingAutocomplete = true
            autocompleteSelectedIndex = Number(frame.selected ?? -1)
            syncingAutocomplete = false
        } else if (autocompleteSelectedIndex >= (frame.items || []).length) {
            commandPreviewText = null
            autocompleteSelectedIndex = -1
        }
    }

    function navigateAutocomplete(delta) {
        const frame = activeAutocompleteFrame()
        const count = frame && frame.items ? frame.items.length : 0
        if (count < 1)
            return
        const step = delta < 0 ? -1 : 1
        let next = autocompleteSelectedIndex < 0 ? (step < 0 ? count - 1 : 0)
                  : (autocompleteSelectedIndex + step + count) % count
        // Only the first blank row restores the query. Later blank rows
        // separate groups and have no completion to commit in the editor.
        while (next > 0 && !frame.items[next].text)
            next = (next + step + count) % count
        autocompleteSelectedIndex = next
    }

    function autocompleteSelectedText() {
        const frame = activeAutocompleteFrame()
        const items = frame && frame.items ? frame.items : []
        const index = autocompleteSelectedIndex
        return index >= 0 && index < items.length
                ? cleanText(items[index].rawText ?? items[index].text) : ""
    }

    function submitAutocomplete() {
        submitAutocompleteAction("command.submit")
    }

    function completeAutocomplete() {
        submitAutocompleteAction("command.complete")
    }

    function submitAutocompleteAction(actionName) {
        const frame = activeAutocompleteFrame()
        if (!frame)
            return
        const shell = sceneStore.shellFrame()
        if (hostWindow.dropdownAnchorForId(frame.ownerId)) {
            action({target: frame.id,
                    action: actionName === "command.preview" ? "autocomplete.select" : "autocomplete.accept",
                    index: autocompleteSelectedIndex,
                    submit: actionName === "command.submit" && autocompleteSelectedIndex < 0}, true)
            return
        }
        const intent = {
            "target": cleanText(shell.id) !== "" ? shell.id : frame.id,
            "action": actionName
        }
        if (actionName === "command.preview") {
            // Show the local choice while Go processes this and any earlier
            // key repeats. A new query invalidates the entire preview.
            if (commandPreviewText !== null || sceneStore.commandLineFrame().text === autocompleteQuery)
                commandPreviewText = autocompleteSelectedText()
            intent.menuId = frame.id
            intent.query = autocompleteQuery
            intent.index = autocompleteSelectedIndex
        } else if (autocompleteSelectedIndex >= 0) {
            intent.text = autocompleteSelectedText()
        }
        action(intent, true)
    }

    function clearMenuPointerSelection() {
        menuPointerSyncTimer.stop()
        menuPointerMenuIndex = -1
        menuPointerItemIndex = -1
        menuPointerSentItemIndex = -1
        menuPointerFrameId = ""
    }

    function menuBarItem(index) {
        const items = sceneStore.menuBarModel.items || []
        for (let itemIndex = 0; itemIndex < items.length; ++itemIndex) {
            if (Number(items[itemIndex].index) === Number(index))
                return items[itemIndex]
        }
        return null
    }

    function setGalleryPanelHost(side, panelHost) {
        if (Number(side) === 0)
            leftGalleryPanelHost = panelHost
        else if (Number(side) === 1)
            rightGalleryPanelHost = panelHost
    }

    function clearGalleryPanelHost(side, panelHost) {
        if (Number(side) === 0 && leftGalleryPanelHost === panelHost)
            leftGalleryPanelHost = null
        else if (Number(side) === 1 && rightGalleryPanelHost === panelHost)
            rightGalleryPanelHost = null
    }

    function galleryPanelHost(side) {
        if (Number(side) === 0)
            return leftGalleryPanelHost
        if (Number(side) === 1)
            return rightGalleryPanelHost
        return null
    }

    function activeOperationsQueueView() {
        if (!hostWindow.queueDropdownOpen
                || sceneStore.hasBlockingOverlay())
            return null
        return operationsQueueLayer ? operationsQueueLayer.item : null
    }

    function navigateOperationsQueue(command) {
        const view = activeOperationsQueueView()
        return view ? view.navigate(command) : false
    }

    function activateOperationsQueueSelection() {
        const view = activeOperationsQueueView()
        return view ? view.activateSelection() : false
    }

    function operationsQueueShortcutCanActivate() {
        const view = activeOperationsQueueView()
        return view !== null && !view.controlOwnsActivation()
    }

    function menuOverlayForId(menuId) {
        return overlayHost ? overlayHost.menuOverlayForId(menuId) : null
    }

    function createDialogOverlay(frame) {
        return overlayHost ? overlayHost.createDialogOverlay(frame) : null
    }

    function scheduleMenuPointerSync() {
        menuPointerSyncTimer.restart()
    }

    function activePanelHasGalleryHost() {
        if (!galleryController.available)
            return false
        const shell = sceneStore.shellFrame()
        const panels = shell && shell.panels ? shell.panels : []
        const activeSide = effectiveActivePanelSide()
        for (let index = 0; index < panels.length; ++index) {
            const side = Number(panels[index].side)
            if (side === activeSide && hostWindow.panelSideVisible(side)
                    && !sceneStore.panelSideCovered(side)) {
                return galleryPanelHost(side) !== null
            }
        }
        return false
    }

    function effectiveActivePanelSide() {
        if (pointerPanelActivationOverride === 0
                || pointerPanelActivationOverride === 1)
            return pointerPanelActivationOverride
        if (sceneStore.panelActivationOverride === 0
                || sceneStore.panelActivationOverride === 1)
            return sceneStore.panelActivationOverride
        const typedShell = sceneStore.typedShellState
        if (typedShell) {
            const typedSide = Number(typedShell.activePanel)
            if (typedSide === 0 || typedSide === 1)
                return typedSide
        }
        const shell = sceneStore.shellFrame()
        const shellSide = Number(shell && shell.activePanel)
        if (shellSide === 0 || shellSide === 1)
            return shellSide
        const panels = shell && shell.panels ? shell.panels : []
        for (let index = 0; index < panels.length; ++index) {
            if (panels[index].active === true)
                return Number(panels[index].side)
        }
        return -1
    }

    function panelIsEffectivelyActive(panel) {
        const activeSide = effectiveActivePanelSide()
        return activeSide >= 0
                ? Number(panel && panel.side) === activeSide
                : Boolean(panel && panel.active === true)
    }

    function beginPointerPanelActivation(side) {
        const normalized = Number(side)
        if (normalized !== 0 && normalized !== 1)
            return
        pointerPanelActivationOverride = normalized
        pointerPanelActivationTimer.restart()
    }

    function finishPointerPanelActivation() {
        pointerPanelActivationOverride = -1
        pointerPanelActivationTimer.stop()
    }

    function galleryInputRoutingActive() {
        if (sceneStore.hasBlockingOverlay() || sceneStore.needsFallbackGrid()
                || sceneStore.hasDocumentSurface()
                || sceneStore.hasOperationsQueueSurface())
            return false
        if (galleryController.viewerVisible)
            return false
        return activePanelHasGalleryHost()
    }

    function galleryViewerOwnsKeyboard() {
        return (galleryController.viewerVisible || (galleryController.quickView && galleryController.quickView.active === true && galleryController.viewerMounted))
                && !sceneStore.hasBlockingOverlay()
                && !sceneStore.needsFallbackGrid()
                && !sceneStore.hasDocumentSurface()
                && !sceneStore.hasOperationsQueueSurface()
    }

    function nativeControlRetainsFocus(inDialog = false) {
        let item = hostWindow.activeFocusItem
        if (!item || !item.visible || !item.enabled)
            return false
        while (item && item !== hostWindow.contentItem) {
            if (inDialog ? item.retainsFocusOnDialogRefresh === true : item.retainsFocusOnShellRefresh === true)
                return true
            item = item.parent
        }
        return false
    }

    function restoreSurfaceFocus() {
        // Deferred panel/shell updates must not take focus from a native queue
        // popup. Go-owned dialogs still need their normal focus hand-off.
        if (hostWindow.queueDropdownOpen && !sceneStore.hasBlockingOverlay())
            return
        if (sceneStore.hasBlockingOverlay() || sceneStore.needsFallbackGrid()) {
            if (!nativeControlRetainsFocus(true))
                focusTarget.forceActiveFocus()
            return
        }
        // Activation and background panel updates can arrive after a click
        // has focused a chrome control. Preserve that focus until the control
        // releases it or a blocking surface takes keyboard ownership.
        if (nativeControlRetainsFocus())
            return
        if (sceneStore.hasDocumentSurface() || sceneStore.hasOperationsQueueSurface()) {
            focusTarget.forceActiveFocus()
            return
        }
        if (galleryViewerOwnsKeyboard()) {
            const viewerLoader = galleryViewerLayer
                    ? galleryViewerLayer.item : null
            if (viewerLoader && viewerLoader.item)
                viewerLoader.item.forceActiveFocus()
            return
        }

        const shell = sceneStore.shellFrame()
        const panels = shell && shell.panels ? shell.panels : []
        const activeSide = effectiveActivePanelSide()
        for (let index = 0; index < panels.length; ++index) {
            const side = Number(panels[index].side)
            if (side !== activeSide)
                continue
            if (!hostWindow.panelSideVisible(side)
                    || sceneStore.panelSideCovered(side)) {
                focusTarget.forceActiveFocus()
                return
            }
            const panelHost = galleryPanelHost(side)
            if (panelHost) {
                panelHost.forceActiveFocus()
                return
            }
        }
        focusTarget.forceActiveFocus()
    }

    Timer {
        id: menuPointerSyncTimer
        interval: 90
        onTriggered: {
            if (controller.menuPointerMenuIndex < 0
                    || controller.menuPointerItemIndex < 0
                    || controller.menuPointerSentItemIndex
                       === controller.menuPointerItemIndex)
                return
            controller.menuPointerSentItemIndex = controller.menuPointerItemIndex
            controller.action({
                "action": "menuBar.itemSelect",
                "target": controller.menuPointerFrameId,
                "menuIndex": controller.menuPointerMenuIndex,
                "index": controller.menuPointerItemIndex
            }, true)
        }
    }

    Timer {
        id: pointerPanelActivationTimer
        interval: Math.max(1, controller.pointerPanelActivationTimeoutMs)
        repeat: false
        onTriggered: controller.finishPointerPanelActivation()
    }

    Connections {
        target: controller.sceneStore

        function onSceneReset() {
            controller.finishPointerPanelActivation()
            controller.syncAutocompleteSelection()
            if (controller.galleryController.viewerVisible
                    && (controller.sceneStore.hasDocumentSurface()
                        || controller.sceneStore.needsFallbackGrid())) {
                controller.galleryController.closeViewer()
            }
            Qt.callLater(controller.restoreSurfaceFocus)
        }

        function onActivePanelAcknowledged(side) {
            controller.finishPointerPanelActivation()
            if (!controller.activePanelHasGalleryHost())
                Qt.callLater(controller.restoreSurfaceFocus)
        }

        function onStructuralSurfaceUpdated() {
            if (controller.galleryController.viewerVisible
                    && (controller.sceneStore.hasDocumentSurface()
                        || controller.sceneStore.needsFallbackGrid())) {
                controller.galleryController.closeViewer()
            }
            Qt.callLater(controller.restoreSurfaceFocus)
        }

        function onCommandMenusUpdated() {
            controller.syncAutocompleteSelection()
            controller.restoreSurfaceFocus()
        }
    }
}
