package popupkeys

import (
	"testing"

	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestNestedPopupOwnsRowsAndMouseTargets(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(96, 20)
	vtui.FrameManager.Init(scr)
	outer := vtui.NewVMenu("outer")
	outer.AddItem(vtui.MenuItem{Text: "Item"})
	Bind(outer, func() []Action {
		return []Action{{"F4", "Edit", "pencil"}, {"ShiftF4", "Rename", "text-cursor-input"}, {"CtrlK", "Assign", "keyboard"}}
	})
	inner := vtui.NewCenteredDialog(24, 6, "Confirm")
	ok := vtui.NewButton(1, 1, "&Yes")
	ok.IsDefault = true
	inner.AddItem(ok)
	var b Bar
	draw := func(f vtui.Frame) {
		t.Helper()
		actions, popup := Resolve(f)
		if !popup {
			t.Fatal("frame did not own the bar")
		}
		b.Draw(scr, f, actions)
	}
	draw(outer)
	if b.items[3].Label != "Edit" || b.items[4].Label != "" {
		t.Fatal(b.items)
	}
	b.Observe(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_SHIFT})
	draw(outer)
	if b.items[3].Label != "Rename" {
		t.Fatal(b.items)
	}
	b.Observe(&vtinput.InputEvent{Type: vtinput.FocusEventType})
	draw(inner)
	actions, _ := Resolve(inner)
	b.Update(inner, actions) // Native export can follow the cell render.
	for _, i := range []int{2, 3, 4, 7} {
		if b.items[i].Key != "" {
			t.Fatalf("parent F%d leaked", i+1)
		}
	}
	found := false
	for _, hit := range b.targets {
		if hit.key == "Enter" {
			found = true
			e := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: int16(hit.left), MouseY: int16(hit.row)}
			if b.Mouse(&e, inner) || e.VirtualKeyCode != vtinput.VK_RETURN {
				t.Fatal(e)
			}
		}
	}
	if !found {
		t.Fatal("missing confirm button binding", b.other)
	}
	empty := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: 28, MouseY: 19}
	if !b.Mouse(&empty, inner) || empty.Type != vtinput.MouseEventType {
		t.Fatal("click on blank F4 dispatched")
	}
	draw(outer)
	if b.items[3].Label != "Edit" {
		t.Fatal("outer bindings were not restored")
	}
	scene := map[string]any{"width": 96, "height": 27}
	b.DecorateScene(scene)
	model := scene["keyBar"].(map[string]any)
	item := model["items"].([]map[string]any)[3]
	if model["y"] != 25 || model["popup"] != true || item["icon"] != "pencil" || item["vk"] != int(vtinput.VK_F4) {
		t.Fatal(item, model["popup"])
	}
	outer.Close()
	Prune()
}

func TestOverflowCanReachEveryShortcut(t *testing.T) {
	s := vtui.NewSilentScreenBuf()
	s.AllocBuf(14, 3)
	vtui.FrameManager.Init(s)
	f := vtui.NewVMenu("menu")
	a := []Action{{"Enter", "Choose", "check"}, {"Esc", "Close", "x"}, {"CtrlK", "Assign", "keyboard"}}
	var b Bar
	seen := map[string]bool{}
	for i := 0; i < len(a); i++ {
		b.Draw(s, f, a)
		for _, h := range b.targets {
			seen[h.key] = true
		}
		e := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseY: 1, MouseX: 13}
		if !b.Mouse(&e, f) {
			t.Fatal("pagination click escaped")
		}
	}
	for _, v := range a {
		if !seen[v.Key] {
			t.Errorf("%s was unreachable", v.Key)
		}
	}
}

func TestTallDialogKeepsButtonsAboveBothRows(t *testing.T) {
	s := vtui.NewSilentScreenBuf()
	s.AllocBuf(40, 12)
	vtui.FrameManager.Init(s)
	w := vtui.NewCenteredDialog(30, 18, "Long dialog")
	button := vtui.NewButton(w.X1+2, w.Y1+16, "OK")
	w.AddItem(button)
	w.SetFocusedItem(button)
	Fit(w, 40, 12)
	w.Show(s)
	_, _, _, bottom := w.GetPosition()
	_, y, _, _ := button.GetPosition()
	if bottom > 9 || y >= bottom {
		t.Fatalf("dialog bottom %d, focused button %d, bar starts at 10", bottom, y)
	}
}

func TestVirtualMenuDoesNotAdvertiseTextFilter(t *testing.T) {
	menu := vtui.NewVMenu("Virtual menu")
	menu.ItemCount = 3
	actions, _ := Resolve(menu)
	for _, action := range actions {
		if action.Key == "CtrlAltF" {
			t.Fatal("virtual menu cannot filter rows without item text")
		}
	}
}

func TestRemovedFrameReleasesItsCustomShortcuts(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 24)
	vtui.FrameManager.Init(scr)
	menu := vtui.NewVMenu("Temporary")
	Bind(menu, func() []Action { return nil })
	Prune() // Preparation can precede Push.
	vtui.FrameManager.Push(menu)
	Prune()
	vtui.FrameManager.RemoveFrame(menu)
	Prune()
	if _, ok := registrations.frames[menu]; ok {
		t.Fatal("removed menu retained its callback")
	}
}

func TestEditShortcutsFollowSelection(t *testing.T) {
	edit := vtui.NewEdit(0, 0, 20, "editable text")
	edit.ClearSelection()
	has := func(key string) bool {
		for _, a := range EditActions(edit) {
			if a.Key == key {
				return true
			}
		}
		return false
	}
	if has("CtrlC") || has("ShiftDel") || !has("CtrlA") {
		t.Fatal("incorrect shortcuts without selection")
	}
	edit.SelectAll()
	if !has("CtrlC") || !has("CtrlX") || !has("ShiftDel") {
		t.Fatal("missing selection shortcuts")
	}
}
