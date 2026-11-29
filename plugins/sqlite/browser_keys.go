package sqlite

import (
	"strings"

	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

func (w *browserWindow) PopupKeys() []popupkeys.Action {
	b := w.browser
	actions := []popupkeys.Action{{Key: "F1", Label: vtui.Msg("KeyBar.F1"), Icon: "circle-question-mark"}}
	// The browser handles Insert and Delete before its focused widget,
	// including the clipboard aliases that use those physical keys.
	if w.GetFocusedItem() == b.query {
		actions = append(actions, popupkeys.Action{Key: "CtrlIns"}, popupkeys.Action{Key: "ShiftIns"}, popupkeys.Action{Key: "ShiftDel"})
	}
	grid := w.GetFocusedItem() == b.resultTable
	if grid {
		// A free-form query has no editable row identity. Enter on its
		// results is still intercepted before the dialog's Run button.
		actions = append(actions, popupkeys.Action{Key: "Enter"})
	}
	add := func(key, label, icon string) {
		actions = append(actions, popupkeys.Action{Key: key, Label: vtui.Msg(label), Icon: icon})
	}
	if !b.closed && strings.TrimSpace(b.query.GetText()) != "" {
		add("F9", "SQLite.Run", "play")
	}
	if b.closed || b.currentTable == "" {
		return actions
	}
	if b.writable {
		add("Ins", "SQLite.InsertRow", "list-plus")
		if w.GetFocusedItem() != b.query {
			actions = popupkeys.InsertAliases(actions)
		}
	}
	if _, _, ok := b.cellUnderCursor(); ok {
		add("F4", "SQLite.EditCell", "pencil")
		add("Del", "SQLite.DeleteRow", "trash-2")
		if grid {
			add("Enter", "SQLite.EditCell", "pencil")
		}
	}
	if clampOffset(b.offset-browsePageSize, b.total) != b.offset {
		add("CtrlPgUp", "SQLite.PreviousPage", "chevron-left")
	}
	if clampOffset(b.offset+browsePageSize, b.total) != b.offset {
		add("CtrlPgDn", "SQLite.NextPage", "chevron-right")
	}
	return actions
}
