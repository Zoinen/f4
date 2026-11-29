package sqlite

import (
	"strings"

	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

func (w *browserWindow) PopupKeys() []popupkeys.Action {
	b := w.browser
	actions := []popupkeys.Action{{Key: "F1", Label: vtui.Msg("KeyBar.F1"), Icon: "circle-question-mark"}}
	grid := w.GetFocusedItem() == b.resultTable
	table := !b.closed && b.currentTable != ""
	_, _, cell := b.cellUnderCursor()
	add := func(key, label, icon string, enabled bool) {
		actions = append(actions, popupkeys.Action{Key: key, Label: vtui.Msg(label), Icon: icon, Disabled: !enabled})
	}
	add("F9", "SQLite.Run", "play", !b.closed && strings.TrimSpace(b.query.GetText()) != "")
	add("Ins", "SQLite.InsertRow", "list-plus", table && b.writable)
	add("F4", "SQLite.EditCell", "pencil", table && cell)
	add("Del", "SQLite.DeleteRow", "trash-2", table && cell)
	add("Enter", "SQLite.EditCell", "pencil", table && cell && grid)
	add("CtrlPgUp", "SQLite.PreviousPage", "chevron-left", table && clampOffset(b.offset-browsePageSize, b.total) != b.offset)
	add("CtrlPgDn", "SQLite.NextPage", "chevron-right", table && clampOffset(b.offset+browsePageSize, b.total) != b.offset)
	if w.GetFocusedItem() != b.query {
		return popupkeys.InsertAliases(actions)
	}
	return actions
}
