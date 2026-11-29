package popupkeys

import (
	"cmp"
	"slices"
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
	items       []Action
	targets     []target
	start, next int
	y           int
}

func (b *Bar) Clear() {
	b.frame = nil
	b.items = nil
	b.targets = nil
	b.start = 0
}

// Update prepares one list for the terminal and native views. All supported
// chords, including modified function keys, remain available on every page.
func (b *Bar) Update(f vtui.Frame, actions []Action) {
	if f != b.frame {
		b.start = 0
	}
	b.frame = f
	b.items = b.items[:0]
	for _, a := range actions {
		if a.Key != "" && a.Label != "" {
			b.items = append(b.items, a)
		}
	}
	slices.SortStableFunc(b.items, func(a, b Action) int {
		return cmp.Compare(shortcutOrder(a.Key), shortcutOrder(b.Key))
	})
	if b.start >= len(b.items) {
		b.start = 0
	}
}

// Confirmation and dismissal come first. Plain F1–F12 follow in order,
// then modified function keys and the popup's remaining bindings.
func shortcutOrder(key string) int {
	const functionKeys = 12
	switch key {
	case "Enter":
		return 0
	case "Esc":
		return 1
	}
	if f := strings.LastIndexByte(key, 'F'); f >= 0 {
		if n, err := strconv.Atoi(key[f+1:]); err == nil && n >= 1 && n <= functionKeys {
			if f == 0 {
				return 1 + n
			}
			return 1 + functionKeys + n
		}
	}
	return 2 + 2*functionKeys
}

func (b *Bar) Draw(scr *vtui.ScreenBuf, f vtui.Frame, actions []Action) {
	b.Update(f, actions)
	b.targets = b.targets[:0]
	b.next = 0
	w := scr.Width()
	b.y = scr.Height() - 1
	if w <= 0 || b.y < 0 {
		return
	}
	num, caption := vtui.Palette[vtui.ColKeyBarNum], vtui.Palette[vtui.ColKeyBarText]
	scr.FillRect(0, b.y, w-1, b.y, ' ', num)
	// The ordinary vtui key bar divides the row into twelve slots, each
	// at least three cells wide including its trailing separator.
	slotWidth := max(3, w/12)
	x := 0
	for i := b.start; i < len(b.items); i++ {
		a := b.items[i]
		key := keymap.FormatKeyForUI(a.Key)
		label := a.Label
		if len(b.items) > 1 {
			// A long button caption should leave room for its neighbors.
			label = runewidth.Truncate(label, max(1, w/3), "…")
		}
		size := max(slotWidth-1, runewidth.StringWidth(key)+1+runewidth.StringWidth(label))
		end := w
		if w > 1 && (i+1 < len(b.items) || b.start != 0) {
			end-- // Keep the last cell for the next-page arrow.
		}
		if x > 0 && x+size > end {
			b.next = i
			break
		}
		kw := write(scr, x, b.y, end-x, key, num)
		right := min(x+size, end)
		if x+kw < right {
			scr.FillRect(x+kw, b.y, right-1, b.y, ' ', caption)
		}
		write(scr, x+kw+1, b.y, right-x-kw-1, label, caption)
		b.targets = append(b.targets, target{x, right, b.y, a.Key})
		x += size + 1
	}
	if w > 1 && (b.next != 0 || b.start != 0) {
		write(scr, w-1, b.y, 1, "›", caption)
		b.targets = append(b.targets, target{w - 1, w, b.y, ""})
	}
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
	if int(e.MouseY) != b.y {
		return false
	}
	if e.WheelDirection != 0 && (b.next != 0 || b.start != 0) && len(b.items) > 0 {
		step := 1
		if e.WheelDirection > 0 {
			step = -1
		}
		b.start = (b.start + len(b.items) + step) % len(b.items)
		vtui.FrameManager.Redraw()
		return true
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
	items := make([]map[string]any, len(b.items))
	for i, a := range b.items {
		items[i] = actionMap(a)
		items[i]["index"] = i
		items[i]["text"] = a.Label
	}
	kb["visible"] = true
	kb["popup"] = true
	kb["items"] = items
	delete(kb, "shortcuts")
	kb["x"] = 0
	kb["w"] = scene["width"]
	height, ok := scene["height"].(int)
	if !ok {
		height = b.y + 1
	}
	kb["y"] = height - 1
	kb["h"] = 1
}
