package popupkeys

import (
	"testing"

	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func resolvedKey(frame vtui.Frame, key string) Action {
	actions, _ := Resolve(frame)
	for _, action := range actions {
		if action.Key == key {
			return action
		}
	}
	return Action{}
}

func TestDialogMnemonicsStayOnControls(t *testing.T) {
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(110, 24)
	vtui.FrameManager.Init(screen)
	w := vtui.NewDialog(1, 1, 48, 14, "Options")
	edit := vtui.NewEdit(14, 3, 20, "")
	label := vtui.NewLabel(3, 3, "&Имя", edit)
	button := vtui.NewButton(3, 6, "&Записать")
	saveCount := 0
	button.OnClick = func() { saveCount++ }
	checks := vtui.NewCheckGroup(3, 8, 1, []string{"&Авто", "&Запасной"})
	radios := vtui.NewRadioGroup(23, 8, 1, []string{"&One", "&Two"})
	checkbox := vtui.NewCheckbox(3, 5, "Enabled", false)
	for _, control := range []vtui.UIElement{label, edit, button, checks, radios, checkbox} {
		w.AddItem(control)
	}
	w.Show(screen)
	for _, focus := range []vtui.UIElement{edit, button, checks, radios} {
		w.SetFocusedItem(focus)
		for _, key := range []string{"Enter", "AltИ", "AltЗ", "AltА", "AltO", "AltT"} {
			if got := resolvedKey(w, key); got.Key != "" {
				t.Errorf("focus %T: caption mnemonic appeared in the popup bar: %v", focus, got)
			}
		}
	}
	w.SetFocusedItem(edit)
	if !w.ProcessKey(keyEvent("AltЗ")) || saveCount != 1 {
		t.Fatal("the localized button mnemonic did not activate Save")
	}
	w.SetFocusedItem(button)
	if !w.ProcessKey(keyEvent("AltИ")) || w.GetFocusedItem() != edit {
		t.Fatal("the field label mnemonic did not focus its edit")
	}
	w.SetFocusedItem(checks)
	if !w.ProcessKey(keyEvent("AltЗ")) || !checks.States[1] {
		t.Fatal("the focused choice group did not receive its own mnemonic")
	}
	if got := resolvedKey(w, "Space"); got.Key != "" {
		t.Fatal("choice group exposed its toggle", got)
	}
	w.SetFocusedItem(checkbox)
	if got := resolvedKey(w, "Space"); got.Key != "" {
		t.Fatal("checkbox exposed its toggle", got)
	}
	if !w.ProcessKey(keyEvent("Space")) || checkbox.State != 1 {
		t.Fatal("checkbox did not handle Space")
	}
	w.SetFocusedItem(checks)
	for _, key := range []string{"Space", "Up", "Down", "Left", "Right"} {
		if got := resolvedKey(w, key); got.Key != "" {
			t.Errorf("choice group exposed the %s shortcut", key)
		}
	}
}

func TestMenuMnemonicsStayOnItems(t *testing.T) {
	m := vtui.NewVMenu("Menu")
	m.AddItem(vtui.MenuItem{Text: "&One", Disabled: true})
	m.AddItem(vtui.MenuItem{Text: "&Other"})
	m.AddItem(vtui.MenuItem{Text: "&Два"})
	check := func() {
		t.Helper()
		for _, key := range []string{"Enter", "AltO", "AltД"} {
			if got := resolvedKey(m, key); got.Key != "" {
				t.Errorf("menu caption mnemonic appeared in the popup bar: %v", got)
			}
		}
	}
	check()
	m.ProcessKey(keyEvent("CtrlAltF"))
	m.ProcessKey(keyEvent("T"))
	check()
	m.ProcessKey(keyEvent("AltO"))
	if !m.IsDone() || m.SelectPos != 1 {
		t.Fatal("filtered mnemonic did not choose Other")
	}
}

func TestExplicitLetterCommandsRemainInTheBar(t *testing.T) {
	m := vtui.NewVMenu("Preview")
	m.AddItem(vtui.MenuItem{Text: "&Preview"})
	commands := []Action{{Key: "P", Label: "Pause", Icon: "pause"}, {Key: "AltP", Label: "Pin", Icon: "pin"}}
	var invoked string
	m.OnKeyDown = func(e *vtinput.InputEvent) bool {
		if e.VirtualKeyCode != vtinput.VK_P {
			return false
		}
		if e.ControlKeyState&vtinput.LeftAltPressed != 0 {
			invoked = "Pin"
		} else {
			invoked = "Pause"
		}
		return true
	}
	Bind(m, func() []Action { return commands })
	t.Cleanup(func() { m.Close(); Prune() })
	for _, want := range commands {
		if got := resolvedKey(m, want.Key); got != want {
			t.Errorf("explicit %s command = %v, want %v", want.Key, got, want)
		}
		if !m.ProcessKey(keyEvent(want.Key)) || invoked != want.Label || m.IsDone() {
			t.Errorf("%s invoked %q, want %q", want.Key, invoked, want.Label)
		}
	}
}

func TestTableCellArrowsStayOnTheControl(t *testing.T) {
	w := vtui.NewDialog(0, 0, 50, 10, "Results")
	table := vtui.NewTable(2, 2, 42, 4, []vtui.TableColumn{{Title: "First"}, {Title: "Second"}})
	table.CellSelection = true
	table.ItemCount = 2
	w.AddItem(table)
	w.SetFocusedItem(table)
	if resolvedKey(w, "Left").Label != "" || resolvedKey(w, "Right").Label != "" {
		t.Fatal("incorrect first-cell shortcuts")
	}
	table.SelectCol = 1
	if !table.ProcessKey(keyEvent("Right")) || table.SelectPos != 1 || table.SelectCol != 0 {
		t.Fatal("cell navigation should wrap onto the next row")
	}
	table.SelectCol = 1
	if resolvedKey(w, "Right").Label != "" || resolvedKey(w, "Left").Label != "" {
		t.Fatal("incorrect last-cell shortcuts")
	}
}
