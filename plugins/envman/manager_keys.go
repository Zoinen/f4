package envman

import (
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

func (window *managerWindow) PopupKeys() []popupkeys.Action {
	actions := []popupkeys.Action{{Key: "F1", Label: vtui.Msg("KeyBar.F1"), Icon: "circle-question-mark"}}
	add := func(enabled bool, key, message, icon string) {
		actions = append(actions, popupkeys.Action{Key: key, Label: vtui.Msg(message), Icon: icon, Disabled: !enabled})
	}
	c := window.controller
	if c.editing {
		add(true, "CtrlEnter", "vtui.Save", "save")
		add(true, "Esc", "vtui.Cancel", "x")
		return actions
	}
	list := window.GetFocusedItem() == c.list
	add(list, "Ins", "EnvMan.AddProfile", "list-plus")
	add(list, "F2", "EnvMan.SettingsTitle", "settings")
	add(list, "ShiftF3", "EnvMan.EnvironmentViewTitle", "eye")
	add(list, "ShiftF4", "EnvMan.EnvironmentEditorTitle", "pencil")
	add(list, "ShiftIns", "Action.Editor.Paste", "clipboard-paste")
	_, entry, selected := c.selected()
	row := list && selected
	add(row, "F5", "EnvMan.Duplicate", "copy-plus")
	add(row, "Del", "EnvMan.Delete", "trash-2")
	add(row, "CtrlUp", "Action.DriveMenu.MoveUp", "arrow-up")
	add(row, "CtrlDown", "Action.DriveMenu.MoveDown", "arrow-down")
	add(row, "ShiftDel", "Action.Editor.Cut", "scissors")
	add(row, "CtrlIns", "Action.Editor.Copy", "copy")
	profile := row && entry.Kind == KindProfile
	add(profile, "F4", "KeyBar.F4", "pencil")
	add(profile, "AltF4", "EnvMan.OpenEditor", "file-pen-line")
	add(profile, "Enter", "EnvMan.Toggle", "toggle-right")
	add(profile, "Space", "EnvMan.ToggleNext", "list-checks")
	add(profile, "Add", "EnvMan.EnableNext", "check")
	add(profile, "Subtract", "EnvMan.DisableNext", "minus")
	return popupkeys.InsertAliases(actions)
}
