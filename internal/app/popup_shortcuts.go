package app

import (
	"strconv"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/popupkeys"
)

func (d *commandPaletteDialog) PopupKeys() []popupkeys.Action {
	a := popupkeys.Navigation()
	i := d.table.SelectPos
	if i < 0 || i >= len(d.filtered) {
		return append(a, popupkeys.Action{Key: "Enter"})
	}
	a = append(a, popupkeys.Msg("Enter", "PopupKeys.Run", "play"))
	target, ok := commandPaletteAssignTarget(d.filtered[i])
	if ok && keymap.GlobalHotkeysMgr != nil {
		a = append(a, popupkeys.Msg("CtrlK", "Plugins.AssignKey", "keyboard"))
		if len(commandPaletteBindings(keymap.GlobalHotkeysMgr, target.Name)) > 0 {
			a = append(a, popupkeys.Msg("CtrlShiftK", "PopupKeys.RemoveKey", "keyboard-off"))
		}
	}
	return a
}

type historyKind uint8

const (
	commandHistory historyKind = iota
	folderHistory
	viewEditHistory
)

func (s *historySearch) popupKeys() []popupkeys.Action {
	a := []popupkeys.Action{popupkeys.Msg("F2", "PopupKeys.Prefix", "list-filter")}
	add := func(k, label, icon string) { a = append(a, popupkeys.Msg(k, label, icon)) }
	if s.showsEntry() {
		add("Type", "SvcMgr.KeyBar.Filter", "search")
	}
	if len(s.query) > 0 {
		add("BS", "Help.Erase", "delete")
	}
	if s.showTimes {
		add("CtrlT", "PopupKeys.Time", "clock")
	}
	if s.hasSecondary() {
		add("CtrlF2", "PopupKeys.Column", "columns-2")
	}
	if s.showDirPrefix && s.timeMode == config.HistoryShowDateTime {
		if s.dirPrefixLen > 4 {
			add("CtrlLeft", "PopupKeys.Narrower", "chevron-left")
		}
		add("CtrlRight", "PopupKeys.Wider", "chevron-right")
	}
	if s.kind == folderHistory {
		add("CtrlR", "PopupKeys.Prune", "list-restart")
	}
	_, record, ok := s.selected()
	if !ok {
		return a
	}
	if s.supportsLocks {
		add("Ins", "PopupKeys.Pin", "pin")
	}
	if !record.Lock {
		add("ShiftDel", "KeyBar.F8", "trash-2")
		add("ShiftBS", "KeyBar.F8", "trash-2")
	}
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
		if s.selectedSecondary() != "" {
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
