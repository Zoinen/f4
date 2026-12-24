package panel

import (
	"github.com/unxed/f4/internal/numeric"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func (pf *PanelsFrame) handleTerminalPointer(action map[string]any) bool {
	if pf.Closed || pf.ShowPanels || pf.TermView == nil || semantic.String(action["target"]) != vtui.SemanticID(pf.TermView) {
		return false
	}
	width, height := pf.TermView.Size()
	x, xOK := numeric.BoundedInt16(semantic.Int(action["column"]))
	y, yOK := numeric.BoundedInt16(semantic.Int(action["row"]))
	if action["column"] == nil || action["row"] == nil || !xOK || !yOK ||
		x < 0 || y < 0 || int(x) >= width || int(y) >= height {
		return false
	}
	button, ok := numeric.BoundedUint32(semantic.Int(action["button"]))
	if !ok || button > 7 {
		return false
	}
	e := vtinput.InputEvent{
		Type: vtinput.MouseEventType, MouseX: x, MouseY: y, ButtonState: button,
		ControlKeyState: vtinput.ControlKeyState(semantic.Int(action["mods"]) & 0x1f),
	}
	switch semantic.String(action["phase"]) {
	case "press", "release":
		if button != vtinput.FromLeft1stButtonPressed && button != vtinput.FromLeft2ndButtonPressed && button != vtinput.RightmostButtonPressed {
			return false
		}
		e.KeyDown = action["phase"] == "press"
	case "move":
		e.MouseEventFlags = vtinput.MouseMoved
		e.KeyDown = button != 0
	case "wheel":
		e.WheelDirection = semantic.Int(action["direction"])
		if e.WheelDirection != 1 && e.WheelDirection != -1 {
			return false
		}
	default:
		return false
	}
	return pf.writeTerminalMouse(&e)
}
