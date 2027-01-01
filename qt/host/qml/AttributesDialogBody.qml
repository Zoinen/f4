pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import F4QtHost 1.0

Item {
    id: body
    objectName: "attributesDialogBody"
    required property ApplicationWindow hostWindow
    required property var widgets

    FontMetrics { id: metrics; font: body.hostWindow.font }
    readonly property real gap: hostWindow.snapPx(8)
    readonly property real inset: hostWindow.snapPx(12)
    readonly property real line: hostWindow.snapPx(Math.max(24, metrics.height + 6))
    readonly property real field: hostWindow.dialogControlHeight
    readonly property real listLine: hostWindow.snapPx(Math.max(21, hostWindow.ch))
    readonly property real footerGap: hostWindow.snapPx(16)
    readonly property var groups: widgets.filter(w => w.kind === "group" && w.visible !== false)
    // Only the bottom action row stays pinned. Buttons next to an edit
    // (Current) share its row and scroll with the rest of the form.
    readonly property var dialogRows: rows(widgets)
    readonly property var buttons: dialogRows.find(row => row[0].kind === "button") || []
    readonly property var formRows: dialogRows.filter(row => row[0].kind !== "button")
    readonly property var fields: {
        const result = []
        for (const row of formRows) {
            const w = row[0]
            if (w.kind === "group")
                result.push(...(w.children || []).filter(c => c.visible !== false))
            else
                result.push(...row)
        }
        // PadLabel reserves terminal cells with spaces. They make a measured
        // label look truncated even when its entire caption fits.
        return result.map(w => w.kind === "text"
            ? Object.assign({}, w, {text: String(w.text || "").trim()}) : w)
    }
    readonly property string focusId: fields.find(w => w.focused)?.id || ""

    function labelWidth(w) {
        return hostWindow.capacityPx(metrics.advanceWidth(String(w.text || "").trim()))
    }

    // Use the semantic coordinates only for ordering and row membership.
    // The available attributes, times and link fields depend on the target.
    function rows(items) {
        const lines = []
        const sorted = items.filter(w => w.visible !== false)
                            .sort((a, b) => a.y - b.y || a.x - b.x)
        for (const w of sorted) {
            if (!lines.length || lines[lines.length - 1][0].y !== w.y)
                lines.push([])
            lines[lines.length - 1].push(w)
        }
        return lines
    }

    readonly property real captionWidth: Math.max(0, ...formRows.filter(r => r.length > 1)
        .map(r => labelWidth(r[0]))) + gap
    function optionWidth(w) {
        return labelWidth(w) + hostWindow.snapPx(w.kind === "checkbox" ? 42 : 28)
    }
    readonly property real timeOptionWidth: Math.max(0, ...formRows.map(row =>
        row.slice(2).reduce((width, w) => width + gap + optionWidth(w), 0)))
    readonly property var buttonWidths: buttons.map(w => Math.max(hostWindow.snapPx(80),
        labelWidth(w) + hostWindow.snapPx(32)))
    readonly property real footerWidth: buttonWidths.reduce((sum, w) => sum + w, 0)
                                        + Math.max(0, buttons.length - 1) * gap
    readonly property real minimumBodyWidth: Math.max(footerWidth, captionWidth + timeOptionWidth
        + hostWindow.capacityPx(metrics.advanceWidth("00.00.0000 00:00:00")) + hostWindow.snapPx(40))

    // Both flag sections share columns. Allow a long translation to use
    // space from its neighbour before falling back to a single column.
    readonly property var checks: fields.filter(w => w.kind === "checkbox"
        && !widgets.some(top => top.id === w.id))
    readonly property var columns: [...new Set(checks.map(w => w.x))].sort((a, b) => a - b)
    readonly property var minWidths: columns.map(x =>
        Math.max(...checks.filter(w => w.x === x).map(w => labelWidth(w))) + hostWindow.snapPx(40))

    function placeGroup(rects, group, top, span, listGrowth) {
        const lines = rows(group.children || [])
        const label = Math.max(0, ...lines.filter(r => r[0].kind === "text").map(r => labelWidth(r[0]) + gap))
        const inner = span - 2 * inset
        const free = inner - label - minWidths.reduce((sum, w) => sum + w, 0)
        const stack = free < 0
        const edges = [0]
        for (const minimum of minWidths)
            edges.push(edges[edges.length - 1] + minimum + free / columns.length)
        let y = top + line + inset
        for (const row of lines) {
            const h = row.some(w => w.kind === "edit") ? field : line
            const start = row[0].kind === "text" ? label : 0
            for (const w of row) {
                if (w.kind === "listBox") {
                    y += gap
                    const listHeight = 4 * listLine + listGrowth
                    rects[w.id] = Qt.rect(inset, y, inner, listHeight)
                    y += listHeight
                } else if (w.kind === "checkbox") {
                    const col = columns.indexOf(w.x)
                    const left = stack ? start : start + hostWindow.snapPx(edges[col])
                    const right = stack ? inner : start + hostWindow.snapPx(edges[col + 1]) - gap
                    rects[w.id] = Qt.rect(inset + left, y, right - left, h)
                    if (stack)
                        y += h
                } else if (w.kind === "text") {
                    rects[w.id] = Qt.rect(inset, y, label, h)
                } else {
                    rects[w.id] = Qt.rect(inset + start, y, inner - start, h)
                }
            }
            if (row[0].kind !== "listBox" && !(stack && row.some(w => w.kind === "checkbox")))
                y += h
            if (h === field && row !== lines[lines.length - 1])
                y += gap
        }
        y += inset
        rects[group.id] = Qt.rect(0, top, span, y - top)
        return y
    }

    function layout(span, listGrowth) {
        const rects = {}
        let y = 0
        let times = false
        for (const row of formRows) {
            const first = row[0]
            if (first.kind === "group") {
                y = placeGroup(rects, first, y, span, listGrowth) + inset
                times = true
            } else if (row.length === 1) {
                rects[first.id] = Qt.rect(0, y, span, line)
                y += line + gap
            } else {
                const right = span - (times ? timeOptionWidth : 0)
                const h = row[1].kind === "text" ? line : field
                rects[first.id] = Qt.rect(0, y, captionWidth, h)
                // Read-only timestamps share the text inset of F4TextField.
                const left = captionWidth + (row[1].kind === "text" ? gap : 0)
                rects[row[1].id] = Qt.rect(left, y, right - left, h)
                let x = right
                for (const option of row.slice(2)) {
                    const width = optionWidth(option)
                    rects[option.id] = Qt.rect(x + gap, y, width, h)
                    x += gap + width
                }
                y += h + gap
            }
        }
        return { rects: rects, height: Math.max(0, y - gap) }
    }

    readonly property var natural: layout(width, 0)
    implicitHeight: natural.height + footerGap + field
    readonly property var plan: {
        const delta = viewport.height - natural.height
        if (delta < -listLine)
            return layout(width - inset, -listLine)
        return layout(width, delta)
    }

    function revealFocus() {
        const r = plan.rects[focusId]
        let offset = viewport.contentY
        if (r && r.y < offset)
            offset = r.y
        else if (r && r.y + r.height > offset + viewport.height)
            offset = r.y + r.height - viewport.height
        viewport.contentY = hostWindow.snapPx(Math.max(0, Math.min(offset, viewport.contentHeight - viewport.height)))
    }
    onFocusIdChanged: Qt.callLater(revealFocus)
    onHeightChanged: Qt.callLater(revealFocus)
    onWidthChanged: Qt.callLater(revealFocus)

    Flickable {
        id: viewport
        objectName: "attributesViewport"
        width: body.width
        height: Math.max(0, body.height - body.field - body.footerGap)
        contentWidth: width
        contentHeight: Math.max(height, body.plan.height)
        clip: true
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        boundsMovement: Flickable.StopAtBounds
        onMovementEnded: contentY = body.hostWindow.snapPx(contentY)
        DialogWheelScroll { viewport: viewport; hostWindow: body.hostWindow }
        ScrollBar.vertical: F4ScrollBar {
            hostWindow: body.hostWindow
            policy: ScrollBar.AsNeeded
            visible: viewport.contentHeight > viewport.height + 0.5
        }

        Repeater {
            model: SemanticChildrenModel { widgets: body.groups }
            delegate: Item {
                id: section
                required property var widgetData
                readonly property rect area: body.plan.rects[widgetData.id] || Qt.rect(0, 0, 0, 0)
                y: area.y
                width: area.width
                height: area.height
                Text {
                    id: heading
                    objectName: "dialogWidget-" + section.widgetData.id + "GroupTitle"
                    x: body.inset
                    width: parent.width - 2 * x
                    height: body.line
                    text: String(section.widgetData.title || "").trim()
                    textFormat: Text.PlainText
                    color: body.hostWindow.textColor
                    font: Qt.font({family: body.hostWindow.font.family,
                                   pixelSize: body.hostWindow.font.pixelSize, bold: true})
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    transform: Translate {
                        x: body.hostWindow.dialogPixelOffsetX(heading, body.hostWindow.contentItem)
                        y: body.hostWindow.dialogPixelOffsetY(heading, body.hostWindow.contentItem)
                    }
                }
                Rectangle {
                    objectName: "dialogWidget-" + section.widgetData.id + "GroupSurface"
                    y: body.line
                    width: parent.width
                    height: Math.max(0, parent.height - y)
                    radius: body.hostWindow.snapPx(10)
                    color: Qt.tint(body.hostWindow.dialogBg, Qt.rgba(1, 1, 1, 0.035))
                }
            }
        }

        Repeater {
            model: SemanticChildrenModel { widgets: body.fields }
            delegate: SemanticWidgetDelegate {
                required property var widgetData
                readonly property rect area: body.plan.rects[widgetData.id] || Qt.rect(0, 0, 0, 0)
                hostWindow: body.hostWindow
                widget: widgetData
                positionedByParent: true
                x: area.x
                y: area.y
                width: area.width
                height: area.height
            }
        }
    }

    Row {
        x: body.hostWindow.snapPx((body.width - width) / 2)
        y: body.height - body.field
        spacing: body.gap
        Repeater {
            model: SemanticChildrenModel { widgets: body.buttons }
            delegate: SemanticWidgetDelegate {
                required property var widgetData
                required property int index
                hostWindow: body.hostWindow
                widget: widgetData
                positionedByParent: true
                width: body.buttonWidths[index]
                height: body.field
            }
        }
    }
}
