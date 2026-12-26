pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

FileFieldDialog {
    id: editor
    required property var fieldChoices
    objectName: "fileFieldColumnsPopup-" + side
    dialogName: "fileFieldColumnsDialog-" + side
    title: qsTr("Details columns")
    bodyComponent: ColumnEditor {}

    property var fields: []
    property var draft: []
    property int selected: 0

    function openFileFieldColumns() {
        // Snapshot the registry so metadata notifications cannot change a
        // half-edited layout. Only Apply and OK publish the draft.
        const items = [
            {heading: qsTr("File")},
            {id: "name", title: qsTr("Name"), width: 40},
            {id: "size", title: qsTr("Size"), width: 14},
            {id: "extension", title: qsTr("Extension"), width: 8},
            {id: "modified", title: qsTr("Date modified"), width: 17},
            {id: "attributes", title: qsTr("Attributes"), width: 11}
        ]
        for (const choice of fieldChoices)
            items.push(choice.separator ? {heading: choice.label}
                                        : {id: choice.fieldId, title: choice.label, width: 12})
        fields = items
        const current = []
        for (const column of panel.galleryColumns || []) {
            const field = items.find(item => item.id === (column.id || column.role))
            if (field && field.id)
                current.push(Object.assign({}, field, {
                    autoWidth: column.autoWidth === true,
                    width: Number(column.width) || field.width
                }))
        }
        draft = current.length ? current : defaults()
        selected = 0
        open()
    }

    function defaults() {
        return fields.filter(field => field.id === "name" || field.id === "size")
                     .map(field => Object.assign({}, field, {autoWidth: true}))
    }

    function toggle(field) {
        const next = draft.slice()
        const index = next.findIndex(column => column.id === field.id)
        if (index < 0) {
            next.push(Object.assign({}, field, {autoWidth: true}))
            draft = next
            selected = next.length - 1
        } else if (next.length > 1) {
            next.splice(index, 1)
            selected = Math.min(next.length - 1, selected > index ? selected - 1 : selected)
            draft = next
        }
    }

    function move(from, to) {
        if (to < 0 || to >= draft.length || from === to)
            return
        const next = draft.slice()
        next.splice(to, 0, next.splice(from, 1)[0])
        draft = next
        selected = to
    }

    function apply() {
        hostWindow.action({action: "panel.fileFields.columns", side: side,
                           panelId: panelId, path: panelPath, fullLayout: true,
                           columns: draft.map(column => ({
                               fieldId: column.id, width: column.autoWidth ? 0 : column.width
                           }))}, true)
    }

    component Caption: Text {
        id: caption
        color: editor.hostWindow.mutedText
        font.family: editor.hostWindow.uiFontFamily
        font.pixelSize: editor.hostWindow.uiTextSize(12)
        textFormat: Text.PlainText
        renderType: Text.NativeRendering
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        transform: Translate {
            x: editor.hostWindow.dialogPixelOffsetX(caption, editor.hostWindow.contentItem)
            y: editor.hostWindow.dialogPixelOffsetY(caption, editor.hostWindow.contentItem)
        }
    }

    component ActionButton: DialogButton {
        hostWindow: editor.hostWindow
        focusPolicy: Qt.StrongFocus
        height: snap(32)
    }

    component Tool: ActionButton {
        required property string glyph
        iconSource: hostWindow.lucideIconSource(glyph, 14, hostWindow.textColor)
        variant: "tool"
        opacity: enabled ? 1 : .4
        width: height
    }

    component Pane: Flickable {
        id: pane
        readonly property real rowWidth: width - (contentHeight > height ? editor.hostWindow.snapPx(12) : 0)
        contentWidth: width
        clip: true
        pixelAligned: false
        boundsBehavior: Flickable.StopAtBounds
        onMovementEnded: contentY = editor.hostWindow.snapPx(contentY)
        onContentHeightChanged: keepInBounds()
        onHeightChanged: keepInBounds()
        function keepInBounds() {
            contentY = Math.max(0, Math.min(contentY, contentHeight - height))
        }
        function reveal(top, extent) {
            if (top < contentY)
                contentY = top
            else if (top + extent > contentY + height)
                contentY = top + extent - height
        }
        ScrollBar.vertical: F4ScrollBar {
            hostWindow: editor.hostWindow
            thickness: 8
            visible: size < 1
            policy: ScrollBar.AsNeeded
        }
    }

    component ColumnEditor: Item {
        id: body
        readonly property var win: editor.hostWindow
        readonly property real gap: win.snapPx(8)
        readonly property real rowHeight: win.snapPx(34)
        readonly property bool compact: width < win.snapPx(485)
        property bool arranging: false
        readonly property real leftWidth: compact ? width : win.snapPx((width - gap * 3) * .45)
        readonly property real paneBottom: footer.y - gap * 2
        readonly property var matches: {
            const query = search.text.trim().toLowerCase()
            const rows = []
            let section = null
            for (const field of editor.fields) {
                if (field.heading) {
                    section = field
                } else if (!query || field.title.toLowerCase().includes(query)
                           || field.id.toLowerCase().includes(query)) {
                    if (section) {
                        rows.push(section)
                        section = null
                    }
                    rows.push(field)
                }
            }
            return rows
        }
        readonly property var widths: {
            const gallery = editor.panelItem.galleryHost()?.galleryPanel
            const sizes = gallery?.fileFieldPresentationHelper?.widthsForColumns(editor.draft)
            return sizes && sizes.some(value => value > 0) ? sizes : editor.draft.map(column => column.width)
        }
        readonly property real total: Math.max(1, widths.reduce((sum, value) => sum + value, 0))
        readonly property real share: (widths[editor.selected] || 0) / total

        // Once adjusted, store the same relative weights as a header drag.
        // Scale the other columns proportionally to keep the total fixed.
        function adjust(delta) {
            const share = body.share
            const next = Math.max(.02, Math.min(.98, share + delta))
            if (share >= 1 || editor.draft.length < 2)
                return
            editor.draft = editor.draft.map((column, i) => {
                const ratio = i === editor.selected ? next
                    : widths[i] / total * (1 - next) / (1 - share)
                return Object.assign({}, column, {width: Math.max(1, Math.round(1000 * ratio)), autoWidth: false})
            })
        }

        function autoSize() {
            editor.draft = editor.draft.map(column => Object.assign({},
                editor.fields.find(field => field.id === column.id), {autoWidth: true}))
        }

        implicitWidth: win.snapPx(630)
        implicitHeight: win.snapPx(386)

        ActionButton {
            id: switchPane
            objectName: "fileFieldColumnsSwitch-" + editor.side
            visible: body.compact
            width: body.width
            text: body.arranging ? qsTr("Choose columns") : qsTr("Arrange columns (%1)").arg(editor.draft.length)
            onClicked: body.arranging = !body.arranging
        }

        Item {
            id: chooser
            y: body.compact ? switchPane.height + body.gap : 0
            width: body.leftWidth
            height: Math.max(0, body.paneBottom - y)
            visible: !body.compact || !body.arranging

            F4TextField {
                id: search
                objectName: "fileFieldColumnsSearch-" + editor.side
                hostWindow: body.win
                width: chooser.width
                height: body.win.snapPx(32)
                placeholderText: qsTr("Search columns")
                leadingIconSource: body.win.lucideIconSource("search", 14, body.win.mutedText)
                onTextChanged: available.contentY = 0
                onAccepted: {
                    if (body.matches.length > 1 && !body.matches[1].heading)
                        editor.toggle(body.matches[1])
                }
            }

            Pane {
                id: available
                objectName: "fileFieldColumnsViewport-" + editor.side
                y: search.height + body.gap
                width: chooser.width
                height: Math.max(0, chooser.height - y)
                readonly property real step: body.win.snapPx(30)
                contentHeight: body.matches.length * step

                Caption {
                    objectName: "fileFieldColumnsEmpty-" + editor.side
                    visible: body.matches.length === 0
                    width: available.width
                    height: available.step
                    text: qsTr("No matching columns")
                }
                Repeater {
                    model: body.matches
                    delegate: Item {
                        id: option
                        required property var modelData
                        required property int index
                        y: index * available.step
                        width: available.rowWidth
                        height: available.step
                        Caption {
                            objectName: "fileFieldColumnsHeading-" + option.index + "-" + editor.side
                            visible: !!option.modelData.heading
                            width: option.width
                            height: option.height
                            text: option.modelData.heading || ""
                            font.weight: Font.DemiBold
                        }
                        F4CheckBox {
                            objectName: "fileFieldColumnsToggle-" + (option.modelData.id || option.index) + "-" + editor.side
                            hostWindow: body.win
                            visible: !option.modelData.heading
                            focusPolicy: Qt.StrongFocus
                            padding: 0
                            x: body.win.snapPx(3)
                            width: Math.max(0, option.width - x * 2)
                            height: option.height
                            text: option.modelData.title || ""
                            checked: editor.draft.some(column => column.id === option.modelData.id)
                            enabled: !checked || editor.draft.length > 1
                            onToggled: editor.toggle(option.modelData)
                            onActiveFocusChanged: if (activeFocus) available.reveal(option.y, option.height)
                        }
                    }
                }
            }
        }

        Rectangle {
            visible: !body.compact
            x: chooser.width + body.win.snapPx(12)
            width: body.win.separatorWidth
            height: chooser.height
            color: body.win.controlBorder
        }

        Item {
            id: order
            visible: !body.compact || body.arranging
            x: body.compact ? 0 : chooser.width + body.gap * 3
            width: body.width - x
            y: chooser.y
            height: chooser.height
            Caption {
                objectName: "fileFieldColumnsVisible-" + editor.side
                text: qsTr("Visible columns (%1)").arg(editor.draft.length)
                color: body.win.textColor
                font.pixelSize: body.win.uiTextSize(13)
                font.weight: Font.DemiBold
                width: up.x
                height: up.height
            }
            Tool {
                id: up
                objectName: "fileFieldColumnsUp-" + editor.side
                x: down.x - width - body.win.snapPx(4)
                glyph: "arrow-up"
                toolTipText: qsTr("Move selected column up")
                enabled: editor.selected > 0
                onClicked: editor.move(editor.selected, editor.selected - 1)
            }
            Tool {
                id: down
                objectName: "fileFieldColumnsDown-" + editor.side
                x: order.width - width
                glyph: "arrow-down"
                toolTipText: qsTr("Move selected column down")
                enabled: editor.selected + 1 < editor.draft.length
                onClicked: editor.move(editor.selected, editor.selected + 1)
            }
            Pane {
                id: visibleColumns
                objectName: "fileFieldColumnsOrder-" + editor.side
                y: up.height + body.gap
                width: order.width
                height: Math.max(0, sizing.y - y - body.gap)
                contentHeight: body.rowHeight * editor.draft.length
                property int dragTarget: -1
                Connections {
                    target: editor
                    function onSelectedChanged() {
                        visibleColumns.reveal(editor.selected * body.rowHeight, body.rowHeight)
                    }
                }
                Repeater {
                    id: orderedRows
                    model: editor.draft.length
                    delegate: Rectangle {
                        id: row
                        required property int index
                        readonly property var column: editor.draft[index] || ({})
                        readonly property string suffix: "-" + column.id + "-" + editor.side
                        objectName: "fileFieldColumnsRow" + suffix
                        y: index * body.rowHeight
                        width: visibleColumns.rowWidth
                        height: body.rowHeight
                        radius: body.win.snapPx(4)
                        color: editor.selected === index ? body.win.selectedBg
                             : drag.containsMouse ? body.win.controlHoverBg : "transparent"
                        border.width: activeFocus ? body.win.separatorWidth : 0
                        border.color: body.win.dialogAccent
                        activeFocusOnTab: true
                        Accessible.role: Accessible.ListItem
                        Accessible.name: label.text
                        Accessible.selected: editor.selected === index
                        onActiveFocusChanged: if (activeFocus) editor.selected = index
                        function moveFocused(delta) {
                            editor.move(index, index + delta)
                            orderedRows.itemAt(editor.selected).forceActiveFocus()
                        }
                        Keys.onUpPressed: moveFocused(-1)
                        Keys.onDownPressed: moveFocused(1)
                        Keys.onDeletePressed: editor.toggle(column)

                        HostPixelAlignedImage {
                            id: grip
                            objectName: "fileFieldColumnsGrip" + row.suffix
                            hostWindow: body.win
                            x: body.gap
                            width: body.win.snapPx(14)
                            height: width
                            y: body.win.centerPx(row.height, height)
                            source: body.win.lucideIconSource("menu", 14, body.win.mutedText)
                            sourceSize: Qt.size(14, 14)
                            smooth: false
                        }
                        Caption {
                            id: label
                            objectName: "fileFieldColumnsTitle" + row.suffix
                            x: grip.x + grip.width + body.gap
                            width: Math.max(0, remove.x - x)
                            height: row.height
                            color: body.win.textColor
                            font.pixelSize: body.win.uiTextSize(13)
                            text: row.column.title || ""
                        }
                        MouseArea {
                            id: drag
                            width: remove.x
                            height: row.height
                            preventStealing: true
                            hoverEnabled: true
                            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                            onPressed: {
                                editor.selected = row.index
                                visibleColumns.dragTarget = row.index
                            }
                            onPositionChanged: mouse => {
                                if (!pressed)
                                    return
                                const target = Math.floor((row.y + mouse.y) / body.rowHeight)
                                visibleColumns.dragTarget = Math.min(editor.draft.length - 1, Math.max(0, target))
                            }
                            onReleased: {
                                editor.move(row.index, visibleColumns.dragTarget)
                                visibleColumns.dragTarget = -1
                            }
                            onCanceled: visibleColumns.dragTarget = -1
                        }
                        Tool {
                            id: remove
                            objectName: "fileFieldColumnsRemove" + row.suffix
                            x: row.width - width
                            y: body.win.centerPx(row.height, height)
                            glyph: "x"
                            flat: !activeFocus
                            toolTipText: qsTr("Hide %1").arg(label.text)
                            enabled: editor.draft.length > 1
                            onActiveFocusChanged: if (activeFocus) editor.selected = row.index
                            onClicked: editor.toggle(row.column)
                        }
                    }
                }
                Rectangle {
                    visible: visibleColumns.dragTarget >= 0 && visibleColumns.dragTarget !== editor.selected
                    width: visibleColumns.rowWidth
                    height: body.win.snapPx(2)
                    y: visibleColumns.dragTarget * body.rowHeight
                       + (visibleColumns.dragTarget > editor.selected ? body.rowHeight - height : 0)
                    color: body.win.dialogAccent
                }
            }

            Item {
                id: sizing
                visible: order.height >= body.win.snapPx(114)
                y: visible ? order.height - height : order.height
                width: order.width
                height: autoButton.height
                Caption {
                    objectName: "fileFieldColumnsWidthLabel-" + editor.side
                    width: minus.x
                    height: sizing.height
                    text: qsTr("Width")
                }
                Tool {
                    id: minus
                    objectName: "fileFieldColumnsNarrower-" + editor.side
                    x: Math.max(body.win.snapPx(46), autoButton.x - body.gap - width * 2 - percent.width)
                    enabled: editor.draft.length > 1 && body.share > .02
                    glyph: "minus"
                    toolTipText: qsTr("Narrow selected column")
                    onClicked: body.adjust(-.02)
                }
                Caption {
                    id: percent
                    objectName: "fileFieldColumnsWidth-" + editor.side
                    x: minus.x + minus.width
                    width: body.win.snapPx(46)
                    height: sizing.height
                    horizontalAlignment: Text.AlignHCenter
                    text: Math.round(body.share * 100) + "%"
                    color: body.win.textColor
                }
                Tool {
                    objectName: "fileFieldColumnsWider-" + editor.side
                    x: percent.x + percent.width
                    enabled: editor.draft.length > 1 && body.share < .98
                    glyph: "plus"
                    toolTipText: qsTr("Widen selected column")
                    onClicked: body.adjust(.02)
                }
                ActionButton {
                    id: autoButton
                    objectName: "fileFieldColumnsAuto-" + editor.side
                    x: sizing.width - width
                    text: qsTr("Auto fit")
                    toolTipText: qsTr("Reset all widths to automatic sizing")
                    enabled: editor.draft.some(column => !column.autoWidth)
                    onClicked: body.autoSize()
                }
            }
        }

        ActionButton {
            objectName: "fileFieldColumnsReset-" + editor.side
            y: footer.y
            width: Math.min(implicitWidth, footer.x - body.gap)
            text: footer.x < body.win.snapPx(140) ? qsTr("Reset") : qsTr("Restore defaults")
            variant: "flat"
            onClicked: {
                editor.selected = 0
                editor.draft = editor.defaults()
                search.text = ""
            }
        }
        DialogButtonBox {
            id: footer
            readonly property real buttonWidth: body.win.snapPx(Math.min(80, (body.width - body.gap * 3) / 4))
            x: body.width - width
            y: body.height - height
            width: implicitWidth
            height: body.win.snapPx(32)
            padding: 0
            spacing: body.gap
            background: null
            alignment: Qt.AlignRight
            ActionButton {
                objectName: "fileFieldColumnsOk-" + editor.side
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                implicitWidth: footer.buttonWidth
                text: qsTr("OK")
                variant: "accent"
                enabled: editor.draft.length > 0
                onClicked: {
                    editor.apply()
                    editor.close()
                }
            }
            ActionButton {
                objectName: "fileFieldColumnsCancel-" + editor.side
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                implicitWidth: footer.buttonWidth
                text: qsTr("Cancel")
                onClicked: editor.close()
            }
            ActionButton {
                objectName: "fileFieldColumnsApply-" + editor.side
                DialogButtonBox.buttonRole: DialogButtonBox.ApplyRole
                implicitWidth: footer.buttonWidth
                text: qsTr("Apply")
                enabled: editor.draft.length > 0
                onClicked: editor.apply()
            }
        }
    }
}
