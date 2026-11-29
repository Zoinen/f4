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
	_, entry, selected := c.selected()
	row := list && selected
	add(row, "F5", "EnvMan.Duplicate", "copy-plus")
	profile := row && entry.Kind == KindProfile
	if c.config.AlwaysUseEditor {
		add(profile, "F4", "EnvMan.OpenEditor", "file-pen-line")
	} else {
		add(profile, "F4", "KeyBar.F4", "pencil")
	}
	add(profile, "AltF4", "EnvMan.OpenEditor", "file-pen-line")
	return popupkeys.InsertAliases(actions)
}
