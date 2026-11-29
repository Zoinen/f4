//go:build !lite

package editor

import (
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

func (f *colorerTypeFrame) PopupMenu() *vtui.VMenu { return f.VMenu }
func (f *colorerTypeFrame) PopupKeys() []popupkeys.Action {
	idx := f.selectedType()
	return popupkeys.InsertAliases([]popupkeys.Action{popupkeys.Msg("F4", "Plugins.AssignKey", "keyboard").When(idx >= 0),
		popupkeys.Msg("Del", "PopupKeys.RemoveFavorite", "star-off").When(idx >= 0 && f.types[idx].favorite),
		popupkeys.Msg("Ins", "PopupKeys.AddFavorite", "star").When(idx >= 0 && !f.types[idx].favorite)})
}

func (f *colorerOutlineFrame) PopupMenu() *vtui.VMenu { return f.VMenu }
func (f *colorerOutlineFrame) PopupKeys() []popupkeys.Action {
	var a []popupkeys.Action
	a = append(a, popupkeys.Msg("Type", "SvcMgr.KeyBar.Filter", "search").When(len(f.filter) == 0))
	a = append(a, popupkeys.Msg("CtrlUp", "PopupKeys.PrevMatch", "arrow-up").When(len(f.rows) > 0), popupkeys.Msg("CtrlDown", "PopupKeys.NextMatch", "arrow-down").When(len(f.rows) > 0), popupkeys.Msg("CtrlEnter", "Calendar.BtnInsert", "text-cursor-input").When(len(f.rows) > 0))
	a = append(a, popupkeys.Msg("Tab", "PopupKeys.Complete", "list-end").When(len(f.auto) > 0))
	a = append(a, popupkeys.Msg("CtrlLeft", "PopupKeys.LessDepth", "fold-vertical").When(f.visible > 0))
	a = append(a, popupkeys.Msg("CtrlRight", "PopupKeys.MoreDepth", "unfold-vertical").When(f.visible < f.deepest))
	return a
}
