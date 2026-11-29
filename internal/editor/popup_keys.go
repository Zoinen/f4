package editor

import (
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

func (f *colorerTypeFrame) PopupMenu() *vtui.VMenu { return f.VMenu }
func (f *colorerTypeFrame) PopupKeys() []popupkeys.Action {
	idx := f.selectedType()
	if idx < 0 {
		return nil
	}
	a := []popupkeys.Action{popupkeys.Msg("F4", "Plugins.AssignKey", "keyboard")}
	if f.types[idx].favorite {
		return append(a, popupkeys.Msg("Del", "PopupKeys.RemoveFavorite", "star-off"))
	}
	return popupkeys.InsertAliases(append(a, popupkeys.Msg("Ins", "PopupKeys.AddFavorite", "star")))
}

func (f *colorerOutlineFrame) PopupMenu() *vtui.VMenu { return f.VMenu }
func (f *colorerOutlineFrame) PopupKeys() []popupkeys.Action {
	a := []popupkeys.Action{popupkeys.Msg("Type", "SvcMgr.KeyBar.Filter", "search")}
	if len(f.rows) > 0 {
		a = append(a, popupkeys.Msg("CtrlUp", "PopupKeys.PrevMatch", "arrow-up"), popupkeys.Msg("CtrlDown", "PopupKeys.NextMatch", "arrow-down"), popupkeys.Msg("CtrlEnter", "Calendar.BtnInsert", "text-cursor-input"))
	}
	if len(f.filter) > 0 {
		a = append(a, popupkeys.Msg("BS", "Help.Erase", "delete"))
	}
	if len(f.auto) > 0 {
		a = append(a, popupkeys.Msg("Tab", "PopupKeys.Complete", "list-end"))
	}
	if f.visible > 0 {
		a = append(a, popupkeys.Msg("CtrlLeft", "PopupKeys.LessDepth", "fold-vertical"))
	}
	if f.visible < f.deepest {
		a = append(a, popupkeys.Msg("CtrlRight", "PopupKeys.MoreDepth", "unfold-vertical"))
	}
	return a
}

func (f *findAllFrame) PopupMenu() *vtui.VMenu { return f.VMenu }
func (f *findAllFrame) PopupKeys() []popupkeys.Action {
	return []popupkeys.Action{popupkeys.Msg("F4", "KeyBar.F4", "file-pen-line"), popupkeys.Msg("F5", "PopupKeys.Zoom", "maximize"), popupkeys.Msg("CtrlEnter", "KeyBar.ViewerAltF8", "corner-down-left"), popupkeys.Msg("CtrlUp", "Help.ScrollUp", "arrow-up"), popupkeys.Msg("CtrlDown", "Help.ScrollDown", "arrow-down")}
}
