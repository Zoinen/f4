package terminal

import (
	"strings"
	"testing"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/vtui"
)

// A selection change in a full-screen file manager repaints the old and new
// highlight while the frame, listings and the other panel remain in place.
func BenchmarkAlternateScreenSelectionProjection(b *testing.B) {
	tv := NewTerminalView(274, 68)
	defer tv.Close()
	tv.SetAltScreen(true)
	panel := vtui.SetIndexBack(DefaultTermAttr, 4)
	selected := vtui.SetIndexBack(panel, 6)
	for _, row := range tv.AltLines {
		for x := range row {
			row[x] = vtui.CharInfo{Char: ' ', Attributes: panel}
		}
		for _, x := range []int{0, 115, 136, 137, 251, 273} {
			row[x].Char = '│'
		}
	}
	tv.SemanticModel(nil)
	b.ReportAllocs()
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		for x := 1; x < 136; x++ {
			tv.AltLines[3+i%2][x].Attributes = selected
			tv.AltLines[4-i%2][x].Attributes = panel
		}
		tv.SemanticModel(nil)
	}
}

func TestAlternateScreenProjectionDoesNotReshapeUnchangedRows(t *testing.T) {
	allocations := func(height int) float64 {
		tv := NewTerminalView(80, height)
		defer tv.Close()
		tv.SetAltScreen(true)
		for _, row := range tv.AltLines {
			for x := range row {
				row[x] = vtui.CharInfo{Char: '│', Attributes: DefaultTermAttr}
			}
		}
		first := tv.SemanticModel(nil)
		nextGlyph, oldGlyph := uint64('─'), uint64('│')
		return testing.AllocsPerRun(10, func() {
			tv.AltLines[1][1].Char = nextGlyph
			nextGlyph, oldGlyph = oldGlyph, nextGlyph
			next := tv.SemanticModel(nil)
			if next.WindowRows[0].ContentKey != first.WindowRows[0].ContentKey ||
				next.WindowRows[1].ContentKey == first.WindowRows[1].ContentKey {
				t.Fatal("projection did not isolate the changed row")
			}
			first = next
		})
	}
	short, tall := allocations(8), allocations(64)
	if tall > short+8 {
		t.Fatalf("one edited row cost %.0f allocations at 8 rows, %.0f at 64", short, tall)
	}
}

func TestTerminalSemanticLiveRewriteRetainsColorsThroughoutScrollback(t *testing.T) {
	vtui.SetDefaultPalette()
	tv := NewTerminalView(80, 8)
	defer tv.Close()
	parser := NewAnsiParser(tv, nil)
	parser.Process([]byte("\x1b[31mMoving 100 files\x1b[0m\r\n\x1b[34mWorker old\x1b[0m"))
	before := tv.SemanticModel(nil)
	parser.Process([]byte("\r\x1b[1A\x1b[2K\x1b[32mDone\x1b[0m\r\n\x1b[2K\x1b[34mWorker new\x1b[0m"))
	after := tv.SemanticModel(nil)
	if after.ContentExtent != before.ContentExtent {
		t.Fatalf("live rewrite grew history: %d -> %d", before.ContentExtent, after.ContentExtent)
	}
	if after.ToMap()["windowContentKey"] == before.ToMap()["windowContentKey"] {
		t.Fatal("live rewrite did not change the published window content key")
	}
	text := terminalModelText(semantic.AppMapSlice(after.ToMap()["windowRows"]))
	if strings.Contains(text, "Moving") || strings.Contains(text, "files") || strings.Contains(text, "old") {
		t.Fatalf("erase-line retained old progress contents: %q", text)
	}
	assertRun := func(model *extui.TerminalModel, label, color string) string {
		t.Helper()
		for _, row := range model.WindowRows {
			for _, run := range row.Runs {
				if run.Text == label {
					if run.Foreground != color {
						t.Fatalf("%q foreground=%q, want %q", label, run.Foreground, color)
					}
					return row.ContentKey
				}
			}
		}
		t.Fatalf("%q absent from semantic window", label)
		return ""
	}
	green := semantic.SemanticAttrColor(vtui.SetIndexFore(DefaultTermAttr, 2), true)
	blue := semantic.SemanticAttrColor(vtui.SetIndexFore(DefaultTermAttr, 4), true)
	assertRun(after, "Done", green)
	oldWorkerKey := assertRun(after, "Worker new", blue)

	// Repainting identical text with another SGR color must invalidate that row.
	parser.Process([]byte("\r\x1b[32mWorker new\x1b[0m"))
	after = tv.SemanticModel(nil)
	if key := assertRun(after, "Worker new", green); key == oldWorkerKey {
		t.Fatal("style-only live rewrite retained the old row content key")
	}

	showStart := func() *extui.TerminalModel {
		t.Helper()
		tv.HandleSemanticAction(map[string]any{
			"target": vtui.SemanticID(tv), "action": "terminal.scroll",
			"visualRow": 0, "followTail": false,
		})
		model := tv.SemanticModel(nil)
		if len(model.WindowRows) > 3*model.ViewportRows {
			t.Fatalf("semantic publication is not bounded: %d rows", len(model.WindowRows))
		}
		assertRun(model, "Done", green)
		assertRun(model, "Worker new", green)
		return model
	}
	parser.Process([]byte(strings.Repeat("\r\nhistory", 12)))
	if len(tv.GridHistory) == 0 {
		t.Fatal("fixture did not move the live rows into staging history")
	}
	showStart()
	parser.Process([]byte(strings.Repeat("\r\nhistory", 2100)))
	if tv.Pt.Size() == 0 {
		t.Fatal("fixture did not extrude rows into permanent scrollback")
	}
	model := showStart()
	if model.FollowTail || model.ViewportStart != 0 {
		t.Fatal("live output moved the user's old-history viewport")
	}
}

func TestTerminalSemanticShortOutputHasNoScrollablePadding(t *testing.T) {
	vtui.SetDefaultPalette()
	tv := NewTerminalView(80, 24)
	defer tv.Close()
	parser := NewAnsiParser(tv, nil)
	parser.Process([]byte("short output"))
	tv.HandleSemanticAction(map[string]any{
		"target": vtui.SemanticID(tv), "action": "terminal.viewport", "rows": 20,
	})
	before := tv.SemanticModel(nil)
	if got := semantic.AppInt64(before.ToMap()["contentStart"]); got != 23 {
		t.Fatalf("content start=%d, want first actual output at absolute row 23", got)
	}
	if before.ContentExtent != 24 || before.CursorAbsoluteRow != 23 {
		t.Fatal("content metadata must not renumber terminal rows or change bottom gravity")
	}
	tv.HandleSemanticAction(map[string]any{
		"target": vtui.SemanticID(tv), "action": "terminal.scroll", "visualRow": 0,
	})
	after := tv.SemanticModel(nil)
	if after.ViewportStart != before.ViewportStart || !after.FollowTail {
		t.Fatalf("short output scrolled into padding: before=%d after=%d follow=%v",
			before.ViewportStart, after.ViewportStart, after.FollowTail)
	}
	if got := tv.semanticBoundarySelectionText(23, 0, 23, 12); got != "short output" {
		t.Fatalf("absolute selection changed: %q", got)
	}
	parser.Process([]byte(strings.Repeat("\r\nreal history", 30)))
	withHistory := tv.SemanticModel(nil)
	if got := semantic.AppInt64(withHistory.ToMap()["contentStart"]); got != 0 {
		t.Fatalf("stored history was excluded from scrolling: contentStart=%d", got)
	}
}

func TestTerminalSelectionDocumentCoordinatesSurviveGravityAndScroll(t *testing.T) {
	tv := newSelectableTV(20, 4)
	defer tv.Close()
	tv.CursorY = 0
	parser := NewAnsiParser(tv, nil)
	parser.Process([]byte("selected"))
	model := tv.SemanticModel(nil)
	if model.SelectionActiveStart != 0 || model.SelectionActiveOffset != 3 {
		t.Fatalf("selection mapping = %d + %d", model.SelectionActiveStart, model.SelectionActiveOffset)
	}
	for i := 0; i < 12; i++ {
		parser.Process([]byte("\r\nnext"))
		if got := tv.semanticSelectionTextWithEndpoints(0, 0, 0, 8, true, true); got != "selected" {
			t.Fatalf("scroll %d: selected %q", i, got)
		}
	}
}
