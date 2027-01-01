package vtui

import "github.com/unxed/vtinput"

// DialogInsertKey maps printable Insert aliases for a dialog's shortcut handler.
// Callers dispatch the original event to text fields and active searches.
func DialogInsertKey(e *vtinput.InputEvent) *vtinput.InputEvent {
	if e == nil || !e.KeyDown || e.ControlKeyState&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed|vtinput.LeftAltPressed|vtinput.RightAltPressed) != 0 {
		return e
	}
	if e.Char != '+' && e.Char != '=' && !(e.Char == 0 && (e.VirtualKeyCode == vtinput.VK_OEM_PLUS || e.VirtualKeyCode == vtinput.VK_ADD)) {
		return e
	}
	key := *e
	key.Char = 0
	key.VirtualKeyCode = vtinput.VK_INSERT
	key.ControlKeyState &^= vtinput.ShiftPressed
	return &key
}
