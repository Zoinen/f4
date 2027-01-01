pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

FileFieldDialog {
    id: filterPopup
    objectName: "fileFieldFilterPopup-" + side
    dialogName: "fileFieldFilterDialog-" + side
    title: qsTr("Filter by file fields")
    bodyComponent: FilterBody {}
    closePolicy: choices.active ? Popup.NoAutoClose : Popup.CloseOnEscape
    LocalComboDropdown {
        id: choices
        hostWindow: filterPopup.hostWindow
        y: -filterPopup.y
    }
    readonly property ListModel conditions: ListModel {}
    property var fields: []
    property bool matchAny: false
    readonly property var fieldTitles: fields.map(field => String(field.title || field.id))
    readonly property var comparisons: ({
        eq: qsTr("Equals"), ne: qsTr("Does not equal"), lt: qsTr("Less than"),
        le: qsTr("At most"), gt: qsTr("Greater than"), ge: qsTr("At least"),
        contains: qsTr("Contains"), has: qsTr("Has a value"), missing: qsTr("Is missing")
    })

    function openFileFieldFilter() {
        // Snapshot the registry and edit individual roles. Background metadata
        // updates must not replace the input that owns the cursor/selection.
        fields = panel.fileFieldDescriptors || []
        matchAny = panel.fileFieldFilterAny === true
        conditions.clear()
        for (const filter of panel.fileFieldFilters || [])
            conditions.append({fieldId: String(filter.fieldId), operation: String(filter.operation),
                               value: String(filter.value || "")})
        if (!conditions.count && fields.length)
            addCondition()
        open()
    }

    function addCondition() {
        conditions.append({fieldId: fields[0].id, operation: fields[0].operations[0], value: ""})
    }

    function apply() {
        const filters = []
        for (let i = 0; i < conditions.count; ++i) {
            const row = conditions.get(i)
            filters.push({fieldId: row.fieldId, operation: row.operation, value: row.value.trim()})
        }
        hostWindow.action({action: "panel.fileFields.filter", side: side,
                           filters: filters, any: matchAny})
        close()
    }

    function needsValue(operation) {
        return operation !== "has" && operation !== "missing"
    }

    function hint(field, operation) {
        if (field.kind === "range")
            return operation === "eq" ? "24–70 mm" : "50 mm"
        switch (field.id) {
        case "exif.exposure_time": return "1/125"
        case "exif.iso": return "800"
        case "exif.f_number": return "f/2.8"
        }
        if (field.unit === "s")
            return qsTr("Seconds")
        if (field.unit)
            return qsTr("Value (%1)").arg(field.unit)
        return qsTr("Value")
    }

    // Follow the panel's accepted units, shutter fractions and lens ranges.
    function valueError(field, operation, value) {
        if (!field || !operation)
            return qsTr("Choose a field and comparison.")
        if (!needsValue(operation))
            return ""
        let input = value.trim().toLowerCase()
        if (!input)
            return qsTr("Enter a value.")
        if (field.kind === "text" || field.kind === "string")
            return ""
        if (field.kind === "range" && operation === "eq") {
            const parts = input.split(/[-–]/).map(s => Number(s.trim().replace(/(mm|мм)$/, "")))
            return parts.length === 2 && parts[0] > 0 && parts[1] >= parts[0] && isFinite(parts[1])
                ? "" : qsTr("Enter a range such as 24–70 mm.")
        }
        input = input.replace(/^f\//, "").replace(/(seconds?|sec|s|с|mm|мм)$/, "").trim()
        let number = Number(input)
        if (field.id === "exif.exposure_time" && input.includes("/")) {
            const parts = input.split("/")
            number = parts.length === 2 ? Number(parts[0]) / Number(parts[1]) : NaN
        }
        if (field.kind === "integer" && !(number > 0 && Number.isInteger(number)))
            return qsTr("Enter a positive whole number.")
        return number > 0 && isFinite(number) ? "" : qsTr("Enter a positive number.")
    }

    component Choice: F4ComboBox {
        id: choice
        hostWindow: filterPopup.hostWindow
        focusPolicy: Qt.StrongFocus
        height: snap(32)
        externallyOwnedPopup: true
        popup: null
        onExternalPopupRequested: choices.openFor(choice)
        Keys.onPressed: event => {
            if ([Qt.Key_Enter, Qt.Key_Return, Qt.Key_Space, Qt.Key_Up, Qt.Key_Down].includes(event.key)) {
                event.accepted = true
                choices.openFor(choice)
            }
        }
    }

    component ActionButton: DialogButton {
        hostWindow: filterPopup.hostWindow
        focusPolicy: Qt.StrongFocus
        height: snap(32)
    }

    component Caption: Text {
        id: caption
        color: filterPopup.hostWindow.mutedText
        font.family: filterPopup.hostWindow.uiFontFamily
        font.pixelSize: filterPopup.hostWindow.uiTextSize(12)
        textFormat: Text.PlainText
        renderType: Text.NativeRendering
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        height: filterPopup.hostWindow.snapPx(24)
        transform: Translate {
            x: filterPopup.hostWindow.dialogPixelOffsetX(caption, filterPopup.hostWindow.contentItem)
            y: filterPopup.hostWindow.dialogPixelOffsetY(caption, filterPopup.hostWindow.contentItem)
        }
    }

    component FilterBody: Item {
        id: body
        readonly property var win: filterPopup.hostWindow
        readonly property real gap: win.snapPx(8)
        readonly property real controlHeight: win.snapPx(32)
        readonly property bool compact: width < win.snapPx(500)
        readonly property bool headings: !compact && height > win.snapPx(165) && rows.count > 0
        readonly property real rowWidth: viewport.width - (viewport.contentHeight > viewport.height
                                                              ? win.snapPx(14) : 0)
        readonly property real inputsWidth: rowWidth - gap - controlHeight
        readonly property real fieldWidth: compact ? inputsWidth : win.snapPx(inputsWidth * 0.39)
        readonly property real operatorX: compact ? 0 : fieldWidth + gap
        readonly property real operatorWidth: win.snapPx(inputsWidth * (compact ? 0.5 : 0.29))
        readonly property real valueX: operatorX + operatorWidth + gap
        readonly property bool valid: {
            for (let i = 0; i < rows.count; ++i) {
                if (rows.itemAt(i)?.error !== "")
                    return false
            }
            return true
        }

        implicitWidth: win.snapPx(618)
        implicitHeight: win.snapPx(206 + 40 * Math.min(4, Math.max(0, rows.count - 2)))

        Choice {
            id: combine
            objectName: "fileFieldFilterCombine-" + filterPopup.side
            width: Math.min(body.win.snapPx(202), add.x - body.gap)
            model: [qsTr("Match all conditions"), qsTr("Match any condition")]
            enabled: rows.count > 1
            currentIndex: filterPopup.matchAny ? 1 : 0
            onActivated: index => filterPopup.matchAny = index === 1
        }
        Caption {
            objectName: "fileFieldFilterPending-" + filterPopup.side
            readonly property int pending: Number(filterPopup.panel.fileFieldPendingCount || 0)
            x: combine.width + body.gap
            width: Math.max(0, add.x - x - body.gap)
            height: body.controlHeight
            visible: pending > 0 && width > implicitWidth
            horizontalAlignment: Text.AlignHCenter
            text: pending === 1 ? qsTr("Checking 1 file…") : qsTr("Checking %1 files…").arg(pending)
        }
        ActionButton {
            id: add
            objectName: "fileFieldFilterAdd-" + filterPopup.side
            x: body.width - width
            text: body.width < body.win.snapPx(350) ? qsTr("Add") : qsTr("Add condition")
            iconSource: body.win.lucideIconSource("plus", 14, body.win.textColor)
            enabled: filterPopup.fields.length > 0
            onClicked: {
                filterPopup.addCondition()
                Qt.callLater(body.focusLastRow)
            }
        }
        function focusLastRow() {
            // A newly appended delegate starts at y=0 until Column lays it out.
            rowColumn.forceLayout()
            const last = rows.itemAt(rows.count - 1)
            if (last) {
                last.focusField()
                last.reveal()
            }
        }

        Item {
            id: header
            width: body.rowWidth
            y: combine.height + body.win.snapPx(12)
            height: body.headings ? body.win.snapPx(26) : 0
            visible: body.headings
            Caption {
                objectName: "fileFieldFilterFieldLabel-" + filterPopup.side
                text: qsTr("Field")
                width: body.fieldWidth
            }
            Caption {
                objectName: "fileFieldFilterOperationLabel-" + filterPopup.side
                text: qsTr("Comparison")
                x: body.operatorX
                width: body.operatorWidth
            }
            Caption {
                objectName: "fileFieldFilterValueLabel-" + filterPopup.side
                text: qsTr("Value")
                x: body.valueX
                width: body.inputsWidth - x
                visible: {
                    for (let i = 0; i < rows.count; ++i)
                        if (rows.itemAt(i)?.hasValue) return true
                    return false
                }
            }
        }
        Flickable {
            id: viewport
            objectName: "fileFieldFilterViewport-" + filterPopup.side
            y: header.y + header.height
            width: body.width
            height: Math.max(0, applyButton.y - y - body.win.snapPx(12))
            contentWidth: width
            contentHeight: rowColumn.height
            clip: true
            pixelAligned: false
            boundsBehavior: Flickable.StopAtBounds
            onMovementEnded: contentY = body.win.snapPx(contentY)
            onContentHeightChanged: {
                if (contentY > contentHeight - height)
                    contentY = Math.max(0, contentHeight - height)
            }
            ScrollBar.vertical: F4ScrollBar {
                hostWindow: body.win
                thickness: 8
                visible: size < 1
                policy: ScrollBar.AsNeeded
            }
            Caption {
                objectName: "fileFieldFilterEmpty-" + filterPopup.side
                width: viewport.width
                height: viewport.height
                visible: rows.count === 0
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Apply to remove all conditions.")
            }
            Column {
                id: rowColumn
                width: body.rowWidth
                spacing: body.gap
                Repeater {
                    id: rows
                    model: filterPopup.conditions
                    delegate: Item {
                        id: row
                        required property int index
                        required property string fieldId
                        required property string operation
                        required property string value
                        readonly property string suffix: "-" + index + "-" + filterPopup.side
                        readonly property int fieldIndex: filterPopup.fields.findIndex(f => f.id === fieldId)
                        readonly property var field: filterPopup.fields[fieldIndex]
                        readonly property var operations: field?.operations || []
                        readonly property bool hasValue: filterPopup.needsValue(operation)
                        readonly property string error: filterPopup.valueError(field, operation, value)
                        width: body.rowWidth
                        height: message.y + (message.visible ? message.height : 0)

                        function focusField() { fieldChoice.forceActiveFocus() }
                        function reveal() {
                            if (y < viewport.contentY)
                                viewport.contentY = y
                            else if (y + height > viewport.contentY + viewport.height)
                                viewport.contentY = y + height - viewport.height
                        }
                        Choice {
                            id: fieldChoice
                            objectName: "fileFieldFilterField" + row.suffix
                            Accessible.name: qsTr("Field")
                            focus: row.index === 0
                            width: body.fieldWidth
                            model: filterPopup.fieldTitles
                            currentIndex: row.fieldIndex
                            onActiveFocusChanged: if (activeFocus) row.reveal()
                            onActivated: index => {
                                const field = filterPopup.fields[index]
                                if (field.id !== row.fieldId)
                                    filterPopup.conditions.set(row.index, {fieldId: field.id,
                                        operation: field.operations[0], value: ""})
                            }
                        }
                        Choice {
                            id: operationChoice
                            objectName: "fileFieldFilterOperation" + row.suffix
                            Accessible.name: qsTr("Comparison")
                            x: body.operatorX
                            y: body.compact ? body.controlHeight + body.gap : 0
                            width: row.hasValue ? body.operatorWidth : body.inputsWidth - x
                            model: row.operations.map(op => filterPopup.comparisons[op] || op)
                            currentIndex: row.operations.indexOf(row.operation)
                            onActiveFocusChanged: if (activeFocus) row.reveal()
                            onActivated: index => {
                                const op = row.operations[index]
                                filterPopup.conditions.setProperty(row.index, "operation", op)
                                if (!filterPopup.needsValue(op))
                                    filterPopup.conditions.setProperty(row.index, "value", "")
                            }
                        }
                        F4TextField {
                            objectName: "fileFieldFilterValue" + row.suffix
                            hostWindow: body.win
                            Accessible.name: qsTr("Value")
                            x: body.valueX
                            y: operationChoice.y
                            width: body.inputsWidth - x
                            height: body.controlHeight
                            visible: row.hasValue
                            placeholderText: row.field ? filterPopup.hint(row.field, row.operation) : ""
                            text: row.value
                            onEditingFocusChanged: if (editingFocus) row.reveal()
                            onTextEdited: filterPopup.conditions.setProperty(row.index, "value", text)
                            onAccepted: if (body.valid) filterPopup.apply()
                        }
                        ActionButton {
                            objectName: "fileFieldFilterRemove" + row.suffix
                            x: body.rowWidth - width
                            width: body.controlHeight
                            variant: "tool"
                            iconSource: body.win.lucideIconSource("trash-2", 14, body.win.mutedText)
                            toolTipText: qsTr("Remove condition")
                            Accessible.name: toolTipText
                            onActiveFocusChanged: if (activeFocus) row.reveal()
                            onClicked: filterPopup.conditions.remove(row.index)
                        }
                        Caption {
                            id: message
                            objectName: "fileFieldFilterError" + row.suffix
                            width: body.inputsWidth
                            y: operationChoice.y + body.controlHeight
                            visible: text !== "" && (row.value !== "" || !row.field)
                            color: body.win.textColor
                            horizontalAlignment: Text.AlignRight
                            text: row.error
                        }
                    }
                }
            }
        }
        ActionButton {
            objectName: "fileFieldFilterClear-" + filterPopup.side
            y: applyButton.y
            enabled: rows.count > 0
            text: qsTr("Clear all")
            variant: "flat"
            onClicked: filterPopup.conditions.clear()
        }
        ActionButton {
            objectName: "fileFieldFilterCancel-" + filterPopup.side
            x: applyButton.x - body.gap - width
            y: applyButton.y
            text: qsTr("Cancel")
            onClicked: filterPopup.close()
        }
        ActionButton {
            id: applyButton
            objectName: "fileFieldFilterApply-" + filterPopup.side
            x: body.width - width
            y: body.height - height
            text: qsTr("Apply")
            variant: "accent"
            enabled: body.valid
            onClicked: filterPopup.apply()
        }
    }
}
