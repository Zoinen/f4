package popupkeys

import (
	"runtime"
	"slices"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/testutil"

	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestNestedPopupOwnsBarAndMouseTargets(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(96, 20)
	vtui.FrameManager.Init(scr)
	outer := vtui.NewVMenu("outer")
	outer.AddItem(vtui.MenuItem{Text: "Item"})
	Bind(outer, func() []Action {
		return []Action{{Key: "F4", Label: "Edit", Icon: "pencil"}, {Key: "ShiftF4", Label: "Rename", Icon: "text-cursor-input"}, {Key: "CtrlK", Label: "Assign", Icon: "keyboard"}}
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
	has := func(key, label string) bool {
		return slices.ContainsFunc(b.items, func(a Action) bool { return a.Key == key && a.Label == label })
	}
	draw(outer)
	if !has("F4", "Edit") || !has("ShiftF4", "Rename") {
		t.Fatalf("missing ordinary or modified function key: %v", b.items)
	}
	draw(inner)
	actions, _ := Resolve(inner)
	b.Update(inner, actions) // Native export can follow the cell render.
	for _, a := range b.items {
		if a.Key == "F4" || a.Key == "ShiftF4" || a.Key == "CtrlK" {
			t.Fatalf("parent action leaked: %v", a)
		}
	}
	found := false
	for _, hit := range b.targets {
		if hit.key == "Enter" {
			found = true
			e := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: testutil.Int16(hit.left), MouseY: testutil.Int16(hit.row)}
			if b.Mouse(&e, inner) || e.VirtualKeyCode != vtinput.VK_RETURN {
				t.Fatal(e)
			}
		}
	}
	if !found {
		t.Fatal("missing confirm button binding", b.items)
	}
	above := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: 28, MouseY: 18}
	if b.Mouse(&above, inner) {
		t.Fatal("popup bar intercepted the row above it")
	}
	draw(outer)
	if !has("F4", "Edit") || !has("ShiftF4", "Rename") {
		t.Fatal("outer bindings were not restored", b.items)
	}
	scene := map[string]any{"width": 96, "height": 27, "keyBar": map[string]any{"shortcuts": []any{"old"}}}
	b.DecorateScene(scene)
	model := scene["keyBar"].(map[string]any)
	if model["y"] != 26 || model["h"] != 1 || model["popup"] != true || model["shortcuts"] != nil {
		t.Fatalf("incorrect popup key bar bounds or extra row: %v", model)
	}
	items := model["items"].([]map[string]any)
	if len(items) != len(b.items) {
		t.Fatalf("exported %d items, want %d", len(items), len(b.items))
	}
	for i, item := range items {
		a := b.items[i]
		if item["index"] != i || item["key"] != a.Key || item["label"] != a.Label || item["icon"] != a.Icon || item["key"] == "" {
			t.Errorf("native item %d = %v, want %v", i, item, a)
		}
		if a.Key == "ShiftF4" && (item["vk"] != int(vtinput.VK_F4) || item["mods"] != int(vtinput.ShiftPressed)) {
			t.Errorf("incorrect modified shortcut event: %v", item)
		}
	}
	outer.Close()
	Prune()
}

func TestOverflowCanReachEveryShortcut(t *testing.T) {
	for _, width := range []int{1, 14, 34} {
		scr := vtui.NewSilentScreenBuf()
		scr.AllocBuf(width, 3)
		vtui.FrameManager.Init(scr)
		f := vtui.NewVMenu("menu")
		a := []Action{
			{Key: "F12", Label: "Workspaces", Icon: "panels-top-left"},
			{Key: "Enter", Label: strings.Repeat("長", 40), Icon: "check"},
			{Key: "Esc", Label: "Close", Icon: "x"},
			{Key: "CtrlShiftF4", Label: "Assign", Icon: "keyboard"},
			{Key: "CtrlK", Label: "Configure", Icon: "keyboard"},
		}
		var b Bar
		seen := map[string]bool{}
		for i := 0; i < len(a); i++ {
			b.Draw(scr, f, a)
			for _, h := range b.targets {
				if h.right <= h.left || h.left < 0 || h.right > width {
					t.Fatalf("width %d has unreachable hit region %+v", width, h)
				}
				seen[h.key] = true
			}
			if i == 0 && width == 34 && (!seen["Enter"] || !seen["Esc"]) {
				t.Fatalf("long caption displaced primary shortcuts at width %d: %+v", width, b.targets)
			}
			e := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseY: 2, MouseX: testutil.Int16(width - 1)}
			if width == 1 {
				// The one available cell belongs to the action. Scroll to
				// page without taking that cell away from its click target.
				e.WheelDirection = -1
			}
			if !b.Mouse(&e, f) {
				t.Fatalf("width %d: pagination click escaped", width)
			}
			if b.start == 0 {
				break
			}
		}
		for _, v := range a {
			if !seen[v.Key] {
				t.Errorf("width %d: %s was unreachable", width, v.Key)
			}
		}
		if b.start != 0 {
			t.Errorf("width %d: final page did not cycle back to Enter", width)
		}
	}
}

func TestPackedPopupChordsShareTheBottomRow(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(76, 4)
	vtui.FrameManager.Init(scr)
	scr.FillRect(0, 2, 75, 2, 'z', 0)
	f := vtui.NewVMenu("Menu")
	actions := []Action{
		{Key: "ShiftF4", Label: "Rename", Icon: "pencil"}, {Key: "CtrlK", Label: "Assign", Icon: "keyboard"},
		{Key: "F4", Label: "Edit", Icon: "pencil"}, {Key: "F10", Label: "Close", Icon: "x"},
		{Key: "Esc", Label: "Close", Icon: "x"}, {Key: "Enter", Label: "Open", Icon: "check"},
	}
	var b Bar
	b.Draw(scr, f, actions)
	want := []string{"Enter", "F4", "ShiftF4", "CtrlK", "F10"}
	var got []string
	for i, hit := range b.targets {
		got = append(got, hit.key)
		if hit.row != 3 || i == 0 && hit.left != 0 || i > 0 && hit.left != b.targets[i-1].right+1 {
			t.Fatalf("unexpected space before hit %d: %+v", i, b.targets)
		}
		event := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: testutil.Int16(hit.left), MouseY: testutil.Int16(hit.row)}
		expected := keyEvent(hit.key)
		if b.Mouse(&event, f) || event.VirtualKeyCode != expected.VirtualKeyCode || event.ControlKeyState != expected.ControlKeyState {
			t.Errorf("click on %s produced %+v", hit.key, event)
		}
	}
	if !slices.Equal(got, want) {
		t.Fatalf("visible shortcuts = %v, want %v", got, want)
	}
	var row strings.Builder
	for x := 0; x < scr.Width(); x++ {
		if c := testutil.Rune(scr.GetCell(x, 2).Char); c != 'z' {
			t.Fatalf("bar painted over the row above at %d", x)
		}
		row.WriteRune(testutil.Rune(scr.GetCell(x, 3).Char))
	}
	if !strings.Contains(row.String(), "F4 Edit Shift+F4 Rename Ctrl+K Assign F10 Close") {
		t.Fatalf("unexpected shortcut row: %q", row.String())
	}
}

func TestDisabledAlternativeDoesNotClaimActiveChord(t *testing.T) {
	a := normalize([]Action{Msg("F4", "KeyBar.F4", "pencil"), Msg("F4", "Plugins.AssignKey", "keyboard").When(false)})
	if len(a) != 2 || a[0].Disabled || !a[1].Disabled {
		t.Fatal(a)
	}
	a = normalize([]Action{Msg("F4", "KeyBar.F4", "pencil"), Msg("F4", "Plugins.AssignKey", "keyboard")})
	if len(a) != 2 || !a[0].Disabled || a[1].Disabled {
		t.Fatal(a)
	}
}

func TestDisabledCommandsKeepTheirPositionAndCannotBeClicked(t *testing.T) {
	s := vtui.NewSilentScreenBuf()
	s.AllocBuf(90, 4)
	vtui.FrameManager.Init(s)
	f := vtui.NewVMenu("Menu")
	var bar Bar
	for _, editable := range []bool{false, true, false} {
		actions := []Action{Msg("F4", "Plugins.AssignKey", "keyboard").When(!editable), Msg("F4", "Menu.Files.Edit", "pencil").When(editable)}
		bar.Draw(s, f, actions)
		scene := map[string]any{}
		bar.DecorateScene(scene)
		items := scene["keyBar"].(map[string]any)["items"].([]map[string]any)
		if len(items) != 2 {
			t.Fatalf("unstable buttons: %v", items)
		}
		for i, item := range items {
			disabled := actions[i].Disabled
			if item["label"] != actions[i].Label || (item["disabled"] == true) != disabled || (item["vk"] == nil) != disabled {
				t.Fatal(item)
			}
		}
		e := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: 0, MouseY: 3}
		if consumed := bar.Mouse(&e, f); consumed != editable || !consumed && e.VirtualKeyCode != vtinput.VK_F4 {
			t.Fatalf("disabled=%v event=%+v", editable, e)
		}
	}
}

func TestPrimaryShortcutsAndHover(t *testing.T) {
	s := vtui.NewSilentScreenBuf()
	s.AllocBuf(180, 4)
	vtui.FrameManager.Init(s)
	f := vtui.NewVMenu("Menu")
	a := append(MenuBarActions(), Msg("F1", "KeyBar.F1", "circle-question-mark"), Action{Key: "F12", Label: "Workspaces", Icon: "panels-top-left"}, Action{Key: "F11", Label: "Plugins", Icon: "plug"})
	var b Bar
	b.Draw(s, f, a)
	var keys []string
	for _, target := range b.targets {
		keys = append(keys, target.key)
	}
	if !slices.Equal(keys, []string{"F1", "Enter", "F10", "F11", "F12"}) {
		t.Fatal(keys)
	}
	scene := map[string]any{}
	b.DecorateScene(scene)
	items := scene["keyBar"].(map[string]any)["items"].([]map[string]any)
	if items[2]["shortcutHint"] != "Esc" || items[1]["shortcutHint"] != nil {
		t.Fatal(items)
	}
	x := b.targets[2].left
	e := vtinput.InputEvent{Type: vtinput.MouseEventType, MouseEventFlags: vtinput.MouseMoved, MouseX: testutil.Int16(x), MouseY: 3}
	b.Mouse(&e, f)
	b.Draw(s, f, a)
	if testutil.Rune(s.GetCell(x+1, 2).Char) != 'E' {
		t.Fatal("missing Esc hover hint")
	}
	e.MouseY = 0
	b.Mouse(&e, f)
	if b.hovered != "" {
		t.Fatal("hover persisted outside the shortcut")
	}
}

func TestPopupButtonsKeepDefaultSlotWidth(t *testing.T) {
	s := vtui.NewSilentScreenBuf()
	s.AllocBuf(245, 4)
	vtui.FrameManager.Init(s)
	f := vtui.NewVMenu("Menu")
	var b Bar
	b.Draw(s, f, []Action{{Key: "F1", Label: "Help", Icon: "help"}, {Key: "F2", Label: "A caption wider than one slot", Icon: "check"}})
	first, second := b.targets[0], b.targets[1]
	if first.right != 19 || second.left != 20 || second.right-second.left <= 20 {
		t.Fatalf("popup buttons do not respect the default slot width: %+v", b.targets)
	}
	e := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: 18, MouseY: 3}
	if b.Mouse(&e, f) || e.VirtualKeyCode != vtinput.VK_F1 {
		t.Fatal("button padding did not activate F1")
	}
}

func TestTallDialogUsesRowAboveBar(t *testing.T) {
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
	if bottom != 10 || y >= bottom {
		t.Fatalf("dialog bottom %d, focused button %d, bar starts at 11", bottom, y)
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

func TestTextFieldsDoNotAdvertiseEditingKeys(t *testing.T) {
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(80, 25)
	vtui.FrameManager.Init(screen)
	w := vtui.NewDialog(0, 0, 40, 12, "Edit")
	edit := vtui.NewEdit(1, 1, 20, "some text")
	edit.History = []string{"previous"}
	multi := vtui.NewMultiLineEdit(1, 2, 20, 3, "more text")
	combo := vtui.NewComboBox(1, 6, 20, []string{"First", "Second"})
	combo.Edit.SetText("First")
	apply := vtui.NewButton(1, 8, "Apply")
	apply.IsDefault = true
	for _, item := range []vtui.UIElement{edit, multi, combo, apply} {
		w.AddItem(item)
	}
	w.Show(screen)
	for _, focus := range []vtui.UIElement{edit, multi, combo, apply} {
		w.SetFocusedItem(focus)
		switch field := focus.(type) {
		case *vtui.Edit:
			field.SelectAll()
		case *vtui.MultiLineEdit:
			field.SelectAll()
		case *vtui.ComboBox:
			field.Edit.SelectAll()
		}
		keys, _ := Resolve(w)
		for _, a := range keys {
			switch a.Key {
			case "CtrlA", "CtrlC", "CtrlX", "CtrlV", "CtrlIns", "ShiftIns", "ShiftDel", "CtrlE", "CtrlZ", "CtrlY", "Tab", "ShiftTab":
				t.Errorf("%T advertised field operation %v", focus, a)
			case "CtrlDown":
				if focus != combo {
					t.Errorf("%T advertised edit history", focus)
				}
			case "Enter":
				if focus == multi {
					t.Error("multiline edit advertised its newline or the blocked default button")
				}
			}
		}
		if focus == combo && resolvedKey(w, "CtrlDown").Key != "" {
			t.Error("editable combo exposed its dropdown shortcut")
		}
		if focus != multi && resolvedKey(w, "Enter").Label != "Apply" {
			t.Errorf("%T lost the default dialog action", focus)
		}
	}
	w.SetFocusedItem(edit)
	if !w.ProcessKey(keyEvent("CtrlA")) || !w.ProcessKey(keyEvent("X")) || !strings.EqualFold(edit.GetText(), "x") {
		t.Fatalf("select-all and typing stopped working: %q", edit.GetText())
	}
}

func TestInsertCaptionAndAliases(t *testing.T) {
	menu := vtui.NewVMenu("Menu")
	for _, primary := range []string{"Ins", "+"} {
		other := "+"
		if primary == "+" {
			other = "Ins"
		}
		var b Bar
		b.Update(menu, []Action{
			{Key: primary, Label: "Add"},
			{Key: other, Label: "Add"},
			{Key: "CtrlN", Label: "Add"},
		})
		scene := map[string]any{}
		b.DecorateScene(scene)
		items := scene["keyBar"].(map[string]any)["items"].([]map[string]any)
		caption, hint := primary, other+", Ctrl+N"
		if runtime.GOOS == "darwin" {
			caption, hint = "+", "Ctrl+N"
		}
		if len(items) != 1 || items[0]["shortcut"] != caption || items[0]["shortcutHint"] != hint || items[0]["key"] != primary || items[0]["vk"] != int(keyEvent(primary).VirtualKeyCode) {
			t.Fatalf("primary %q: got %v, want caption %q and hint %q", primary, items, caption, hint)
		}
	}
}
