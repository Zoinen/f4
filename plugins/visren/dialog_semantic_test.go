package visren

import (
	"testing"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtinput"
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
	for _, line := range []*vtui.Text{d.separators[6], d.separators[7]} {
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
	if !d.HandleSemanticAction(map[string]any{"target": vtui.SemanticID(d.logCheck), "action": "control.toggle"}) || d.logCheck.State != 0 {
		t.Fatal("log checkbox did not toggle logging")
	}
	if d.GetFocusedItem() != d.logCheck {
		t.Fatal("clicking the log checkbox did not give it focus")
	}
	d.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_SPACE})
	if d.logCheck.State != 1 {
		t.Fatal("Space did not enable logging")
	}
	d.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F2})
	if d.logCheck.State != 0 {
		t.Fatal("F2 did not clear the checkbox")
	}

}

func TestNativeResizeReflowsAndRestoresRenameDialog(t *testing.T) {
	d := setupDialogTestAt(t, 120, 50)
	target := vtui.SemanticID(d.Window)
	if !d.HandleSemanticAction(map[string]any{"target": target, "action": "dialog.geometry", "x": 5, "y": 3, "w": 66, "h": 19}) {
		t.Fatal("resize was not handled")
	}
	check := func() {
		t.Helper()
		if d.X2-d.X1+1 != 66 || d.Y2-d.Y1+1 != 19 || d.preview.Y2 != d.Y2-4 ||
			d.namePlus.X2 != d.nameEdit.X2 || d.extPlus.X2 != d.extEdit.X2 {
			t.Fatalf("unexpected dialog bounds %d x %d or control alignment", d.X2-d.X1+1, d.Y2-d.Y1+1)
		}
	}
	check()
	d.HandleSemanticAction(map[string]any{"target": target, "action": "dialog.zoom", "zoomed": true})
	if !d.maximized {
		t.Fatal("maximize was not handled")
	}
	d.toggleZoom()
	check()
}
