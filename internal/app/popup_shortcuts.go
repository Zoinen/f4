package app

import (
	"strconv"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/popupkeys"
)

func (d *commandPaletteDialog) PopupKeys() []popupkeys.Action {
	i := d.table.SelectPos
	selected := i >= 0 && i < len(d.filtered)
	assign, remove := false, false
	if selected && keymap.GlobalHotkeysMgr != nil {
		if target, ok := commandPaletteAssignTarget(d.filtered[i]); ok {
			assign = true
			remove = len(commandPaletteBindings(keymap.GlobalHotkeysMgr, target.Name)) > 0
		}
	}
	return []popupkeys.Action{popupkeys.Msg("Enter", "PopupKeys.Run", "play").When(selected), popupkeys.Msg("CtrlK", "Plugins.AssignKey", "keyboard").When(assign), popupkeys.Msg("CtrlShiftK", "PopupKeys.RemoveKey", "keyboard-off").When(remove)}
}

type historyKind uint8

const (
	commandHistory historyKind = iota
	folderHistory
	viewEditHistory
)

func (s *historySearch) popupKeys() []popupkeys.Action {
	a := []popupkeys.Action{popupkeys.Msg("F2", "PopupKeys.Prefix", "list-filter")}
	enabled := true
	add := func(k, label, icon string) { a = append(a, popupkeys.Msg(k, label, icon).When(enabled)) }
	a = append(a, popupkeys.Msg("Type", "SvcMgr.KeyBar.Filter", "search").When(len(s.query) == 0 && s.showsEntry()))
	if s.showTimes {
		add("CtrlT", "PopupKeys.Time", "clock")
	}
	if s.hasSecondary() {
		add("CtrlF2", "PopupKeys.Column", "columns-2")
	}
	if s.showDirPrefix {
		enabled = s.timeMode == config.HistoryShowDateTime && s.dirPrefixLen > 4
		{
			add("CtrlLeft", "PopupKeys.Narrower", "chevron-left")
		}
		enabled = s.timeMode == config.HistoryShowDateTime
		add("CtrlRight", "PopupKeys.Wider", "chevron-right")
	}
	enabled = true
	if s.kind == folderHistory {
		add("CtrlR", "PopupKeys.Prune", "list-restart")
	}
	_, record, ok := s.selected()
	enabled = ok
	if s.supportsLocks {
		add("Ins", "PopupKeys.Pin", "pin")
	}
	{
		enabled = ok && !record.Lock
		add("ShiftDel", "KeyBar.F8", "trash-2")
		add("ShiftBS", "KeyBar.F8", "trash-2")
	}
	enabled = ok
	add("Del", "PopupKeys.Clear", "list-x")
	add("CtrlC", "Sheet.MenuCopy", "copy")
	add("CtrlIns", "Sheet.MenuCopy", "copy")
	if s.showDetails {
		add("F3", "ProcList.KeyBar.Details", "info")
	}
	if s.onCtrlF10 != nil {
		add("CtrlF10", "PopupKeys.Locate", "folder-search")
	}
	switch s.kind {
	case folderHistory:
		add("ShiftEnter", "PathHints.SourcePassive", "panel-right-open")
		add("CtrlEnter", "Action.Panel.InsertPath", "text-cursor-input")
		if s.pinSlotOf != nil {
			for _, r := range s.all {
				if slot := s.pinSlotOf(r); slot >= 0 && slot <= 9 {
					a = append(a, popupkeys.Action{Key: "Alt" + strconv.Itoa(slot), Label: r.Name, Icon: "pin"})
				}
			}
		}
	case commandHistory:
		add("Enter", "PopupKeys.Run", "play")
		add("CtrlEnter", "PopupKeys.InsertCommand", "text-cursor-input")
		{
			enabled = ok && s.selectedSecondary() != ""
			add("CtrlShiftEnter", "Action.Panel.InsertPath", "text-cursor-input")
			add("CtrlPgDn", "PopupKeys.Locate", "folder-search")
		}
	case viewEditHistory:
		add("F3", "KeyBar.F3", "eye")
		add("F4", "KeyBar.F4", "pencil")
	}
	if len(s.query) == 0 {
		a = popupkeys.InsertAliases(a)
	}
	return a
}
