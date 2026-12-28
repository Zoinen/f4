package nativeui

import (
	"testing"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestAppVMenuFilterProjectsVisibleRowsAndInvalidatesRetainedItems(t *testing.T) {
	old := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = old
	}()
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(100, 40)
	vtui.FrameManager.Init(screen)
	menu := vtui.NewVMenu("User menu")
	menu.AddItem(vtui.MenuItem{Text: "Other"})
	menu.AddItem(vtui.MenuItem{Text: "&Build", Details: map[string]string{"kind": "userMenu"}})
	menu.AddSeparator()
	menu.AddItem(vtui.MenuItem{Text: "Edit"})
	menu.AddItem(vtui.MenuItem{Text: "Rebuild", SubItems: []vtui.MenuItem{{Text: "Child"}}})
	menu.SetPosition(1, 1, 32, 10)
	menu.SemanticItemsRevision = 3
	vtui.FrameManager.PushMenu(menu)

	var previous map[string]any
	snapshot := func(active bool, text string, locked bool, selected int, indices ...int) {
		t.Helper()
		next, ok := BuildAppMenuState(nil, previous)
		if !ok {
			t.Fatal("menu projection unavailable")
		}
		menus := semantic.AppMapSlice(semantic.CompactMenuRows(previous, next)["menus"])
		if len(menus) != 1 {
			t.Fatalf("expected one menu, got %v", menus)
		}
		m := menus[0]
		if semantic.Bool(m["filterActive"]) != active || semantic.String(m["filterText"]) != text ||
			semantic.Bool(m["filterLocked"]) != locked || m["selected"] != selected {
			t.Fatalf("filter state and selection: %#v", m)
		}
		if active && (semantic.String(m["filterLabel"]) == "" || semantic.String(m["filterEmptyText"]) == "") {
			t.Fatal("missing filter captions")
		}
		rows := semantic.AppMapSlice(m["items"])
		if len(rows) != len(indices) || semantic.Bool(m["itemsUnchanged"]) {
			t.Fatalf("want indices %v, got items %v", indices, m)
		}
		for row, idx := range indices {
			if rows[row]["index"] != idx {
				t.Fatalf("row %d: got %v, want original index %d", row, rows[row], idx)
			}
		}
		previous = next
	}
	chord := func(vk uint16) {
		t.Helper()
		if !menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true,
			VirtualKeyCode: vk, ControlKeyState: vtinput.LeftCtrlPressed | vtinput.LeftAltPressed}) {
			t.Fatalf("filter chord %d rejected", vk)
		}
	}
	snapshot(false, "", false, 0, 0, 1, 2, 3, 4)
	chord(vtinput.VK_F)
	snapshot(true, "", false, 0, 0, 1, 2, 3, 4)
	menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'b'})
	snapshot(true, "b", false, 0, 1, 2, 4)
	menu.SetSelectPos(4)
	chord(vtinput.VK_L)
	snapshot(true, "b", true, 2, 1, 2, 4)
	if !menu.HandleSemanticAction(map[string]any{"action": "menu.activate", "target": vtui.SemanticID(menu), "index": 4}) {
		t.Fatal("could not activate matched submenu")
	}
	state, _ := BuildAppMenuState(nil, previous)
	menus := semantic.AppMapSlice(state["menus"])
	if len(menus) != 2 || menus[0]["filterText"] != "b" || menus[1]["anchorIndex"] != 2 {
		t.Fatalf("submenu anchor must use the displayed row: %v", menus)
	}
	menu.CloseSubmenu()
	chord(vtinput.VK_L)
	menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'x'})
	snapshot(true, "bx", false, -1)
	chord(vtinput.VK_F)
	snapshot(false, "", false, 4, 0, 1, 2, 3, 4)
}
