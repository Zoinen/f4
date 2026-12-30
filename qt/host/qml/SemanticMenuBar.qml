pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls


Rectangle {
    id: menuBarRoot
    property point pointerSelectionPosition: hostWindow.focusTarget.pointerScreenPosition()
    required property ApplicationWindow hostWindow
    required property Item semanticLayer
    required property QtObject nativeWindowAgent
    required property bool nativeWindowAgentReady
    required property bool usesQwk
    property var menu: ({})
    property int pointerHoverIndex: -1
    // itemWindowX() reads delegate geometry through JavaScript.  QML cannot
    // infer dependencies on the delegate's dynamically-created x/width from
    // that call, so publish one explicit revision whenever the Row settles.
    // This keeps a popup opened during the same turn aligned on its first
    // rendered frame instead of waiting for the next keyboard event.
    property int layoutRevision: 0
    readonly property int effectiveSelected:
        hostWindow.menuBarPreviewIndex >= 0
        ? hostWindow.menuBarPreviewIndex : Number(menu.selected || 0)
    property color overlayColor: "transparent"
    color: "transparent"
    visible: menu.items !== undefined

    function registerNativeHitTargets() {
        if (!usesQwk || !nativeWindowAgentReady)
            return
        for (var i = 0; i < menuItemRepeater.count; ++i) {
            var item = menuItemRepeater.itemAt(i)
            if (item)
                item.registerNativeHitTarget()
        }
    }

    onNativeWindowAgentReadyChanged: registerNativeHitTargets()

    Timer {
        id: menuBarHoverSyncTimer
        interval: 12
        onTriggered: {
            var preview = hostWindow.menuBarPreviewIndex
            if (menu.active !== true || preview < 0
                    || Number(menu.selected || 0) === preview)
                return
            // The preview has already been painted locally. Synchronize
            // Go on the next event-loop turn so IPC and scene generation
            // never delay the menu-bar hover frame.
            hostWindow.action({
                "action": "menuBar.activate",
                "index": preview
            }, true)
        }
    }

    onMenuChanged: {
        if (menu.active !== true) {
            menuBarHoverSyncTimer.stop()
            hostWindow.menuBarPreviewIndex = -1
            hostWindow.menuBarOpenedByPointer = false
            hostWindow.menuBarPointerHasSelectedItem = false
            hostWindow.clearMenuPointerSelection()
            return
        }

        var selected = Number(menu.selected || 0)
        if (hostWindow.menuBarPreviewIndex === selected) {
            // Go acknowledged the exact item already shown locally. Drop
            // the preview without changing a pixel so later Left/Right
            // scenes can become authoritative.
            menuBarHoverSyncTimer.stop()
            hostWindow.menuBarPreviewIndex = -1
        }
        if (hostWindow.menuPointerMenuIndex >= 0
                && hostWindow.menuPointerMenuIndex !== selected
                && hostWindow.menuPointerMenuIndex
                   !== hostWindow.menuBarPreviewIndex)
            hostWindow.clearMenuPointerSelection()
    }

    function activateItem(item, hoverOnly) {
        if (!item || item.disabled === true)
            return true
        if (hoverOnly) {
            if (menu.active === true
                    && item.index !== effectiveSelected) {
                // Paint first; the short single-shot lets QML process the
                // local state and coalesces rapid passes over adjacent
                // top-level items before notifying Go.
                hostWindow.clearMenuPointerSelection()
                hostWindow.menuBarPointerHasSelectedItem = false
                hostWindow.menuBarPreviewIndex = item.index
                menuBarHoverSyncTimer.restart()
            }
        } else {
            menuBarHoverSyncTimer.stop()
            var closing = menu.active === true
                          && item.index === effectiveSelected
            // A closing popup is still visible until Go acknowledges this
            // request. Preserve its hovered row (including no selection).
            if (!closing) {
                hostWindow.clearMenuPointerSelection()
                hostWindow.menuBarOpenedByPointer = true
                hostWindow.menuBarPointerHasSelectedItem = false
                hostWindow.menuBarPreviewIndex = item.index
            }
            hostWindow.action({
                "action": "menuBar.toggle",
                "index": item.index
            }, true)
        }
        return true
    }

    function activateAt(localX, hoverOnly) {
        for (var i = 0; i < menuItemRepeater.count; ++i) {
            var visualItem = menuItemRepeater.itemAt(i)
            if (!visualItem)
                continue
            var x1 = visualItem.mapToItem(menuBarRoot, 0, 0).x
            var x2 = x1 + visualItem.width
            if (localX >= x1 && localX < x2) {
                pointerHoverIndex = visualItem.menuIndex
                return activateItem(visualItem.menuData, hoverOnly)
            }
        }
        pointerHoverIndex = -1
        return false
    }

    function itemWindowX(menuIndex) {
        const layoutRevision = menuBarRoot.layoutRevision
        for (var i = 0; i < menuItemRepeater.count; ++i) {
            var visualItem = menuItemRepeater.itemAt(i)
            if (visualItem
                    && Number(visualItem.menuIndex) === Number(menuIndex))
                return visualItem.mapToItem(semanticLayer, 0, 0).x
                        + layoutRevision * 0
        }
        var fallbackItem = hostWindow.menuBarItem(menuIndex)
        return mapToItem(semanticLayer,
                         fallbackItem ? hostWindow.pxX(fallbackItem.x) : 0,
                         0).x + layoutRevision * 0
    }

    function windowBottom() {
        return mapToItem(semanticLayer, 0, height).y
    }

    Rectangle {
        objectName: "semanticMenuBarOverlay"
        anchors.fill: parent
        color: menuBarRoot.overlayColor
    }

    Row {
        id: menuItemsRow
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        spacing: hostWindow.snapPx(2)

        Repeater {
            id: menuItemRepeater
            // The inactive bar is hidden. Its panel and terminal variants
            // can alternate without constructing menu delegates.
            model: menu.active === true ? (menu.items || []) : []
            delegate: Item {
                id: menuItemHitTarget
                required property var modelData
                readonly property var menuData: modelData
                readonly property int menuIndex: Number(modelData.index)
                objectName: "semanticMenuBarItem-" + menuIndex
                height: parent.height
                width: hostWindow.snapPx(label.implicitWidth
                       + hostWindow.menuItemHorizontalPadding * 2)

                onXChanged: menuBarRoot.layoutRevision += 1
                onWidthChanged: menuBarRoot.layoutRevision += 1

                function registerNativeHitTarget() {
                    if (menuItemHitTarget.nativeHitTargetRegistered
                            || !menuBarRoot.usesQwk
                            || !menuBarRoot.nativeWindowAgentReady)
                        return
                    menuBarRoot.nativeWindowAgent.setHitTestVisible(
                                menuItemHitTarget)
                    menuItemHitTarget.nativeHitTargetRegistered = true
                }

                property bool nativeHitTargetRegistered: false

                Component.onCompleted: registerNativeHitTarget()

                Rectangle {
                    objectName: "semanticMenuBarHighlight-" + menuItemHitTarget.menuIndex
                    anchors.fill: parent
                    anchors.leftMargin: hostWindow.snapPx(2)
                    anchors.rightMargin: hostWindow.snapPx(2)
                    anchors.topMargin: hostWindow.snapPx(3)
                    anchors.bottomMargin: hostWindow.snapPx(3)
                    radius: 5
                    color: modelData.index
                           === menuBarRoot.effectiveSelected
                           && menu.active
                           ? hostWindow.selectedBg
                           : modelData.index
                             === menuBarRoot.pointerHoverIndex
                             ? hostWindow.panelSelectionBg : "transparent"
                }

                SemanticMenuPanelMarker {
                    id: panelMarker
                    objectName: "semanticMenuBarPanelMarker-" + menuItemHitTarget.menuIndex
                    hostWindow: menuBarRoot.hostWindow
                    categoryId: modelData.id || ""
                    x: hostWindow.snapPx(6)
                }

                Text {
                    id: label
                    objectName: "semanticMenuBarLabel-" + menuItemHitTarget.menuIndex
                    width: hostWindow.capacityPx(implicitWidth)
                    height: hostWindow.capacityPx(implicitHeight)
                    x: hostWindow.centerPx(menuItemHitTarget.width, width)
                    y: hostWindow.centerPx(menuItemHitTarget.height, height)
                    font.pixelSize: hostWindow.semanticTextFontPixelSize
                    font.bold: panelMarker.current
                    renderType: hostWindow.fontRenderType
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(label, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(label, hostWindow.contentItem)
                    }
                    text: hostWindow.mnemonicText(modelData.text,
                                            modelData.hotkey)
                    textFormat: Text.StyledText
                    color: modelData.disabled ? hostWindow.mutedText : hostWindow.chromeText
                }
            }
        }
    }

    MouseArea {
        id: menuBarPointerArea
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        preventStealing: true
        onPressed: (mouse) => {
            if (!parent.activateAt(mouse.x, false) && menu.active === true) {
                menuBarHoverSyncTimer.stop()
                hostWindow.action({action: "menuBar.close"}, true)
            }
        }
        onPositionChanged: (mouse) => {
            if (!hostWindow.pointerSelectionMoved(menuBarRoot, menuBarPointerArea, mouse.x, mouse.y))
                return
            if (mouse.y >= 0 && mouse.y < height)
                parent.activateAt(mouse.x, true)
            if (pressed) {
                const point = mapToItem(hostWindow.contentItem, mouse.x, mouse.y)
                hostWindow.overlayHost.routeMenuBarPointer(point.x, point.y, false)
            }
        }
        onReleased: (mouse) => {
            const point = mapToItem(hostWindow.contentItem, mouse.x, mouse.y)
            hostWindow.overlayHost.routeMenuBarPointer(point.x, point.y, true)
        }
        onCanceled: hostWindow.overlayHost.routeMenuBarPointer(-1, -1, true)
        onExited: parent.pointerHoverIndex = -1
    }
}
