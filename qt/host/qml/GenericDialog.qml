pragma ComponentBehavior: Bound
// architecture-check: allow-file-lines - dialog chrome and its semantic/native content share one geometry and lifecycle boundary

import QtQuick
import F4QtHost 1.0
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import QtQuick.Controls.impl
import QtQuick.Layouts
import ZoinGallery 1.0 as ZG

Rectangle {
    id: dialogRoot
    required property ApplicationWindow hostWindow
    required property Item menuBar
    objectName: "semanticDialog-" + hostWindow.cleanText(frame.id)
    property var frame: ({})
    // Optional native content uses the same chrome, geometry and resize path as
    // semantic form controls. The content component owns only its body.
    property Component contentComponent: null
    readonly property bool customContent: contentComponent !== null
    readonly property bool isWarning: frame.isWarning === true
    property color accentColor: isWarning ? "#d47777" : hostWindow.dialogAccent
    readonly property DialogPalette dialogColors: DialogPalette {
        hostWindow: dialogRoot.hostWindow
        accent: dialogRoot.accentColor
    }
    property string backAction: hostWindow.cleanText(frame.backAction)
    property bool canGoBack: frame.canGoBack === true
    readonly property var paneSplit: frame.paneSplit || null
    readonly property real paneHeaderHeight: paneSplit ? hostWindow.snapPx(28) : 0
    readonly property real paneDividerX: environmentProfilesLayout
        ? environmentBody.x + environmentBody.splitX
        : hostWindow.snapPx(contentPadding + hostWindow.pxX(Number(paneSplit ? paneSplit.x : 0) - contentLeft))
    readonly property var keyHints: hostWindow.keyBarModel.popup ? [] : (frame.keyHints || [])
    readonly property bool settingsLayout: frame.layout === "settings"
    readonly property bool environmentProfilesLayout: frame.layout === "environmentProfiles"
    readonly property bool attributesLayout: frame.layout === "attributes"
    readonly property bool defaultBody: !settingsLayout && !environmentProfilesLayout && !attributesLayout && !customContent
    property bool nativeLayout: hostWindow.isAppScene()
    property bool userGeometrySet: false
    readonly property bool renameLayout: frame.layout === "visualRename"
    readonly property var renamePreview: renameLayout
        ? (frame.children || []).find(item => item.layoutRole === "rename-preview") : null
    readonly property real renameWidthDelta: renamePreview
        ? width - 2 * contentPadding - hostWindow.pxW(contentRight - contentLeft) : 0
    readonly property real renameHalfDelta: hostWindow.snapPx(renameWidthDelta / 2)
    readonly property var dialogViewport:
        (frame.children || []).find(item => item.layoutRole === "dialog-viewport")
    readonly property bool tableViewport: dialogViewport?.kind === "table"
    readonly property real tableRowHeight: hostWindow.snapPx(hostWindow.ch + 8)
    readonly property real minimumViewportHeight: tableViewport
        ? tableRowHeight * (dialogViewport.showHeader === false ? 1 : 2) : hostWindow.snapPx(36)
    readonly property var flexibleViewport: renamePreview || dialogViewport ||
        (frame.children || []).find(item => item.layoutRole === "report-viewport")
    readonly property real viewportHeightDelta: flexibleViewport
        ? Math.max(dialogBody.height - bodyContentHeight,
                   minimumViewportHeight - widgetHeight(flexibleViewport)) : 0
    property bool localMaximized: false
    readonly property bool maximized: renameLayout ? frame.zoomed === true : localMaximized
    property bool macWindowControls: Qt.platform.os === "osx"
    // A virtualized menu can supply its own body beneath the shared chrome.
    property bool externalBody: false
    property string closeAction: "dialog.close"
    signal localCloseRequested()
    property string geometryAction: "dialog.geometry"
    property real userX: 0
    property real userY: 0
    property real userWidth: 0
    property real userHeight: 0
    property rect restoredGeometry: Qt.rect(0, 0, 0, 0)
    property string restoredFrameId: ""
    property bool sizeEdited: false
    property bool geometryReady: false

    function dialogSizeKey() {
        return hostWindow.cleanText(frame.sizeKey || frame.title || "")
    }

    function restoreSize() {
        const identity = hostWindow.cleanText(frame.id)
        if (!identity || identity === restoredFrameId)
            return
        restoredFrameId = identity
        userGeometrySet = false
        localMaximized = false
        sizeEdited = false
        const size = typeof qtDialogGeometry === "undefined" ? ({}) : qtDialogGeometry.dialogSize(dialogSizeKey())
        const hasSavedSize = Number(size.w) > 0 && Number(size.h) > 0
        if (hasSavedSize) {
            // Keep the stored size, but center the actual clamped rectangle.
            // Moving or resizing it explicitly takes over both coordinates.
            userWidth = Number(size.w)
            userHeight = Number(size.h)
            userGeometrySet = true
            userX = Qt.binding(() => (hostWindow.width - width) / 2)
            userY = Qt.binding(() => (hostWindow.height - height) / 2)
        }
        const fileGroupEditor = frame.settingsSectionsOnly === true && identity.startsWith("id:filegroup-editor:")
        if (hasSavedSize || (fileGroupEditor && Number(frame.w) !== Math.round(width / hostWindow.cw)))
            Qt.callLater(commitGeometry)
    }
    // OverlayHost can bind the frame after the Loader has created its item.
    // Restore before the first paint in either order. Only the notification
    // back to the core needs to wait for the layout to settle.
    Component.onCompleted: {
        geometryReady = true
        restoreSize()
    }
    readonly property real contentLeft: {
        const items = (frame.children || []).filter(isContent)
        return items.length ? Math.min(...items.map(w => Number(w.x || 0))) : Number(frame.x || 0)
    }
    readonly property real contentRight: {
        const items = (frame.children || []).filter(isContent)
        return items.length ? Math.max(...items.map(w => Number(w.x || 0) + Math.max(1, Number(w.w || 1)))) : contentLeft
    }
    readonly property real contentPadding: hostWindow.snapPx(24)
    readonly property string bodyIconName: hostWindow.cleanText(frame.bodyIcon)
    readonly property var messageWidgets: {
        const items = (frame.children || []).filter(isContent)
        const controls = items.filter(item => item.kind !== "text")
        const end = controls.length ? Math.min(...controls.map(item => Number(item.y))) : Infinity
        return items.filter(item => item.kind === "text" && Number(item.y) < end)
    }
    readonly property bool messageIconEnabled: bodyIconName !== "" && messageWidgets.length > 0
    readonly property real bodyIconSize: hostWindow.snapPx(40)
    readonly property real bodyIconGap: hostWindow.snapPx(16)
    readonly property real messageTextWidth: Math.max(1, Math.min(
        Math.max(1, ...messageWidgets.map(presentationWidth)),
        width - 2 * contentPadding - bodyIconSize - bodyIconGap))
    readonly property real messageGroupX: contentPadding
    readonly property real messageTextX: messageGroupX + bodyIconSize + bodyIconGap
    function isIconMessage(widget) {
        return messageIconEnabled && messageWidgets.some(item => item.id === widget.id)
    }
    readonly property var rowEdges: calculateRowEdges()
    readonly property real bodyContentHeight: defaultBody ? calculateBodyContentHeight() : 0
    // A long result list can scroll from the initial size. The user can
    // expand the viewport by resizing the dialog.
    readonly property real preferredBodyHeight: tableViewport
        ? bodyContentHeight - Math.max(0, widgetHeight(dialogViewport) - 17 * tableRowHeight)
        : bodyContentHeight
    property real geometryLeft: 12
    readonly property real geometryTop: Math.max(hostWindow.menuTop, hostWindow.menuBarHeight + 8)
    property real geometryRight: hostWindow.width - 12
    readonly property real geometryBottom: hostWindow.height - hostWindow.keyBarHeight() - 12
    readonly property real availableWidth: Math.max(
                                               1, geometryRight - geometryLeft)
    readonly property real availableHeight: Math.max(
                                                1, geometryBottom - geometryTop)
    readonly property real minimumDialogWidth: Math.min(availableWidth,
        Math.max(renameLayout ? hostWindow.pxW(54) + 2 * contentPadding : 320,
                 environmentProfilesLayout ? environmentBody.minimumBodyWidth + 2 * contentPadding : 0,
                 attributesBody.item ? attributesBody.item.minimumBodyWidth + 2 * contentPadding : 0))
    property real minimumDialogHeight: Math.min(availableHeight,
        Math.max(flexibleViewport ? dialogHeader.height + contentPadding + bodyContentHeight
                 - widgetHeight(flexibleViewport) + minimumViewportHeight : 160, dialogHeader.height + contentPadding + paneHeaderHeight
                 + dialogKeyHints.height + (environmentProfilesLayout
                    ? environmentBody.minimumBodyHeight + contentPadding + hostWindow.snapPx(1) : hostWindow.snapPx(32))))
    property real preferredWidth: attributesLayout
        ? Math.min(availableWidth, Math.max(minimumDialogWidth, hostWindow.snapPx(536))) : customContent
        ? Math.min(availableWidth, Math.max(320, (customBody.item ? customBody.item.implicitWidth : 0) + 2 * contentPadding)) : settingsLayout
        ? Math.min(availableWidth, Math.max(640, availableWidth * 0.8)) : nativeLayout
        ? Math.min(availableWidth, Math.max(320, hostWindow.pxW(contentRight - contentLeft) + 2 * contentPadding
            + (messageIconEnabled ? bodyIconSize + bodyIconGap : 0)))
        : Math.min(availableWidth, hostWindow.pxW(frame.w))
    property real preferredHeight: attributesLayout
        ? Math.min(availableHeight, Math.max(minimumDialogHeight, attributesBody.y
            + (attributesBody.item ? attributesBody.item.implicitHeight : 0) + attributesBody.bottomInset + dialogKeyHints.height))
        : environmentProfilesLayout
        ? Math.min(availableHeight, Math.max(minimumDialogHeight, hostWindow.pxH(frame.h))) : customContent
        ? Math.min(availableHeight, Math.max(160, (customBody.item ? customBody.item.implicitHeight : 0) + dialogHeader.height + 2 * contentPadding + dialogKeyHints.height + paneHeaderHeight)) : settingsLayout
        ? Math.min(availableHeight, Math.max(400, availableHeight * 0.8)) : nativeLayout
        ? Math.min(availableHeight, Math.max(tableViewport ? minimumDialogHeight : 100,
            preferredBodyHeight + dialogHeader.height + contentPadding + dialogKeyHints.height + paneHeaderHeight))
        : Math.min(availableHeight, hostWindow.pxH(frame.h))

    SemanticDialogLayout {
        id: contentLayout
        hostWindow: dialogRoot.hostWindow
        widgets: dialogRoot.defaultBody ? frame.children || [] : []
        originX: dialogRoot.contentLeft
        originY: Number(frame.y || 0) + 1
        maximumWidth: Math.max(1, dialogRoot.width - 2 * dialogRoot.contentPadding)
        widthOverrides: {
            const result = ({})
            if (dialogRoot.messageIconEnabled)
                for (const widget of dialogRoot.messageWidgets)
                    result[widget.id] = dialogRoot.messageTextWidth
            return result
        }
    }

    function isContent(widget) { return contentLayout.isContent(widget) }
    function presentationWidth(widget) { return contentLayout.presentationWidth(widget) }
    function horizontalExpansionBefore(widget) { return contentLayout.horizontalExpansionBefore(widget) }
    function visualHeight(widget) { return contentLayout.visualHeight(widget) }

    function contentX(widget) {
        const items = (frame.children || []).filter(isContent)
        const row = items.filter(item => Number(item.y) === Number(widget.y))
        if (nativeLayout && widget.kind === "button" && row.every(item => item.kind === "button")) {
            const left = Math.min(...row.map(item => Number(item.x)))
            const right = Math.max(...row.map(item => Number(item.x) + Number(item.w)))
            return hostWindow.snapPx((width - hostWindow.pxW(right - left)) / 2
                + hostWindow.pxX(Number(widget.x) - left))
        }
        return contentPadding + hostWindow.pxX(Number(widget.x || 0) - contentLeft)
    }

    function clamped(value, minimum, maximum) {
        return Math.max(minimum, Math.min(maximum, value))
    }

    function chromePixelOffset(item, horizontal) {
        if (!item || !item.parent)
            return 0
        // Header glyphs and traffic lights: observe their small geometry chain directly
        // when traffic lights change the control strip's origin and spacing.
        let revision = dialogWindowButtons.placementRevision
        for (let ancestor = item; ancestor && ancestor !== dialogRoot; ancestor = ancestor.parent)
            revision += ancestor.x + ancestor.y + ancestor.width + ancestor.height
        const point = item.parent.mapToItem(hostWindow.contentItem, item.x, item.y)
        const value = horizontal ? point.x : point.y
        return hostWindow.snapPx(value) - value + revision * 0
    }

    function setUserGeometry(nextX, nextY, nextWidth, nextHeight) {
        localMaximized = false
        userGeometrySet = true
        userWidth = clamped(nextWidth, minimumDialogWidth, availableWidth)
        userHeight = clamped(nextHeight, minimumDialogHeight,
                             availableHeight)
        userX = clamped(nextX, geometryLeft,
                        Math.max(geometryLeft, geometryRight - userWidth))
        userY = clamped(nextY, geometryTop,
                        Math.max(geometryTop, geometryBottom - userHeight))
    }

    function moveTo(nextX, nextY) {
        if (maximized) {
            if (renameLayout) hostWindow.action({target: frame.id, action: "dialog.zoom", zoomed: false})
            const restore = restoredGeometry
            setUserGeometry(nextX, nextY,
                            restore.width > 0 ? restore.width : preferredWidth,
                            restore.height > 0 ? restore.height : preferredHeight)
            return
        }
        setUserGeometry(nextX, nextY, width, height)
    }

    function resizeFrom(edges, deltaX, deltaY, start) {
        if (maximized)
            return

        let left = start.x
        let top = start.y
        let right = start.x + start.width
        let bottom = start.y + start.height
        if ((edges & 1) !== 0)
            left = clamped(start.x + deltaX, geometryLeft,
                           right - minimumDialogWidth)
        if ((edges & 2) !== 0)
            right = clamped(start.x + start.width + deltaX,
                            left + minimumDialogWidth, geometryRight)
        if ((edges & 4) !== 0)
            top = clamped(start.y + deltaY, geometryTop,
                          bottom - minimumDialogHeight)
        if ((edges & 8) !== 0)
            bottom = clamped(start.y + start.height + deltaY,
                             top + minimumDialogHeight, geometryBottom)
        setUserGeometry(left, top, right - left, bottom - top)
        sizeEdited = true
    }

    function commitGeometry() {
        if (!frame || hostWindow.cleanText(frame.id) === "")
            return
        if (sizeEdited && !maximized && typeof qtDialogGeometry !== "undefined") {
            qtDialogGeometry.saveDialogSize(dialogSizeKey(), width, height)
            sizeEdited = false
        }
        // Attributes arranges the original field rows in pixels. Resizing the
        // terminal groups as well would change those rows underneath the form.
        if (attributesLayout) {
            commitPosition()
            return
        }
        hostWindow.action({
            "target": frame.id,
            "action": geometryAction,
            "x": Math.round(x / hostWindow.cw),
            "y": Math.round(y / hostWindow.ch),
            "w": Math.max(1, Math.round(renamePreview ? frame.w + renameWidthDelta / hostWindow.cw
                : tableViewport ? frame.w - (contentRight - contentLeft) + (width - 2 * contentPadding) / hostWindow.cw
                : width / hostWindow.cw)),
            // The native viewport already consumes the extra height. Sending
            // chrome height back as console rows would inflate it a second time.
            "h": dialogViewport ? frame.h
                : Math.max(1, Math.round(renamePreview ? frame.h + viewportHeightDelta / hostWindow.ch : height / hostWindow.ch))
        }, true)
    }

    function commitPosition() {
        if (hostWindow.cleanText(frame.id) === "")
            return
        // Native dialog chrome and padding are not part of the console size.
        hostWindow.action({
            "target": frame.id,
            "action": geometryAction,
            "positionOnly": true,
            "x": Math.round(x / hostWindow.cw),
            "y": Math.round(y / hostWindow.ch),
            "w": frame.w,
            "h": frame.h
        }, true)
    }

    function toggleMaximized() {
        if (renameLayout) {
            if (!maximized) restoredGeometry = Qt.rect(x, y, width, height)
            hostWindow.action({target: frame.id, action: "dialog.zoom", zoomed: !maximized})
            return
        }
        console.debug("[dialogs] toggle maximize", hostWindow.cleanText(frame.id), "restore", maximized,
                      "macOS controls", macWindowControls)
        if (maximized) {
            const restore = restoredGeometry
            setUserGeometry(restore.x, restore.y,
                            restore.width, restore.height)
        } else {
            restoredGeometry = Qt.rect(x, y, width, height)
            localMaximized = true
        }
        Qt.callLater(commitGeometry)
    }

    function widgetBottom(widget) { return contentLayout.widgetBottom(widget) }
    function calculateRowEdges() { return contentLayout.rowEdges }
    function rowTop(row) { return contentLayout.rowTop(row) }
    function widgetHeight(widget) { return contentLayout.widgetHeight(widget) }
    function widgetTop(widget) { return contentLayout.widgetTop(widget) }

    function calculateBodyContentHeight() {
        var bottom = 0
        var children = frame.children || []
        for (var i = 0; i < children.length; ++i)
            bottom = Math.max(bottom, widgetBottom(children[i]))
        return hostWindow.capacityPx(bottom + contentPadding)
    }

    function focusedWidget(widgets) {
        for (var i = 0; i < widgets.length; ++i) {
            var widget = widgets[i]
            if (!isContent(widget))
                continue
            if (widget.focused === true || (widget.scrollable === true && contentLayout.focusedWidget(widget.children || [])))
                return widget
            var nested = focusedWidget(widget.children || [])
            if (nested)
                return nested
        }
        return null
    }

    function ensureFocusedWidgetVisible() {
        if (!defaultBody || !dialogBody || dialogBody.height <= 0)
            return
        var widget = focusedWidget(frame.children || [])
        if (!widget)
            return

        const growth = flexibleViewport && widget.id === flexibleViewport.id ? viewportHeightDelta : 0
        const shift = flexibleViewport && widget.y > flexibleViewport.y ? viewportHeightDelta : 0
        const top = widgetTop(widget) + shift
        const bottom = top + widgetHeight(widget) + growth
        var maximum = Math.max(0, dialogBody.contentHeight - dialogBody.height)
        if (top < dialogBody.contentY)
            dialogBody.contentY = Math.max(0, top - 6)
        else if (bottom > dialogBody.contentY + dialogBody.height)
            dialogBody.contentY = Math.min(maximum, bottom - dialogBody.height + 6)
    }

    onFrameChanged: {
        if (geometryReady)
            restoreSize()
        Qt.callLater(ensureFocusedWidgetVisible)
    }

    width: hostWindow.snapPx(maximized ? availableWidth
                     : userGeometrySet
                       ? clamped(userWidth, minimumDialogWidth,
                                 availableWidth)
                       : preferredWidth)
    height: hostWindow.snapPx(maximized ? availableHeight
                      : userGeometrySet
                        ? clamped(userHeight, minimumDialogHeight,
                                  availableHeight)
                        : preferredHeight)
    x: hostWindow.snapPx(maximized ? geometryLeft
                 : userGeometrySet
                   ? clamped(userX, geometryLeft,
                             Math.max(geometryLeft, geometryRight - width))
                   : clamped(nativeLayout
                             ? Math.round((hostWindow.width - width) / 2)
                             : hostWindow.pxX(frame.x),
                             geometryLeft,
                             Math.max(geometryLeft, geometryRight - width)))
    y: hostWindow.snapPx(maximized ? geometryTop
                 : userGeometrySet
                   ? clamped(userY, geometryTop,
                             Math.max(geometryTop, geometryBottom - height))
                   : clamped(nativeLayout
                             ? Math.round((hostWindow.height - height) / 2)
                             : hostWindow.pxY(frame.y),
                             geometryTop,
                             Math.max(geometryTop, geometryBottom - height)))
    color: externalBody ? "transparent" : dialogColors.dialogBg
    border.width: hostWindow.snapPx(1)
    border.color: dialogColors.chromeBorder
    radius: hostWindow.snapPx(9)
    clip: true

    MouseArea {
        z: -1
        enabled: !dialogRoot.externalBody
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        preventStealing: true
        onPressed: (mouse) => { mouse.accepted = true }
        onReleased: (mouse) => { mouse.accepted = true }
        onPositionChanged: (mouse) => { mouse.accepted = true }
        onWheel: (wheel) => { wheel.accepted = true }
    }

    Rectangle {
        id: dialogHeader
        objectName: "dialogMoveHandle"
        x: hostWindow.snapPx(1)
        y: hostWindow.snapPx(1)
        width: parent.width - 2 * x
        height: hostWindow.snapPx(dialogRoot.settingsLayout && settingsBody.hasNavigation ? 52 : 43)
        color: dialogRoot.dialogColors.dialogHeaderBg
        radius: hostWindow.snapPx(8)

        Rectangle {
            objectName: "dialogHeaderFill"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: parent.radius
            color: parent.color
        }

        Rectangle {
            objectName: "dialogHeaderSeparator"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: hostWindow.snapPx(1)
            color: dialogRoot.dialogColors.separatorColor
            opacity: 0.55
        }

        MouseArea {
            id: dialogMoveArea
            anchors.fill: parent
            anchors.leftMargin: dialogRoot.macWindowControls ? dialogWindowButtons.x + dialogWindowButtons.width : 0
            anchors.rightMargin: dialogRoot.macWindowControls ? 0 : dialogWindowButtons.width
            acceptedButtons: Qt.LeftButton
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.SizeAllCursor
            property point pressPoint: Qt.point(0, 0)
            property point startPosition: Qt.point(0, 0)
            property bool restoresLocalSize: false

            onPressed: function(mouse) {
                pressPoint = mapToItem(dialogRoot.parent, mouse.x, mouse.y)
                startPosition = Qt.point(dialogRoot.x, dialogRoot.y)
                restoresLocalSize = dialogRoot.maximized && !dialogRoot.renameLayout
                mouse.accepted = true
            }
            onPositionChanged: function(mouse) {
                if (!pressed)
                    return
                const point = mapToItem(dialogRoot.parent, mouse.x, mouse.y)
                dialogRoot.moveTo(startPosition.x + point.x - pressPoint.x,
                                  startPosition.y + point.y - pressPoint.y)
                mouse.accepted = true
            }
            onReleased: function(mouse) {
                if (restoresLocalSize || dialogRoot.geometryAction !== "dialog.geometry")
                    dialogRoot.commitGeometry()
                else
                    dialogRoot.commitPosition()
                mouse.accepted = true
            }
            onDoubleClicked: function(mouse) {
                dialogRoot.toggleMaximized()
                mouse.accepted = true
            }
        }
    }

    Text {
        id: dialogTitle
        objectName: "semanticDialogTitle"
        transform: Translate {
            x: hostWindow.dialogPixelOffsetX(dialogTitle, hostWindow.contentItem)
            y: hostWindow.dialogPixelOffsetY(dialogTitle, hostWindow.contentItem)
        }
        anchors.left: parent.left
        anchors.right: dialogRoot.macWindowControls ? parent.right : dialogWindowButtons.left
        anchors.top: dialogHeader.top
        height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
        anchors.topMargin: hostWindow.snapPx((dialogHeader.height - height) / 2)
        anchors.leftMargin: dialogBackButton.visible
                            ? hostWindow.snapPx(dialogBackButton.x + dialogBackButton.width + 8)
                            : dialogRoot.settingsLayout && settingsBody.hasNavigation
                              ? settingsBody.mainX
                              : dialogRoot.macWindowControls
                                ? hostWindow.snapPx(dialogWindowButtons.x + dialogWindowButtons.width + 12)
                                : hostWindow.snapPx(18)
        anchors.rightMargin: dialogRoot.macWindowControls ? hostWindow.snapPx(18) : 0
        text: dialogRoot.settingsLayout && settingsBody.hasNavigation && settingsBody.sectionTitle !== ""
              ? settingsBody.sectionTitle : hostWindow.cleanText(frame.title)
        font.family: hostWindow.uiFontFamily
        color: hostWindow.textColor
        font.pixelSize: (hostWindow ? hostWindow.uiTextSize(14) : 14)
        font.weight: Font.DemiBold
        elide: Text.ElideMiddle
    }

    F4Button {
        id: dialogBackButton
        objectName: "dialogBackButton"
        hostWindow: dialogRoot.hostWindow
        visible: dialogRoot.canGoBack && dialogRoot.backAction !== ""
        variant: "tool"
        flat: true
        x: dialogRoot.macWindowControls
            ? hostWindow.snapPx(dialogWindowButtons.x + dialogWindowButtons.width + 8) : hostWindow.snapPx(8)
        y: hostWindow.snapPx(dialogHeader.y + (dialogHeader.height - height) / 2)
        iconSource: hostWindow.semanticMenuIconSource("arrow-left", iconSize, hostWindow.textColor)
        Accessible.name: "Back"
        onClicked: hostWindow.action({ "target": frame.id, "action": dialogRoot.backAction }, true)
    }

    Row {
        id: dialogWindowButtons
        anchors.top: dialogHeader.top
        x: dialogRoot.macWindowControls ? hostWindow.snapPx(12) : dialogHeader.x + dialogHeader.width - width
        height: dialogHeader.height
        spacing: dialogRoot.macWindowControls ? hostWindow.snapPx(2) : 0
        layoutDirection: dialogRoot.macWindowControls ? Qt.RightToLeft : Qt.LeftToRight
        readonly property real placementRevision: x + y + width + dialogRoot.x + dialogRoot.y + dialogRoot.width
        HoverHandler { id: windowControlsHover }

        ZG.TitleButton {
            id: dialogMaximizeButton
            objectName: "dialogMaximizeButton"
            visible: dialogRoot.macWindowControls || frame.showZoom === true
            enabled: frame.showZoom === true
            Accessible.name: dialogRoot.maximized ? qsTr("Restore") : qsTr("Maximize")
            devicePixelRatio: hostWindow.iconDevicePixelRatio
            function iconPixelOffsetX(item) {
                return dialogRoot.chromePixelOffset(item, true)
            }
            function iconPixelOffsetY(item) {
                return dialogRoot.chromePixelOffset(item, false)
            }
            implicitWidth: hostWindow.snapPx(dialogRoot.macWindowControls ? 20 : 42)
            implicitHeight: dialogHeader.height
            opacity: 1
            source: dialogRoot.macWindowControls
                    ? (windowControlsHover.hovered && enabled
                       ? hostWindow.lucideIconSource("maximize-2", 10, "#a6195424") : "")
                    : dialogRoot.maximized
                    ? "qrc:/ZoinGallery/resources/WindowRestore.svg"
                    : "qrc:/ZoinGallery/resources/WindowMaximize.svg"
            icon.color: dialogRoot.macWindowControls
                ? (windowControlsHover.hovered && enabled ? "#a6195424" : "transparent") : ZG.Style.text
            background: Item {
                Rectangle {
                    id: maximizeBackground
                    objectName: "dialogMaximizeBackground"
                    antialiasing: dialogRoot.macWindowControls || radius > 0
                    x: hostWindow.snapPx((parent.width - width) / 2)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(dialogRoot.macWindowControls ? 14 : parent.width)
                    height: dialogRoot.macWindowControls ? width : parent.height
                    radius: dialogRoot.macWindowControls ? width / 2 : 0
                    color: dialogRoot.macWindowControls
                        ? (dialogMaximizeButton.enabled ? (dialogMaximizeButton.pressed ? "#20a432" : "#28c840") : "#5f6062")
                        : dialogMaximizeButton.backgroundColor
                    border.width: dialogRoot.macWindowControls ? 1 / hostWindow.iconDevicePixelRatio : 0
                    border.pixelAligned: !dialogRoot.macWindowControls
                    border.color: dialogMaximizeButton.enabled ? "#179b2e" : "#49494b"
                    gradient: dialogRoot.macWindowControls ? macMaximizeGradient : null
                    Gradient {
                        id: macMaximizeGradient
                        GradientStop {
                            position: 0
                            color: dialogMaximizeButton.enabled
                                ? (dialogMaximizeButton.pressed ? "#27ae3b" : "#39d451")
                                : "#6a6b6d"
                        }
                        GradientStop {
                            position: 1
                            color: dialogMaximizeButton.enabled
                                ? (dialogMaximizeButton.pressed ? "#1b982d" : "#25bf3b")
                                : "#5b5c5e"
                        }
                    }
                    transform: Translate {
                        x: dialogRoot.macWindowControls ? dialogRoot.chromePixelOffset(maximizeBackground, true) : 0
                        y: dialogRoot.macWindowControls ? dialogRoot.chromePixelOffset(maximizeBackground, false) : 0
                    }
                }
            }
            onClicked: dialogRoot.toggleMaximized()
        }

        ZG.TitleButton {
            objectName: "dialogMinimizeButton"
            visible: dialogRoot.macWindowControls
            enabled: false // In-window modal dialogs cannot be minimized independently.
            Accessible.name: qsTr("Minimize")
            devicePixelRatio: hostWindow.iconDevicePixelRatio
            implicitWidth: hostWindow.snapPx(20)
            implicitHeight: dialogHeader.height
            opacity: 1
            source: ""
            background: Item {
                Rectangle {
                    id: minimizeBackground
                    objectName: "dialogMinimizeBackground"
                    antialiasing: true
                    x: dialogRoot.hostWindow.snapPx((parent.width - width) / 2)
                    y: dialogRoot.hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(14); height: width; radius: width / 2
                    color: "#5f6062"
                    border.width: 1 / hostWindow.iconDevicePixelRatio
                    border.pixelAligned: false
                    border.color: "#49494b"
                    gradient: Gradient {
                        GradientStop { position: 0; color: "#6a6b6d" }
                        GradientStop { position: 1; color: "#5b5c5e" }
                    }
                    transform: Translate {
                        x: dialogRoot.chromePixelOffset(minimizeBackground, true)
                        y: dialogRoot.chromePixelOffset(minimizeBackground, false)
                    }
                }
            }
        }

        ZG.TitleButton {
            id: dialogCloseButton
            objectName: "dialogCloseButton"
            devicePixelRatio: hostWindow.iconDevicePixelRatio
            function iconPixelOffsetX(item) {
                return dialogRoot.chromePixelOffset(item, true)
            }
            function iconPixelOffsetY(item) {
                return dialogRoot.chromePixelOffset(item, false)
            }
            implicitWidth: hostWindow.snapPx(dialogRoot.macWindowControls ? 20 : 42)
            implicitHeight: dialogHeader.height
            opacity: 1
            visible: dialogRoot.macWindowControls || frame.showClose === true
            enabled: frame.showClose === true
            source: dialogRoot.macWindowControls
                ? (windowControlsHover.hovered && enabled ? hostWindow.lucideIconSource("x", 10, "#a6641a15") : "")
                : "qrc:/ZoinGallery/resources/WindowClose.svg"
            Accessible.name: qsTr("Close")
            icon.color: dialogRoot.macWindowControls
                ? (windowControlsHover.hovered && enabled ? "#a6641a15" : "transparent")
                : hovered ? ZG.Style.closeButtonHoveredIcon : ZG.Style.text
            backgroundColor: {
                if (!enabled)
                    return "gray"
                if (pressed)
                    return ZG.Style.closeButtonPressed
                if (hovered)
                    return ZG.Style.closeButtonHovered
                return "transparent"
            }
            background: Item {
                Rectangle {
                    id: closeBackground
                    objectName: "dialogCloseBackground"
                    antialiasing: dialogRoot.macWindowControls || radius > 0
                    x: hostWindow.snapPx((parent.width - width) / 2)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(dialogRoot.macWindowControls ? 14 : parent.width)
                    height: dialogRoot.macWindowControls ? width : parent.height
                    color: dialogRoot.macWindowControls
                        ? (dialogCloseButton.enabled
                           ? (dialogCloseButton.pressed ? "#df4941" : "#ff5f57") : "#5f6062")
                        : dialogCloseButton.backgroundColor
                    radius: dialogRoot.macWindowControls ? width / 2 : 0
                    topRightRadius: dialogRoot.macWindowControls ? radius : hostWindow.snapPx(dialogHeader.radius)
                    border.width: dialogRoot.macWindowControls ? 1 / hostWindow.iconDevicePixelRatio : 0
                    border.pixelAligned: !dialogRoot.macWindowControls
                    border.color: dialogCloseButton.enabled ? "#db4c43" : "#49494b"
                    gradient: dialogRoot.macWindowControls ? macCloseGradient : null
                    Gradient {
                        id: macCloseGradient
                        GradientStop {
                            position: 0
                            color: dialogCloseButton.enabled
                                ? (dialogCloseButton.pressed ? "#eb5a51" : "#ff746b")
                                : "#6a6b6d"
                        }
                        GradientStop {
                            position: 1
                            color: dialogCloseButton.enabled
                                ? (dialogCloseButton.pressed ? "#d84038" : "#fa574f")
                                : "#5b5c5e"
                        }
                    }
                    transform: Translate {
                        x: dialogRoot.macWindowControls ? dialogRoot.chromePixelOffset(closeBackground, true) : hostWindow.dialogPixelOffsetX(closeBackground, hostWindow.contentItem)
                        y: dialogRoot.macWindowControls ? dialogRoot.chromePixelOffset(closeBackground, false) : hostWindow.dialogPixelOffsetY(closeBackground, hostWindow.contentItem)
                    }
                }
            }
            onClicked: {
                if (dialogRoot.closeAction)
                    hostWindow.action({target: frame.id, action: dialogRoot.closeAction})
                else
                    dialogRoot.localCloseRequested()
            }
        }
    }

    SettingsDialogBody {
        id: settingsBody
        hostWindow: dialogRoot.hostWindow
        rightGutter: settingsBody.nativePage
            ? dialogRoot.contentPadding
            : dialogRoot.hostWindow.snapPx(12)
        sectionsOnly: dialogRoot.frame.settingsSectionsOnly === true
        globalSettings: dialogRoot.frame.settingsGlobal === true
        visible: dialogRoot.settingsLayout
        widgets: visible ? dialogRoot.frame.children || [] : []
        anchors.fill: parent
        anchors.margins: dialogRoot.contentPadding
        anchors.leftMargin: sectionsOnly ? dialogRoot.contentPadding : 0
        anchors.rightMargin: rightGutter
        anchors.topMargin: dialogHeader.height + (sectionsOnly ? dialogRoot.contentPadding : 0) + dialogRoot.paneHeaderHeight
        // The sidebar/scrollbar may use the wider horizontal gutter, while
        // the shared footer keeps the dialog's established 12px bottom
        // margin. Do not let a right-gutter change move the footer vertically.
        anchors.bottomMargin: dialogRoot.hostWindow.snapPx(12) + dialogKeyHints.height
        onCloseRequested: hostWindow.action({target: dialogRoot.frame.id, action: "dialog.close"})
    }

    Loader {
        id: customBody
        objectName: "dialogCustomBody"
        active: dialogRoot.customContent
        sourceComponent: dialogRoot.contentComponent
        x: dialogRoot.contentPadding
        y: dialogHeader.height + dialogRoot.contentPadding + dialogRoot.paneHeaderHeight
        width: Math.max(0, dialogRoot.width - 2 * dialogRoot.contentPadding)
        height: Math.max(0, dialogRoot.height - y - dialogRoot.contentPadding - dialogKeyHints.height)
    }

    EnvironmentProfilesBody {
        id: environmentBody
        hostWindow: dialogRoot.hostWindow
        visible: dialogRoot.environmentProfilesLayout
        widgets: visible ? dialogRoot.frame.children || [] : []
        x: dialogRoot.contentPadding
        y: dialogHeader.height + dialogRoot.contentPadding + dialogRoot.paneHeaderHeight
        width: Math.max(0, dialogRoot.width - 2 * x)
        height: Math.max(0, dialogKeyHints.y - y - dialogRoot.contentPadding)
    }

    Loader {
        id: attributesBody
        readonly property real bottomInset: hostWindow.snapPx(16)
        active: dialogRoot.attributesLayout
        x: dialogRoot.contentPadding
        y: dialogHeader.height + hostWindow.snapPx(14)
        width: Math.max(0, dialogRoot.width - 2 * x)
        height: Math.max(0, dialogKeyHints.y - y - bottomInset)
        sourceComponent: AttributesDialogBody {
            hostWindow: dialogRoot.hostWindow
            widgets: dialogRoot.frame.children || []
        }
    }

    Flickable {
        id: dialogBody
        visible: dialogRoot.defaultBody && !dialogRoot.externalBody
        objectName: "dialogBody"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: dialogHeader.height + dialogRoot.contentPadding + dialogRoot.paneHeaderHeight
        anchors.bottom: parent.bottom
        anchors.bottomMargin: dialogKeyHints.visible ? dialogKeyHints.height + hostWindow.snapPx(1) : 0
        clip: true
        contentWidth: width
        contentHeight: Math.max(height, dialogRoot.bodyContentHeight + dialogRoot.viewportHeightDelta)
        flickableDirection: Flickable.VerticalFlick
        boundsBehavior: Flickable.StopAtBounds
        boundsMovement: Flickable.StopAtBounds
        interactive: contentHeight > height
        DialogWheelScroll { viewport: dialogBody; hostWindow: dialogRoot.hostWindow }

        onHeightChanged: contentY = Math.min(contentY, Math.max(0, contentHeight - height))
        onContentHeightChanged: contentY = Math.min(contentY, Math.max(0, contentHeight - height))

        ScrollBar.vertical: F4ScrollBar {
            objectName: "dialogBodyScrollBar"
            hostWindow: dialogRoot.hostWindow
            policy: ScrollBar.AsNeeded
            visible: dialogBody.contentHeight > dialogBody.height + 0.5
        }

        Item {
            width: dialogBody.width
            height: dialogBody.contentHeight

            HostPixelAlignedImage {
                objectName: "semanticDialogBodyIcon"
                hostWindow: dialogRoot.hostWindow
                visible: dialogRoot.messageIconEnabled
                x: dialogRoot.messageGroupX
                y: {
                    const items = dialogRoot.messageWidgets
                    if (!items.length) return 0
                    const top = Math.min(...items.map(dialogRoot.widgetTop))
                    return hostWindow.snapPx(Math.max(0, top
                        - dialogRoot.rowTop(Number(frame.y || 0) + 1)))
                }
                width: dialogRoot.bodyIconSize
                height: width
                source: visible ? hostWindow.lucideIconSource(dialogRoot.bodyIconName,
                    width, dialogRoot.dialogColors.dialogAccent) : ""
                sourceSize: Qt.size(width, height)
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                smooth: false
            }

            Repeater {
                model: SemanticChildrenModel { widgets: dialogRoot.defaultBody ? frame.children || [] : [] }
                delegate: SemanticWidgetDelegate {
                    required property var widgetData
                    required labelData
                    hostWindow: dialogRoot.hostWindow
                    dialogLayout: dialogRoot
                    widget: widgetData
                    leftAlignText: dialogRoot.isIconMessage(widgetData)
                    visible: dialogRoot.isContent(widgetData)
                    originX: dialogRoot.contentLeft
                    originY: frame.y || 0
                    readonly property bool rightColumn: dialogRoot.renameLayout &&
                        Number(widget.x) >= (dialogRoot.contentLeft + dialogRoot.contentRight) / 2
                    readonly property bool plusButton: widget.kind === "button" && widget.variant === "tool"
                    readonly property real columnShift: rightColumn ? dialogRoot.renameHalfDelta : 0
                    readonly property real columnGrowth: rightColumn
                        ? dialogRoot.renameWidthDelta - dialogRoot.renameHalfDelta : dialogRoot.renameHalfDelta
                    horizontalGrowth: widget.layoutRole === "report-viewport" || (dialogRoot.tableViewport && widget.fillWidth === true)
                        ? maximumWidth - nativeWidth
                        : !dialogRoot.renameLayout ? 0
                        : widget.kind === "separator" || widget.kind === "table" || widget.layoutRole === "ruled-checkbox" ? dialogRoot.renameWidthDelta
                        : ["edit", "comboBox"].includes(widget.kind) ? columnGrowth : 0
                    verticalGrowth: dialogRoot.flexibleViewport?.id === widget.id ? dialogRoot.viewportHeightDelta : 0
                    topShift: dialogRoot.flexibleViewport && widget.y > dialogRoot.flexibleViewport.y
                        ? dialogRoot.viewportHeightDelta : 0
                    x: dialogRoot.isIconMessage(widgetData)
                       ? dialogRoot.messageTextX
                       : widgetData.horizontalAlignment === "center"
                       ? hostWindow.snapPx((dialogBody.width - width) / 2)
                       : dialogRoot.renameLayout && (widgetData.kind !== "button" || plusButton)
                       ? dialogRoot.contentPadding + horizontalPosition + columnShift + (plusButton ? columnGrowth : 0)
                       : widgetData.kind === "button" ? dialogRoot.contentX(widgetData)
                       : dialogRoot.contentPadding + horizontalPosition
                    maximumWidth: dialogRoot.isIconMessage(widgetData) ? dialogRoot.messageTextWidth
                        : Math.max(1, widgetData.horizontalAlignment === "center"
                        ? dialogBody.width - 2 * dialogRoot.contentPadding
                        : dialogBody.width - x - dialogRoot.contentPadding)
                }
            }
        }
    }

    Item {
        id: paneHeaders
        visible: dialogRoot.paneSplit !== null
        x: dialogRoot.contentPadding
        y: dialogHeader.height + dialogRoot.contentPadding
        width: dialogRoot.width - 2 * x
        height: dialogRoot.paneHeaderHeight

        Text {
            id: leftPaneTitle
            objectName: "semanticDialogLeftPaneTitle"
            text: hostWindow.cleanText(dialogRoot.paneSplit ? dialogRoot.paneSplit.leftTitle : "")
            width: Math.max(0, Math.min(paneHeaders.width, dialogRoot.paneDividerX - paneHeaders.x - hostWindow.snapPx(12)))
            height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
            color: dialogRoot.paneSplit && dialogRoot.paneSplit.active === "left" ? dialogRoot.dialogColors.dialogAccent : hostWindow.textColor
            font.family: hostWindow.font.family
            font.pixelSize: hostWindow.font.pixelSize
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(leftPaneTitle, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(leftPaneTitle, hostWindow.contentItem)
            }
        }
        Text {
            id: rightPaneTitle
            objectName: "semanticDialogRightPaneTitle"
            x: dialogRoot.paneDividerX - paneHeaders.x + hostWindow.snapPx(12)
            width: Math.max(0, paneHeaders.width - x)
            height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
            text: hostWindow.cleanText(dialogRoot.paneSplit ? dialogRoot.paneSplit.rightTitle : "")
            color: dialogRoot.paneSplit && dialogRoot.paneSplit.active === "right" ? dialogRoot.dialogColors.dialogAccent : hostWindow.textColor
            font.family: hostWindow.font.family
            font.pixelSize: hostWindow.font.pixelSize
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(rightPaneTitle, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(rightPaneTitle, hostWindow.contentItem)
            }
        }
    }
    Rectangle {
        objectName: "semanticDialogPaneDivider"
        visible: paneHeaders.visible
        x: dialogRoot.paneDividerX
        y: paneHeaders.y
        width: hostWindow.separatorWidth
        height: Math.max(0, dialogKeyHints.y - y)
        color: dialogRoot.dialogColors.separatorColor
        opacity: 0.55
    }

    Rectangle {
        id: dialogKeyHints
        objectName: "semanticDialogKeyHints"
        visible: dialogRoot.keyHints.length > 0
        x: hostWindow.snapPx(1)
        y: dialogRoot.height - height - hostWindow.snapPx(1)
        width: dialogRoot.width - 2 * x
        height: visible ? hintFlow.height + 2 * hostWindow.snapPx(hostWindow.actionBarVerticalMargin) : 0
        color: dialogRoot.dialogColors.dialogHeaderBg

        Rectangle {
            objectName: "semanticDialogKeyHintsSeparator"
            width: parent.width
            height: hostWindow.separatorWidth
            color: dialogRoot.dialogColors.separatorColor
            opacity: 0.55
        }

        Flow {
            id: hintFlow
            x: hostWindow.snapPx(16)
            y: hostWindow.snapPx(hostWindow.actionBarVerticalMargin)
            width: Math.max(1, parent.width - 2 * x)
            spacing: 0

            Repeater {
                model: dialogRoot.keyHints
                delegate: KeyBarActionButton {
                    id: hintItem
                    required property int index
                    required property var modelData
                    hostWindow: dialogRoot.hostWindow
                    objectName: "semanticDialogHintButton-" + index
                    labelObjectName: "semanticDialogHintLabel-" + index
                    shortcutObjectName: "semanticDialogHintKey-" + index
                    iconObjectName: "semanticDialogHintIcon-" + index
                    separatorObjectName: "semanticDialogHintSeparator-" + index
                    width: Math.min(hintFlow.width, naturalWidth)
                    height: hostWindow.snapPx(32)
                    label: hostWindow.cleanText(modelData.text)
                    labelFormat: Text.PlainText
                    shortcut: hostWindow.cleanText(modelData.key)
                    iconName: hostWindow.cleanText(modelData.icon)
                    labelColor: hostWindow.textColor
                    shortcutColor: dialogRoot.dialogColors.dialogAccent
                    shortcutHoverColor: dialogRoot.dialogColors.dialogAccent
                    labelFont: hostWindow.font
                    shortcutFont: Qt.font({family: hostWindow.font.family,
                        pixelSize: hostWindow.font.pixelSize, weight: Font.DemiBold})
                    enabled: modelData.disabled !== true && hostWindow.cleanText(modelData.action) !== ""
                    separatorVisible: index < dialogRoot.keyHints.length - 1
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.LeftButton)
                            hostWindow.action({target: dialogRoot.frame.id, action: modelData.action})
                    }
                }
            }
        }
    }

    DialogResizeHandle {
        targetDialog: dialogRoot
        edges: 1
        x: 0
        y: 9
        width: 6
        height: Math.max(1, dialogRoot.height - 18)
        z: 500
        visible: !dialogRoot.maximized
    }
    DialogResizeHandle {
        targetDialog: dialogRoot
        edges: 2
        x: dialogRoot.width - width
        y: 9
        width: 6
        height: Math.max(1, dialogRoot.height - 18)
        z: 500
        visible: !dialogRoot.maximized
    }
    DialogResizeHandle {
        targetDialog: dialogRoot
        edges: 4
        x: 9
        y: 0
        width: Math.max(1, dialogRoot.width - 18)
        height: 6
        z: 500
        visible: !dialogRoot.maximized
    }
    DialogResizeHandle {
        targetDialog: dialogRoot
        edges: 8
        x: 9
        y: dialogRoot.height - height
        width: Math.max(1, dialogRoot.width - 18)
        height: 6
        z: 500
        visible: !dialogRoot.maximized
    }
    DialogResizeHandle {
        objectName: "dialogResizeTopLeft"
        targetDialog: dialogRoot
        edges: 5
        x: 0
        y: 0
        width: 10
        height: 10
        z: 501
        visible: !dialogRoot.maximized
    }
    DialogResizeHandle {
        objectName: "dialogResizeTopRight"
        targetDialog: dialogRoot
        edges: 6
        x: dialogRoot.width - width
        y: 0
        width: 10
        height: 10
        z: 501
        visible: !dialogRoot.maximized
    }
    DialogResizeHandle {
        objectName: "dialogResizeBottomLeft"
        targetDialog: dialogRoot
        edges: 9
        x: 0
        y: dialogRoot.height - height
        width: 10
        height: 10
        z: 501
        visible: !dialogRoot.maximized
    }
    DialogResizeHandle {
        objectName: "dialogResizeBottomRight"
        targetDialog: dialogRoot
        edges: 10
        x: dialogRoot.width - width
        y: dialogRoot.height - height
        width: 10
        height: 10
        z: 501
        visible: !dialogRoot.maximized
    }
}
