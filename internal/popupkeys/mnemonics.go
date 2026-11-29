package popupkeys

import (
	"strings"
	"unicode"

	"github.com/unxed/vtui"
)

// The Alt form works in text fields and in menus that filter as you type.
// ParseFarKey preserves its character for non-Latin keyboard layouts.
func mnemonic(key rune, label, icon string) Action {
	return Action{"Alt" + string(unicode.ToUpper(key)), label, icon}
}

func menuMnemonics(menu *vtui.VMenu) []Action {
	var actions []Action
	seen := make(map[rune]bool)
	filter := strings.ToLower(menu.FilterText())
	for i, item := range menu.Items {
		if item.Separator || !strings.Contains(item.Text, "&") {
			continue
		}
		label, key, _ := vtui.ParseAmpersandString(item.Text)
		if key == 0 || seen[key] || !strings.Contains(strings.ToLower(label), filter) {
			continue
		}
		// VMenu stops at the first matching mnemonic even if it is disabled.
		seen[key] = true
		if item.Disabled || vtui.FrameManager.DisabledCommands.IsDisabled(item.Command) {
			continue
		}
		icon := "check"
		if menu.HasSubMenu(i) {
			icon = "chevron-right"
		}
		actions = append(actions, mnemonic(key, item.Text, icon))
	}
	return actions
}

// Group.ActivateHotkey descends only into children that implement the same
// operation. A layout or proxy may expose children solely for rendering.
func controlMnemonics(actions []Action, items []vtui.UIElement, seen map[rune]bool) []Action {
	for _, item := range items {
		if key := item.GetHotkey(); key != 0 && !seen[key] {
			seen[key] = true
			if item.IsVisible() && !item.IsDisabled() {
				if label, icon := controlMnemonicCaption(item); label != "" {
					actions = append(actions, mnemonic(key, label, icon))
				}
			}
		}
		if group, ok := item.(interface {
			GetChildren() []vtui.UIElement
			ActivateHotkey(rune) bool
		}); ok && item.IsVisible() && !item.IsDisabled() {
			actions = controlMnemonics(actions, group.GetChildren(), seen)
		}
	}
	return actions
}

func controlMnemonicCaption(item vtui.UIElement) (label, icon string) {
	switch c := item.(type) {
	case *vtui.Button:
		if c.OnClick != nil || c.Command != 0 && !vtui.FrameManager.DisabledCommands.IsDisabled(c.Command) {
			return c.GetCaption(), "circle-check"
		}
	case *vtui.Checkbox:
		return c.GetText(), "toggle-left"
	case *vtui.RadioButton:
		return c.GetText(), "circle-check"
	case *vtui.Text:
		// A label can link through another label to its focusable control.
		visited := map[vtui.UIElement]bool{c: true}
		for target := c.GetFocusLink(); target != nil && !visited[target]; target = target.GetFocusLink() {
			if target.GetFocusLink() == nil && target.CanFocus() && target.IsVisible() && !target.IsDisabled() {
				return c.GetText(), "focus"
			}
			visited[target] = true
		}
	}
	return "", ""
}

func choiceGroupKeys(items []string) []Action {
	if len(items) == 0 {
		return nil
	}
	actions := []Action{Msg("Space", "PopupKeys.Toggle", "toggle-left")}
	if len(items) > 1 {
		actions = append(actions, Navigation()[:2]...)
		actions = append(actions, Msg("Left", "PopupKeys.Previous", "arrow-left"), Msg("Right", "PopupKeys.Next", "arrow-right"))
	}
	seen := make(map[rune]bool)
	for _, item := range items {
		if key := vtui.ExtractHotkey(item); key != 0 && !seen[key] {
			actions = append(actions, mnemonic(key, item, "circle-check"))
			seen[key] = true
		}
	}
	return actions
}
