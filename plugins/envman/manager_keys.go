package envman

import (
	"strings"

	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

func (window *managerWindow) PopupKeys() []popupkeys.Action {
	actions := []popupkeys.Action{{Key: "F1", Label: vtui.Msg("KeyBar.F1"), Icon: "circle-question-mark"}}
	add := func(key, message, icon string) {
		actions = append(actions, popupkeys.Action{Key: key, Label: vtui.Msg(message), Icon: icon})
	}
	c := window.controller
	if c.editing {
		add("CtrlEnter", "vtui.Save", "save")
		add("Esc", "vtui.Cancel", "x")
		return actions
	}
	if window.GetFocusedItem() != c.list {
		return actions
	}
	add("Ins", "EnvMan.AddProfile", "list-plus")
	add("F2", "EnvMan.SettingsTitle", "settings")
	add("ShiftF3", "EnvMan.EnvironmentViewTitle", "eye")
	add("ShiftF4", "EnvMan.EnvironmentEditorTitle", "pencil")
	add("ShiftIns", "Action.Editor.Paste", "clipboard-paste")
	_, entry, selected := c.selected()
	if selected {
		add("F5", "EnvMan.Duplicate", "copy-plus")
		add("Del", "EnvMan.Delete", "trash-2")
		add("CtrlUp", "Action.DriveMenu.MoveUp", "arrow-up")
		add("CtrlDown", "Action.DriveMenu.MoveDown", "arrow-down")
		add("ShiftDel", "Action.Editor.Cut", "scissors")
		add("CtrlIns", "Action.Editor.Copy", "copy")
		if entry.Kind == KindProfile {
			add("F4", "KeyBar.F4", "pencil")
			add("AltF4", "EnvMan.OpenEditor", "file-pen-line")
			add("Enter", "EnvMan.Toggle", "toggle-right")
			add("Space", "EnvMan.ToggleNext", "list-checks")
			add("-", "EnvMan.DisableNext", "minus")
			add("Subtract", "EnvMan.DisableNext", "minus")
		} else {
			// A separator consumes Enter without acting on a profile.
			actions = append(actions, popupkeys.Action{Key: "Enter"})
		}
	}
	seen := make(map[rune]bool)
	for _, profile := range c.config.Entries {
		if profile.Kind == KindProfile {
			name, key := profileMenuLabel(profile.Name)
			if key != 0 && !seen[key] {
				actions = append(actions, popupkeys.Action{Key: strings.ToUpper(string(key)), Label: name, Icon: "toggle-right"})
				seen[key] = true
			}
		}
	}
	return popupkeys.InsertAliases(actions)
}
