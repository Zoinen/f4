package editor

import (
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

func (f *findAllFrame) PopupMenu() *vtui.VMenu { return f.VMenu }
func (f *findAllFrame) PopupKeys() []popupkeys.Action {
	return []popupkeys.Action{popupkeys.Msg("F4", "KeyBar.F4", "file-pen-line"), popupkeys.Msg("F5", "PopupKeys.Zoom", "maximize"), popupkeys.Msg("CtrlEnter", "KeyBar.ViewerAltF8", "corner-down-left"), popupkeys.Msg("CtrlUp", "Help.ScrollUp", "arrow-up"), popupkeys.Msg("CtrlDown", "Help.ScrollDown", "arrow-down")}
}
