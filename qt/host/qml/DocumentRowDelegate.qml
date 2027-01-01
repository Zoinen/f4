pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

Rectangle {
    id: documentRow

    required property int index
    required property bool loaded
    required property var rowData
    required property ApplicationWindow hostWindow
    required property var documentRoot
    required property ListView documentList
    required property DocumentViewportController viewportController

    objectName: "documentRowDelegate"
    property bool countedAsLive: true
    // Live delegate text remains active for loaded slots so viewport rebases
    // and navigation updates do not blank the text between placement and render.
    readonly property bool contentActive: loaded || documentRoot.documentKind === "editor"
    readonly property bool previewOccurrences: loaded && documentRoot.pointerOccurrences !== null
        && (rowData.occurrenceText !== undefined || !rowData.visualWidth)
    readonly property var occurrenceSpans: previewOccurrences
        ? (documentRoot.pointerOccurrences[rowData.visualRow] || []) : []
    // Retain match rectangles while dragging back and forth over the same
    // word, including frames where the shorter selection has more matches.
    property int occurrenceCapacity: 0
    readonly property int occurrenceCount: occurrenceSpans.length
    onOccurrenceCountChanged: if (occurrenceCount > occurrenceCapacity) occurrenceCapacity = occurrenceCount
    onPreviewOccurrencesChanged: if (!previewOccurrences) occurrenceCapacity = 0
    readonly property string editorMarkup:
        documentRoot.documentKind === "editor" && documentRoot.rendererColumns > 0
        && !(previewOccurrences && rowData.occurrenceBaseRuns) ? rowData._inlineMarkup || "" : ""
    readonly property var paintedRuns: {
        const runs = (previewOccurrences && rowData.occurrenceBaseRuns) || rowData.runs || []
        if (!documentRoot.terminalSurface || !loaded)
            return runs
        let parts = null
        for (let i = 0; i < runs.length; ++i) {
            const run = runs[i]
            const text = run.text || ""
            const boxes = /[─│┌┐└┘├┤┬┴┼━┃┏┓┗┛┣┫┳┻╋]+/g
            let start = 0
            for (let match = boxes.exec(text); match; match = boxes.exec(text)) {
                if (!parts)
                    parts = runs.slice(0, i)
                if (match.index > start)
                    parts.push(Object.assign({}, run, {text: text.slice(start, match.index)}))
                parts.push(Object.assign({}, run, {text: match[0], boxDrawing: true}))
                start = match.index + match[0].length
            }
            if (parts && start < text.length)
                parts.push(start ? Object.assign({}, run, {text: text.slice(start)}) : run)
        }
        return parts || runs
    }
    // A numeric Repeater replaces every delegate when its count changes.
    // MC merges styles across a selected file and splits them on deselection.
    // Keep this physical row's slots while it presents the alternate screen.
    readonly property int alternateRunCount: loaded && documentRoot.terminalAlternateScreen
                                              ? paintedRuns.length : 0
    property int alternateRunCapacity: 0
    onAlternateRunCountChanged: {
        if (alternateRunCount === 0 || alternateRunCount > alternateRunCapacity)
            alternateRunCapacity = alternateRunCount
    }
    onRowDataChanged: if (runRow.visible) viewportController.placeStyledRow(runRow)
    onLoadedChanged: if (runRow.visible) viewportController.placeStyledRow(runRow)
    width: ListView.view.width
    height: documentRoot.rowHeight
    color: "transparent"
    Component.onCompleted: {
        ++documentRoot.liveRowDelegateCount
        if (runRow.visible && viewportController.applyingFrameWindow)
            viewportController.placeStyledRow(runRow)
    }
    Component.onDestruction: {
        if (countedAsLive)
            --documentRoot.liveRowDelegateCount
    }
    ListView.onPooled: {
        if (countedAsLive) {
            countedAsLive = false
            --documentRoot.liveRowDelegateCount
        }
    }
    ListView.onReused: {
        if (!countedAsLive) {
            countedAsLive = true
            ++documentRoot.liveRowDelegateCount
        }
    }

    Loader {
        id: separator
        active: documentRow.loaded && documentRow.documentRoot.terminalSurface
                && documentRow.hostWindow.showTerminalCommandSeparators
                && !!documentRow.rowData.commandSeparator
        y: documentRow.rowData.commandSeparator === "center"
           ? (documentRow.height - height) / 2 : 0
        width: documentRow.hostWindow.snapPx(documentRow.width)
        height: 1 / documentRow.hostWindow.dpr
        sourceComponent: Rectangle {
            id: separatorLine
            objectName: "terminalCommandSeparator"
            color: documentRow.hostWindow.separatorColor
            transform: Translate {
                x: documentRow.documentRoot.pixelOffsetX(separatorLine)
                y: documentRow.documentRoot.pixelOffsetY(separatorLine)
            }
            Accessible.ignored: true
        }
    }

    Row {
        id: runRow
        anchors.left: parent.left
        anchors.leftMargin: documentRow.documentRoot.textHorizontalInset
        height: parent.height
        z: 1
        visible: documentRow.loaded
                 && documentRow.editorMarkup === ""
                 && documentRow.rowData.runs !== undefined
                 && documentRow.rowData.runs.length > 0
        onVisibleChanged: {
            if (visible && documentRow.viewportController.applyingFrameWindow)
                documentRow.viewportController.placeStyledRow(runRow)
        }

        Repeater {
            id: runRepeater
            // A new array value is not a new set of visual objects. Keep the
            // same run leaves while their count is stable; data/style bindings
            // update them in place.
            model: documentRow.editorMarkup !== "" ? 0 : documentRow.documentRoot.documentKind === "editor"
                   ? documentRow.paintedRuns.length
                   : (documentRow.documentRoot.standaloneViewport
                    || documentRow.documentRoot.terminalSurface)
                   ? (documentRow.loaded
                      ? Math.max(documentRow.paintedRuns.length, documentRow.alternateRunCapacity) : 0)
                   : (documentRow.loaded
                      ? documentRow.rowData.runs || [] : [])

            delegate: Item {
                id: runSegment
                required property int index
                readonly property var runData:
                    documentRow.paintedRuns[index] || ({})
                visible: index < documentRow.paintedRuns.length
                height: runRow.height
                width: Math.max(runLabel.implicitWidth,
                                Number((runSegment.runData.text || "").length)
                                * Number(documentRow.documentRoot.terminalCellWidth || 0))
                readonly property color color: documentRow.documentRoot.terminalSurface
                       ? documentRow.hostWindow.terminalPalette.resolve(runData, false, runData.background || "transparent")
                       : documentRow.documentRoot.runBackground(runData.background)

                // Keep backgrounds below the row selection, independently of
                // the text layer. A colored run must not cover mouse selection.
                Rectangle {
                    objectName: "documentRunBackground"
                    parent: documentRow
                    x: runRow.x + runSegment.x
                    y: runRow.y + runSegment.y
                    width: runSegment.width
                    height: runSegment.height
                    visible: runRow.visible && runSegment.visible
                    color: runSegment.color
                    z: -1
                }

                Text {
                    id: runLabel
                    objectName: "documentRunText"
                    anchors.verticalCenter: parent.verticalCenter
                    visible: runSegment.runData.boxDrawing !== true || font.underline || font.strikeout
                    text: !documentRow.contentActive ? ""
                          : runSegment.runData.boxDrawing === true
                          ? (font.underline || font.strikeout ? " ".repeat(runSegment.runData.text.length) : "")
                          : documentRow.hostWindow.cleanText(runSegment.runData.text)
                    textFormat: Text.PlainText
                    renderType: documentRow.hostWindow.fontRenderType
                    color: documentRow.documentRoot.terminalSurface
                           ? documentRow.hostWindow.terminalPalette.resolve(runSegment.runData, true,
                                runSegment.runData.foreground || documentRow.hostWindow.textColor)
                           : documentRow.hostWindow.cleanText(
                               runSegment.runData.foreground) !== ""
                           ? runSegment.runData.foreground
                           : documentRow.hostWindow.textColor
                    font.family:
                        documentRow.hostWindow.guiMonospaceFontFamily
                    font.pixelSize:
                        documentRow.documentRoot.documentFontPixelSize
                    font.bold: runSegment.runData.bold === true
                    font.underline: runSegment.runData.underline === true
                    font.strikeout: runSegment.runData.strikeout === true
                    transform: Translate {
                        x: documentRow.documentRoot.pixelOffsetX(runLabel)
                        y: documentRow.documentRoot.pixelOffsetY(runLabel)
                    }
                }

                Loader {
                    id: boxLayer
                    anchors.fill: parent
                    // A change in the preceding ANSI runs can make this slot
                    // alternate between a border and a caption. Retain the
                    // strokes until the row stops presenting that screen.
                    readonly property string currentGlyphs: runSegment.runData.boxDrawing === true
                                                            ? runSegment.runData.text : ""
                    property string lastGlyphs: ""
                    onCurrentGlyphsChanged: if (currentGlyphs !== "") lastGlyphs = currentGlyphs
                    active: currentGlyphs !== "" || (documentRow.alternateRunCapacity > 0 && lastGlyphs !== "")
                    visible: currentGlyphs !== ""
                    onActiveChanged: if (!active) lastGlyphs = ""
                    sourceComponent: TerminalBoxRun {
                        glyphs: boxLayer.currentGlyphs || boxLayer.lastGlyphs
                        ink: runLabel.color
                        cellWidth: documentRow.documentRoot.terminalCellWidth
                        dpr: documentRow.hostWindow.dpr
                    }
                }
            }
        }
    }

    Text {
        id: plainDocumentText
        objectName: "documentPlainText"
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: documentRow.documentRoot.textHorizontalInset
        // Let Text manage its own implicit height outside Quick View. Binding
        // height back to implicitHeight re-enters elision when the dock closes.
        height: documentRow.documentRoot.quickViewText ? parent.height : undefined
        verticalAlignment: Text.AlignVCenter
        // Tight native-text bounds avoid rasterizing the empty viewport tail.
        // Allocate complete physical pixels once when the text width changes.
        width: documentRow.editorMarkup !== ""
            ? Math.ceil(implicitWidth * documentRow.hostWindow.dpr) / documentRow.hostWindow.dpr
            : Math.max(0, documentRow.width
                       - documentRow.documentRoot.textHorizontalInset * 2
                       - documentRow.documentRoot.documentGutterWidth)
        visible: documentRow.loaded
                 && (documentRow.editorMarkup !== "" || !documentRow.rowData.runs
                     || documentRow.rowData.runs.length === 0)
        // Styled runs already own their text layout. An invisible fallback
        // must not concatenate and shape the same row again.
        text: documentRow.editorMarkup !== "" ? documentRow.editorMarkup
              : documentRow.contentActive && (!documentRow.rowData.runs
                   || documentRow.rowData.runs.length === 0)
              ? documentRow.hostWindow.rowText(documentRow.rowData) : ""
        textFormat: documentRow.editorMarkup !== "" ? Text.StyledText : Text.PlainText
        renderType: documentRow.hostWindow.fontRenderType
        color: documentRow.hostWindow.textColor
        font.family: documentRow.hostWindow.guiMonospaceFontFamily
        font.pixelSize: documentRow.documentRoot.documentFontPixelSize
        elide: documentRow.editorMarkup !== "" ? Text.ElideNone : Text.ElideRight
        z: 1
        transform: Translate {
            x: documentRow.documentRoot.pixelOffsetX(plainDocumentText)
            y: documentRow.documentRoot.pixelOffsetY(plainDocumentText)
        }
    }

    readonly property var terminalSelectionRange:
        documentRoot.terminalSurface ? documentRoot.terminalSelectionRangeForRow(
            loaded ? Number(rowData.visualRow || 0) : -1, width)
            : ({valid: false, start: 0, end: 0})
    readonly property var viewerSelectionRange:
        documentRoot.viewerSelectionEnabled
        ? documentRoot.viewerSelectionRangeForRow(loaded ? rowData : null)
        : ({valid: false, start: 0, end: 0})

    Repeater {
        model: documentRow.documentRoot.editorSelectionOverlayCount
        delegate: Rectangle {
            required property int index
            readonly property var modelData: documentRow.documentRoot.editorSelectionRangeForRow(
                documentRow.loaded ? Number(documentRow.rowData.visualRow || 0) : -1,
                documentRow.loaded ? Number(documentRow.rowData.visualWidth || 0) : 0,
                index === 0 ? documentRow.documentRoot.selectionCursorFrame
                            : (documentRow.documentRoot.cursorFrame.secondaryCarets || [])[index - 1])
            id: editorSelectionClip
            objectName: index === 0 ? "documentEditorSelectionClip" : "documentEditorSecondarySelectionClip-" + index
            readonly property real rawStartX:
                documentRow.documentRoot.textHorizontalInset
                + editorSelectionClip.modelData.start
                  * documentRow.documentRoot.terminalCellWidth
            readonly property real rawEndX:
                documentRow.documentRoot.textHorizontalInset
                + editorSelectionClip.modelData.end
                  * documentRow.documentRoot.terminalCellWidth
            readonly property real snappedEndX:
                documentRow.hostWindow.snapPx(rawEndX)
            x: documentRow.hostWindow.snapPx(rawStartX)
            y: 0
            width: Math.max(0, snappedEndX - x)
            // Repeater detaches this item before disposal; the row still owns
            // its height throughout that cleanup interval.
            height: documentRow.height
            visible: documentRow.loaded && editorSelectionClip.modelData.valid
            color: documentRow.hostWindow.cleanText(
                       documentRow.documentRoot.cursorFrame.selectionBackground)
                   !== ""
                   ? documentRow.documentRoot.cursorFrame.selectionBackground
                   : documentRow.hostWindow.selectedBg
            clip: true
            z: 2

            Text {
                id: editorSelectedText
                objectName: editorSelectionClip.index === 0 ? "documentEditorSelectedText" : "documentEditorSecondarySelectedText-" + editorSelectionClip.index
                x: documentRow.documentRoot.textHorizontalInset
                   - editorSelectionClip.x
                anchors.verticalCenter: parent.verticalCenter
                text: documentRow.contentActive && editorSelectionClip.visible
                      ? documentRow.hostWindow.rowText(documentRow.rowData) : ""
                textFormat: Text.PlainText
                renderType: documentRow.hostWindow.fontRenderType
                color: documentRow.hostWindow.cleanText(
                           documentRow.documentRoot.cursorFrame.selectionForeground)
                       !== ""
                       ? documentRow.documentRoot.cursorFrame.selectionForeground
                       : documentRow.hostWindow.textColor
                font.family: documentRow.hostWindow.guiMonospaceFontFamily
                font.pixelSize: documentRow.hostWindow.guiMonospaceFontPixelSize
                font.bold:
                    documentRow.documentRoot.cursorFrame.selectionBold === true
                font.underline:
                    documentRow.documentRoot.cursorFrame.selectionUnderline
                    === true
                font.strikeout:
                    documentRow.documentRoot.cursorFrame.selectionStrikeout
                    === true
                transform: Translate {
                    x: documentRow.documentRoot.pixelOffsetX(editorSelectedText)
                    y: documentRow.documentRoot.pixelOffsetY(editorSelectedText)
                }
            }
        }
    }

    Repeater {
        model: documentRow.occurrenceCapacity
        delegate: Rectangle {
            id: occurrenceClip
            required property int index
            objectName: "documentPointerOccurrence"
            visible: index < documentRow.occurrenceCount
            readonly property var span: documentRow.occurrenceSpans[index] || {start: 0, end: 0}
            readonly property int scrollLeft: documentRow.documentRoot.presentationFrame.scrollLeft || 0
            readonly property real cell: documentRow.documentRoot.terminalCellWidth
            readonly property real inset: documentRow.documentRoot.textHorizontalInset
            x: documentRow.hostWindow.snapPx(inset + Math.max(0, span.start - scrollLeft) * cell)
            width: Math.max(0, documentRow.hostWindow.snapPx(inset + Math.min(span.end - scrollLeft,
                documentRow.documentRoot.presentationFrame.viewportColumns || span.end) * cell) - x)
            height: documentRow.height
            color: documentRow.documentRoot.presentationFrame.occurrenceBackground
            transform: Translate {
                x: documentRow.documentRoot.pixelOffsetX(occurrenceClip)
                y: documentRow.documentRoot.pixelOffsetY(occurrenceClip)
            }
        }
    }

    Loader {
        id: terminalSearchHighlight
        readonly property var match: documentRow.documentRoot.terminalSurface
            ? documentRow.documentRoot.presentationFrame.searchMatch : null
        readonly property int row: documentRow.loaded ? Number(documentRow.rowData.visualRow) : -1
        active: !!match && row >= match.startRow && row <= match.endRow
        readonly property real cellWidth: documentRow.documentRoot.terminalCellWidth
        readonly property real leftEdge: active && row === match.startRow
            ? documentRow.hostWindow.snapPx(match.startColumn * cellWidth) : 0
        readonly property real rightEdge: active && row === match.endRow
            ? documentRow.hostWindow.snapPx(match.endColumn * cellWidth)
            : documentRow.hostWindow.snapPx(documentRow.width)
        x: leftEdge
        width: Math.max(0, rightEdge - leftEdge)
        height: documentRow.height
        sourceComponent: Rectangle {
            id: highlight
            objectName: "terminalSearchMatch"
            color: documentRow.hostWindow.selectedBg
            transform: Translate {
                x: documentRow.documentRoot.pixelOffsetX(highlight)
                y: documentRow.documentRoot.pixelOffsetY(highlight)
            }
        }
    }

    Rectangle {
        x: documentRow.documentRoot.textHorizontalInset
           + documentRow.terminalSelectionRange.start
             * documentRow.documentRoot.terminalCellWidth
        y: 0
        width: Math.max(0,
            (documentRow.terminalSelectionRange.end
             - documentRow.terminalSelectionRange.start)
            * documentRow.documentRoot.terminalCellWidth)
        height: parent.height
        visible: documentRow.documentRoot.terminalSurface
                 && documentRow.loaded
                 && documentRow.terminalSelectionRange.valid
        color: documentRow.hostWindow.selectedBg
        opacity: 0.72
        z: 0
    }

    Rectangle {
        objectName: "documentViewerSelection"
        x: documentRow.hostWindow.snapPx(documentRow.documentRoot.textHorizontalInset
            + documentRow.viewerSelectionRange.start * documentRow.documentRoot.terminalCellWidth)
        y: 0
        width: Math.max(0, documentRow.hostWindow.snapPx(documentRow.documentRoot.textHorizontalInset
            + documentRow.viewerSelectionRange.end * documentRow.documentRoot.terminalCellWidth) - x)
        height: parent.height
        visible: documentRow.documentRoot.viewerSelectionEnabled
                 && documentRow.loaded
                 && documentRow.viewerSelectionRange.valid
        color: documentRow.hostWindow.selectedBg
        opacity: 0.72
        z: 0
    }
}
