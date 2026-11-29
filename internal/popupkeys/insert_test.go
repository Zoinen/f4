package popupkeys

import (
	"testing"

	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestInsertAliasesFollowTheToolkit(t *testing.T) {
	insert := Action{Key: "Ins", Label: "Add column", Icon: "plus"}
	actions := InsertAliases([]Action{insert})
	if len(actions) != 4 {
		t.Fatalf("insert shortcuts = %v", actions)
	}
	for _, a := range actions {
		e := vtui.DialogInsertKey(keymap.ParseFarKey(a.Key))
		if e.VirtualKeyCode != vtinput.VK_INSERT || a.Label != insert.Label || a.Icon != insert.Icon {
			t.Errorf("shortcut %+v does not activate the same Insert action", a)
		}
	}
}

func TestListBoxInsertAliasesYieldToSearch(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)
	dialog := vtui.NewCenteredDialog(40, 12, "Choose")
	list := vtui.NewListBox(0, 0, 30, 7, []string{"first", "second"})
	list.MultiSelect = true
	dialog.AddItem(list)
	dialog.SetFocusedItem(list)
	for _, search := range []string{"", "first"} {
		list.SetSearchText(search)
		actions, _ := Resolve(dialog)
		available := false
		for _, a := range actions {
			available = available || a.Key == "="
		}
		if available != (search == "") {
			t.Errorf("Insert aliases with search %q: %v", search, actions)
		}
	}
}

func TestFrameLabelsKeepAssignedIcons(t *testing.T) {
	set := &vtui.KeySet{}
	set.Normal[2], set.NormalIcons[2] = "View", "eye"
	set.CtrlShift[3], set.CtrlShiftIcons[3] = "Edit", "file-pen-line"
	actions := frameLabels(set)
	if len(actions) != 2 || actions[0].Icon != "eye" || actions[1].Key != "CtrlShiftF4" || actions[1].Icon != "file-pen-line" {
		t.Fatalf("inherited actions = %+v", actions)
	}
}

func TestEditShortcutsFollowUndoHistory(t *testing.T) {
	edit := vtui.NewEdit(0, 0, 20, "")
	keys := func() map[string]bool {
		result := make(map[string]bool)
		for _, action := range editActions(edit) {
			result[action.Key] = true
		}
		return result
	}
	if k := keys(); k["CtrlZ"] || k["CtrlY"] {
		t.Fatal("empty edit offered undo or redo", k)
	}
	edit.InsertString("text")
	if k := keys(); !k["CtrlZ"] || k["CtrlY"] {
		t.Fatal("undo unavailable after insertion", k)
	}
	edit.Undo()
	if k := keys(); k["CtrlZ"] || !k["CtrlY"] || !k["CtrlShiftZ"] {
		t.Fatal("redo unavailable after undo", k)
	}
}
