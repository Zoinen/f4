package popupkeys

import (
	"strconv"

	"github.com/unxed/vtui"
)

func Navigation() []Action {
	return []Action{
		Msg("Up", "PopupKeys.Previous", "arrow-up"),
		Msg("Down", "PopupKeys.Next", "arrow-down"),
		Msg("PgUp", "PopupKeys.PageUp", "chevrons-up"),
		Msg("PgDn", "PopupKeys.PageDown", "chevrons-down"),
		Msg("Home", "PopupKeys.First", "arrow-up-to-line"),
		Msg("End", "PopupKeys.Last", "arrow-down-to-line"),
	}
}

func MenuBarActions() []Action {
	return []Action{
		Msg("Left", "PopupKeys.Previous", "arrow-left"),
		Msg("Right", "PopupKeys.Next", "arrow-right"),
		Msg("Down", "Action.Panel.Open", "menu"),
		Msg("Enter", "Action.Panel.Open", "menu"),
		Msg("Esc", "KeyBar.CtrlF12", "x"),
	}
}

func standard(f vtui.Frame) []Action {
	closeKeys := []Action{Msg("Esc", "KeyBar.CtrlF12", "x"), Msg("F10", "KeyBar.CtrlF12", "x")}
	if _, ok := f.(*vtui.AutoCompleteMenu); ok {
		return CompletionActions()
	}
	if f.GetType() == vtui.TypeMenu {
		actions := closeKeys
		m, _ := f.(*vtui.VMenu)
		if x, ok := f.(interface{ PopupMenu() *vtui.VMenu }); ok {
			m = x.PopupMenu()
		}
		if m != nil {
			if !m.DisableFilter && len(m.Items) == m.ItemCount {
				actions = append(actions, Msg("CtrlAltF", "SvcMgr.KeyBar.Filter", "list-filter"))
			}
			if _, bar := m.GetOwner().(*vtui.MenuBar); bar {
				actions = append(actions, MenuBarActions()[:2]...)
			}
			if m.HasSubMenu(m.SelectPos) {
				actions = append(actions, Msg("Right", "Action.Panel.Open", "chevron-right"))
			}
			if m.SelectPos >= 0 && m.SelectPos < m.ItemCount {
				enabled := true
				if m.SelectPos < len(m.Items) {
					item := m.Items[m.SelectPos]
					enabled = !item.Header && !item.Separator && !item.Disabled && !vtui.FrameManager.DisabledCommands.IsDisabled(item.Command)
				}
				if enabled {
					actions = append(actions, Msg("Enter", "PopupKeys.Choose", "check"))
				}
			}
			if m.ItemCount < 2 {
				return actions
			}
		} else {
			actions = append(actions, Msg("Enter", "PopupKeys.Choose", "check"))
		}
		return append(actions, Navigation()...)
	}
	// Only infer BaseWindow bindings for frames implementing the window widget
	// interface. Modal custom frames may handle every key themselves.
	fc, ok := f.(vtui.FocusContainer)
	if !ok {
		return nil
	}
	actions := closeKeys
	if vtui.GlobalHelpEngine != nil {
		actions = append(actions, Msg("F1", "KeyBar.F1", "circle-question-mark"))
	}
	if w, ok := f.(*vtui.Window); ok && w.ShowZoom {
		actions = append(actions, Msg("F5", "PopupKeys.Zoom", "maximize"))
	}
	var leaves []vtui.UIElement
	if c, ok := f.(interface{ GetChildren() []vtui.UIElement }); ok {
		leaves = controls(c.GetChildren(), nil)
	}
	var confirm *vtui.Button
	count := 0
	for _, item := range leaves {
		if item.CanFocus() {
			count++
		}
		if b, ok := item.(*vtui.Button); ok && (b.IsDefault || confirm == nil && (b.OnClick != nil || b.Command != 0)) {
			confirm = b
		}
	}
	if count > 1 {
		actions = append(actions, Msg("Tab", "PopupKeys.NextField", "arrow-right"), Msg("ShiftTab", "PopupKeys.PreviousField", "arrow-left"))
	}
	focus := fc.GetFocusedItem()
	for focus != nil {
		inner, ok := focus.(vtui.FocusContainer)
		if !ok {
			break
		}
		next := inner.GetFocusedItem()
		if next == nil || next == focus {
			break
		}
		focus = next
	}
	switch v := focus.(type) {
	case *vtui.Button:
		confirm = v
	case *vtui.RadioButton, *vtui.Checkbox:
		actions = append(actions, Msg("Space", "PopupKeys.Toggle", "toggle-left"))
	case *vtui.Edit:
		actions = append(actions, editActions(v)...)
	case *vtui.ComboBox:
		actions = append(actions, Msg("CtrlDown", "PopupKeys.Options", "list"))
		if !v.DropdownOnly {
			actions = append(actions, editActions(v.Edit)...)
		} else if confirm == nil || !confirm.IsDefault {
			confirm = nil
			actions = append(actions, Msg("Enter", "PopupKeys.Options", "list"))
		}
	case *vtui.Table:
		if v.ItemCount > 1 {
			actions = append(actions, Navigation()...)
		}
	case *vtui.ListBox:
		if v.ItemCount > 1 {
			actions = append(actions, Navigation()...)
		}
		if v.MultiSelect && v.ItemCount > 0 {
			actions = append(actions, Msg("Ins", "PopupKeys.Toggle", "list-checks"), Msg("Space", "PopupKeys.Toggle", "list-checks"))
			if v.SearchText() == "" {
				actions = InsertAliases(actions)
			}
		}
	}
	if confirm != nil {
		actions = append(actions, Action{"Enter", confirm.GetCaption(), "check"})
	}
	return actions
}

func controls(items []vtui.UIElement, out []vtui.UIElement) []vtui.UIElement {
	for _, item := range items {
		if item.IsDisabled() || !item.IsVisible() {
			continue
		}
		if c, ok := item.(interface{ GetChildren() []vtui.UIElement }); ok {
			out = controls(c.GetChildren(), out)
		} else {
			out = append(out, item)
		}
	}
	return out
}

func editActions(e *vtui.Edit) []Action {
	a := []Action{Msg("CtrlV", "Sheet.MenuPaste", "clipboard-paste")}
	if len(e.History) > 0 {
		a = append(a, Msg("CtrlDown", "KeyBar.AltF8", "clock-arrow-left"))
	}
	if e.GetText() != "" {
		a = append(a, Msg("CtrlC", "Sheet.MenuCopy", "copy"), Msg("CtrlX", "Sheet.MenuCut", "scissors"))
	}
	return a
}

func frameLabels(ks *vtui.KeySet) []Action {
	if ks == nil {
		return nil
	}
	var a []Action
	for _, row := range []struct {
		prefix   string
		labels   vtui.KeyBarLabels
		disabled vtui.KeyBarDisabled
		icons    vtui.KeyBarIconNames
	}{
		{"", ks.Normal, ks.NormalDisabled, ks.NormalIcons},
		{"Ctrl", ks.Ctrl, ks.CtrlDisabled, ks.CtrlIcons},
		{"Shift", ks.Shift, ks.ShiftDisabled, ks.ShiftIcons},
		{"Alt", ks.Alt, ks.AltDisabled, ks.AltIcons},
		{"CtrlShift", ks.CtrlShift, ks.CtrlShiftDisabled, ks.CtrlShiftIcons},
		{"AltShift", ks.AltShift, ks.AltShiftDisabled, ks.AltShiftIcons},
		{"CtrlAlt", ks.CtrlAlt, ks.CtrlAltDisabled, ks.CtrlAltIcons},
	} {
		for i, label := range row.labels {
			if label != "" && !row.disabled[i] {
				icon := row.icons[i]
				if icon == "" {
					icon = "keyboard"
				}
				a = append(a, Action{row.prefix + "F" + strconv.Itoa(i+1), label, icon})
			}
		}
	}
	return a
}

func CompletionActions() []Action {
	a := Navigation()[:4]
	return append(a, Msg("Esc", "KeyBar.CtrlF12", "x"), Msg("Tab", "PopupKeys.Complete", "list-end"), Msg("Enter", "PopupKeys.Choose", "check"))
}

// Fit keeps a modal frame's bottom border and controls above the shortcut
// rows. A frame which already fits keeps the position the user chose for it.
func Fit(f vtui.Frame, w, h int) {
	if !f.IsModal() || w < 1 || h < 4 {
		return
	}
	x, y, right, bottom := f.GetPosition()
	if bottom < h-2 {
		return
	}
	// Full-screen private overlays (the grabber, for example) own their
	// geometry. Only move dialogs and menus that participate in the popup bar.
	if f.GetType() != vtui.TypeDialog && f.GetType() != vtui.TypeMenu {
		return
	}
	height := h - 2
	if bottom-y+1 > height {
		f.ResizeConsole(w, height)
		x, y, right, bottom = f.GetPosition()
	}
	if bottom < height {
		return
	}
	top := max(0, y-(bottom-height+1))
	if mover, ok := f.(interface{ MoveRelative(int, int) }); ok && bottom-y+1 <= height {
		mover.MoveRelative(0, top-y)
		return
	}
	f.SetPosition(x, top, right, height-1)
}
