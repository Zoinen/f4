pragma ComponentBehavior: Bound

import QtQml

QtObject {
    required property var frame
    required property var presentationFrame
    required property var selectionCursorFrame

    function columnAt(row, index) {
        return row.occurrenceColumns ? row.occurrenceColumns[index]
                                     : (row.occurrenceStart || 0) + index
    }

    function indexAt(row, column) {
        const text = row.occurrenceText || ""
        if (!row.occurrenceColumns)
            return Math.max(0, Math.min(text.length, column - (row.occurrenceStart || 0)))
        let i = 0
        while (i < text.length && columnAt(row, i + 1) <= column)
            ++i
        return i
    }

    // Work on the committed viewport only. Join soft wraps before matching,
    // then project each overlap back onto that fragment's display cells.
    function prepareWindow(rows) {
        const byRow = {}
        const lines = []
        for (let i = 0; i < rows.length;) {
            const group = []
            let text = ""
            let row = rows[i++]
            if (!row || !row.occurrenceText)
                continue
            while (true) {
                const item = {row: row, start: text.length, line: lines.length}
                group.push(item)
                byRow[row.visualRow] = item
                text += row.occurrenceText
                const next = i < rows.length ? rows[i] : null
                if (!next || next.logicalLine !== row.logicalLine || !next.occurrenceText
                        || next.offset !== row.endOffset || next.occurrenceStart
                        || columnAt(row, row.occurrenceText.length) !== row.visualWidth)
                    break
                row = next
                ++i
            }
            lines.push({parts: group, text: text})
        }
        return {byRow: byRow, lines: lines}
    }

    function pointerMatches(preview, source) {
        const result = {}
        if (preview.rectSelection)
            return result
        const anchor = source.byRow[preview.selectionAnchorRow]
        const focus = source.byRow[preview.cursorAbsoluteRow]
        if (!anchor || !focus)
            return null
        if (anchor.row.logicalLine !== focus.row.logicalLine)
            return result
        if (anchor.line !== focus.line)
            return null
        function position(item, column) {
            const row = item.row
            if (column < columnAt(row, 0) || column > columnAt(row, row.occurrenceText.length))
                return -1
            return item.start + indexAt(row, column)
        }
        const start = position(anchor, preview.selectionAnchorColumn)
        const end = position(focus, preview.cursorAbsoluteColumn)
        if (start < 0 || end < 0)
            return null
        if (Math.abs(end - start) > 256)
            return result
        const needle = source.lines[anchor.line].text.substring(start, end)
        if (!needle || /^[ \t]*$|[\r\n]/.test(needle))
            return result
        const bytes = encodeURIComponent(needle).replace(/%[0-9A-F]{2}/g, "x").length
        if (bytes < 2 || bytes > 256)
            return result

        for (const line of source.lines) {
            const group = line.parts
            const text = line.text
            let part = 0
            for (let pos = text.indexOf(needle); pos >= 0; pos = text.indexOf(needle, pos + 1)) {
                while (part + 1 < group.length && group[part + 1].start <= pos)
                    ++part
                for (let j = part; j < group.length && group[j].start < pos + needle.length; ++j) {
                    const item = group[j]
                    const r = item.row
                    const a = columnAt(r, Math.max(0, pos - item.start))
                    const b = columnAt(r, Math.min(r.occurrenceText.length, pos + needle.length - item.start))
                    const spans = result[r.visualRow] || (result[r.visualRow] = [])
                    if (spans.length && spans[spans.length - 1].end >= a)
                        spans[spans.length - 1].end = Math.max(b, spans[spans.length - 1].end)
                    else
                        spans.push({start: a, end: b})
                }
            }
        }
        // Clip the merged hits so an overlapping match can still show on
        // either side of a selection, including across soft wraps.
        const carets = [preview].concat(preview.secondaryCarets || [])
        const left = Number(presentationFrame.scrollLeft || 0)
        for (const key of Object.keys(result)) {
            const row = source.byRow[key].row
            for (const caret of carets) {
                const range = rangeForRow(row.visualRow, row.visualWidth, caret)
                if (!range.valid)
                    continue
                const a = left + range.start
                const b = left + range.end
                const visible = []
                for (const span of result[key]) {
                    if (span.end <= a || span.start >= b) {
                        visible.push(span)
                    } else {
                        if (span.start < a)
                            visible.push({start: span.start, end: a})
                        if (span.end > b)
                            visible.push({start: b, end: span.end})
                    }
                }
                result[key] = visible
            }
        }
        return result
    }

    function rangeForRow(visualRow, visualWidth, caretState) {
        const caret = caretState || selectionCursorFrame
        let empty = ({ "valid": false, "start": 0, "end": 0 })
        const rectangular = caret.rectSelection === true
        if (frame.kind !== "editor" || presentationFrame.hexMode === true
                || presentationFrame.decodeMode === true
                || (caret.selection !== true && !rectangular) || visualRow < 0)
            return empty
        let anchorRow = Number(rectangular ? caret.rectAnchorRow : caret.selectionAnchorRow) || 0
        let anchorColumn = Number(rectangular ? caret.rectAnchorColumn : caret.selectionAnchorColumn) || 0
        let focusRow = Number(rectangular ? caret.rectFocusRow : caret.cursorAbsoluteRow) || 0
        let focusColumn = Number(rectangular ? caret.rectFocusColumn : caret.cursorAbsoluteColumn) || 0
        if (rectangular) {
            if (anchorRow > focusRow) {
                let swapRow = anchorRow
                anchorRow = focusRow
                focusRow = swapRow
            }
        } else if (anchorRow > focusRow
                || (anchorRow === focusRow && anchorColumn > focusColumn)) {
            let swapRow = anchorRow
            let swapColumn = anchorColumn
            anchorRow = focusRow
            anchorColumn = focusColumn
            focusRow = swapRow
            focusColumn = swapColumn
        }
        if (visualRow < anchorRow || visualRow > focusRow)
            return empty
        let start = rectangular ? Math.min(anchorColumn, focusColumn)
            : visualRow === anchorRow ? anchorColumn : 0
        let end = rectangular ? Math.max(anchorColumn, focusColumn)
            : visualRow === focusRow ? focusColumn : Math.max(0, visualWidth)
        const scrollLeft = Math.max(0, Number(presentationFrame.scrollLeft || 0))
        const rowEnd = Math.max(0, Number(visualWidth || 0) - scrollLeft)
        const viewportEnd = Math.max(0, Number(presentationFrame.viewportColumns || 0))
        start = Math.max(0, start - scrollLeft)
        end = Math.max(0, end - scrollLeft)
        if (viewportEnd > 0) {
            start = Math.min(start, viewportEnd)
            end = Math.min(end, viewportEnd)
        }
        if (!rectangular) {
            start = Math.min(start, rowEnd)
            end = Math.min(end, rowEnd)
        }
        return ({ "valid": end > start, "start": start, "end": end })
    }
}
