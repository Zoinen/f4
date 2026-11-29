package visren

import (
	"testing"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtui"
)

func TestNativeRenamePreviewAndTemplateControls(t *testing.T) {
	d := setupDialogTest(t)
	child := func(el vtui.UIElement) map[string]any {
		t.Helper()
		for _, node := range semantic.AppMapSlice(d.SemanticNode(&vtui.SemanticContext{})["children"]) {
			if node["id"] == vtui.SemanticID(el) {
				return node
			}
		}
		t.Fatalf("missing %T", el)
		return nil
	}
	if child(d.preview)["kind"] != "table" {
		t.Fatal("missing two-column preview")
	}
	d.searchEdit.SetText("example")
	d.replaceEdit.SetText("sample")
	d.refreshPreview()
	rows := semantic.AppMapSlice(child(d.preview)["rows"])
	if len(rows) != 1 {
		t.Fatalf("preview rows: %v", rows)
	}
	cells := semantic.AppStringSlice(rows[0]["cells"])
	if len(cells) != 2 || cells[0] != "example.txt" || cells[1] != "sample.txt" {
		t.Fatalf("preview cells: %v", cells)
	}
	for _, button := range []*tokenButton{d.namePlus, d.extPlus} {
		if child(button)["kind"] != "button" || !d.HandleSemanticAction(map[string]any{"target": vtui.SemanticID(button), "action": "control.activate"}) {
			t.Fatal("template button unavailable")
		}
	}
	if !d.HandleSemanticAction(map[string]any{"target": vtui.SemanticID(d.preview), "action": "control.select", "index": 0}) || d.GetFocusedItem() != d.preview {
		t.Fatal("preview selection did not receive focus")
	}
	for _, line := range []*vtui.Text{d.separators[6], d.separators[7], d.logLine} {
		if child(line)["kind"] != "separator" {
			t.Fatal("missing section divider")
		}
	}
}

func TestNativePreviewRowActions(t *testing.T) {
	d := setupDialogTest(t)
	d.engine.Items = append(d.engine.Items, testItem("second.txt"))
	d.refreshPreview()
	action := func(name string, index int) bool {
		return d.HandleSemanticAction(map[string]any{"target": vtui.SemanticID(d.preview), "action": name, "index": index})
	}
	if !action("control.move", 1) || d.preview.cursor != 1 || d.rows[1].Item.Source != "example.txt" {
		t.Fatal("moving a row did not reorder the preview")
	}
	if action("control.details", 2) || !action("control.details", 0) || d.preview.cursor != 0 {
		t.Fatal("details did not target the selected row")
	}
	if !d.HandleSemanticAction(map[string]any{"target": vtui.SemanticID(d.logLine), "action": "control.toggle"}) || d.logging {
		t.Fatal("log caption did not toggle logging")
	}
}
