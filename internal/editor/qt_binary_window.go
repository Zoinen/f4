package editor

import (
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/vtui"
)

// Binary modes have no relationship to the text line index. Collect the byte
// ranges and the caret from the same rendering pass that produces the cells.
func (ev *EditorView) semanticBinaryWindow(width int) (semantic.SemanticSurfaceWindow, semanticEditorCursorState) {
	height := ev.ViewportHeight()
	window := semantic.SemanticSurfaceWindow{ViewportRows: height}
	cursor := semanticEditorCursorState{line: ev.CursorLine, pos: ev.CursorPos}
	if height <= 0 || width <= 0 || semantic.NativeDocumentLayoutPending(ev.NativeViewportRevision) {
		return window, cursor
	}

	buffer := semantic.SemanticWindowBufferRows(height)
	// At most one instruction per byte before the viewport. The first
	// visible instruction always starts exactly at HexTopOffset.
	lookback := buffer
	render := ev.renderDecode
	if ev.HexMode {
		lookback *= 16
		render = ev.renderHex
	}
	start := max(0, ev.HexTopOffset-lookback)
	count := height + 2*buffer
	window.Start = int64(start)
	window.Rows = make([]extui.TextRowModel, 0, count)
	addRow := func(from, to int) {
		index := len(window.Rows)
		if from < ev.HexTopOffset {
			window.ViewportRow++
		} else if index-window.ViewportRow < height {
			window.ViewportSpan = int64(to - ev.HexTopOffset)
		}
		window.End = int64(to)
		window.Rows = append(window.Rows, extui.TextRowModel{
			Index: index, VisualRow: from, Offset: int64(from), EndOffset: int64(to),
		})
	}
	rendered := semantic.SemanticRenderSurface(ev.X1, ev.Y1+1, ev.X1+width-1, ev.Y1+count, func(scr *vtui.ScreenBuf) {
		scr.FillRect(ev.X1, ev.Y1+1, ev.X1+width-1, ev.Y1+count, ' ', ev.colorerBaseAttr())
		render(scr, start, count, addRow)
	})
	for i := range window.Rows {
		window.Rows[i].Runs = rendered.Rows[i]
	}
	window.Rows = semantic.SemanticRowsWithContentKeys(window.Rows)
	window.Ready = len(window.Rows) > window.ViewportRow || ev.Pt.Size() == 0
	if rendered.CursorVisible && rendered.CursorY >= 0 && rendered.CursorY < len(window.Rows) {
		cursor.visible = ev.IsVisible() && !ev.Saving && !ev.pasting
		cursor.visualRow, cursor.visualColumn = rendered.CursorY-window.ViewportRow, rendered.CursorX
		cursor.absoluteRow, cursor.absoluteColumn = window.Rows[rendered.CursorY].Offset, rendered.CursorX
		cursor.shape = rendered.CursorShape
	}
	return window, cursor
}
