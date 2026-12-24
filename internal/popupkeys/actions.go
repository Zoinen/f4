// Package popupkeys describes the shortcuts owned by the active popup.
package popupkeys

import (
	"slices"
	"strings"
	"sync"

	"github.com/unxed/vtui"
)

// Action pairs a keymap chord with its localized caption and Lucide icon.
type Action struct {
	Key, Label, Icon string
	Disabled         bool
}

// When keeps a command in the popup layout while its selection changes.
func (a Action) When(enabled bool) Action {
	a.Disabled = !enabled
	return a
}

type registration struct {
	actions func() []Action
	shown   bool
}

var registrations = struct {
	sync.Mutex
	frames map[vtui.Frame]registration
}{frames: make(map[vtui.Frame]registration)}

// Bind augments the toolkit's bindings on a stock menu or dialog.
func Bind(frame vtui.Frame, actions func() []Action) {
	registrations.Lock()
	defer registrations.Unlock()
	registrations.frames[frame] = registration{actions: actions}
}

// Prune releases frame-specific closures after their popup closes.
func Prune() {
	registrations.Lock()
	defer registrations.Unlock()
	fm := vtui.FrameManager
	for f, reg := range registrations.frames {
		if f.IsDone() {
			delete(registrations.frames, f)
			continue
		}
		onStack := slices.Contains(fm.GetActiveFrames(fm.ActiveIdx), f)
		for idx := range fm.Screens {
			if onStack {
				break
			}
			if idx != fm.ActiveIdx {
				onStack = slices.Contains(fm.GetActiveFrames(idx), f)
			}
		}
		if onStack && !reg.shown {
			reg.shown = true
			registrations.frames[f] = reg
		} else if !onStack && reg.shown {
			// RemoveFrame and Pop can detach a live frame without closing it.
			delete(registrations.frames, f)
		}
	}
}

type provider interface{ PopupKeys() []Action }

// Resolve returns the active popup's actions. A true result, even with no
// actions, takes ownership of the bar and prevents parent labels leaking.
func Resolve(frame vtui.Frame) ([]Action, bool) {
	actions, popup := ResolveBar(frame)
	return slices.DeleteFunc(actions, func(a Action) bool { return a.Disabled }), popup
}

// ResolveBar includes disabled commands in their declared positions.
func ResolveBar(frame vtui.Frame) ([]Action, bool) {
	if frame == nil {
		return nil, false
	}
	registrations.Lock()
	reg, bound := registrations.frames[frame]
	registrations.Unlock()
	p, provided := frame.(provider)
	var custom []Action
	if provided {
		custom = p.PopupKeys()
		if custom == nil && !frame.IsModal() && !bound {
			return nil, false
		}
	}
	_, completion := frame.(*vtui.AutoCompleteMenu)
	_, window := frame.(*vtui.Window)
	if !window && !completion && !provided && !bound && !frame.IsModal() && frame.GetType() != vtui.TypeMenu && frame.GetType() != vtui.TypeDialog {
		return nil, false
	}
	exclusive := false
	if x, ok := frame.(interface{ ExclusivePopupKeys() bool }); ok {
		exclusive = x.ExclusivePopupKeys()
	}
	var actions []Action
	if !exclusive {
		actions = standard(frame)
		actions = overlay(actions, frameLabels(frame.GetKeyLabels()))
	}
	if bound {
		actions = overlay(actions, reg.actions())
	}
	actions = overlay(actions, custom)
	if exclusive {
		return normalize(actions), true
	}
	return WithFrameworkActions(frame, actions), true
}

// Each owner replaces inherited bindings for the chords it handles. A chord
// may perform several distinct commands in mutually exclusive selections.
func overlay(base, owned []Action) []Action {
	if len(owned) == 0 {
		return base
	}
	claimed := make(map[string]bool, len(owned))
	muted := make(map[string]bool)
	for _, a := range owned {
		if a.Disabled && a.Label == "" {
			muted[a.Key] = true
		} else {
			claimed[a.Key] = true
		}
	}
	for i, a := range base {
		if muted[a.Key] {
			base[i].Disabled = true
		}
	}
	return append(slices.DeleteFunc(base, func(a Action) bool { return claimed[a.Key] }), owned...)
}

func normalize(actions []Action) []Action {
	// Later bindings take precedence for a chord. A disabled alternative
	// preserves its button without claiming the active binding.
	active := make(map[string]int, len(actions))
	for i, a := range actions {
		if !a.Disabled {
			active[a.Key] = i
		}
	}
	out := make([]Action, 0, len(actions))
	for i, a := range actions {
		if a.Key == "" || a.Label == "" {
			continue
		}
		a.Disabled = a.Disabled || active[a.Key] != i
		a.Label, _, _ = vtui.ParseAmpersandString(a.Label)
		a.Label = strings.TrimSpace(a.Label)
		if a.Label != "" {
			out = append(out, a)
		}
	}
	return out
}
