// Package popupkeys describes the shortcuts owned by the active popup.
package popupkeys

import (
	"strings"
	"sync"

	"github.com/unxed/vtui"
)

// Action pairs a keymap chord with its localized caption and Lucide icon.
type Action struct{ Key, Label, Icon string }

var registrations = struct {
	sync.Mutex
	frames map[vtui.Frame]func() []Action
}{frames: make(map[vtui.Frame]func() []Action)}

// Bind augments the toolkit's bindings on a stock menu or dialog.
func Bind(frame vtui.Frame, actions func() []Action) {
	registrations.Lock()
	defer registrations.Unlock()
	registrations.frames[frame] = actions
}

// Prune releases frame-specific closures after their popup closes.
func Prune() {
	registrations.Lock()
	defer registrations.Unlock()
	for f := range registrations.frames {
		if f.IsDone() {
			delete(registrations.frames, f)
		}
	}
}

type provider interface{ PopupKeys() []Action }

// Resolve returns the active popup's actions. A true result, even with no
// actions, takes ownership of both rows and prevents parent labels leaking.
func Resolve(frame vtui.Frame) ([]Action, bool) {
	if frame == nil {
		return nil, false
	}
	registrations.Lock()
	boundActions, bound := registrations.frames[frame]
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
		actions = append(actions, frameLabels(frame.GetKeyLabels())...)
	}
	if bound {
		actions = append(actions, boundActions()...)
	}
	return normalize(append(actions, custom...)), true
}

// Later declarations override toolkit defaults. An empty label explicitly
// suppresses a binding which the popup intercepts.
func normalize(actions []Action) []Action {
	last := make(map[string]int, len(actions))
	for i, a := range actions {
		last[a.Key] = i
	}
	out := make([]Action, 0, len(last))
	for i, a := range actions {
		if a.Key == "" || a.Label == "" || last[a.Key] != i {
			continue
		}
		a.Label, _, _ = vtui.ParseAmpersandString(a.Label)
		a.Label = strings.TrimSpace(a.Label)
		if a.Label != "" {
			out = append(out, a)
		}
	}
	return out
}
