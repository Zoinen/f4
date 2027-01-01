package semantic

import (
	"fmt"
	"testing"

	"github.com/unxed/f4/sdk/extui"
)

func panelTerminalPatchFixture() extui.TerminalModel {
	const rows, columns = 57, 307
	model := extui.TerminalModel{
		ID: "remote", AltScreen: true, Columns: columns, WindowEnd: rows,
		ViewportRows: rows, WindowRows: make([]extui.TextRowModel, rows),
	}
	for y := range model.WindowRows {
		row := extui.TextRowModel{Index: y, VisualRow: y}
		for x := 0; x < 12; x++ {
			row.Runs = append(row.Runs, extui.RunModel{
				Text: fmt.Sprintf(" %03d_%02d file ", y, x), Attr: uint64(x),
			})
		}
		row.ContentKey = extui.TextRowContentKey(row)
		model.WindowRows[y] = row
	}
	return model
}

func BenchmarkTerminalUnchangedShellPatch(b *testing.B) {
	model := panelTerminalPatchFixture()
	// Input is dispatched and redrawn before a remote PTY returns its bytes.
	// The two semantic maps were exported independently from the same grid.
	before := extui.M{"terminal": model.ToMap()}
	after := extui.M{"terminal": model.ToMap()}
	keys := []string{"terminal"}
	b.ReportAllocs()
	for b.Loop() {
		SemanticPatchChangedKeys(before, after, keys)
	}
}

func TestAlternateTerminalPatchComparesTheWindowAndAllMetadata(t *testing.T) {
	model := panelTerminalPatchFixture()
	left := model.ToMap()
	right := model.ToMap()
	before, after := extui.M{"terminal": left}, extui.M{"terminal": right}
	changed := func() bool {
		set, _ := SemanticPatchChangedKeys(before, after, []string{"terminal"})
		return set["terminal"] != nil
	}
	if allocs := testing.AllocsPerRun(5, func() {
		if changed() {
			t.Fatal("equal exports produced a patch")
		}
	}); allocs > 100 {
		t.Errorf("unchanged window compared its full row payload: %.0f allocations", allocs)
	}
	right["cursorX"] = 5
	if !changed() {
		t.Fatal("cursor motion was lost with identical rows")
	}
	right["cursorX"] = left["cursorX"]
	right["windowContentKey"] = "next"
	if !changed() {
		t.Fatal("changed window fingerprint was ignored")
	}
	delete(left, "windowContentKey")
	delete(right, "windowContentKey")
	AppMapSlice(right["windowRows"])[0]["text"] = "legacy update"
	if !changed() {
		t.Fatal("legacy window without a content key lost its update")
	}
}
