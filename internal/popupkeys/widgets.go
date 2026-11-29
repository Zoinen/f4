package popupkeys

import (
	"strconv"

	"github.com/unxed/vtui"
)

func MenuBarActions() []Action {
	return []Action{
		Msg("Esc", "KeyBar.CtrlF12", "x"),
		Msg("F10", "KeyBar.CtrlF12", "x"),
	}
}

func standard(f vtui.Frame) []Action {
	closeKeys := []Action{Msg("Esc", "KeyBar.CtrlF12", "x"), Msg("F10", "KeyBar.CtrlF12", "x")}
	if _, ok := f.(*vtui.AutoCompleteMenu); ok {
		return CompletionActions()
	}
	if f.GetType() == vtui.TypeMenu {
		actions := closeKeys
		if m := verticalMenu(f); m != nil {
			if !m.DisableFilter && len(m.Items) == m.ItemCount {
				actions = append(actions, Msg("CtrlAltF", "SvcMgr.KeyBar.Filter", "list-filter"))
			}
			// A combobox may reuse its menu on every opening and forward
			// editing shortcuts to its owner (the editable font chooser).
			if owner, ok := m.GetOwner().(interface{ PopupMenuKeys() []Action }); ok {
				actions = append(actions, owner.PopupMenuKeys()...)
			}
		}
		return actions
	}
	// Only infer BaseWindow bindings for frames implementing the window widget
	// interface. Modal custom frames may handle every key themselves.
	_, ok := f.(vtui.FocusContainer)
	if !ok {
		return nil
	}
	actions := closeKeys
	if w, ok := f.(*vtui.Window); ok && w.ShowZoom {
		actions = append(actions, Msg("F5", "PopupKeys.Zoom", "maximize"))
	}
	return actions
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
			if label != "" {
				icon := row.icons[i]
				if icon == "" {
					icon = "keyboard"
				}
				a = append(a, Action{Key: row.prefix + "F" + strconv.Itoa(i+1), Label: label, Icon: icon, Disabled: row.disabled[i]})
			}
		}
	}
	return a
}

func CompletionActions() []Action {
	return []Action{Msg("Esc", "KeyBar.CtrlF12", "x")}
}

// Fit keeps a modal frame's bottom border and controls above the shortcut
// row. A frame which already fits keeps the position the user chose for it.
func Fit(f vtui.Frame, w, h int) {
	if !f.IsModal() || w < 1 || h < 3 {
		return
	}
	x, y, right, bottom := f.GetPosition()
	if bottom < h-1 {
		return
	}
	// Full-screen private overlays (the grabber, for example) own their
	// geometry. Only move dialogs and menus that participate in the popup bar.
	if f.GetType() != vtui.TypeDialog && f.GetType() != vtui.TypeMenu {
		return
	}
	height := h - 1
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
