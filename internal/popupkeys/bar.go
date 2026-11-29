package popupkeys

import (
	"cmp"
	"slices"
	"strconv"
	"strings"

	"github.com/mattn/go-runewidth"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type target struct {
	left, right, row int
	key, label       string
}

// Bar holds only the current presentation and hit regions, all on the UI thread.
type Bar struct {
	frame       vtui.Frame
	dispatch    map[string]string
	items       []Action
	targets     []target
	aliases     map[string][]string
	hovered     string
	start, next int
	y           int
}

func (b *Bar) Clear() {
	b.frame = nil
	b.items = nil
	b.targets = nil
	b.hovered = ""
	b.start = 0
}

// Update prepares one list for the terminal and native views. All supported
// chords, including modified function keys, remain available on every page.
func (b *Bar) Update(f vtui.Frame, actions []Action) {
	if f != b.frame {
		b.hovered = ""
		b.start = 0
	}
	b.frame = f
	b.items = b.items[:0]
	for _, a := range actions {
		if a.Key != "" && a.Label != "" {
			b.items = append(b.items, a)
		}
	}
	// Select a primary chord independently of where the button is placed.
	slices.SortStableFunc(b.items, func(a, b Action) int {
		return cmp.Compare(primaryRank(a), primaryRank(b))
	})
	if b.aliases == nil {
		b.aliases = make(map[string][]string)
	}
	clear(b.aliases)
	if b.dispatch == nil {
		b.dispatch = make(map[string]string)
	}
	clear(b.dispatch)
	primary := make(map[string]string, len(b.items))
	unique := b.items[:0]
	for _, a := range b.items {
		label := strings.ToLower(a.Label)
		if !a.Disabled && b.dispatch[label] == "" {
			b.dispatch[label] = a.Key
		}
		if primaryCaption, found := primary[label]; found {
			chord := shortcutCaption(a.Key)
			if !a.Disabled && chord != primaryCaption && !slices.Contains(b.aliases[label], chord) {
				b.aliases[label] = append(b.aliases[label], chord)
			}
			continue
		}
		primary[label] = shortcutCaption(a.Key)
		unique = append(unique, a)
	}
	b.items = unique
	for i, a := range b.items {
		b.items[i].Disabled = b.dispatch[strings.ToLower(a.Label)] == ""
	}
	slices.SortStableFunc(b.items, func(a, b Action) int {
		return cmp.Compare(buttonOrder(a), buttonOrder(b))
	})
	if b.start >= len(b.items) {
		b.start = 0
	}
}

func isClose(a Action) bool {
	return a.Key == "F10" && (a.Icon == "x" || strings.EqualFold(a.Label, i18n.Msg("KeyBar.CtrlF12")))
}

func isHelp(a Action) bool {
	return a.Key == "F1" && (a.Icon == "circle-question-mark" || strings.EqualFold(a.Label, i18n.Msg("KeyBar.F1")))
}

func primaryRank(a Action) int {
	if isClose(a) || isHelp(a) {
		return -1
	}
	return shortcutOrder(a.Key)
}

func buttonOrder(a Action) int {
	const tail = 30 // after every ordinary and modified shortcut rank
	switch {
	case isHelp(a):
		return -1
	case isClose(a):
		return tail
	case a.Key == "F11":
		return tail + 1
	case a.Key == "F12":
		return tail + 2
	}
	return shortcutOrder(a.Key)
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
		key := shortcutCaption(a.Key)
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
		keyColor, labelColor := num, caption
		if a.Disabled {
			keyColor = vtui.DimColor(num)
			labelColor = vtui.DimColor(caption)
		}
		kw := write(scr, x, b.y, end-x, key, keyColor)
		right := min(x+size, end)
		if x+kw < right {
			scr.FillRect(x+kw, b.y, right-1, b.y, ' ', labelColor)
		}
		write(scr, x+kw+1, b.y, right-x-kw-1, label, labelColor)
		if !a.Disabled {
			b.targets = append(b.targets, target{x, right, b.y, b.dispatch[strings.ToLower(a.Label)], strings.ToLower(a.Label)})
		}
		x += size + 1
	}
	if w > 1 && (b.next != 0 || b.start != 0) {
		write(scr, w-1, b.y, 1, "›", caption)
		b.targets = append(b.targets, target{w - 1, w, b.y, "", ""})
	}
	if b.y > 0 {
		for _, t := range b.targets {
			if t.key != "" && t.key == b.hovered && len(b.aliases[t.label]) > 0 {
				tip := " " + strings.Join(b.aliases[t.label], ", ") + " "
				left := max(0, min(t.left, w-runewidth.StringWidth(tip)))
				write(scr, left, b.y-1, w-left, tip, caption)
				break
			}
		}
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

func shortcutCaption(key string) string {
	if key == "Ins" {
		return insertCaption
	}
	return keymap.FormatKeyForUI(key)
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
	if e.MouseEventFlags&vtinput.MouseMoved != 0 {
		hovered := ""
		for _, t := range b.targets {
			if t.row == int(e.MouseY) && int(e.MouseX) >= t.left && int(e.MouseX) < t.right && len(b.aliases[t.label]) > 0 {
				hovered = t.key
				break
			}
		}
		if hovered != b.hovered {
			b.hovered = hovered
			vtui.FrameManager.Redraw()
		}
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

func actionMap(a Action, dispatch string) map[string]any {
	m := map[string]any{"key": a.Key, "shortcut": shortcutCaption(a.Key), "label": a.Label, "icon": a.Icon}
	if a.Disabled {
		m["disabled"] = true
		return m
	}
	if e := keyEvent(dispatch); e != nil {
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
		items[i] = actionMap(a, b.dispatch[strings.ToLower(a.Label)])
		if aliases := b.aliases[strings.ToLower(a.Label)]; len(aliases) > 0 {
			items[i]["shortcutHint"] = strings.Join(aliases, ", ")
		}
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
