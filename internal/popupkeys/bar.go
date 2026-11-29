package popupkeys

import (
	"strconv"
	"strings"

	"github.com/mattn/go-runewidth"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type target struct {
	left, right, row int
	key              string
}

// Bar holds only the current presentation and hit regions, all on the UI thread.
type Bar struct {
	frame       vtui.Frame
	items       [12]Action
	other       []Action
	targets     []target
	start, next int
	mods        vtinput.ControlKeyState
	y           int
}

func (b *Bar) Clear() {
	b.frame = nil
	b.other = nil
	b.targets = nil
	b.start = 0
}

// Observe matches vtui's modifier latch. A terminal chord without separate
// modifier releases must never leave a modifier row stuck on screen.
func (b *Bar) Observe(e *vtinput.InputEvent) {
	if e.Type == vtinput.FocusEventType {
		b.mods = 0
		return
	}
	const ctrl = vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed
	const alt = vtinput.LeftAltPressed | vtinput.RightAltPressed
	mask := vtinput.ControlKeyState(0)
	if e.Type == vtinput.KeyEventType {
		switch e.VirtualKeyCode {
		case vtinput.VK_SHIFT, vtinput.VK_LSHIFT, vtinput.VK_RSHIFT:
			mask = vtinput.ShiftPressed
		case vtinput.VK_CONTROL, vtinput.VK_LCONTROL, vtinput.VK_RCONTROL:
			mask = ctrl
		case vtinput.VK_MENU, vtinput.VK_LMENU, vtinput.VK_RMENU:
			mask = alt
		}
	}
	if mask == 0 {
		b.mods &= e.ControlKeyState
		return
	}
	b.mods = e.ControlKeyState &^ mask
	if e.KeyDown {
		b.mods |= mask
	}
}

func (b *Bar) prefix() string {
	p := ""
	if b.mods&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed) != 0 {
		p += "Ctrl"
	}
	if b.mods&(vtinput.LeftAltPressed|vtinput.RightAltPressed) != 0 {
		p += "Alt"
	}
	if b.mods&vtinput.ShiftPressed != 0 {
		p += "Shift"
	}
	return p
}

func (b *Bar) Update(f vtui.Frame, actions []Action) {
	if f != b.frame {
		b.start = 0
	}
	b.frame = f
	b.items = [12]Action{}
	b.other = b.other[:0]
	for _, a := range actions {
		prefix, key := splitFunction(a.Key)
		if key == 0 {
			b.other = append(b.other, a)
		} else if prefix == b.prefix() {
			b.items[key-1] = a
		}
	}
}

func (b *Bar) Draw(scr *vtui.ScreenBuf, f vtui.Frame, actions []Action) {
	b.Update(f, actions)
	b.targets = b.targets[:0]
	w, h := scr.Width(), scr.Height()
	b.y = h - 1
	if w <= 0 || h <= 0 {
		return
	}
	num, caption := vtui.Palette[vtui.ColKeyBarNum], vtui.Palette[vtui.ColKeyBarText]
	scr.FillRect(0, b.y, w-1, b.y, ' ', num)
	for i, a := range b.items {
		if a.Label == "" {
			continue
		}
		x, end := i*w/12, (i+1)*w/12
		if end <= x {
			continue
		}
		numStr := strconv.Itoa(i + 1)
		write(scr, x, b.y, end-x, numStr, num)
		write(scr, x+len(numStr), b.y, end-x-len(numStr), a.Label, caption)
		b.targets = append(b.targets, target{x, end, b.y, a.Key})
	}
	if len(b.other) == 0 || h < 2 {
		return
	}
	y := b.y - 1
	scr.FillRect(0, y, w-1, y, ' ', num)
	if b.start >= len(b.other) {
		b.start = 0
	}
	x := 0
	for i := b.start; i < len(b.other); i++ {
		a := b.other[i]
		key := keymap.FormatKeyForUI(a.Key)
		size := runewidth.StringWidth(key) + 1 + runewidth.StringWidth(a.Label)
		end := w
		if i+1 < len(b.other) || b.start != 0 {
			end = max(1, w-2)
		}
		if x != 0 && x+size > end {
			b.next = i
			break
		}
		kw := write(scr, x, y, end-x, key, num)
		write(scr, x+kw+1, y, end-x-kw-1, a.Label, caption)
		b.targets = append(b.targets, target{x, min(x+size, end), y, a.Key})
		x += size + 2
		b.next = 0
	}
	if b.next != 0 || b.start != 0 {
		write(scr, max(0, w-2), y, 2, " ›", caption)
		b.targets = append(b.targets, target{max(0, w-2), w, y, ""})
	}
}

func splitFunction(chord string) (string, int) {
	i := strings.LastIndexByte(chord, 'F')
	if i < 0 {
		return "", 0
	}
	n, err := strconv.Atoi(chord[i+1:])
	if err != nil || n < 1 || n > 12 {
		return "", 0
	}
	return chord[:i], n
}

func write(scr *vtui.ScreenBuf, x, y, w int, s string, color uint64) int {
	if w <= 0 {
		return 0
	}
	s = runewidth.Truncate(s, w, "")
	scr.Write(x, y, vtui.StringToCharInfo(s, color))
	return runewidth.StringWidth(s)
}

func keyEvent(key string) *vtinput.InputEvent {
	if key == "" || key == "Type" {
		return nil
	}
	return keymap.ParseFarKey(key)
}

// Mouse translates clicks in place so normal event filters, including Help
// search and the user's remappings, see precisely the same key as typing.
func (b *Bar) Mouse(e *vtinput.InputEvent, f vtui.Frame) bool {
	if e.Type != vtinput.MouseEventType || f == nil || f != b.frame {
		return false
	}
	if int(e.MouseY) != b.y && (len(b.other) == 0 || int(e.MouseY) != b.y-1) {
		return false
	}
	if vtui.IsMousePress(e) && e.ButtonState == vtinput.FromLeft1stButtonPressed {
		for _, t := range b.targets {
			if t.row != int(e.MouseY) || int(e.MouseX) < t.left || int(e.MouseX) >= t.right {
				continue
			}
			if t.key == "" {
				b.start = b.next
				vtui.FrameManager.Redraw()
			} else if key := keyEvent(t.key); key != nil {
				*e = *key
				return false
			}
			break
		}
	}
	return true
}

func actionMap(a Action) map[string]any {
	m := map[string]any{"key": a.Key, "shortcut": keymap.FormatKeyForUI(a.Key), "label": a.Label, "icon": a.Icon}
	if e := keyEvent(a.Key); e != nil {
		m["vk"] = int(e.VirtualKeyCode)
		m["ch"] = int(e.Char)
		m["mods"] = int(e.ControlKeyState)
	}
	return m
}

func (b *Bar) DecorateScene(scene map[string]any) {
	if b.frame == nil {
		return
	}
	kb, ok := scene["keyBar"].(map[string]any)
	if !ok {
		kb = map[string]any{}
		scene["keyBar"] = kb
	}
	items := make([]map[string]any, 12)
	for i, a := range b.items {
		items[i] = actionMap(a)
		items[i]["index"] = i
		items[i]["text"] = a.Label
	}
	others := make([]map[string]any, len(b.other))
	for i, a := range b.other {
		others[i] = actionMap(a)
	}
	kb["visible"] = true
	kb["popup"] = true
	kb["items"] = items
	kb["shortcuts"] = others
	kb["x"] = 0
	kb["w"] = scene["width"]
	height, ok := scene["height"].(int)
	if !ok {
		height = b.y + 1
	}
	kb["y"] = height - 1
	kb["h"] = 1
	if len(others) > 0 {
		kb["y"] = height - 2
		kb["h"] = 2
	}
}
