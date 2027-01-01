package viewer

import (
	"fmt"

	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// DocumentKeyBar is the shared state of the viewer and editor function keys.
// DisasmBits is zero outside disassembly, even if a previous mode is remembered.
type DocumentKeyBar struct {
	Codepage        int
	HexMode         bool
	DisasmBits      int
	Wrap            bool
	WrapSuppressed  bool
	ShowWhitespaces bool
}

// Button describes what pressing the key will do, independently of its slot.
func (m DocumentKeyBar) Button(action string) (label, icon string, override bool) {
	switch action {
	case "Editor.HexMode", "Viewer.HexMode":
		switch {
		case m.HexMode:
			return i18n.Msg("Viewer.ModeDisasm"), "file-code", true
		case m.DisasmBits != 0:
			return i18n.Msg("Viewer.ModeText"), "file-text", true
		default:
			return i18n.Msg("Viewer.ModeHex"), "binary", true
		}
	case "Editor.DisasmMode", "Viewer.DisasmMode":
		if m.DisasmBits == 0 {
			return "", "", true
		}
		return fmt.Sprintf(i18n.Msg("Viewer.ModeBits"), NextDisasmMode(m.DisasmBits)), "file-code", true
	case "Editor.WordWrap", "Viewer.WrapMode":
		if m.HexMode || m.DisasmBits != 0 || m.WrapSuppressed {
			return "", "", true
		}
		if m.Wrap {
			return i18n.Msg("KeyBar.UnwrapLines"), "text-wrap", true
		}
		return i18n.Msg("KeyBar.WrapLines"), "text-wrap", true
	case "Editor.ShowWhitespaces":
		if m.HexMode || m.DisasmBits != 0 {
			return "", "", true
		}
		if m.ShowWhitespaces {
			return i18n.Msg("KeyBar.HideSpaces"), "space", true
		}
		return i18n.Msg("KeyBar.ShowSpaces"), "space", true
	case "Editor.SearchNext":
		// Shift+F7 repeats the previous direction, including backward.
		return i18n.Msg("KeyBar.RepeatSearch"), "search", true
	case "Editor.CodepageNext", "Viewer.CodepageNext":
		return vfs.DisplayCodepageName(vfs.GetNextFastSwitchCodepage(m.Codepage)), "languages", true
	}
	return "", "", false
}

// ApplyDefaults keeps the unwired frame and keys without a binding consistent
// with the normal action lookup. Explicit unbinds still win during resolution.
func (m DocumentKeyBar) ApplyDefaults(area string, set *vtui.KeySet) {
	set.Normal[3], set.NormalIcons[3], _ = m.Button(area + ".HexMode")
	set.Shift[3], set.ShiftIcons[3], _ = m.Button(area + ".DisasmMode")
	set.Normal[7], set.NormalIcons[7], _ = m.Button(area + ".CodepageNext")
	if area == "Editor" {
		set.Normal[2], set.NormalIcons[2], _ = m.Button("Editor.WordWrap")
		set.Normal[4], set.NormalIcons[4], _ = m.Button("Editor.ShowWhitespaces")
	} else {
		set.Normal[1], set.NormalIcons[1], _ = m.Button("Viewer.WrapMode")
	}
}
