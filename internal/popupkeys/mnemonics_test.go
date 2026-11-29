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

func TestLocalizedAcceleratorsFollowFocusedControls(t *testing.T) {
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(110, 24)
	vtui.FrameManager.Init(screen)
	w := vtui.NewDialog(1, 1, 48, 14, "Options")
	edit := vtui.NewEdit(14, 3, 20, "")
	fieldLabel := vtui.NewLabel(3, 3, "&Имя", edit)
	button := vtui.NewButton(3, 6, "&Записать")
	timesSaved := 0
	button.OnClick = func() { timesSaved++ }
	choices := vtui.NewCheckGroup(3, 8, 1, []string{"&Авто", "&Запасной"})
	for _, control := range []vtui.UIElement{fieldLabel, edit, button, choices} {
		w.AddItem(control)
	}
	w.SetFocusedItem(edit)
	w.Show(screen)
	save := resolvedKey(w, "AltЗ")
	if save.Label != "Записать" {
		t.Fatal("missing button mnemonic", save)
	}
	model := actionMap(save)
	if model["ch"] != int('З') || model["mods"] != int(vtinput.LeftAltPressed) {
		t.Fatal("native click lost mnemonic character", model)
	}
	var bar Bar
	actions, _ := Resolve(w)
	bar.Draw(screen, w, actions)
	// An editing field can fill the first page with its own shortcuts.
	// Keep paging until the actual button hit target appears.
	found := false
	for page := 0; page < len(actions) && !found; page++ {
		for _, hit := range bar.targets {
			if hit.key != save.Key {
				continue
			}
			event := vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true,
				ButtonState: vtinput.FromLeft1stButtonPressed, MouseX: int16(hit.left), MouseY: int16(hit.row)}
			if bar.Mouse(&event, w) || !w.ProcessKey(&event) || timesSaved != 1 {
				t.Fatalf("mnemonic click dispatched %+v, callback count %d", event, timesSaved)
			}
			found = true
			break
		}
		bar.start = bar.next
		bar.Draw(screen, w, actions)
	}
	if !found {
		t.Fatal("localized button is missing from the shortcut strip")
	}
	if resolvedKey(w, "AltИ").Label != "Имя" || !w.ProcessKey(keyEvent("AltИ")) || w.GetFocusedItem() != edit {
		t.Fatal("label mnemonic did not reach the associated field")
	}
	w.SetFocusedItem(choices)
	if resolvedKey(w, "AltЗ").Label != "Запасной" || !w.ProcessKey(keyEvent("AltЗ")) || !choices.States[1] {
		t.Fatal("focused choice group's own mnemonic must handle the duplicate")
	}
	w.SetFocusedItem(edit)
	button.SetDisabled(true)
	if got := resolvedKey(w, "AltЗ"); got.Label != "" {
		t.Fatal("disabled button exposes a mnemonic", got)
	}
}

func TestMenuMnemonicsRespectFilteringAndDisabledItems(t *testing.T) {
	m := vtui.NewVMenu("Menu")
	m.AddItem(vtui.MenuItem{Text: "&One", Disabled: true})
	m.AddItem(vtui.MenuItem{Text: "&Other"})
	m.AddItem(vtui.MenuItem{Text: "&Два"})
	if resolvedKey(m, "AltO").Label != "" || resolvedKey(m, "AltД").Label != "Два" {
		t.Fatal("incorrect disabled or non-Latin menu shortcut")
	}
	m.ProcessKey(keyEvent("CtrlAltF"))
	m.ProcessKey(keyEvent("T"))
	if resolvedKey(m, "AltO").Label != "Other" || resolvedKey(m, "AltД").Label != "" {
		t.Fatal("filtered-out items should not own mnemonics")
	}
	m.ProcessKey(keyEvent("AltO"))
	if !m.IsDone() || m.SelectPos != 1 {
		t.Fatal("filtered mnemonic did not choose Other")
	}
}

func TestPopupCellArrowsFollowSelection(t *testing.T) {
	w := vtui.NewDialog(0, 0, 50, 10, "Results")
	table := vtui.NewTable(2, 2, 42, 4, []vtui.TableColumn{{Title: "First"}, {Title: "Second"}})
	table.CellSelection = true
	table.ItemCount = 2
	w.AddItem(table)
	w.SetFocusedItem(table)
	if resolvedKey(w, "Left").Label != "" || resolvedKey(w, "Right").Label == "" {
		t.Fatal("incorrect first-cell shortcuts")
	}
	table.SelectCol = 1
	if !table.ProcessKey(keyEvent("Right")) || table.SelectPos != 1 || table.SelectCol != 0 {
		t.Fatal("cell navigation should wrap onto the next row")
	}
	table.SelectCol = 1
	if resolvedKey(w, "Right").Label != "" || resolvedKey(w, "Left").Label == "" {
		t.Fatal("incorrect last-cell shortcuts")
	}
}
