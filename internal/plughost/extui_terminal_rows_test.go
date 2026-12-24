package plughost

import (
	"bytes"
	"fmt"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
)

func TestAlternateTerminalWindowRowsOnWire(t *testing.T) {
	window := func(columns, rows, selected int) map[string]any {
		term := extui.TerminalModel{
			ID: "ssh", AltScreen: true, Columns: columns, ViewportRows: rows,
			WindowEnd: int64(rows), WindowRows: make([]extui.TextRowModel, rows),
		}
		for i := range term.WindowRows {
			r := extui.TextRowModel{Index: i, VisualRow: i,
				Runs: []extui.RunModel{{Text: fmt.Sprintf("%2d %s", i, strings.Repeat("x", columns-3))}}}
			if i == selected {
				r.Runs[0].Background = "#00aaaa"
			}
			r.ContentKey = extui.TextRowContentKey(r)
			term.WindowRows[i] = r
		}
		return term.ToMap()
	}
	for _, negotiated := range []bool{false, true} {
		t.Run(fmt.Sprintf("negotiated=%t", negotiated), func(t *testing.T) {
			var wire bytes.Buffer
			sender := &extUiMessageSender{w: &wire, terminalWindowRows: negotiated}
			read := func() (map[string]any, int) {
				t.Helper()
				size := wire.Len()
				payload, err := extUiReadMessage(&wire)
				if err != nil {
					t.Fatal(err)
				}
				return payload, size
			}
			patch := func(terminal map[string]any) (map[string]any, int) {
				t.Helper()
				value := extui.ScenePatch{Shell: &extui.ShellPatch{
					MapPatch: extui.MapPatch{Set: extui.M{"terminal": terminal}},
				}}
				if err := sender.Send(value.ToMap()); err != nil {
					t.Fatal(err)
				}
				message, size := read()
				return semantic.AppMap(semantic.AppMap(semantic.AppMap(message["shell"])["set"])["terminal"]), size
			}
			first := window(120, 60, 12)
			full, fullSize := patch(first)
			if len(semantic.AppMapSlice(full["windowRows"])) != 60 {
				t.Fatal("first update did not establish the full terminal")
			}
			second := window(120, 60, 13)
			move, moveSize := patch(second)
			if negotiated {
				updates := semantic.AppMapSlice(move["windowRowUpdates"])
				if len(updates) != 2 || semantic.Int(updates[0]["index"]) != 12 || semantic.Int(updates[1]["index"]) != 13 ||
					move["windowRows"] != nil || move["baseWindowContentKey"] != first["windowContentKey"] ||
					moveSize >= fullSize/4 {
					t.Fatalf("cursor move: updates=%d bytes=%d vs %d", len(updates), moveSize, fullSize)
				}
				t.Logf("60x120 cursor move: %d bytes (full %d)", moveSize, fullSize)
			} else if len(semantic.AppMapSlice(move["windowRows"])) != 60 || move["windowRowUpdates"] != nil {
				t.Fatal("legacy host did not receive complete rows")
			}
			// A gap can request a complete replacement even between two identical-size updates.
			scene := extui.M{"shell": extui.M{"terminal": second}}
			snapshot, ok := semanticStreamSnapshot(scene, "shell")
			if !ok {
				t.Fatal("no authoritative shell snapshot")
			}
			if err := sender.SendSemanticSnapshot("shell", snapshot); err != nil {
				t.Fatal(err)
			}
			reply, _ := read()
			term := semantic.AppMap(semantic.AppMap(semantic.AppMap(reply["state"])["shell"])["terminal"])
			if len(semantic.AppMapSlice(term["windowRows"])) != 60 || term["windowContentKey"] != second["windowContentKey"] {
				t.Fatal("resync did not deliver the complete current grid")
			}
			resized, _ := patch(window(132, 60, 13))
			if len(semantic.AppMapSlice(resized["windowRows"])) != 60 || resized["windowRowUpdates"] != nil {
				t.Fatal("width change reused old row coordinates")
			}
		})
	}
}
