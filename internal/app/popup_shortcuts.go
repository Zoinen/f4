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
	add := func(enabled bool, k, label, icon string) { a = append(a, popupkeys.Msg(k, label, icon).When(enabled)) }
	a = append(a, popupkeys.Msg("Type", "SvcMgr.KeyBar.Filter", "search").When(len(s.query) == 0 && s.showsEntry()))
	if s.showTimes {
		add(true, "CtrlT", "PopupKeys.Time", "clock")
	}
	if s.hasSecondary() {
		add(true, "CtrlF2", "PopupKeys.Column", "columns-2")
	}
	if s.showDirPrefix {
		add(s.timeMode == config.HistoryShowDateTime && s.dirPrefixLen > 4, "CtrlLeft", "PopupKeys.Narrower", "chevron-left")
		add(s.timeMode == config.HistoryShowDateTime, "CtrlRight", "PopupKeys.Wider", "chevron-right")
	}
	if s.kind == folderHistory {
		add(true, "CtrlR", "PopupKeys.Prune", "list-restart")
	}
	_, record, ok := s.selected()
	if s.supportsLocks {
		add(ok, "Ins", "PopupKeys.Pin", "pin")
	}
	add(ok && !record.Lock, "ShiftDel", "KeyBar.F8", "trash-2")
	add(ok && !record.Lock, "ShiftBS", "KeyBar.F8", "trash-2")
	add(ok, "Del", "PopupKeys.Clear", "list-x")
	add(ok, "CtrlC", "Sheet.MenuCopy", "copy")
	add(ok, "CtrlIns", "Sheet.MenuCopy", "copy")
	if s.showDetails {
		add(ok, "F3", "ProcList.KeyBar.Details", "info")
	}
	if s.onCtrlF10 != nil {
		add(ok, "CtrlF10", "PopupKeys.Locate", "folder-search")
	}
	switch s.kind {
	case folderHistory:
		add(ok, "ShiftEnter", "PathHints.SourcePassive", "panel-right-open")
		add(ok, "CtrlEnter", "Action.Panel.InsertPath", "text-cursor-input")
		if s.pinSlotOf != nil {
			for _, r := range s.all {
				if slot := s.pinSlotOf(r); slot >= 0 && slot <= 9 {
					a = append(a, popupkeys.Action{Key: "Alt" + strconv.Itoa(slot), Label: r.Name, Icon: "pin"})
				}
			}
		}
	case commandHistory:
		add(ok, "Enter", "PopupKeys.Run", "play")
		add(ok, "CtrlEnter", "PopupKeys.InsertCommand", "text-cursor-input")
		add(ok && s.selectedSecondary() != "", "CtrlShiftEnter", "Action.Panel.InsertPath", "text-cursor-input")
		add(ok && s.selectedSecondary() != "", "CtrlPgDn", "PopupKeys.Locate", "folder-search")
	case viewEditHistory:
		add(ok, "F3", "KeyBar.F3", "eye")
		add(ok, "F4", "KeyBar.F4", "pencil")
	}
	if len(s.query) == 0 {
		a = popupkeys.InsertAliases(a)
	}
	return a
}
