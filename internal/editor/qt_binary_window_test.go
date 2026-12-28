package editor

import (
	"strings"
	"testing"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtui"
)

func TestEditorDecodeWindowStartsAtChosenByte(t *testing.T) {
	// Force the preceding buffer to begin in the middle of a MOV instruction.
	ev := projectionTestEditor(t, strings.Repeat("\x48\x89\xc8", 30))
	ev.SetFocus(true)
	ev.NativeViewportColumns, ev.NativeViewportRows, ev.NativeViewportRevision = 90, 8, 1
	ev.DecodeMode, ev.DisasmMode = true, 64
	ev.HexTopOffset, ev.CursorPos = 30, 34
	node := ev.SemanticNode(nil)
	rows := semantic.AppMapSlice(node["rows"])
	if len(rows) != 8 || semantic.Int(rows[0]["offset"]) != 30 || semantic.Int(rows[0]["endOffset"]) != 33 ||
		semantic.Int(node["cursorVisualRow"]) != 1 || semantic.Int(node["cursorVisualColumn"]) != 15 {
		t.Fatalf("incorrect instruction boundary or cursor at offset %d", ev.CursorPos)
	}
	ev.CursorPos, ev.HexTopOffset = ev.Pt.Size(), ev.Pt.Size()
	node = ev.SemanticNode(nil)
	if semantic.Bool(node["layoutPending"]) || !semantic.Bool(node["cursorVisible"]) || semantic.Int(node["cursorVisualRow"]) != 0 {
		t.Fatal("switching at EOF lost the caret or left the layout pending")
	}
}

func TestEditorBinaryWindowIgnoresTextLineCount(t *testing.T) {
	for _, mode := range []string{"hex", "decode"} {
		t.Run(mode, func(t *testing.T) {
			// A single text line, but many byte rows. PUSH RAX is one byte.
			ev := projectionTestEditor(t, strings.Repeat("P", 1024))
			ev.NativeViewportColumns, ev.NativeViewportRows, ev.NativeViewportRevision = 90, 8, 1
			ev.SetFocus(true)
			ev.HexMode, ev.DecodeMode = mode == "hex", mode == "decode"
			ev.InvalidateDocumentMapping()
			step := 1
			if ev.HexMode {
				step = 16
			}
			ev.CursorPos = 3 * step
			node := ev.SemanticNode(nil)
			rows := semantic.AppMapSlice(node["rows"])
			if len(rows) != 8 || node["scrollUnit"] != "bytes" || node["mode"] != mode {
				t.Fatalf("got %d rows, unit %v, mode %v", len(rows), node["scrollUnit"], node["mode"])
			}
			if !semantic.Bool(node["cursorVisible"]) || semantic.Int(node["cursorVisualRow"]) != 3 ||
				semantic.Int(node["cursorVisualColumn"]) != 12 || semantic.Int(node["cursorAbsoluteRow"]) != ev.CursorPos {
				t.Fatalf("cursor visible=%v row=%v column=%v offset=%v", node["cursorVisible"], node["cursorVisualRow"], node["cursorVisualColumn"], node["cursorAbsoluteRow"])
			}
			if !ev.HandleSemanticAction(map[string]any{"action": "editor.scroll", "target": vtui.SemanticID(ev), "offset": 515, "generation": 2}) {
				t.Fatal("byte scroll ignored")
			}
			node = ev.SemanticNode(nil)
			top := 515 / step * step
			rows = semantic.AppMapSlice(node["rows"])
			if len(rows) != 8 || semantic.Int(node["viewportStart"]) != top || semantic.Int(node["viewportSpan"]) != 8*step ||
				semantic.Int(node["contentExtent"]) != 1024 || semantic.Int(node["windowGeneration"]) != 2 {
				t.Fatalf("scrolled rows=%d viewport=%v+%v extent=%v generation=%v", len(rows), node["viewportStart"], node["viewportSpan"], node["contentExtent"], node["windowGeneration"])
			}
			for i, row := range rows {
				if semantic.Int(row["offset"]) != top+i*step || semantic.Int(row["endOffset"]) != top+(i+1)*step {
					t.Fatalf("row %d addresses %v..%v", i, row["offset"], row["endOffset"])
				}
			}
			ev.HexMode, ev.DecodeMode = false, false
			ev.InvalidateDocumentMapping()
			node = ev.SemanticNode(nil)
			if node["scrollUnit"] != "rows" || semantic.Int(node["viewportStart"]) != 0 {
				t.Fatalf("byte scroll leaked into text mode: %v at %v", node["scrollUnit"], node["viewportStart"])
			}
		})
	}
}
