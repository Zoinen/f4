package app

import (
	"github.com/unxed/f4/internal/appcmd"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/macro"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// viewerApplication is the application side of viewer.Application: the action
// registry, the hotkey manager and the frame commands the viewer itself does
// not own.
type viewerApplication struct{}

func (viewerApplication) MenuBarItems(area string) []vtui.MenuBarItem {
	return BuildMenuBarItems(area)
}

func (viewerApplication) KeyBarLabels(area string, fallbacks *vtui.KeySet, override keymap.KeyBarOverride) *vtui.KeySet {
	set := keymap.DocumentKeyBarLabels(area, fallbacks, override)
	// Qt owns this application shortcut before Go's hotkey filter.
	if panel.GUIViewModesAvailable() {
		set.Shift[11], set.ShiftIcons[11], set.ShiftDisabled[11] = i18n.Msg("KeyBar.ShiftF12"), "monitor", false
	}
	return set
}

func (viewerApplication) ActionForKey(area, key string) string {
	if keymap.GlobalHotkeysMgr == nil {
		return ""
	}
	return keymap.GlobalHotkeysMgr.GetAction(area, key)
}

func (viewerApplication) HandleCommand(v *viewer.ViewerView, cmd int, args any) bool {
	switch cmd {
	case appcmd.CmSwitchToEditor:
		ActionSwitchViewerToEditor(v)
		return true
	case appcmd.CmSearch:
		ActionViewerSearch(v)
		return true
	}
	return HandleWorkspaceForkCommand(cmd, args)
}

func (viewerApplication) LookupHotkey(e *vtinput.InputEvent) bool {
	return macroLookupHotkey(macro.MacroMgr, e)
}

var _ viewer.Application = viewerApplication{}

func init() { viewer.App = viewerApplication{} }
