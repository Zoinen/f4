package dialog

import (
	"path/filepath"
	"testing"

	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestAttributesDialog_SemanticControls(t *testing.T) {
	dir := t.TempDir()
	targets := []AttributesTarget{
		{Path: filepath.Join(dir, "a"), Item: vfs.VFSItem{Name: "a"}},
		{Path: dir, Item: vfs.VFSItem{Name: filepath.Base(dir), IsDir: true, UnixMode: 0755, WinAttrs: 1}},
	}
	for _, tc := range []struct {
		name  string
		open  func(func(), vfs.VFS, []AttributesTarget)
		count int
	}{
		{"Windows file", ShowAttributesWindowsForTargets, 1},
		{"Windows selection", ShowAttributesWindowsForTargets, 2},
		{"Unix file", ShowAttributesUnixForTargets, 1},
		{"Unix selection", ShowAttributesUnixForTargets, 2},
	} {
		t.Run(tc.name, func(t *testing.T) {
			vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
			tc.open(nil, vfs.NewOSVFS(dir), targets[:tc.count])
			dlg := vtui.FrameManager.GetTopFrame().(*vtui.Window)
			if got := dlg.SemanticNode(nil)["layout"]; got != "attributes" {
				t.Errorf("layout = %v, want attributes", got)
			}

			var groups []*vtui.GroupBox
			seen := make(map[string]bool)
			states := make(map[*vtui.Checkbox]int)
			walkUI(dlg, func(el vtui.UIElement) bool {
				switch c := el.(type) {
				case *vtui.GroupBox:
					groups = append(groups, c)
				case *vtui.Checkbox:
					states[c] = c.State
				}
				id := vtui.SemanticID(el)
				if seen[id] {
					t.Errorf("duplicate semantic target %q", id)
				}
				seen[id] = true
				return true
			})
			if len(groups) != 2 {
				t.Fatalf("got %d groups, want 2", len(groups))
			}

			// The first checkbox in each group and UTC previously shared an ID.
			// Unix also reused the owner edit's ID for octal permissions.
			var toggle *vtui.Checkbox
			var detail vtui.UIElement
			for _, child := range groups[1].GetChildren() {
				switch c := child.(type) {
				case *vtui.Checkbox:
					if toggle == nil {
						toggle = c
					}
				case *vtui.ListBox, *vtui.Edit:
					detail = c
				}
			}
			if toggle == nil || detail == nil {
				t.Fatal("missing second group controls")
			}
			send := func(action string, target vtui.UIElement) {
				t.Helper()
				id := vtui.SemanticID(target)
				if !dlg.HandleSemanticAction(map[string]any{"action": action, "target": id}) {
					t.Fatalf("%s on %s was ignored", action, id)
				}
				if dlg.GetFocusedItem() != groups[1] || groups[1].GetFocusedItem() != target {
					t.Errorf("%s on %s focused the wrong control", action, id)
				}
			}
			send("control.toggle", toggle)
			for box, before := range states {
				if changed := box.State != before; changed != (box == toggle) {
					t.Errorf("toggling %q changed %q from %d to %d", toggle.GetText(), box.GetText(), before, box.State)
				}
			}
			send("control.focus", detail)
		})
	}
}
