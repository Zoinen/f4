pragma ComponentBehavior: Bound
// architecture-check: allow-file-lines - the delegate owns all semantic widget variants so their shared keyboard and geometry contract stays atomic

import QtQuick
import F4QtHost 1.0
import ZoinGallery.Native 1.0 as ZGN
import QtQuick.Controls
import QtQuick.Controls.Basic as T
import QtQuick.Controls.impl as Impl

Item {
    id: widgetRoot

    readonly property var dialogColors: dialogColorContext.colors
    DialogColorContext {
        id: dialogColorContext
        control: widgetRoot
    }
    required property ApplicationWindow hostWindow
    property var widget: ({})
    property var tableRowAction: (action, index) => hostWindow.action({target: widget.id, action: action, index: index})
    property var buttonAction: () => hostWindow.action({target: widget.id, action: "control.activate"})
    property bool tableKeyboardNavigation: false
    property bool groupHeading: false
    property string headingIconName: ""
    property bool leftAlignText: false
    property var dialogLayout: null
    property real groupBodyGrowth: 0
    property bool positionedByParent: false
    property real horizontalGrowth: 0
    property real topShift: 0
    property real verticalGrowth: 0
    readonly property real naturalGroupHeight: presentation.item
        && presentation.item.naturalGroupHeight !== undefined ? presentation.item.naturalGroupHeight : visualHeight
    property var labelData: ({})
    readonly property var inlineLabel: labelData && labelData.kind === "text" ? labelData : null
    FontMetrics { id: matrixLabelMetrics; font: widgetRoot.hostWindow.font }
    readonly property real matrixLabelWidth: (widget.items || []).length > 0
        ? Math.max(0, ...(widget.items || []).map(text => matrixLabelMetrics.advanceWidth(String(text))))
        : inlineLabelMeasure.contentWidth
    // Use the same styled text and font as the visible label, including mnemonics.
    Text {
        id: inlineLabelMeasure
        visible: false
        text: widgetRoot.inlineLabel
              ? (widgetRoot.inlineLabel.hotkey
                 ? hostWindow.mnemonicTextWithAccent(widgetRoot.inlineLabel.text, widgetRoot.inlineLabel.hotkey, widgetRoot.dialogColors.dialogAccent)
                 : String(widgetRoot.inlineLabel.text || "")) : ""
        textFormat: widgetRoot.inlineLabel && widgetRoot.inlineLabel.hotkey ? Text.StyledText : Text.PlainText
        font: hostWindow.font
    }
    function columnPosition(item) {
        return hostWindow.pxX((item.x || 0) - originX)
            + (dialogLayout && typeof dialogLayout.horizontalExpansionBefore === "function"
               ? dialogLayout.horizontalExpansionBefore(item) : 0)
    }
    readonly property real horizontalPosition: inlineLabel
        ? hostWindow.snapPx(columnPosition(inlineLabel)
                            + (inlineLabel.iconName ? hostWindow.snapPx(16)
                                                    : widget.colorMatrixCell === true ? matrixLabelWidth : inlineLabelMeasure.contentWidth) + 12)
        : columnPosition(widget)
    property int originX: 0
    property int originY: 0
    property real maximumWidth: Number.POSITIVE_INFINITY
    readonly property real semanticTop: hostWindow.pxY(
        (widget.y || 0) - originY - 1)
    readonly property real semanticHeight:
        hostWindow.dialogWidgetSemanticHeight(widget)
    readonly property real visualHeight:
        dialogLayout ? dialogLayout.widgetHeight(widget)
                     : hostWindow.dialogWidgetVisualHeight(widget)
    readonly property bool visuallyOverflows:
        visualHeight > semanticHeight + 0.001

    objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "Root"

    x: positionedByParent ? 0 : horizontalPosition
    y: positionedByParent ? 0 : dialogLayout ? dialogLayout.widgetTop(widget) - dialogLayout.rowTop(originY + 1) + topShift
                    : hostWindow.dialogWidgetVisualTop(
           (widget.y || 0) - originY - 1, widget)
    readonly property real nativeWidth: widget.inlineCaption && !widget.iconName && presentation.item
        ? hostWindow.capacityPx(presentation.item.implicitWidth)
        : inlineLabel && widget.kind === "edit" && !hostWindow.isCompactDialogEdit(widget)
        ? Math.max(1, hostWindow.pxX(Number(widget.x) + Number(widget.w) - originX) - horizontalPosition)
        : dialogLayout && typeof dialogLayout.presentationWidth === "function"
                    ? dialogLayout.presentationWidth(widget) : hostWindow.dialogWidgetVisualWidth(widget)
    width: positionedByParent || widget.colorMatrixCell === true ? maximumWidth : Math.max(1, Math.min(nativeWidth + horizontalGrowth, maximumWidth))
    height: visualHeight + verticalGrowth
    visible: widget.visible !== false
    clip: false
    opacity: widget.dimmed === true && widget.kind !== "group" ? 0.5 : 1

    // Correct the whole control subtree in scene space so backgrounds,
    // hit regions, text, and icons share the same physical-pixel origin.
    readonly property point dialogPixelTranslation: Qt.point(pixelTranslation.x, pixelTranslation.y)
    transform: Translate {
        id: pixelTranslation
        x: widgetRoot.visuallyOverflows
           ? hostWindow.dialogPixelOffsetX(
                 widgetRoot, hostWindow.contentItem) : 0
        y: widgetRoot.visuallyOverflows
           ? hostWindow.dialogPixelOffsetY(
                 widgetRoot, hostWindow.contentItem) : 0
    }

    HoverHandler {
        enabled: !!widgetRoot.widget.explainTarget
                 && widgetRoot.widget.kind !== "radioGroup"
                 && widgetRoot.widget.kind !== "checkGroup"
        onHoveredChanged: if (hovered) hostWindow.action({
            target: widgetRoot.widget.explainTarget, action: "control.explain"
        }, true)
    }

    Loader {
        id: presentation
        anchors.fill: parent
        sourceComponent: {
            if (widget.layoutRole === "description") return settingsHelpDelegate
            if (widget.layoutRole === "association-buttons") return associationButtonRow
            switch (widget.kind) {
            case "button": return buttonDelegate
            case "checkbox": return widget.layoutRole === "ruled-checkbox" ? separatorDelegate : checkboxDelegate
            case "edit": return widget.colorMatrixCell === true ? colorMatrixDelegate : editDelegate
            case "multiLineEdit": return multilineDelegate
            case "text": return textDelegate
            case "separator": return separatorDelegate
            case "progressBar": return progressDelegate
            case "radioGroup": return choiceDelegate
            case "checkGroup": return choiceDelegate
            case "listBox": return listDelegate
            case "table": return tableDelegate
            case "comboBox": return comboDelegate
            case "group": return widget.fileGroupSample === true ? (widget.appearanceColumn === true ? fileGroupAppearanceDelegate : fileGroupSampleDelegate) : widget.fileGroupsOverview === true ? fileGroupsOverviewDelegate : widget.fullPage === true && (widget.children || []).some(child => child.kind === "table") ? fullPageTableDelegate : widget.scrollable === true ? viewportDelegate : groupDelegate
            default: return textDelegate
            }
        }
    }

    Component {
        id: settingsHelpDelegate
        SettingsHelpCard {
            hostWindow: widgetRoot.hostWindow
            widget: widgetRoot.widget
            stacked: widgetRoot.widget.helpStacked === true
        }
    }

    Component {
        id: colorMatrixDelegate
        Item {
            id: matrixCell
            readonly property string namePrefix: "dialogWidget-" + hostWindow.cleanText(widget.id)
            readonly property var preview: widget.colorPreview || ({})
            readonly property bool inherited: String(widget.text || "").trim() === ""
            readonly property bool available: enabled && widget.disabled !== true
            function openPicker() {
                hostWindow.action({target: widget.id, action: "control.focus"}, true)
                picker.active = true
            }

            Rectangle {
                id: swatch
                objectName: matrixCell.namePrefix + "ColorSwatch"
                visible: widget.previewState === undefined
                width: hostWindow.snapPx(Math.max(1, editColor.x - 8))
                height: parent.height
                radius: hostWindow.snapPx(4)
                color: matrixCell.preview.background || widgetRoot.dialogColors.dialogBg
                border.width: hostWindow.separatorWidth
                border.color: widgetRoot.dialogColors.controlBorder
                Text {
                    id: swatchText
                    objectName: swatch.objectName + "Text"
                    x: hostWindow.snapPx(6)
                    y: hostWindow.centerPx(parent.height, height)
                    width: hostWindow.snapPx(Math.max(1, parent.width - 12))
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: matrixCell.inherited ? qsTr("Inherited") : "Aa"
                    font: hostWindow.font
                    color: matrixCell.preview.foreground || hostWindow.textColor
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(swatchText, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(swatchText, hostWindow.contentItem)
                    }
                }
            }
            DialogButton {
                id: editColor
                objectName: matrixCell.namePrefix + "ColorEditButton"
                hostWindow: widgetRoot.hostWindow
                text: qsTr("Edit…")
                Accessible.name: qsTr("Edit %1 colors").arg(widget.previewState
                    || (widgetRoot.inlineLabel ? widgetRoot.inlineLabel.text : ""))
                width: hostWindow.capacityPx(Math.max(54, matrixLabelMetrics.advanceWidth(text) + 16))
                x: hostWindow.snapPx(Math.max(0, parent.width - width))
                y: hostWindow.centerPx(parent.height, height)
                height: implicitHeight
                enabled: matrixCell.available
                semanticFocus: widget.focused === true
                onClicked: matrixCell.openPicker()
            }
            Shortcut {
                sequences: ["Return", "Enter", "Space"]
                enabled: matrixCell.visible && matrixCell.available && widget.focused === true && !picker.active
                onActivated: matrixCell.openPicker()
            }
            Loader {
                id: picker
                active: false
                sourceComponent: colorPicker
                onLoaded: item.open()
            }
            Component {
                id: colorPicker
                Popup {
                    id: colorDialog
                    readonly property PopupKeyContext keyContext: PopupKeyContext {
                        popup: colorDialog
                    }
                    objectName: matrixCell.namePrefix + "ColorPicker"
                    parent: Overlay.overlay
                    focus: true
                    x: hostWindow.centerPx(parent.width, width)
                    y: hostWindow.centerPx(parent.height, height)
                    width: hostWindow.snapPx(376)
                    padding: hostWindow.snapPx(16)
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                    property string channel: "foreground"
                    property string foreground: (widget.colorComponents || {}).foreground || ""
                    property string backgroundToken: (widget.colorComponents || {}).background || ""
                    readonly property string currentToken: channel === "foreground" ? foreground : backgroundToken
                    readonly property var colors: ["#000000", "#0028a0", "#00a000", "#00a0a0", "#a00000", "#a000a0", "#a0a000", "#c0c0c0",
                                                    "#808080", "#0055ff", "#00ff00", "#00ffff", "#ff0000", "#ff00ff", "#ffff00", "#ffffff"]
                    function syncWheel() {
                        wheelDraft.setFromColor(Qt.color(hexColor.acceptableInput ? hexColor.text
                            : (matrixCell.preview[channel] || (channel === "foreground"
                                ? hostWindow.textColor : widgetRoot.dialogColors.controlBg))))
                    }
                    function selectChannel(value) {
                        channel = value
                        hexColor.text = /^\w+:#([0-9a-f]{6})$/i.test(currentToken)
                            ? currentToken.slice(currentToken.indexOf(":") + 1) : ""
                        syncWheel()
                    }
                    function choose(value) {
                        const token = value ? channel + ":" + value : ""
                        if (channel === "foreground")
                            foreground = token
                        else
                            backgroundToken = token
                    }
                    function inheritBoth() {
                        foreground = ""
                        backgroundToken = ""
                        selectChannel(channel)
                    }
                    function accept() {
                        const initial = widget.colorComponents || ({})
                        if (foreground !== (initial.foreground || "") || backgroundToken !== (initial.background || ""))
                            hostWindow.action({target: widget.id, action: "control.setText",
                                text: [foreground, backgroundToken].filter(Boolean).join(" | ")})
                        close()
                    }
                    onOpened: {
                        selectChannel("foreground")
                        textChannel.forceActiveFocus()
                    }
                    onClosed: picker.active = false
                    ThemeDraftModel {
                        id: wheelDraft
                        hostWindow: widgetRoot.hostWindow
                        colorSink: color => {
                            hexColor.text = color.toString()
                            colorDialog.choose(hexColor.text)
                        }
                    }
                    background: Rectangle {
                        color: widgetRoot.dialogColors.dialogBg
                        border.width: hostWindow.separatorWidth
                        border.color: widgetRoot.dialogColors.controlBorder
                        radius: hostWindow.snapPx(8)
                    }
                    contentItem: Column {
                        spacing: hostWindow.snapPx(10)
                        readonly property bool retainsFocusOnDialogRefresh: true
                        Text {
                            id: pickerTitle
                            objectName: matrixCell.namePrefix + "ColorPickerTitle"
                            text: editColor.Accessible.name
                            color: hostWindow.textColor
                            font: hostWindow.font
                            transform: Translate {
                                x: hostWindow.dialogPixelOffsetX(pickerTitle, hostWindow.contentItem)
                                y: hostWindow.dialogPixelOffsetY(pickerTitle, hostWindow.contentItem)
                            }
                        }
                        Row {
                            spacing: hostWindow.snapPx(8)
                            DialogButton {
                                id: textChannel
                                objectName: matrixCell.namePrefix + "ColorTextChannel"
                                hostWindow: widgetRoot.hostWindow
                                focusPolicy: Qt.StrongFocus
                                text: colorDialog.foreground === "" ? qsTr("Text (inherited)") : qsTr("Text (override)")
                                highlighted: colorDialog.channel === "foreground"
                                onClicked: colorDialog.selectChannel("foreground")
                            }
                            DialogButton {
                                objectName: matrixCell.namePrefix + "ColorBackgroundChannel"
                                hostWindow: widgetRoot.hostWindow
                                focusPolicy: Qt.StrongFocus
                                text: colorDialog.backgroundToken === "" ? qsTr("Background (inherited)") : qsTr("Background (override)")
                                highlighted: colorDialog.channel === "background"
                                onClicked: colorDialog.selectChannel("background")
                            }
                        }
                        ThemeColorWheel {
                            objectName: matrixCell.namePrefix + "ColorWheel"
                            hostWindow: widgetRoot.hostWindow
                            editorWindow: widgetRoot.hostWindow
                            draft: wheelDraft
                            x: hostWindow.centerPx(parent.width, width)
                            width: hostWindow.snapPx(170)
                            height: width
                        }
                        Text {
                            id: lightnessLabel
                            objectName: matrixCell.namePrefix + "ColorLightnessLabel"
                            text: qsTr("Lightness")
                            font: hostWindow.font
                            color: hostWindow.mutedText
                            transform: Translate {
                                x: hostWindow.dialogPixelOffsetX(lightnessLabel, hostWindow.contentItem)
                                y: hostWindow.dialogPixelOffsetY(lightnessLabel, hostWindow.contentItem)
                            }
                        }
                        F4Slider {
                            objectName: matrixCell.namePrefix + "ColorLightness"
                            hostWindow: widgetRoot.hostWindow
                            Accessible.name: lightnessLabel.text
                            width: parent.width
                            height: hostWindow.snapPx(28)
                            from: 0
                            to: 1
                            value: wheelDraft.selectedLightness
                            onMoved: {
                                wheelDraft.selectedLightness = value
                                wheelDraft.applyCurrentColor()
                            }
                        }
                        Grid {
                            columns: 8
                            spacing: hostWindow.snapPx(6)
                            Repeater {
                                model: colorDialog.colors
                                delegate: DialogButton {
                                    id: preset
                                    required property string modelData
                                    required property int index
                                    objectName: matrixCell.namePrefix + "ColorPreset-" + index
                                    hostWindow: widgetRoot.hostWindow
                                    focusPolicy: Qt.StrongFocus
                                    width: hostWindow.snapPx(36)
                                    height: hostWindow.snapPx(28)
                                    Accessible.name: modelData
                                    background: Rectangle {
                                        readonly property bool emphasized: preset.focusHighlighted || preset.hovered
                                            || hexColor.text.toLowerCase() === preset.modelData
                                        color: preset.modelData
                                        radius: hostWindow.snapPx(4)
                                        border.width: emphasized ? hostWindow.snapPx(2) : hostWindow.separatorWidth
                                        border.color: emphasized ? hostWindow.textColor : widgetRoot.dialogColors.controlBorder
                                    }
                                    onClicked: {
                                        hexColor.text = modelData
                                        colorDialog.choose(modelData)
                                        colorDialog.syncWheel()
                                    }
                                }
                            }
                        }
                        Row {
                            spacing: hostWindow.snapPx(8)
                            F4TextField {
                                id: hexColor
                                objectName: matrixCell.namePrefix + "ColorHex"
                                hostWindow: widgetRoot.hostWindow
                                width: hostWindow.snapPx(116)
                                height: hostWindow.snapPx(32)
                                placeholderText: "#RRGGBB"
                                Accessible.name: qsTr("Custom hex color")
                                validator: RegularExpressionValidator { regularExpression: /^#[0-9a-f]{6}$/i }
                                onTextEdited: {
                                    if (acceptableInput || text === "") {
                                        colorDialog.choose(text)
                                        colorDialog.syncWheel()
                                    }
                                }
                            }
                            Rectangle {
                                width: hostWindow.snapPx(32)
                                height: width
                                radius: hostWindow.snapPx(4)
                                border.width: hostWindow.separatorWidth
                                border.color: widgetRoot.dialogColors.controlBorder
                                color: hexColor.acceptableInput ? hexColor.text : colorDialog.currentToken !== ""
                                    ? (matrixCell.preview[colorDialog.channel] || widgetRoot.dialogColors.controlBg)
                                    : widgetRoot.dialogColors.controlBg
                            }
                            DialogButton {
                                objectName: matrixCell.namePrefix + "ColorInherit"
                                hostWindow: widgetRoot.hostWindow
                                focusPolicy: Qt.StrongFocus
                                text: qsTr("Inherit")
                                Accessible.description: qsTr("Clear the selected channel’s override and use the highlighting rules.")
                                highlighted: colorDialog.currentToken === ""
                                onClicked: {
                                    hexColor.text = ""
                                    colorDialog.choose("")
                                    colorDialog.syncWheel()
                                }
                            }
                        }
                        Row {
                            spacing: hostWindow.snapPx(8)
                            DialogButton {
                                objectName: matrixCell.namePrefix + "ColorApply"
                                hostWindow: widgetRoot.hostWindow
                                focusPolicy: Qt.StrongFocus
                                text: qsTr("OK")
                                enabled: hexColor.text === "" || hexColor.acceptableInput
                                onClicked: colorDialog.accept()
                            }
                            DialogButton {
                                objectName: matrixCell.namePrefix + "ColorCancel"
                                hostWindow: widgetRoot.hostWindow
                                focusPolicy: Qt.StrongFocus
                                text: qsTr("Cancel")
                                onClicked: colorDialog.close()
                            }
                            DialogButton {
                                objectName: matrixCell.namePrefix + "ColorReset"
                                hostWindow: widgetRoot.hostWindow
                                focusPolicy: Qt.StrongFocus
                                text: qsTr("Inherit both")
                                Accessible.description: qsTr("Clear both color overrides for this state.")
                                onClicked: colorDialog.inheritBoth()
                            }
                        }
                    }
                }
            }
        }
    }

    function fileGroupPreviewTextColor(patch, selected, directory) {
        return hostWindow.galleryThemePalette.entryNameColor(directory, selected,
            patch.foreground, patch.fileNameForeground)
    }

    component FileGroupPreviewSample: Rectangle {
        id: sample
        required property ApplicationWindow hostWindow
        required property var sampleData
        required property var style
        required property string iconUrl
        required property string iconKey
        required property var iconResolver
        readonly property bool tinted: palette.entryIconTinted(style.tintIcon,
            sampleData.previewCatalog === "system" || iconResolver.isSystemFileSource(iconUrl),
            iconResolver.isMonochrome(iconKey, iconUrl))
        required property int state
        property bool pinned: false
        readonly property var gallery: {
            const panelHost = hostWindow.galleryPanelHost(hostWindow.effectiveActivePanelSide())
            return panelHost ? panelHost.galleryPanel : null
        }
        readonly property var palette: gallery ? gallery.theme : hostWindow.galleryThemePalette
        readonly property string mode: gallery ? gallery.presentationMode : "details"
        readonly property bool selected: state % 2 === 1
        readonly property bool current: state >= 2
        readonly property bool directory: sampleData.previewDirectory === true
        readonly property real contentOpacity: sampleData.previewHidden === true ? 0.5 : 1
        readonly property var normal: style.normal || ({})
        readonly property var cursor: style.cursor || ({})
        readonly property var patch: ([style.normal, style.selected, style.cursor, style.selectedCursor][state]) || ({})
        readonly property color iconColor: palette.entryIconColor(directory, selected, normal.foreground)
        readonly property real inset: hostWindow.snapPx(6)
        readonly property real iconExtent: hostWindow.snapPx(16)
        radius: hostWindow.snapPx(mode === "details" || mode === "columns" ? 4 : 6)
        color: palette.panelBackground

        Rectangle {
            anchors.fill: parent
            objectName: (sample.pinned ? "fileGroupPinnedSample-" : "fileGroupPreviewSurface-") + sample.state
            radius: sample.radius
            color: sample.palette.entrySurfaceColor(sample.mode === "details", sample.mode === "masonry",
                sample.directory, false, sample.selected, sample.current, sample.normal.background, sample.cursor.background)
            border.width: sample.current ? sample.hostWindow.separatorWidth : 0
            border.color: sample.palette.entryCursorBorder(sample.mode === "details", sample.selected)
        }
        ZGN.GalleryIconImage {
            id: previewIcon
            objectName: (sample.pinned ? "fileGroupPinnedIcon-" : "fileGroupPreviewIcon-") + sample.state
            x: sample.inset
            y: sample.hostWindow.centerPx(sample.height, height)
            width: sample.iconExtent
            height: width
            source: sample.palette.entryIconSource(sample.hostWindow.iconProvider, sample.iconResolver,
                sample.iconKey, sample.iconUrl, 16, sample.hostWindow.dpr,
                sample.tinted ? sample.iconColor : "", sample.mode === "details" || sample.mode === "columns", false)
            visible: sample.iconUrl !== ""
            sourceSize: Qt.size(16, source.toString().startsWith("image://") ? 16 : 0)
            color: sample.tinted ? sample.iconColor : "transparent"
            opacity: sample.contentOpacity
            fillMode: Image.PreserveAspectFit
            transform: Translate {
                x: sample.hostWindow.dialogPixelOffsetX(previewIcon, sample.hostWindow.contentItem)
                y: sample.hostWindow.dialogPixelOffsetY(previewIcon, sample.hostWindow.contentItem)
            }
        }
        Text {
            id: marker
            objectName: (sample.pinned ? "fileGroupPinnedMarker-" : "fileGroupPreviewMarker-") + sample.state
            visible: !previewIcon.visible
            x: previewIcon.x
            y: sample.hostWindow.centerPx(sample.height, height)
            width: previewIcon.width
            text: sample.palette.entryFallbackMarker(sample.directory, sample.sampleData.previewName === "..", sample.style.marker)
            color: sample.iconColor
            opacity: sample.contentOpacity
            font: sample.hostWindow.font
            horizontalAlignment: Text.AlignHCenter
            transform: Translate {
                x: sample.hostWindow.dialogPixelOffsetX(marker, sample.hostWindow.contentItem)
                y: sample.hostWindow.dialogPixelOffsetY(marker, sample.hostWindow.contentItem)
            }
        }
        Rectangle {
            objectName: (sample.pinned ? "fileGroupPinnedLabel-" : "fileGroupPreviewLabel-") + sample.state
            visible: sample.mode === "masonry"
            x: previewIcon.x + previewIcon.width + sample.inset
            y: sample.hostWindow.centerPx(sample.height, height)
            width: Math.max(0, sample.width - x - sample.inset)
            height: sample.hostWindow.snapPx(fileName.height)
            radius: sample.hostWindow.snapPx(3)
            color: sample.palette.entryMasonryLabelColor(sample.selected, sample.current, sample.normal.background)
        }
        Text {
            id: fileName
            objectName: (sample.pinned ? "fileGroupPinnedName-" : "fileGroupPreviewName-") + sample.state
            x: previewIcon.x + previewIcon.width + sample.inset
            y: sample.hostWindow.centerPx(sample.height, height)
            width: Math.max(0, sample.width - x - sample.inset)
            text: String(sample.sampleData.previewName || "")
            font: !sample.gallery ? sample.hostWindow.font
                : sample.mode === "details" || sample.mode === "columns"
                    ? Qt.font({family: sample.gallery.metrics.panelFontFamily, pixelSize: sample.gallery.detailsNameFontPixelSize})
                    : sample.gallery.iconLabelFont
            color: sample.palette.entryNameColor(sample.directory, sample.selected,
                sample.patch.foreground, sample.patch.fileNameForeground)
            opacity: sample.contentOpacity
            elide: Text.ElideMiddle
            transform: Translate {
                x: sample.hostWindow.dialogPixelOffsetX(fileName, sample.hostWindow.contentItem)
                y: sample.hostWindow.dialogPixelOffsetY(fileName, sample.hostWindow.contentItem)
            }
        }
    }

    Component {
        id: fileGroupAppearanceDelegate
        Item {
            id: appearance
            readonly property var style: widget.previewStyle || ({})
            readonly property real rowHeight: hostWindow.capacityPx(Math.max(36,
                stateMetrics.height + overrideMetrics.height + 6))
            readonly property real gap: hostWindow.snapPx(8)
            readonly property real editWidth: hostWindow.capacityPx(Math.max(64, matrixLabelMetrics.advanceWidth(qsTr("Edit…")) + 18))
            readonly property font overrideFont: Qt.font({
                family: hostWindow.font.family, pixelSize: hostWindow.uiTextSize(11)
            })
            readonly property var overrideLabels: [qsTr("Inherited"), qsTr("Text override"),
                qsTr("Background override"), qsTr("Both overridden")]
            readonly property real stateWidth: hostWindow.capacityPx(Math.min(width * .38,
                Math.max(0, ...(widget.items || []).map(text => matrixLabelMetrics.advanceWidth(String(text))),
                    ...overrideLabels.map(text => overrideMetrics.advanceWidth(text))) + gap))
            FontMetrics { id: stateMetrics; font: hostWindow.font }
            FontMetrics { id: overrideMetrics; font: appearance.overrideFont }
            readonly property real naturalGroupHeight: iconButton.y + iconButton.height
            readonly property var resolved: hostWindow.iconProvider
                && typeof hostWindow.iconProvider.previewFileStyle === "function"
                ? hostWindow.iconProvider.previewFileStyle(String(widget.previewCatalog || ""), style,
                    {name: widget.previewName || "", isDir: widget.previewDirectory === true, isUp: widget.previewName === ".."}, 16, hostWindow.dpr) : ({})
            readonly property string previewIconUrl: String(resolved.icon || "")
            ZGN.GalleryIconResolver { id: appearanceIconResolver }
            readonly property var iconGroups: widget.iconGroups || []
            readonly property var colorRows: widget.previewRows || []
            readonly property string focusedIconID: {
                for (const group of iconGroups) {
                    const control = [group.headerControl, ...(group.children || [])]
                        .find(item => item && item.focused === true)
                    if (control)
                        return String(control.id)
                }
                return ""
            }
            onFocusedIconIDChanged: if (focusedIconID) iconPicker.open()

            ListView {
                id: previewList
                objectName: "fileGroupPreviewList"
                width: appearance.width
                height: count * appearance.rowHeight
                interactive: false
                model: widget.items || []
                delegate: Item {
                    id: previewRow
                    required property int index
                    required property string modelData
                    readonly property var components: (colorEdit.colorField || {}).colorComponents || ({})
                    readonly property int overrideIndex: (components.foreground ? 1 : 0) + (components.background ? 2 : 0)
                    readonly property real captionHeight: hostWindow.capacityPx(stateLabel.implicitHeight)
                        + hostWindow.capacityPx(overrideLabel.implicitHeight)
                    width: previewList.width
                    height: appearance.rowHeight
                    Text {
                        id: stateLabel
                        objectName: "fileGroupPreviewState-" + previewRow.index
                        width: appearance.stateWidth - appearance.gap
                        y: hostWindow.centerPx(parent.height, previewRow.captionHeight)
                        text: previewRow.modelData
                        font: hostWindow.font
                        color: hostWindow.mutedText
                        elide: Text.ElideRight
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(stateLabel, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(stateLabel, hostWindow.contentItem)
                        }
                    }
                    Text {
                        id: overrideLabel
                        objectName: "fileGroupPreviewOverride-" + previewRow.index
                        x: stateLabel.x
                        y: stateLabel.y + hostWindow.capacityPx(stateLabel.implicitHeight)
                        width: stateLabel.width
                        text: appearance.overrideLabels[previewRow.overrideIndex]
                        font: appearance.overrideFont
                        color: hostWindow.mutedText
                        elide: Text.ElideRight
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(overrideLabel, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(overrideLabel, hostWindow.contentItem)
                        }
                    }
                    FileGroupPreviewSample {
                        hostWindow: widgetRoot.hostWindow
                        sampleData: widgetRoot.widget
                        style: appearance.style
                        iconUrl: appearance.previewIconUrl
                        iconResolver: appearanceIconResolver
                        iconKey: String(appearance.resolved.iconKey || "")
                        state: previewRow.index
                        x: appearance.stateWidth
                        y: hostWindow.centerPx(parent.height, height)
                        width: hostWindow.snapPx(Math.max(1, parent.width - x - appearance.editWidth - appearance.gap))
                        height: hostWindow.snapPx(parent.height - 6)
                    }
                    Loader {
                        id: colorEdit
                        readonly property var colorField: appearance.colorRows[previewRow.index]
                        active: !!colorField
                        x: hostWindow.snapPx(parent.width - width)
                        width: appearance.editWidth
                        height: previewRow.height
                        Component.onCompleted: setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {
                            hostWindow: widgetRoot.hostWindow,
                            widget: Qt.binding(() => Object.assign({}, colorEdit.colorField,
                                {previewState: previewRow.modelData})),
                            x: 0, y: 0,
                            width: Qt.binding(() => colorEdit.width),
                            height: Qt.binding(() => colorEdit.height)
                        })
                    }
                }
            }
            Text {
                id: problem
                objectName: "fileGroupPreviewProblem"
                visible: text !== ""
                y: previewList.height + appearance.gap
                width: appearance.width
                text: String(widget.text || "")
                font: hostWindow.font
                color: hostWindow.mutedText
                wrapMode: Text.Wrap
                transform: Translate {
                    x: hostWindow.dialogPixelOffsetX(problem, hostWindow.contentItem)
                    y: hostWindow.dialogPixelOffsetY(problem, hostWindow.contentItem)
                }
            }
            DialogButton {
                id: iconButton
                objectName: "fileGroupChangeIcon"
                hostWindow: widgetRoot.hostWindow
                y: hostWindow.snapPx((problem.visible ? problem.y + problem.height : previewList.height) + appearance.gap)
                text: qsTr("Change icon…")
                enabled: appearance.iconGroups.length > 0
                onClicked: iconPicker.open()
            }
            Popup {
                id: iconPicker
                readonly property PopupKeyContext keyContext: PopupKeyContext {
                    popup: iconPicker
                }
                objectName: "fileGroupIconSettings"
                parent: Overlay.overlay
                focus: true
                width: hostWindow.snapPx(Math.min(540, parent.width - 32))
                height: hostWindow.snapPx(Math.min(420, parent.height - 32))
                x: hostWindow.centerPx(parent.width, width)
                y: hostWindow.centerPx(parent.height, height)
                padding: hostWindow.snapPx(12)
                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                background: Rectangle {
                    color: widgetRoot.dialogColors.dialogBg
                    border.width: hostWindow.separatorWidth
                    border.color: widgetRoot.dialogColors.controlBorder
                    radius: hostWindow.snapPx(8)
                }
                contentItem: Loader {
                    active: iconPicker.visible
                    sourceComponent: SemanticGroupViewport {
                        hostWindow: widgetRoot.hostWindow
                        widget: {
                            const first = appearance.iconGroups[0] || {}
                            return {id: "filegroup-icon-settings", x: first.x, y: first.y,
                                children: appearance.iconGroups, localScrollOnly: true, focused: true}
                        }
                    }
                }
            }
        }
    }

    Component {
        id: fileGroupSampleDelegate
        Item {
            id: samplesRoot
            readonly property var style: widgetRoot.widget.previewStyle || ({})
            readonly property int columns: width < 560 ? 2 : 4
            readonly property real tileWidth: widgetRoot.hostWindow.snapPx((width - (columns - 1)*8) / columns)
            readonly property var resolved: widgetRoot.hostWindow.iconProvider
                && typeof widgetRoot.hostWindow.iconProvider.previewFileStyle === "function"
                ? widgetRoot.hostWindow.iconProvider.previewFileStyle(String(widgetRoot.widget.previewCatalog || ""), style,
                    {name: widgetRoot.widget.previewName || "", isDir: widgetRoot.widget.previewDirectory === true,
                     isUp: widgetRoot.widget.previewName === ".."},
                    16, widgetRoot.hostWindow.dpr) : ({})
            ZGN.GalleryIconResolver { id: pinnedIconResolver }
            readonly property string iconUrl: String(resolved.icon || "")
            Repeater {
                model: widgetRoot.widget.items || []
                delegate: Item {
                    id: sampleTile
                    required property int index
                    required property string modelData
                    x: (index % samplesRoot.columns) * (samplesRoot.tileWidth + 8)
                    y: Math.floor(index / samplesRoot.columns) * 48
                    width: samplesRoot.tileWidth; height: 44
                    Text {
                        x: 4; width: parent.width - 8; height: 18
                        text: sampleTile.modelData; font: widgetRoot.hostWindow.font
                        color: widgetRoot.hostWindow.mutedText; elide: Text.ElideRight
                    }
                    FileGroupPreviewSample {
                        hostWindow: widgetRoot.hostWindow
                        sampleData: widgetRoot.widget
                        style: samplesRoot.style
                        iconUrl: samplesRoot.iconUrl
                        iconResolver: pinnedIconResolver
                        iconKey: String(samplesRoot.resolved.iconKey || "")
                        state: sampleTile.index
                        pinned: true
                        y: hostWindow.snapPx(19)
                        width: parent.width
                        height: hostWindow.snapPx(25)
                    }
                }
            }
            Text {
                x: 0; y: samplesRoot.columns === 2 ? 96 : 48; width: parent.width; height: 16
                text: String(widgetRoot.widget.text || ""); font: widgetRoot.hostWindow.font
                color: widgetRoot.hostWindow.mutedText; elide: Text.ElideRight
            }
        }
    }

    Component {
        id: fileGroupsOverviewDelegate
        Item {
            readonly property var childrenData: widgetRoot.widget.children || []
            readonly property bool hasColorTheme: childrenData.some(w => w.layoutRole === "overview-color-theme" && w.visible !== false)
            Loader {
                id: overviewTheme
                readonly property var projection: parent.childrenData.find(w => w.layoutRole === "overview-theme") || ({})
                x: 0; y: 0; width: Math.min(parent.width * (parent.hasColorTheme ? .34 : .58), 300); height: 34
                Component.onCompleted: setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {hostWindow: widgetRoot.hostWindow, widget: Qt.binding(() => overviewTheme.projection)})
                onLoaded: { item.x = 0; item.y = 0; item.width = Qt.binding(() => overviewTheme.width); item.height = Qt.binding(() => overviewTheme.height) }
            }
            Loader {
                id: overviewColors
                readonly property var projection: parent.childrenData.find(w => w.layoutRole === "overview-color-theme") || ({})
                active: parent.hasColorTheme
                visible: active
                x: overviewTheme.width + 8; y: 0
                width: active ? Math.min(parent.width * .34, 300) : 0
                height: 34
                Component.onCompleted: if (active) setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {hostWindow: widgetRoot.hostWindow, widget: Qt.binding(() => overviewColors.projection)})
                onLoaded: { item.x = 0; item.y = 0; item.width = Qt.binding(() => overviewColors.width); item.height = Qt.binding(() => overviewColors.height) }
            }
            Text {
                x: (parent.hasColorTheme ? overviewColors.x + overviewColors.width : overviewTheme.width) + 12; y: 0
                width: Math.max(0,parent.width-x); height: 34
                text: (overviewTable.projection.searchText ? "Search: " + overviewTable.projection.searchText : "Type to search groups")
                font: widgetRoot.hostWindow.font
                color: widgetRoot.hostWindow.mutedText
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                MouseArea { anchors.fill: parent; onClicked: widgetRoot.hostWindow.action({target: overviewTable.projection.id,action:"control.focus"}) }
            }
            Loader {
                id: overviewTable
                readonly property var projection: parent.childrenData.find(w => w.layoutRole === "overview-table") || ({})
                x: 0; y: 44; width: parent.width; height: Math.max(1, actionFlow.y - y - 10)
                Component.onCompleted: setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {hostWindow: widgetRoot.hostWindow, widget: Qt.binding(() => overviewTable.projection)})
                onLoaded: { item.x = 0; item.y = 0; item.width = Qt.binding(() => overviewTable.width); item.height = Qt.binding(() => overviewTable.height) }
            }
            Flow {
                id: actionFlow
                x: 0; y: parent.height - height
                width: parent.width
                spacing: widgetRoot.hostWindow.snapPx(6)
                Repeater {
                    model: (parent.parent.childrenData.find(w => w.layoutRole === "overview-actions") || {}).children || []
                    delegate: Loader {
                        id: actionLoader
                        required property var modelData
                        required property int index
                        readonly property var projected: index === 7
                            ? Object.assign({}, modelData, {iconName:"rotate-ccw"})
                            : index < 2 ? modelData : Object.assign({},modelData,{
                            text:"",hotkey:"",toolTipText:String(modelData.text || ""),iconName:["plus","pencil","copy","trash-2","chevron-up","chevron-down","menu"][index] || "menu"})
                        width: widgetRoot.hostWindow.snapPx(index === 7 ? 180 : index < 2 ? 80 : 34); height: 34
                        Component.onCompleted: setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {hostWindow: widgetRoot.hostWindow, widget: Qt.binding(() => actionLoader.projected)})
                        onLoaded: { item.x = 0; item.y = 0; item.width = Qt.binding(() => actionLoader.width); item.height = Qt.binding(() => actionLoader.height) }
                    }
                }
            }
        }
    }

    Component {
        id: tableDelegate
        Item {
            id: tableControl
            enabled: widget.disabled !== true
            objectName: "dialogWidget-" + widget.id + "Table"
            readonly property var columns: widget.columns || []
            readonly property bool settingsNavigation: widget.settingsNavigation === true
            readonly property real rowHeight: hostWindow.snapPx(settingsNavigation
                ? Math.max(32, hostWindow.uiTextSize(13) + 18) : hostWindow.ch + 8)
            readonly property real cellInset: hostWindow.snapPx(settingsNavigation ? 9 : 6)
            function categoryColor(icon) {
                const colors = {palette:"#a980dc", "circle-play":"#69b968",
                    "panels-top-left":"#619fe4", "columns-2":"#619fe4",
                    "hard-drive":"#a0a8b4", "copy":"#e1a04f", "files":"#e1a04f",
                    "file-pen-line":"#e1a04f", "file-code":"#66bfa7", "keyboard":"#a0a8b4",
                    "square-terminal":"#7ba88d", "clock-3":"#c588ce", "file-type":"#579ee8",
                    "network":"#56b2dc", "globe":"#56b2dc", "info":"#579ee8",
                    "refresh-cw":"#69b968", "download":"#69b968", "plug":"#e1a04f",
                    "sparkles":"#bf86df", "monitor":"#579ee8", "image":"#66bfa7",
                    "type":"#e1a04f", "file-cog":"#a0a8b4"}
                return colors[icon] || "#579ee8"
            }
            readonly property real availableWidth: width - (tableScrollBar.visible ? tableScrollBar.width : 0)
                - (settingsNavigation ? hostWindow.snapPx(8) : 0)
            Rectangle {
                objectName: "dialogWidget-" + widget.id + "TableBackground"
                anchors.fill: parent
                color: tableControl.settingsNavigation ? "transparent" : widgetRoot.dialogColors.controlPressedBg
                radius: hostWindow.snapPx(4)
            }
            function columnWidth(index) {
                let weight = 0
                for (const col of columns) weight += Math.max(8, Number(col.width) > 0 ? Number(col.width) : Number(col.minWidth || 24))
                return hostWindow.snapPx(availableWidth * Math.max(8, Number(columns[index].width) > 0 ? Number(columns[index].width) : Number(columns[index].minWidth || 24)) / Math.max(1, weight))
            }
            function columnX(index) {
                let result = 0
                for (let i = 0; i < index; ++i) result += columnWidth(i)
                return result
            }
            Text {
                id: tableSearch
                objectName: "dialogWidget-" + widget.id + "TableSearch"
                visible: widget.quickSearch === true && widget.layoutRole !== "overview-table"
                width: parent.width
                height: visible ? tableControl.rowHeight : 0
                text: widget.searchText ? "Search: " + widget.searchText : "Type to search"
                font: hostWindow.font
                color: hostWindow.textColor
                verticalAlignment: Text.AlignVCenter
                transform: Translate {
                    x: hostWindow.dialogPixelOffsetX(tableSearch, hostWindow.contentItem)
                    y: hostWindow.dialogPixelOffsetY(tableSearch, hostWindow.contentItem)
                }
                MouseArea { anchors.fill: parent; onClicked: hostWindow.action({target: widget.id, action: "control.focus"}) }
            }
            Item {
                id: tableHeader
                y: tableSearch.height
                width: parent.width
                height: widget.showHeader === false ? 0 : tableControl.rowHeight
                visible: height > 0
                Repeater {
                    model: tableControl.columns
                    Text {
                        id: headerText
                        required property var modelData
                        required property int index
                        objectName: "dialogWidget-" + widget.id + "TableHeader-" + index
                        x: tableControl.columnX(index) + hostWindow.snapPx(6)
                        width: Math.max(0, tableControl.columnWidth(index) - hostWindow.snapPx(12))
                        height: tableHeader.height
                        text: modelData.title + (widget.sortColumn === index ? (widget.sortAscending ? " ↑" : " ↓") : "")
                        font: hostWindow.font
                        color: hostWindow.textColor
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(headerText, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(headerText, hostWindow.contentItem)
                        }
                        MouseArea { anchors.fill: parent; enabled: widget.sortable !== false; onClicked: hostWindow.action({target: widget.id, action: "control.sort", index: headerText.index}) }
                    }
                }
            }
            ListView {
                id: tableRows
                objectName: "dialogWidget-" + widget.id + "TableRows"
                y: tableHeader.y + tableHeader.height
                width: parent.width
                height: Math.max(0, parent.height - y)
                clip: true
                model: SemanticChildrenModel { widgets: widgetRoot.widget.rows || [] }
                currentIndex: Number(widget.cursor || 0)
                highlightFollowsCurrentItem: false
                onCurrentIndexChanged: if (!tableWheel.running) positionViewAtIndex(currentIndex, ListView.Contain)
                interactive: contentHeight > height
                DialogWheelScroll {
                    id: tableWheel
                    viewport: tableRows
                    hostWindow: widgetRoot.hostWindow
                    rowHeight: tableControl.rowHeight
                    property real rowRemainder: 0
                    onScrolled: rows => {
                        if (widget.layoutRole === "overview-table" || tableControl.settingsNavigation || widget.disabled === true)
                            return
                        rowRemainder += rows
                        const wholeRows = Math.trunc(rowRemainder)
                        if (wholeRows !== 0) {
                            rowRemainder -= wholeRows
                            hostWindow.action({target: widget.id, action: "control.scroll", delta: wholeRows}, true)
                        }
                    }
                }
                // Passive hover/help/mark updates must not snap back to the
                // keyboard cursor while the user scrolls the list independently.
                onModelChanged: if (widget.layoutRole !== "overview-table" && !tableControl.settingsNavigation)
                    Qt.callLater(function() { positionViewAtIndex(currentIndex, ListView.Contain) })
                pixelAligned: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: F4ScrollBar {
                    id: tableScrollBar
                    objectName: "dialogWidget-" + widget.id + "TableScrollBar"
                    hostWindow: widgetRoot.hostWindow
                    policy: ScrollBar.AlwaysOn
                    visible: tableRows.contentHeight > tableRows.height
                }
                delegate: Rectangle {
                    id: tableRow
                    objectName: "dialogWidget-" + widget.id + "TableRow-" + index
                    radius: hostWindow.snapPx(tableControl.settingsNavigation ? 8 : 4)
                    required property var widgetData
                    readonly property var modelData: widgetData
                    required property int index
                    width: tableControl.availableWidth
                    height: tableControl.rowHeight
                    color: index === tableRows.currentIndex && (widget.layoutRole !== "rename-preview" || widget.focused)
                        ? (tableControl.settingsNavigation ? widgetRoot.dialogColors.controlHoverBg : widgetRoot.dialogColors.selectedBg) : "transparent"
                    readonly property string iconName: (widget.itemIcons || [])[index] || ""
                    readonly property bool filePreview: widget.layoutRole === "overview-table"
                    readonly property bool separator: !!modelData.separator
                    readonly property var appearance: modelData.appearance || ({})
                    readonly property bool marked: modelData.marked === true
                    readonly property bool cursor: index === tableRows.currentIndex
                    readonly property var patch: (marked ? (cursor ? appearance.selectedCursor : appearance.selected)
                                                         : (cursor ? appearance.cursor : appearance.normal)) || ({})
                    readonly property var iconChoice: (appearance.iconChoices || {})[String(widget.previewCatalog || "")] || ({})
                    readonly property var resolvedPreview: filePreview && !separator && hostWindow.iconProvider
                        && typeof hostWindow.iconProvider.previewFileStyle === "function"
                        ? hostWindow.iconProvider.previewFileStyle(String(widget.previewCatalog || ""), appearance,
                            {name: modelData.sampleName || "", isDir: modelData.directory === true}, 16, hostWindow.dpr) : ({})
                    readonly property bool dimmed: ((widget.itemStates || [])[index] || {}).dimmed === true
                    readonly property color foregroundColor: dimmed ? hostWindow.mutedText : hostWindow.textColor
                    readonly property real iconSpace: filePreview || iconName !== ""
                        ? hostWindow.snapPx(tableControl.settingsNavigation ? 27 : 24) : 0
                    Rectangle {
                        objectName: "settingsCategoryIconBadge-" + tableRow.index
                        visible: tableControl.settingsNavigation && tableRow.iconName !== ""
                        x: tableControl.cellInset
                        y: hostWindow.snapPx((tableRow.height - height) / 2)
                        width: hostWindow.snapPx(20); height: width
                        radius: hostWindow.snapPx(5)
                        antialiasing: true
                        color: "#18191b"
                        gradient: Gradient {
                            GradientStop { position: 0; color: "#28292b" }
                            GradientStop { position: 1; color: "#111214" }
                        }
                        border.width: 1 / hostWindow.dpr
                        border.color: "#38393b"
                        opacity: tableRow.dimmed ? 0.35 : 1
                    }
                    Repeater {
                        model: tableRow.filePreview && !tableRow.separator ? Math.max(0, tableControl.columns.length - 1) : 0
                        Rectangle {
                            required property int index
                            x: tableControl.columnX(index + 1)
                            width: 1 / hostWindow.dpr
                            height: tableRow.height
                            color: widgetRoot.dialogColors.controlBorder
                        }
                    }
                    Rectangle {
                        x: 0; y: 0; width: tableControl.columnWidth(0); height: parent.height
                        visible: tableRow.filePreview && !tableRow.separator
                        color: tableRow.patch.background || (tableRow.cursor ? widgetRoot.dialogColors.selectedBg : "transparent")
                    }
                    Impl.IconImage {
                        objectName: "dialogWidget-" + widget.id + "TableItemIcon-" + tableRow.index
                        x: hostWindow.snapPx(tableControl.settingsNavigation ? 11 : 6)
                        y: hostWindow.snapPx((tableRow.height - height) / 2)
                        width: hostWindow.snapPx(16)
                        height: width
                        visible: !tableRow.separator && (tableRow.iconName !== "" || (tableRow.filePreview && !!tableRow.resolvedPreview.icon))
                        source: tableRow.filePreview && visible
                                ? tableRow.resolvedPreview.icon
                                : visible ? hostWindow.lucideIconSource(tableRow.iconName, 16,
                                    tableControl.settingsNavigation && !tableRow.dimmed
                                        ? tableControl.categoryColor(tableRow.iconName) : tableRow.foregroundColor) : ""
                        sourceSize: Qt.size(width * hostWindow.dpr, height * hostWindow.dpr)
                        color: tableRow.filePreview && tableRow.appearance.tintIcon === true && widget.previewCatalog !== "system"
                            ? (tableRow.patch.foreground || tableRow.foregroundColor) : "transparent"
                        fillMode: Image.PreserveAspectFit
                    }
                    Repeater {
                        model: tableControl.columns
                        Text {
                            id: cellText
                            required property int index
                            objectName: "dialogWidget-" + widget.id + "TableCell-" + tableRow.index + "-" + index
                            readonly property real iconSpace: index === 0 && !tableRow.separator ? tableRow.iconSpace : 0
                            x: tableControl.columnX(index) + tableControl.cellInset + iconSpace
                            width: tableRow.separator && index === 0 ? tableControl.availableWidth - 2 * tableControl.cellInset
                                : Math.max(0, tableControl.columnWidth(index) - 2 * tableControl.cellInset - iconSpace)
                            height: tableRow.height
                            readonly property var matches: (tableRow.modelData.matches || [])[index] || []
                            textFormat: matches.length ? Text.StyledText : Text.PlainText
                            text: {
                                const value = String(tableRow.modelData.cells[index] || "")
                                const offset = (widget.columnOffsets || [])[index] || 0
                                if (!offset && !matches.length) return value
                                const letters = Array.from(value)
                                if (!matches.length) return letters.slice(offset).join("")
                                let result = "", start = offset
                                function escaped(first, last) {
                                    return hostWindow.richTextEscape(letters.slice(first, last).join("")).replace(/ /g, "&nbsp;")
                                }
                                for (const match of matches) {
                                    if (match.End <= start) continue
                                    const from = Math.max(start, match.Start)
                                    result += escaped(start, from) + '<font color="' + widgetRoot.dialogColors.dialogAccent
                                           + '">' + escaped(from, match.End) + '</font>'
                                    start = match.End
                                }
                                return result + escaped(start, letters.length)
                            }
                            visible: !tableRow.separator || index === 0
                            font: Qt.font({family: hostWindow.font.family, pixelSize: hostWindow.font.pixelSize,
                                bold: tableRow.separator || (tableControl.settingsNavigation && tableRow.cursor)})
                            color: index === 0 && tableRow.filePreview && !tableRow.separator
                                ? widgetRoot.fileGroupPreviewTextColor(tableRow.patch, tableRow.marked,
                                                                       tableRow.modelData.directory === true)
                                : tableRow.foregroundColor
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                            transform: Translate {
                                x: hostWindow.dialogPixelOffsetX(cellText, hostWindow.contentItem)
                                y: hostWindow.dialogPixelOffsetY(cellText, hostWindow.contentItem)
                            }
                        }
                    }
                }
            }
            SemanticListPointer {
                objectName: "dialogWidget-" + widget.id + "TablePointer"
                hostWindow: widgetRoot.hostWindow
                widget: widgetRoot.widget
                view: tableRows
                rowAction: widgetRoot.tableRowAction
                keyboardNavigation: widgetRoot.tableKeyboardNavigation
                y: tableRows.y
                width: tableControl.availableWidth
                height: tableRows.height
                activateOnDoubleClick: true
            }
            // A single overlay keeps column boundaries continuous while rows scroll.
            Repeater {
                model: Math.max(0, tableControl.columns.length - 1)
                Rectangle {
                    id: tableDivider
                    required property int index
                    objectName: "dialogWidget-" + widget.id + "TableDivider-" + (index + 1)
                    x: tableControl.columnX(index + 1)
                    y: tableHeader.y
                    width: 1 / hostWindow.dpr
                    height: hostWindow.snapPx(Math.max(0, tableControl.height - y))
                    visible: widget.layoutRole !== "overview-table"
                    color: widgetRoot.dialogColors.controlBorder
                    z: 3
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(tableDivider, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(tableDivider, hostWindow.contentItem)
                    }
                }
            }
        }
    }

    Component {
        id: textDelegate
        Text {
            id: dialogText
            objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                        + "Text"
            text: widget.iconName ? "" : (widget.wrapText === true || !widget.hotkey
                  ? String(widget.text || widget.typeName || "")
                  : hostWindow.mnemonicTextWithAccent(widget.text || widget.typeName, widget.hotkey, widgetRoot.dialogColors.dialogAccent))
            textFormat: widget.wrapText === true || !widget.hotkey ? Text.PlainText : Text.StyledText
            wrapMode: widget.wrapText === true ? Text.Wrap : Text.NoWrap
            readonly property bool labelEnabled: enabled && widget.disabled !== true
            color: labelEnabled ? hostWindow.textColor : hostWindow.mutedText
            opacity: labelEnabled ? 1.0 : 0.55
            font: hostWindow.font
            elide: widget.inlineCaption || widget.wrapText === true ? Text.ElideNone : Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: widgetRoot.leftAlignText ? Text.AlignLeft
                : widget.horizontalAlignment === "center" ? Text.AlignHCenter
                : widget.horizontalAlignment === "right" ? Text.AlignRight : Text.AlignLeft
            TapHandler {
                enabled: dialogText.labelEnabled && !!widgetRoot.widget.focusTarget
                onTapped: widgetRoot.hostWindow.action({target: widgetRoot.widget.focusTarget, action: "control.focus"})
            }
            HostPixelAlignedImage {
                objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "TextIcon"
                hostWindow: widgetRoot.hostWindow
                y: hostWindow.centerPx(parent.height, height)
                width: hostWindow.snapPx(16)
                height: width
                visible: !!widget.iconName
                source: visible ? hostWindow.lucideIconSource(widget.iconName, 16, dialogText.color) : ""
                sourceSize: Qt.size(width * hostWindow.dpr, height * hostWindow.dpr)
            }
            transform: Translate {
                x: hostWindow.dialogPixelOffsetX(
                       dialogText, hostWindow.contentItem)
                y: hostWindow.dialogPixelOffsetY(
                       dialogText, hostWindow.contentItem)
            }
        }
    }

    Component {
        id: separatorDelegate
        Item {
            id: separatorControl
            readonly property bool hasCaption: String(widget.text || "").length > 0
            readonly property real captionGap: hostWindow.snapPx(8)

            readonly property Item caption: checkCaption.active ? checkCaption : separatorCaption
            Loader {
                id: checkCaption
                active: widget.kind === "checkbox"
                sourceComponent: checkboxDelegate
                width: item ? Math.min(separatorControl.width,
                    hostWindow.capacityPx(item.contentItem.implicitWidth + item.leftPadding + item.rightPadding)) : 0
                height: separatorControl.height
                x: hostWindow.snapPx((separatorControl.width - width) / 2)
            }

            Text {
                id: separatorCaption
                objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "SeparatorText"
                x: hostWindow.snapPx((separatorControl.width - width) / 2)
                y: hostWindow.snapPx((separatorControl.height - height) / 2)
                width: Math.min(hostWindow.capacityPx(implicitWidth), separatorControl.width)
                height: Math.ceil(implicitHeight * hostWindow.dpr) / hostWindow.dpr
                visible: separatorControl.hasCaption && !checkCaption.active
                text: String(widget.text || "")
                textFormat: Text.PlainText
                font: hostWindow.font
                color: hostWindow.mutedText
                elide: Text.ElideRight
                transform: Translate {
                    x: hostWindow.dialogPixelOffsetX(separatorCaption, hostWindow.contentItem)
                    y: hostWindow.dialogPixelOffsetY(separatorCaption, hostWindow.contentItem)
                }
            }

            Repeater {
                model: 2
                Rectangle {
                    id: separatorLine
                    required property int index
                    objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "SeparatorLine-" + index
                    x: index === 0 ? 0
                        : hostWindow.snapPx(separatorControl.caption.x + separatorControl.caption.width + separatorControl.captionGap)
                    y: hostWindow.snapPx((separatorControl.height - height) / 2)
                    width: hostWindow.snapPx(Math.max(0, separatorControl.hasCaption
                        ? (index === 0 ? separatorControl.caption.x - separatorControl.captionGap
                           : separatorControl.width - x)
                        : (index === 0 ? separatorControl.width : 0)))
                    height: 1 / hostWindow.dpr
                    visible: width > 0
                    color: widgetRoot.dialogColors.controlBorder
                    MouseArea {
                        anchors.centerIn: parent
                        width: parent.width
                        height: separatorControl.height
                        enabled: widget.activateRule === true
                        onClicked: hostWindow.action({target: widget.id, action: "control.activate"})
                    }
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(separatorLine, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(separatorLine, hostWindow.contentItem)
                    }
                }
            }
        }
    }

    Component {
        id: multilineDelegate
        DialogMultiLineEdit {
            objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "MultiLine"
            hostWindow: widgetRoot.hostWindow
            widget: widgetRoot.widget
        }
    }

    Component {
        id: editDelegate
        DialogTextField {
            objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                        + "Edit"
            hostWindow: widgetRoot.hostWindow
            widget: widgetRoot.widget
        }
    }

    Component {
        id: associationButtonRow
        Row {
            spacing: hostWindow.snapPx(4)
            Repeater {
                model: SemanticChildrenModel { widgets: widgetRoot.widget.children || [] }
                delegate: DialogButton {
                    id: actionButton
                    required property var widgetData
                    objectName: "dialogWidget-" + hostWindow.cleanText(widgetData.id) + "Button"
                    hostWindow: widgetRoot.hostWindow
                    variant: "tool"
                    toolTipText: hostWindow.cleanText(widgetData.text)
                    enabled: widgetData.disabled !== true
                    semanticFocus: widgetData.focused === true
                    width: hostWindow.snapPx(28)
                    height: width
                    iconSource: hostWindow.lucideIconSource(widgetData.iconName, iconSize,
                        enabled ? hostWindow.textColor : hostWindow.mutedText)
                    contentItem: Item {
                        HostPixelAlignedImage {
                            objectName: actionButton.objectName + "Icon"
                            hostWindow: widgetRoot.hostWindow
                            width: hostWindow.snapPx(actionButton.iconSize)
                            height: width
                            x: hostWindow.centerPx(parent.width, width)
                            y: hostWindow.centerPx(parent.height, height)
                            source: actionButton.iconSource
                            sourceSize: Qt.size(actionButton.iconSize, actionButton.iconSize)
                            smooth: false
                        }
                    }
                    onClicked: hostWindow.action({target: widgetData.id, action: "control.activate"})
                }
            }
        }
    }

    Component {
        id: buttonDelegate
        DialogButton {
            objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                        + "Button"
            hostWindow: widgetRoot.hostWindow
            text: hostWindow.cleanText(widget.text)
            toolTipText: hostWindow.cleanText(widget.toolTipText)
            variant: widget.variant || "standard"
            flat: widget.flat === true
            cornerRadius: widget.cornerRadius !== undefined ? widget.cornerRadius : 4
            iconSource: widget.iconName
                ? hostWindow.lucideIconSource(widget.iconName, 14, hostWindow.textColor) : ""
            mnemonicHotkey: hostWindow.cleanText(widget.hotkey)
            enabled: widget.disabled !== true
            semanticFocus: widget.focused === true
            onClicked: widgetRoot.buttonAction()
        }
    }

    Component {
        id: checkboxDelegate
        DialogCheckBox {
            objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                        + "CheckBox"
            hostWindow: widgetRoot.hostWindow
            font: widgetRoot.groupHeading
                ? Qt.font({family: hostWindow.font.family, pixelSize: hostWindow.font.pixelSize,
                           italic: hostWindow.font.italic, bold: true})
                : hostWindow.font
            text: hostWindow.cleanText(widget.text)
            leadingIconName: widgetRoot.headingIconName
            fitFocusFrameToLabel: widgetRoot.groupHeading
            Binding on rightPadding {
                when: widget.layoutRole === "highlighting-option"
                      || widget.layoutRole === "highlighting-option-last"
                value: 0
            }
            mnemonicHotkey: hostWindow.cleanText(widget.hotkey)
            checked: widget.state === 1
            tristate: widget.threeState === true
            enabled: widget.disabled !== true
            semanticFocus: widget.focused === true
            onClicked: hostWindow.action({ "target": widget.id, "action": "control.toggle" })
        }
    }

    Component {
        id: progressDelegate
        DialogProgressBar {
            hostWindow: widgetRoot.hostWindow
            from: 0
            to: 100
            value: widget.percent || 0
        }
    }

    Component {
        id: choiceDelegate
        SemanticChoiceGroup {
            hostWindow: widgetRoot.hostWindow
            widget: widgetRoot.widget
        }
    }

    Component {
        id: listDelegate
        Item {
            id: listControl
            enabled: widget.disabled !== true
            objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                        + "ListBox"
            property bool semanticFocus: widget.focused === true && widget.disabled !== true
            Rectangle {
                objectName: "dialogWidget-" + widget.id + "ListBackground"
                anchors.fill: parent
                color: widgetRoot.dialogColors.controlPressedBg
                radius: hostWindow.snapPx(4)
            }
            ListView {
                id: listView
                objectName: "dialogWidget-" + widget.id + "ListView"
                anchors.fill: parent
                pixelAligned: true
                boundsBehavior: Flickable.StopAtBounds
                currentIndex: Number(widget.cursor || 0)
                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                interactive: contentHeight > height
                DialogWheelScroll {
                    viewport: listView
                    hostWindow: widgetRoot.hostWindow
                    rowHeight: listView.currentItem ? listView.currentItem.height : hostWindow.ch
                }
                ScrollBar.vertical: F4ScrollBar {
                    id: listScrollBar
                    objectName: "dialogWidget-" + widget.id + "ListScrollBar"
                    hostWindow: widgetRoot.hostWindow
                    policy: ScrollBar.AlwaysOn
                    visible: listView.contentHeight > listView.height
                }
                clip: true
                model: widget.items || []
                delegate: Rectangle {
                    id: listRow
                    objectName: "dialogWidget-" + widget.id + "ListRow-" + index
                    required property var modelData
                    required property int index
                    readonly property string iconName: (widget.itemIcons || [])[index] || ""
                    readonly property var itemState: (widget.itemStates || [])[index] || ({})
                    readonly property var field: (widget.itemFields || [])[index] || ({})
                    readonly property bool hasField: String(field.name || "") !== ""
                    function markedText(value, mask) {
                        if (!mask) return value
                        const letters = Array.from(value)
                        let result = ""
                        for (let i = 0; i < letters.length;) {
                            let end = i + 1
                            while (end < letters.length && mask[end] === mask[i]) ++end
                            const part = hostWindow.richTextEscape(letters.slice(i, end).join(""))
                            result += mask[i] === "1" ? '<font color="' + widgetRoot.dialogColors.dialogAccent + '">' + part + '</font>' : part
                            i = end
                        }
                        return result
                    }
                    readonly property real fieldWidth: hasField
                        ? hostWindow.snapPx(Math.min(hostWindow.pxW(widget.fieldColumnWidth || 1), width * 0.45)) : 0
                    readonly property bool checkable: itemState.checkable === true
                    readonly property real contentOpacity: itemState.dimmed === true ? 0.75 : 1
                    width: listView.width - (listScrollBar.visible ? listScrollBar.width : 0)
                    height: widget.wrapText === true
                            ? hostWindow.snapPx(Math.max(21, listRowText.contentHeight,
                                                       hasField ? listFieldText.contentHeight : 0) + 12)
                            : hostWindow.snapPx(Math.max(21, hostWindow.ch))
                    radius: 4
                    color: widget.readOnly === true ? "transparent"
                           : index === widget.cursor && listControl.semanticFocus
                           ? widgetRoot.dialogColors.selectedBg
                           : index === widget.cursor || listHover.hovered
                             ? widgetRoot.dialogColors.controlHoverBg : "transparent"
                    // Keyboard repeat can outrun a color fade. Show the Go-owned
                    // cursor immediately, without fading the old and new rows.
                    F4CheckBox {
                        objectName: "dialogWidget-" + widget.id + "ListCheck-" + listRow.index
                        hostWindow: widgetRoot.hostWindow
                        x: hostWindow.snapPx(8)
                        y: 0
                        width: hostWindow.snapPx(18)
                        height: listRow.height
                        visible: listRow.checkable
                        checked: listRow.itemState.checked === true
                        opacity: listRow.contentOpacity
                        // The viewport owns pointer gestures and sends intent to Go.
                        // This control only presents the acknowledged row state.
                        enabled: false
                        contentItem: Item {}
                    }
                    HostPixelAlignedImage {
                        objectName: "dialogWidget-" + widget.id + "ListItemIcon-" + listRow.index
                        hostWindow: widgetRoot.hostWindow
                        x: hostWindow.snapPx(listRow.checkable ? 34 : 8)
                        opacity: listRow.contentOpacity
                        y: hostWindow.snapPx((listRow.height - height) / 2)
                        width: hostWindow.snapPx(16)
                        height: width
                        visible: listRow.iconName !== ""
                        source: visible ? hostWindow.lucideIconSource(listRow.iconName, 16, hostWindow.textColor) : ""
                        sourceSize: Qt.size(width * hostWindow.dpr, height * hostWindow.dpr)
                    }
                    Text {
                        id: listFieldText
                        objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                                    + "ListItemFieldText-" + listRow.index
                        visible: listRow.hasField
                        x: hostWindow.snapPx(8)
                        width: listRow.fieldWidth
                        height: listRow.height
                        text: listRow.markedText(String(listRow.field.name || ""), listRow.field.nameMatches)
                        textFormat: listRow.field.nameMatches ? Text.StyledText : Text.PlainText
                        wrapMode: Text.Wrap
                        opacity: 0.75 * listRow.contentOpacity
                        color: hostWindow.textColor
                        font: hostWindow.font
                        verticalAlignment: Text.AlignTop
                        topPadding: hostWindow.snapPx(6)
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(listFieldText, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(listFieldText, hostWindow.contentItem)
                        }
                    }
                    Text {
                        id: listRowText
                        objectName: "dialogWidget-"
                                    + hostWindow.cleanText(widget.id)
                                    + "ListItemText-" + listRow.index
                        anchors.fill: parent
                        anchors.leftMargin: hostWindow.snapPx((listRow.iconName !== "" ? 32 : 8)
                                                               + (listRow.checkable ? 26 : 0)) + listRow.fieldWidth
                        opacity: listRow.contentOpacity
                        anchors.rightMargin: hostWindow.snapPx(8)
                        text: listRow.field.valueMatches ? listRow.markedText(listRow.hasField ? String(listRow.field.value) : String(modelData), listRow.field.valueMatches)
                              : listRow.hasField ? String(listRow.field.value || "")
                              : widget.wrapText === true || listRow.checkable ? String(modelData)
                              : hostWindow.mnemonicTextWithAccent(modelData, "", widgetRoot.dialogColors.dialogAccent)
                        textFormat: listRow.field.valueMatches ? Text.StyledText : widget.wrapText === true || listRow.checkable ? Text.PlainText : Text.StyledText
                        wrapMode: widget.wrapText === true ? Text.Wrap : Text.NoWrap
                        color: hostWindow.textColor
                        font: hostWindow.font
                        verticalAlignment: listRow.hasField ? Text.AlignTop : Text.AlignVCenter
                        topPadding: listRow.hasField ? hostWindow.snapPx(6) : 0
                        elide: widget.wrapText === true ? Text.ElideNone : Text.ElideRight
                        transform: Translate {
                            x: hostWindow.dialogPixelOffsetX(
                                   listRowText, hostWindow.contentItem)
                            y: hostWindow.dialogPixelOffsetY(
                                   listRowText, hostWindow.contentItem)
                        }
                    }
                    HoverHandler {
                        id: listHover
                        enabled: widget.readOnly !== true
                    }
                }
            }

            SemanticListPointer {
                objectName: "dialogWidget-" + widget.id + "ListPointer"
                hostWindow: widgetRoot.hostWindow
                widget: widgetRoot.widget
                view: listView
                checkboxLeft: hostWindow.snapPx(8)
                checkboxWidth: hostWindow.snapPx(18)
                width: listView.width - (listScrollBar.visible ? listScrollBar.width : 0)
                height: listView.height
            }

            Rectangle {
                id: listFocusFrame
                objectName: "dialogWidget-"
                            + hostWindow.cleanText(widget.id)
                            + "ListFocusFrame"
                readonly property color testBorderColor: border.color
                readonly property real testBorderWidth: border.width
                x: 0
                y: 0
                width: hostWindow.snapPx(listControl.width)
                height: hostWindow.snapPx(listControl.height)
                z: 2
                color: "transparent"
                radius: hostWindow.snapPx(4)
                border.width: listControl.semanticFocus
                              ? hostWindow.separatorWidth : 0
                border.color: listControl.semanticFocus
                              ? widgetRoot.dialogColors.dialogAccent
                              : widgetRoot.dialogColors.controlBorder
                transform: Translate {
                    x: hostWindow.dialogPixelOffsetX(
                           listFocusFrame, hostWindow.contentItem)
                    y: hostWindow.dialogPixelOffsetY(
                           listFocusFrame, hostWindow.contentItem)
                }

                Behavior on border.color {
                    ColorAnimation { duration: 90 }
                }
            }
        }
    }

    Component {
        id: comboDelegate
        DialogComboBox {
            objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                        + "ComboBox"
            hostWindow: widgetRoot.hostWindow
            widget: widgetRoot.widget
        }
    }

    Component {
        id: viewportDelegate
        SemanticGroupViewport {
            hostWindow: widgetRoot.hostWindow
            widget: widgetRoot.widget
        }
    }

    Component {
        id: fullPageTableDelegate
        Item {
            id: tablePage
            readonly property var tableWidget: (widgetRoot.widget.children || []).find(child => child.kind === "table") || ({})
            Loader {
                id: pageTable
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: pageActions.top
                anchors.bottomMargin: hostWindow.snapPx(12)
                Component.onCompleted: setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {
                    hostWindow: widgetRoot.hostWindow,
                    widget: Qt.binding(() => tablePage.tableWidget),
                    tableKeyboardNavigation: true,
                    x: 0, y: 0,
                    width: Qt.binding(() => pageTable.width),
                    height: Qt.binding(() => pageTable.height)
                })
            }
            Row {
                id: pageActions
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                spacing: hostWindow.snapPx(8)
                height: hostWindow.snapPx(Math.max(32, hostWindow.font.pixelSize + 16))
                Repeater {
                    model: SemanticChildrenModel { widgets: (widgetRoot.widget.children || []).filter(child => child.kind === "button") }
                    delegate: Loader {
                        id: pageAction
                        required property var widgetData
                        required property var labelData
                        width: Math.max(hostWindow.snapPx(80), hostWindow.pxW(widgetData.w || 1))
                        height: pageActions.height
                        Component.onCompleted: setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {
                            hostWindow: widgetRoot.hostWindow,
                            widget: Qt.binding(() => pageAction.widgetData),
                            x: 0, y: 0,
                            width: Qt.binding(() => pageAction.width),
                            height: Qt.binding(() => pageAction.height)
                        })
                    }
                }
            }
        }
    }

    Component {
        id: groupDelegate
        Item {
            id: groupContainer
            readonly property bool conditionGroup: widget.layoutRole === "condition-group"
            readonly property bool sectionHeading: widget.layoutRole === "section-header"
            readonly property string sectionIconName: sectionHeading ? String(widget.iconName || "") : ""
            readonly property real sectionIconInset: sectionIconName ? hostWindow.snapPx(16) + hostWindow.snapPx(9) : 0
            readonly property bool hasHeading: hostWindow.cleanText(widget.title) !== ""
            readonly property real headingHeight: hasHeading
                ? hostWindow.snapPx(widget.headerControl ? 32 : Math.max(22, matrixLabelMetrics.height)) : 0
            readonly property real headingGap: hostWindow.snapPx(10)
            readonly property real contentPadding: hostWindow.snapPx(12)
            TextMetrics {
                id: sectionTitleMetrics
                font: groupTitle.font
                text: groupContainer.sectionHeading || !!widgetRoot.widget.headerControl
                    ? String(widgetRoot.widget.title || "") : ""
            }
            readonly property bool stackConditions: conditionGroup && widgetRoot.positionedByParent
                && widgetRoot.width < hostWindow.pxW(widgetRoot.widget.w || 1)
            readonly property var fields: {
                const group = widgetRoot.widget
                const children = (group.children || []).filter(child =>
                    !group.headerControl || child.id !== group.headerControl.id)
                if (!stackConditions)
                    return children

                // The file group viewport can dock a full-width wire group in
                // a narrower column. Keep field order and IDs, but give each
                // field a row inside the native card.
                let row = Number(group.y || 0) + 1
                return children.map(child => {
                    const label = child.kind === "text"
                    const choice = child.compactChoices === true
                    const span = label ? 1 : Math.max(1, Number(child.h || 1))
                    const field = Object.assign({}, child, {
                        x: Number(group.x || 0) + 2, y: row, h: span,
                        fillWidth: label || choice || child.fillWidth === true
                    })
                    if (label)
                        field.wrapText = true
                    row += span
                    return field
                })
            }
            readonly property real highlightingOptionGap: hostWindow.snapPx(8)
            readonly property real highlightingOptionInset: hostWindow.pxW(2)
            readonly property real highlightingOptionsWidth: Math.max(0, widgetRoot.width
                - highlightingOptionInset - hostWindow.snapPx(6) - highlightingOptionGap)
            readonly property real firstHighlightingOptionWidth: {
                const first = fields.find(field => field.layoutRole === "highlighting-option")
                const second = fields.find(field => field.layoutRole === "highlighting-option-last")
                if (!first || !second)
                    return 0
                const firstWidth = hostWindow.capacityPx(matrixLabelMetrics.advanceWidth(first.text) + 35)
                const secondWidth = hostWindow.capacityPx(matrixLabelMetrics.advanceWidth(second.text) + 35)
                return Math.min(firstWidth,
                    hostWindow.snapPx(highlightingOptionsWidth * firstWidth / (firstWidth + secondWidth)))
            }
            readonly property var fieldLayout: conditionMetrics.item || widgetRoot.dialogLayout
            readonly property real naturalGroupHeight: groupSurface.y + naturalBodyHeight
            readonly property real naturalBodyHeight: widget.bordered === true && contentBounds.height > 0
                ? hostWindow.snapPx(contentBounds.height + 2 * contentPadding)
                : Math.max(0, widgetRoot.visualHeight - groupSurface.y)
            Loader {
                id: conditionMetrics
                active: widgetRoot.widget.conditionColumn === true
                sourceComponent: SemanticDialogLayout {
                    hostWindow: widgetRoot.hostWindow
                    widgets: groupContainer.fields
                    originX: Number(widgetRoot.widget.x || 0)
                    originY: Number(widgetRoot.widget.y || 0)
                    maximumWidth: widgetRoot.width
                    naturalText: groupContainer.stackConditions
                }
            }
            // Measure native control extents, not the terminal's spare rows:
            // an edit and a checkbox have different visual heights.
            readonly property rect contentBounds: {
                let top = Number.POSITIVE_INFINITY
                let bottom = 0
                for (let i = 0; i < groupChildren.count; ++i) {
                    const loader = groupChildren.itemAt(i)
                    const child = loader ? loader.item : null
                    if (child && child.visible) {
                        top = Math.min(top, child.y)
                        bottom = Math.max(bottom, child.y + child.visualHeight)
                    }
                }
                return Qt.rect(0, Number.isFinite(top) ? top : 0, 0,
                               Number.isFinite(top) ? bottom - top : 0)
            }
            Rectangle {
                id: groupSurface
                objectName: "dialogWidget-" + hostWindow.cleanText(widget.id)
                            + "GroupBorder"
                readonly property color testBorderColor: border.color
                readonly property real testBorderWidth: border.width
                visible: !groupContainer.sectionHeading
                x: 0
                y: groupContainer.hasHeading ? groupContainer.headingHeight + hostWindow.snapPx(4) : 0
                width: parent.width
                height: groupContainer.naturalBodyHeight + widgetRoot.groupBodyGrowth
                color: widget.bordered === true ? Qt.tint(widgetRoot.dialogColors.dialogBg, Qt.rgba(1, 1, 1, 0.035)) : "transparent"
                border.width: 0
                border.color: widgetRoot.dialogColors.controlBorder
                radius: hostWindow.snapPx(10)
            }

            Rectangle {
                objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "GroupTitleBackground"
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.leftMargin: groupContainer.sectionHeading ? 0 : hostWindow.snapPx(8)
                width: Math.max(0, parent.width - hostWindow.snapPx(16))
                height: groupContainer.headingHeight
                readonly property real titleWidth: sectionDisclosure.visible
                    ? Math.max(0, sectionDisclosure.x - groupContainer.headingGap) : width
                color: "transparent"
                visible: groupContainer.hasHeading

                HostPixelAlignedImage {
                    id: sectionIcon
                    objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "SectionIcon"
                    hostWindow: widgetRoot.hostWindow
                    visible: groupContainer.sectionIconName !== "" && !widget.headerControl
                    y: hostWindow.centerPx(parent.height, height)
                    width: hostWindow.snapPx(16)
                    height: width
                    source: visible ? hostWindow.lucideIconSource(groupContainer.sectionIconName, 16, groupTitle.color) : ""
                    // Qt scales this logical request before calling the image provider.
                    sourceSize: Qt.size(16, 16)
                    smooth: false
                }
                Text {
                    id: groupTitle
                    objectName: "dialogWidget-"
                                + hostWindow.cleanText(widget.id)
                                + "GroupTitle"
                    x: groupContainer.sectionIconInset
                    y: hostWindow.centerPx(parent.height, height)
                    width: groupContainer.sectionHeading
                        ? Math.max(0, Math.min(parent.titleWidth - x, hostWindow.capacityPx(sectionTitleMetrics.advanceWidth)))
                        : parent.width
                    elide: Text.ElideRight
                    text: widget.hotkey ? hostWindow.mnemonicTextWithAccent(widget.title, widget.hotkey, widgetRoot.dialogColors.dialogAccent) : String(widget.title || "")
                    textFormat: widget.hotkey ? Text.StyledText : Text.PlainText
                    color: widget.dimmed === true ? hostWindow.mutedText : hostWindow.textColor
                    font.family: hostWindow.font.family
                    font.pixelSize: hostWindow.font.pixelSize
                    font.italic: hostWindow.font.italic
                    font.bold: true
                    visible: !widget.headerControl
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(
                               groupTitle, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(
                               groupTitle, hostWindow.contentItem)
                    }
                }
                Loader {
                    id: headerToggle
                    width: widget.headerControl
                        ? Math.min(parent.titleWidth, hostWindow.capacityPx(sectionTitleMetrics.advanceWidth)
                            + hostWindow.snapPx(44) + groupContainer.sectionIconInset)
                        : parent.width
                    height: parent.height
                    active: !!widgetRoot.widget.headerControl
                    function loadHeader() { if (active && source.toString() === "") setSource(Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {
                        hostWindow: widgetRoot.hostWindow, groupHeading: true,
                        headingIconName: Qt.binding(() => groupContainer.sectionIconName),
                        widget: Qt.binding(() => widgetRoot.widget.headerControl || ({}))
                    }) }
                    Component.onCompleted: loadHeader()
                    onActiveChanged: loadHeader()
                    onLoaded: { item.x = 0; item.y = 0; item.width = Qt.binding(() => headerToggle.width); item.height = Qt.binding(() => headerToggle.height) }
                }
                DialogButton {
                    id: sectionDisclosure
                    objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "SectionDisclosure"
                    hostWindow: widgetRoot.hostWindow
                    visible: groupContainer.sectionHeading && widget.collapsible === true
                    variant: "tool"
                    width: hostWindow.snapPx(26)
                    height: width
                    x: hostWindow.snapPx(parent.width - width)
                    y: hostWindow.centerPx(parent.height, height)
                    iconSource: visible ? hostWindow.lucideIconSource(
                        widget.collapsed === true ? "chevron-down" : "chevron-up", iconSize, hostWindow.textColor) : ""
                    Accessible.name: widget.collapsed === true ? qsTr("Expand %1").arg(widget.title)
                                                               : qsTr("Collapse %1").arg(widget.title)
                    onClicked: hostWindow.action({target: widget.id, action: "control.toggleSection"}, true)
                }
                Rectangle {
                    id: sectionRule
                    objectName: "dialogWidget-" + hostWindow.cleanText(widget.id) + "SectionRule"
                    visible: groupContainer.sectionHeading && width > 0
                    x: hostWindow.snapPx((headerToggle.active ? headerToggle.width : groupTitle.x + groupTitle.width)
                                         + groupContainer.headingGap)
                    y: hostWindow.snapPx((parent.height - height) / 2)
                    width: hostWindow.snapPx(Math.max(0, (sectionDisclosure.visible
                        ? sectionDisclosure.x - groupContainer.headingGap : parent.width) - x))
                    height: 1 / hostWindow.dpr
                    color: widgetRoot.dialogColors.controlBorder
                    transform: Translate {
                        x: hostWindow.dialogPixelOffsetX(sectionRule, hostWindow.contentItem)
                        y: hostWindow.dialogPixelOffsetY(sectionRule, hostWindow.contentItem)
                    }
                }
            }

            Item {
                width: parent.width
                enabled: !groupContainer.conditionGroup || widgetRoot.widget.headerControl.state === 1
                y: widget.bordered === true
                    && groupContainer.contentBounds.height > 0
                    ? groupSurface.y + groupContainer.contentPadding - groupContainer.contentBounds.y : 0
                Repeater {
                    id: groupChildren
                    model: SemanticChildrenModel { widgets: groupContainer.fields }
                    delegate: Loader {
                        id: childLoader
                        required property var widgetData
                        required property var labelData
                        readonly property real choiceOffset: widgetData.compactChoices === true
                            ? widgetRoot.groupBodyGrowth : 0
                        y: choiceOffset

                        readonly property bool highlightingOption: widgetData.layoutRole === "highlighting-option"
                            || widgetData.layoutRole === "highlighting-option-last"
                        readonly property bool lastHighlightingOption: widgetData.layoutRole === "highlighting-option-last"
                        readonly property real optionWidth: Math.max(1, lastHighlightingOption
                            ? groupContainer.highlightingOptionsWidth - groupContainer.firstHighlightingOptionWidth
                            : groupContainer.firstHighlightingOptionWidth)
                        x: highlightingOption ? groupContainer.highlightingOptionInset + (lastHighlightingOption
                            ? groupContainer.firstHighlightingOptionWidth + groupContainer.highlightingOptionGap : 0) : 0

                        readonly property real leftInset: item ? item.x
                            : hostWindow.pxX(Number(widgetData.x || 0) - Number(widgetRoot.widget.x || 0))
                        readonly property real rightEdge: widgetRoot.width
                            - (widgetRoot.widget.bordered === true ? hostWindow.pxW(2) : 0)
                        readonly property real columnEdge: widgetData.colorMatrixColumnWidth > 0 && labelData.kind === "text"
                            ? hostWindow.pxX(Number(labelData.x) - Number(widgetRoot.widget.x)
                                            + Number(widgetData.colorMatrixColumnWidth)) : rightEdge
                        readonly property real availableWidth: Math.max(1, Math.min(rightEdge, columnEdge) - leftInset)
                        width: highlightingOption ? optionWidth
                            : widgetData.fillWidth === true || widgetData.colorMatrixCell === true ? availableWidth
                            : Math.min(hostWindow.dialogWidgetVisualWidth(widgetData), availableWidth)

                        // URL-backed loading keeps this bounded hierarchy dynamic
                        // instead of embedding a recursive QML component tree.
                        Component.onCompleted: setSource(
                            Qt.resolvedUrl("SemanticWidgetDelegate.qml"), {
                                "hostWindow": widgetRoot.hostWindow,
                                "dialogLayout": Qt.binding(() => groupContainer.fieldLayout),
                                "verticalGrowth": Qt.binding(() => childLoader.widgetData.maskChips != null
                                    ? widgetRoot.groupBodyGrowth : 0),
                                "labelData": Qt.binding(() => childLoader.labelData),
                                "widget": Qt.binding(() => childLoader.widgetData),
                                // Coordinates remain absolute in the wire frame.
                                "originX": Qt.binding(() => Number((childLoader.highlightingOption
                                    ? childLoader.widgetData : widgetRoot.widget).x || 0)),
                                "originY": Qt.binding(() => Number(widgetRoot.widget.y || 0) - 1),
                                "maximumWidth": Qt.binding(() => childLoader.highlightingOption
                                    ? childLoader.optionWidth : childLoader.availableWidth)
                            })
                    }
                }
            }
        }
    }
}
