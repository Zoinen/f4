package dialog

import (
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestParseAttributesTimeLocalAndUTC(t *testing.T) {
	text := "04.03.2021 05:06:07"
	for _, tc := range []struct {
		name string
		utc  bool
		want *time.Location
	}{
		{"local", false, time.Local},
		{"UTC", true, time.UTC},
	} {
		t.Run(tc.name, func(t *testing.T) {
			got, err := parseAttributesTime(text, tc.utc)
			if err != nil {
				t.Fatal(err)
			}
			if got.Location() != tc.want {
				t.Errorf("location = %v, want %v", got.Location(), tc.want)
			}
		})
	}
}

func TestAttributesDialog_CurrentWriteTime(t *testing.T) {
	for _, tc := range []struct {
		name  string
		open  func(func(), vfs.VFS, []AttributesTarget)
		count int
		utc   bool
	}{
		{"Windows local", ShowAttributesWindowsForTargets, 1, false},
		{"Windows selection UTC", ShowAttributesWindowsForTargets, 2, true},
		{"Unix UTC", ShowAttributesUnixForTargets, 1, true},
		{"Unix selection local", ShowAttributesUnixForTargets, 2, false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			fm := vtui.FrameManager
			fm.Init(vtui.NewSilentScreenBuf())
			calls := map[string]vfs.VFSItem{}
			v := &mockMetadataVFS{VFS: vfs.NewOSVFS(t.TempDir()), onSetAttrPath: func(path string, item vfs.VFSItem) {
				calls[path] = item
			}}
			seen := time.Date(2020, 1, 1, 0, 0, 0, 0, time.Local)
			targets := []AttributesTarget{
				{Path: "a", Item: vfs.VFSItem{Name: "a", MTime: seen, ATime: seen, UnixMode: 0644}},
				{Path: "b", Item: vfs.VFSItem{Name: "b", MTime: seen, ATime: seen, UnixMode: 0644}},
			}
			tc.open(nil, v, targets[:tc.count])
			dlg := fm.GetTopFrame().(*vtui.Window)
			var current, set *vtui.Button
			for _, child := range dlg.GetChildren() {
				if btn, ok := child.(*vtui.Button); ok {
					if vtui.SemanticID(btn) == "id:attributes:current-time" {
						current = btn
					}
					if btn.IsDefault {
						set = btn
					}
				}
			}
			if current == nil || set == nil {
				t.Fatal("expected Current and Set buttons")
			}
			var edit *vtui.Edit
			var utc *vtui.Checkbox
			for _, child := range dlg.GetChildren() {
				if _, y, _, _ := child.GetPosition(); y == current.Y1 {
					switch c := child.(type) {
					case *vtui.Edit:
						edit = c
					case *vtui.Checkbox:
						utc = c
					}
				}
			}
			if edit == nil || utc == nil || edit.X2 >= current.X1 || current.X2 >= utc.X1 || utc.X2 >= dlg.X2 {
				t.Fatal("Current must fit between Last write and UTC")
			}
			if tc.utc {
				utc.State = 1
			}
			before := time.Now().Truncate(time.Second)
			if !dlg.HandleSemanticAction(map[string]any{"action": "control.activate", "target": vtui.SemanticID(current)}) {
				t.Fatal("Current was not activated")
			}
			now, err := parseAttributesTime(edit.GetText(), tc.utc)
			if err != nil || now.Before(before) || now.After(time.Now()) {
				t.Fatalf("Current produced %q, expected current time (UTC=%t)", edit.GetText(), tc.utc)
			}
			if len(calls) != 0 || dlg.IsDone() {
				t.Fatal("Current must only update the draft")
			}
			set.OnClick()
			runUITasksUntil(t, fm.TaskChan, dlg.IsDone)
			for _, target := range targets[:tc.count] {
				got := calls[target.Path]
				if !got.MTime.Equal(now) || !got.ATime.Equal(seen) {
					t.Errorf("%s: modified %v, accessed %v, want %v and %v", target.Path, got.MTime, got.ATime, now, seen)
				}
			}
		})
	}
}
