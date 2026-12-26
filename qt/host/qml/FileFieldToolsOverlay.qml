pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Item {
    id: fileFieldTools
    required property ApplicationWindow hostWindow
    required property Item panelItem
    required property var panel
    width: 0
    height: 0

    // Panel updates also carry cursor and selection changes. Keep both
    // menus' delegates intact until the field names or order change.
    property var menuFields: []
    onPanelChanged: {
        const fields = panel.fileFieldDescriptors || []
        if (fields.length !== menuFields.length || fields.some((field, i) =>
                field.id !== menuFields[i].id || field.title !== menuFields[i].title))
            menuFields = fields
    }

    function fileFieldDescriptor(fieldId) {
        const fields = menuFields
        for (let index = 0; index < fields.length; ++index) {
            if (String(fields[index].id || "") === String(fieldId || ""))
                return fields[index]
        }
        return null
    }

    function buildSortChoices() {
        const choices = [
            { "label": "Name", "mode": "name", "icon": "arrow-down-a-z", "shortcut": "Ctrl+F3" },
            { "label": "Extension", "mode": "extension", "icon": "file-type", "shortcut": "Ctrl+F4" },
            { "label": "Time", "mode": "time", "icon": "clock-3", "shortcut": "Ctrl+F5" },
            { "label": "Size", "mode": "size", "icon": "arrow-down-wide-narrow", "shortcut": "Ctrl+F6" },
            { "label": "Unsorted", "mode": "unsorted", "icon": "list", "shortcut": "Ctrl+F7" }
        ]
        const fields = menuFields
        if (fields.length)
            choices.push({ "heading": true, "label": qsTr("Sort by file field") })
        for (let index = 0; index < fields.length; ++index) {
            choices.push({
                "label": String(fields[index].title || fields[index].id),
                "mode": String(fields[index].id),
                "icon": "image", "shortcut": ""
            })
        }
        choices.push({ "heading": true, "label": "File field tools" })
        choices.push({ "label": "Filter…", "mode": "file-field-filter",
                        "icon": "list-checks", "shortcut": "" })
        return choices
    }

    readonly property var sortChoices: buildSortChoices()

    readonly property var groupFieldChoices: {
        const sections = [
            { prefix: "exif.", label: qsTr("Photo (EXIF)"), icon: "image" },
            { prefix: "media.", label: qsTr("Media"), icon: "file-type" },
            { prefix: "video.", label: qsTr("Video"), icon: "video" },
            { prefix: "audio.", label: qsTr("Audio"), icon: "audio-lines" },
            { prefix: "", label: qsTr("Other fields"), icon: "list-tree" }
        ]
        for (const field of menuFields) {
            const id = String(field.id || "")
            if (!id)
                continue
            const section = sections.find(item => id.startsWith(item.prefix))
            if (!section.rows)
                section.rows = []
            section.rows.push({ label: String(field.title || id), mode: "FileField",
                                fieldId: id, icon: section.icon })
        }
        const choices = []
        for (const section of sections) {
            if (section.rows)
                choices.push({ separator: true, label: section.label }, ...section.rows)
        }
        return choices
    }

    function sortModeLabel(mode) {
        const custom = fileFieldDescriptor(mode)
        if (custom)
            return String(custom.title || custom.id)
        switch (mode) {
        case "extension": return "Extension"
        case "time": return "Time"
        case "size": return "Size"
        case "unsorted": return "Unsorted"
        default: return "Name"
        }
    }

    function openFileFieldColumns() {
        fileFieldColumnsPopup.openFileFieldColumns()
    }

    function openFileFieldFilter() {
        fileFieldFilterPopup.openFileFieldFilter()
    }

    FileFieldColumnsPopup {
        id: fileFieldColumnsPopup
        hostWindow: fileFieldTools.hostWindow
        panelItem: fileFieldTools.panelItem
        fieldChoices: fileFieldTools.groupFieldChoices
        panel: fileFieldTools.panel
    }

    FileFieldFilterPopup {
        id: fileFieldFilterPopup
        hostWindow: fileFieldTools.hostWindow
        panelItem: fileFieldTools.panelItem
        panel: fileFieldTools.panel
    }
}
