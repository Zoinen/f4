package popupkeys

import (
	"strings"

	"github.com/unxed/vtui"
)

// WithFrameworkActions adds the function keys vtui handles when the popup
// leaves a key unhandled. A popup can override or suppress any fallback.
func WithFrameworkActions(frame vtui.Frame, actions []Action) []Action {
	menu := vtui.FrameManager.GetActiveMenuBar()
	isMenu := frame.GetType() == vtui.TypeMenu
	if menu != nil && menu.Active && (!frame.IsModal() || isMenu || frame.GetMenuBar() == menu) {
		// The raised horizontal menu swallows everything its dropdown and
		// its own handler leave unhandled. No framework fallback follows.
		return normalize(actions)
	}
	var defaults []Action
	if vtui.GlobalHelpEngine != nil {
		defaults = append(defaults, Msg("F1", "KeyBar.F1", "circle-question-mark"))
	}
	if !isMenu {
		defaults = append(defaults, Msg("F12", "Action.Workspace.List", "panels-top-left"))
	}
	if menu != nil && !menu.Active && (!frame.IsModal() || isMenu || frame.GetMenuBar() != nil) {
		defaults = append(defaults, Msg("F9", "Action.App.MainMenu", "menu").When(!menuFilterBlocksKeys(verticalMenu(frame))))
	}
	return normalize(overlay(defaults, actions))
}

func verticalMenu(frame vtui.Frame) *vtui.VMenu {
	if wrapper, ok := frame.(interface{ PopupMenu() *vtui.VMenu }); ok {
		return wrapper.PopupMenu()
	}
	menu, _ := frame.(*vtui.VMenu)
	return menu
}

// A filtering VMenu consumes F9 before its callback or framework fallbacks
// when there are no selectable matches. F1 can still reach the framework.
func menuFilterBlocksKeys(menu *vtui.VMenu) bool {
	if menu == nil || menu.DisableFilter || len(menu.Items) != menu.ItemCount || menu.FilterText() == "" {
		return false
	}
	filter := strings.ToLower(menu.FilterText())
	for i, item := range menu.Items {
		if item.Separator || menu.IsSelectable != nil && !menu.IsSelectable(i) {
			continue
		}
		label, _, _ := vtui.ParseAmpersandString(item.Text)
		if strings.Contains(strings.ToLower(label), filter) {
			return false
		}
	}
	return true
}
