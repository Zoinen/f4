pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import ZoinGallery 1.0 as ZG

Item {
    id: pair

    required property ApplicationWindow hostWindow
    required property Item panelsSurface
    required property Item menuBar
    required property Item focusTarget
    required property var galleryController
    required property ZG.GalleryThemePalette galleryTheme
    required property ZG.GalleryPresentationMetrics galleryMetrics
    readonly property bool panelMenusVisible: leftPanel.panelMenuVisible
                                              || rightPanel.panelMenuVisible

    property var pendingSplitUpdate: null
    function flushSplitUpdate() {
        splitUpdateTimer.stop()
        if (!pendingSplitUpdate)
            return
        const update = pendingSplitUpdate
        pendingSplitUpdate = null
        hostWindow.action(update, true)
    }
    function publishSplitRatio(ratio) {
        hostWindow.panelSplitRatio = ratio
        pendingSplitUpdate = {
            action: "panel.setSplit",
            target: String(hostWindow.shellFrame().id || ""),
            ratioMillionths: Math.round(ratio * 1000000)
        }
        if (!splitUpdateTimer.running)
            splitUpdateTimer.start()
    }
    Timer {
        id: splitUpdateTimer
        interval: 16
        onTriggered: pair.flushSplitUpdate()
    }

    property bool leftInfoCreated: false
    property bool rightInfoCreated: false
    property bool leftQuickViewCreated: false
    property bool rightQuickViewCreated: false

    function retainOptionalPanels() {
        if (panelsSurface.infoPanelForSide(0) !== null)
            leftInfoCreated = true
        if (panelsSurface.infoPanelForSide(1) !== null)
            rightInfoCreated = true
        if (panelsSurface.quickViewForSide(0) !== null)
            leftQuickViewCreated = true
        if (panelsSurface.quickViewForSide(1) !== null)
            rightQuickViewCreated = true
    }

    Component.onCompleted: retainOptionalPanels()

    Connections {
        target: pair.hostWindow.sceneStoreApi
        function onQuickViewDockChanged() { pair.retainOptionalPanels() }
    }

    Connections {
        target: pair.panelsSurface

        function onFrameChanged() {
            pair.retainOptionalPanels()
        }
    }

    FilePanelView {
        id: leftPanel
        hostWindow: pair.hostWindow
        galleryController: pair.galleryController
        focusTarget: pair.focusTarget
        menuBar: pair.menuBar
        galleryTheme: pair.galleryTheme
        galleryMetrics: pair.galleryMetrics
        panel: pair.panelsSurface.panelForSide(0)
        panelMenusVisible: pair.panelMenusVisible
        layoutState: pair.hostWindow.leftPanelLayoutStateOverride
        visible: pair.hostWindow.panelSideVisible(0)
                 && !pair.panelsSurface.altPanelForSide(0)
    }

    FilePanelView {
        id: rightPanel
        hostWindow: pair.hostWindow
        galleryController: pair.galleryController
        focusTarget: pair.focusTarget
        menuBar: pair.menuBar
        galleryTheme: pair.galleryTheme
        galleryMetrics: pair.galleryMetrics
        panel: pair.panelsSurface.panelForSide(1)
        panelMenusVisible: pair.panelMenusVisible
        layoutState: pair.hostWindow.rightPanelLayoutStateOverride
        visible: pair.hostWindow.panelSideVisible(1)
                 && !pair.panelsSurface.altPanelForSide(1)
    }

    Loader {
        active: pair.leftInfoCreated
        sourceComponent: Component {
            InfoPanelView {
                hostWindow: pair.hostWindow
                menuBar: pair.menuBar
                panel: pair.panelsSurface.infoPanelForSide(0)
                       || ({ "side": 0 })
                visible: pair.hostWindow.panelSideVisible(0)
                         && pair.panelsSurface.infoPanelForSide(0) !== null
            }
        }
    }

    Loader {
        active: pair.rightInfoCreated
        sourceComponent: Component {
            InfoPanelView {
                hostWindow: pair.hostWindow
                menuBar: pair.menuBar
                panel: pair.panelsSurface.infoPanelForSide(1)
                       || ({ "side": 1 })
                visible: pair.hostWindow.panelSideVisible(1)
                         && pair.panelsSurface.infoPanelForSide(1) !== null
            }
        }
    }

    Repeater {
        model: 2
        delegate: Loader {
            id: treeLoader
            required property int index
            readonly property var tree: pair.hostWindow.sceneStoreApi.treePanelForSide(index)
            active: tree !== null && pair.hostWindow.panelSideVisible(index)
            sourceComponent: TreePanelView {
                hostWindow: pair.hostWindow
                panel: treeLoader.tree || ({})
            }
        }
    }

    function quickViewKey(event) {
        return (leftPreview.item && leftPreview.item.handleKey(event))
            || (rightPreview.item && rightPreview.item.handleKey(event))
    }

    // Keep native Quick View hosts alive with the persistent panel pair.
    Loader {
        id: leftPreview
        active: pair.leftQuickViewCreated
        sourceComponent: Component {
            QuickViewPanelView {
                keyTarget: pair.focusTarget
                hostWindow: pair.hostWindow
                menuBar: pair.menuBar
                galleryController: pair.galleryController
                quickView: pair.panelsSurface.quickViewForSide(0)
                           || ({ "side": 0 })
                visible: pair.hostWindow.panelSideVisible(0)
                         && pair.panelsSurface.quickViewForSide(0) !== null
            }
        }
    }

    Loader {
        id: rightPreview
        active: pair.rightQuickViewCreated
        sourceComponent: Component {
            QuickViewPanelView {
                keyTarget: pair.focusTarget
                hostWindow: pair.hostWindow
                menuBar: pair.menuBar
                galleryController: pair.galleryController
                quickView: pair.panelsSurface.quickViewForSide(1)
                           || ({ "side": 1 })
                visible: pair.hostWindow.panelSideVisible(1)
                         && pair.panelsSurface.quickViewForSide(1) !== null
            }
        }
    }

    // Keep these hit areas above the divider, including while their visuals
    // are hidden. They occupy only the existing inset after the View button.
    property int expandButtonHoverMask: 0
    readonly property bool expandButtonsHovered: expandButtonHoverMask !== 0

    Repeater {
        id: expandButtons
        parent: pair.panelsSurface.panelChromeLayer
        model: 2
        delegate: ToolButton {
            id: expandButton
            opacity: pair.hostWindow.normalSurfaceOpacity
            required property int index
            objectName: "panelExpandButton-" + index
            readonly property bool expanded: pair.hostWindow.widePanelSide() === index
            readonly property bool revealed: !pair.panelsSurface.splitterDragging
                && (hovered || pair.expandButtonsHovered || pair.panelsSurface.splitterHovered)
            readonly property string iconName: (index === 0) !== expanded
                ? "arrow-right-from-line" : "arrow-left-from-line"
            x: pair.hostWindow.nativePanelX(index)
               + (index === 0 ? pair.hostWindow.nativePanelWidth(index) - width : 0)
            y: pair.hostWindow.snapPx(pair.hostWindow.menuBarHeight
               + (pair.hostWindow.panelPathRowHeight - height) / 2)
            width: pair.hostWindow.snapPx(pair.hostWindow.panelTextInset)
            height: Math.min(pair.hostWindow.panelPathRowHeight - 4, 28)
            z: 62
            padding: 0
            hoverEnabled: true
            onHoveredChanged: {
                if (hovered)
                    pair.expandButtonHoverMask |= (1 << index)
                else
                    pair.expandButtonHoverMask &= ~(1 << index)
            }
            focusPolicy: Qt.NoFocus
            visible: pair.hostWindow.panelPathBarsVisible
                     && !pair.panelsSurface.splitterDragging
                     && pair.hostWindow.panelSideVisible(index)
                     && !pair.panelsSurface.altPanelForSide(index)
                     && pair.panelsSurface.hasPanelForSide(index)
            enabled: pair.hostWindow.nativeTwoPanelSurfaceActive
            Accessible.name: expanded ? qsTr("Restore split panels")
                                     : qsTr("Expand panel to full size")
            contentItem: Item {
                HostPixelAlignedImage {
                    hostWindow: pair.hostWindow
                    objectName: "panelExpandIcon-" + expandButton.index
                    width: pair.hostWindow.snapPx(12)
                    height: width
                    x: pair.hostWindow.snapPx((parent.width - width) / 2)
                    y: pair.hostWindow.snapPx((parent.height - height) / 2)
                    visible: expandButton.revealed
                    source: pair.hostWindow.lucideIconSource(
                                expandButton.iconName,
                                12, pair.hostWindow.galleryPathTextColor)
                }
            }
            background: Rectangle {
                objectName: "panelExpandBackground-" + expandButton.index
                radius: 5
                visible: expandButton.revealed
                color: expandButton.down ? pair.hostWindow.controlPressedBg
                     : expandButton.hovered ? pair.hostWindow.controlHoverBg
                                            : "transparent"
            }
            F4ToolTip {
                id: expandTip
                hostWindow: pair.hostWindow
                objectName: "panelExpandToolTip-" + expandButton.index
                visible: expandButton.hovered
                text: expandButton.Accessible.name
                mainTextObjectName: "panelExpandToolTipText-" + expandButton.index
            }
            onClicked: pair.hostWindow.action({
                action: "panel.setWide", side: index, enabled: !expanded
            }, true)
        }
    }

    Rectangle {
        id: splitPercentageChip
        objectName: "panelSplitPercentageChip"
        parent: pair.panelsSurface.panelChromeLayer
        visible: pair.panelsSurface.splitterDragging
        readonly property real leftPercent: pair.hostWindow.width > 0
            ? pair.hostWindow.nativePanelWidth(0) / pair.hostWindow.width * 100 : 50
        readonly property real alignmentRevision:
            x + y + width + height + pair.hostWindow.width + pair.hostWindow.height + pair.hostWindow.dpr
        x: pair.hostWindow.snapPx(pair.hostWindow.nativePanelX(1) - width / 2)
        y: pair.hostWindow.snapPx(pair.hostWindow.menuBarHeight
            + (pair.hostWindow.panelPathRowHeight - height) / 2)
        width: pair.hostWindow.snapPx(splitPercentageText.implicitWidth)
            + pair.hostWindow.snapPx(20)
        height: pair.hostWindow.snapPx(28)
        radius: pair.hostWindow.snapPx(6)
        color: pair.hostWindow.controlBg
        border.color: pair.hostWindow.separatorActiveColor
        border.width: pair.hostWindow.separatorWidth
        z: 63
        transform: Translate {
            x: pair.hostWindow.dialogPixelOffsetX(splitPercentageChip, pair.hostWindow.contentItem)
                + splitPercentageChip.alignmentRevision * 0
            y: pair.hostWindow.dialogPixelOffsetY(splitPercentageChip, pair.hostWindow.contentItem)
                + splitPercentageChip.alignmentRevision * 0
        }
        Text {
            id: splitPercentageText
            objectName: "panelSplitPercentageText"
            text: qsTr("%1%").arg(splitPercentageChip.leftPercent.toFixed(2))
            color: pair.hostWindow.chromeText
            font.family: pair.hostWindow.uiFontFamily
            font.pixelSize: pair.hostWindow.semanticTextFontPixelSize
            renderType: pair.hostWindow.fontRenderType
            width: pair.hostWindow.snapPx(implicitWidth)
            height: pair.hostWindow.snapPx(implicitHeight)
            x: pair.hostWindow.snapPx((parent.width - width) / 2)
            y: pair.hostWindow.snapPx((parent.height - height) / 2)
            transform: Translate {
                x: pair.hostWindow.dialogPixelOffsetX(splitPercentageText, pair.hostWindow.contentItem)
                    + splitPercentageChip.alignmentRevision * 0
                y: pair.hostWindow.dialogPixelOffsetY(splitPercentageText, pair.hostWindow.contentItem)
                    + splitPercentageChip.alignmentRevision * 0
            }
        }
    }
}
