package app

import (
	"context"
	"fmt"
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/action"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/editor"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestDocumentKeyBarFollowsMode(t *testing.T) {
	for _, area := range []string{"Editor", "Viewer"} {
		t.Run(area, func(t *testing.T) {
			initFrameworkActionTestScreen(t)
			presentation := config.App.GuiPresentation
			config.App.GuiPresentation = config.GuiPresentationGUI
			t.Cleanup(func() { config.App.GuiPresentation = presentation })
			vtui.FrameManager.Screen().Renderer = shortcutNativeRenderer{}
			old := keymap.GlobalHotkeysMgr
			t.Cleanup(func() { keymap.GlobalHotkeysMgr = old })
			hm := keymap.NewHotkeyManager("")
			keymap.GlobalHotkeysMgr = hm
			data := []byte("a short line of text\n")
			var frame vtui.Frame
			wrap := 2
			wrapAction := "Editor.WordWrap"
			if area == "Editor" {
				ev := editor.NewEditorView(piecetable.New(data), nil, "")
				t.Cleanup(ev.Close)
				ev.SetPosition(0, 0, 79, 24)
				frame = ev
			} else {
				dir := t.TempDir()
				path := filepath.Join(dir, "plain.txt")
				if err := os.WriteFile(path, data, 0600); err != nil {
					t.Fatal(err)
				}
				vv, err := viewer.NewViewerView(context.Background(), vfs.NewOSVFS(dir), path)
				if err != nil {
					t.Fatal(err)
				}
				t.Cleanup(vv.Close)
				vv.SetPosition(0, 0, 79, 24)
				frame, wrap = vv, 1
				wrapAction = "Viewer.WrapMode"
			}
			vtui.FrameManager.Push(frame)
			checkBindings := func() {
				t.Helper()
				keys := frame.GetKeyLabels()
				want := []string{"App.Help", "Viewer.WrapMode", "Viewer.Quit", "Viewer.HexMode", "",
					"Viewer.SwitchToEditor", "Viewer.Search", "Viewer.CodepageNext", "App.MainMenu",
					"Viewer.Quit", "", "Workspace.List"}
				if area == "Editor" {
					want = []string{"App.Help", "Editor.Save", "Editor.WordWrap", "Editor.HexMode", "Editor.ShowWhitespaces",
						"Editor.SwitchToViewer", "Editor.Search", "Editor.CodepageNext", "App.MainMenu",
						"Editor.Quit", "Editor.Base64Menu", "Workspace.List"}
				}
				for i, name := range want {
					if i != 0 && i != 8 && i != 11 {
						if bound := hm.GetAction(area, fmt.Sprintf("F%d", i+1)); bound != name {
							t.Errorf("F%d bound to %q, want %q", i+1, bound, name)
						}
					}
					if name == "" {
						if keys.Normal[i] != "" || keys.NormalIcons[i] != "" {
							t.Errorf("unassigned F%d = %q/%q", i+1, keys.Normal[i], keys.NormalIcons[i])
						}
						continue
					}
					if keys.Normal[i] == "" || keys.NormalIcons[i] != keymap.KeyBarIconForAction(name) || keys.NormalDisabled[i] {
						t.Errorf("F%d (%s) = %q/%q disabled=%t", i+1, name, keys.Normal[i], keys.NormalIcons[i], keys.NormalDisabled[i])
					}
					switch name {
					case "Editor.Save", "Viewer.Quit", "Editor.Quit", "Editor.SwitchToViewer", "Viewer.SwitchToEditor",
						"Editor.Search", "Viewer.Search", "Editor.Base64Menu":
						if label := action.PlainLabel(mustAction(t, name).DisplayLabel()); keys.Normal[i] != label {
							t.Errorf("F%d label = %q, want %q", i+1, keys.Normal[i], label)
						}
					}
				}
				if keys.Shift[11] != i18n.Msg("KeyBar.ShiftF12") || keys.ShiftIcons[11] != "monitor" {
					t.Errorf("Qt Shift+F12 = %q/%q", keys.Shift[11], keys.ShiftIcons[11])
				}
				menu := action.PlainLabel(mustAction(t, "App.MainMenu").DisplayLabel())
				list := action.PlainLabel(mustAction(t, "Workspace.List").DisplayLabel())
				if keys.Normal[8] != menu || keys.Normal[11] != list {
					t.Errorf("framework captions = %q/%q, want %q/%q", keys.Normal[8], keys.Normal[11], menu, list)
				}
				if keys.Shift[8] != menu || keys.Ctrl[8] != menu || keys.CtrlShift[8] != menu || keys.CtrlAlt[8] != menu ||
					keys.AltIcons[8] != "maximize-2" || keys.CtrlShift[6] != "" {
					t.Errorf("modified F9 or Ctrl+Shift+F7 mismatch: %q %q %q %q %q / %q",
						keys.Shift[8], keys.Ctrl[8], keys.CtrlShift[8], keys.CtrlAlt[8], keys.Alt[8], keys.CtrlShift[6])
				}
				if keys.AltIcons[7] != "locate-fixed" || keys.ShiftIcons[7] != "languages" || keys.ShiftIcons[6] != "search" {
					t.Errorf("wrong Go to / Codepage / Search icons: %q %q %q", keys.AltIcons[7], keys.ShiftIcons[7], keys.ShiftIcons[6])
				}
				if area == "Editor" && (keys.NormalIcons[10] != "plug" || keys.AltShiftIcons[8] != "settings" ||
					keys.ShiftIcons[1] != "save-pen" || keys.ShiftIcons[9] != "save") {
					t.Errorf("editor plugins/settings/save icons: %q %q %q %q", keys.NormalIcons[10], keys.AltShiftIcons[8], keys.ShiftIcons[1], keys.ShiftIcons[9])
				}
			}
			checkBindings()
			before := frame.GetKeyLabels()
			if !RunAction(wrapAction) ||
				frame.GetKeyLabels().Normal[wrap] == before.Normal[wrap] {
				t.Error("wrap button did not describe the next action after toggling")
			}
			if area == "Editor" {
				if !RunAction("Editor.ShowWhitespaces") || frame.GetKeyLabels().Normal[4] == before.Normal[4] {
					t.Error("whitespace caption did not follow the toggle")
				}
			}
			press := func(shift bool) {
				t.Helper()
				e := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F4}
				if shift {
					e.ControlKeyState = vtinput.ShiftPressed
				}
				if !pressKey(frame, e) {
					t.Fatalf("F4 with shift=%v was not handled", shift)
				}
			}
			check := func(next, icon, bits string) {
				t.Helper()
				keys := frame.GetKeyLabels()
				if keys.NormalIcons[8] != "menu" || keys.NormalIcons[11] != "panels-top-left" {
					t.Errorf("F9 or F12 missing in mode with next action %q", next)
				}
				if keys.Normal[3] != next || keys.NormalIcons[3] != icon || keys.Shift[3] != bits {
					t.Fatalf("F4=%q/%q Shift+F4=%q, want %q/%q and %q", keys.Normal[3], keys.NormalIcons[3], keys.Shift[3], next, icon, bits)
				}
				if (keys.ShiftIcons[3] != "") != (bits != "") {
					t.Fatalf("incorrect Shift+F4 icon %q for %q", keys.ShiftIcons[3], bits)
				}
				text := next == "Hex"
				if (keys.Normal[wrap] != "") != text || (keys.NormalIcons[wrap] != "") != text {
					t.Fatalf("wrap label/icon = %q/%q in text mode %v", keys.Normal[wrap], keys.NormalIcons[wrap], text)
				}
				if area == "Editor" && (keys.Normal[4] != "") != text {
					t.Fatalf("whitespace label = %q in text mode %v", keys.Normal[4], text)
				}
				if !text && (RunAction(wrapAction) || (area == "Editor" && RunAction("Editor.ShowWhitespaces"))) {
					t.Fatal("hidden text options remained active in a binary mode")
				}
			}
			check("Hex", "binary", "")
			press(false)
			check("Disasm", "file-code", "")
			press(false)
			check("Text", "file-text", "32-bit")
			press(true)
			check("Text", "file-text", "16-bit")
			press(false)
			check("Hex", "binary", "")

			hm.Bind(area, "F4", area+".Search")
			hm.Bind(area, "F9", area+".Search")
			hm.Bind("Common", "F12", "None")
			hm.Bind(area, "CtrlF9", "None")
			hm.Bind(area, "ShiftF4", "None")
			hm.Bind(area, "CtrlShiftF9", area+".HexMode")
			hm.Unbind(area, "F7")
			keys := frame.GetKeyLabels()
			if keys.Normal[6] != "" || keys.NormalIcons[6] != "" {
				t.Errorf("removed search binding still advertised: %q", keys.Normal[6])
			}
			if keys.NormalIcons[8] != "search" || keys.Normal[11] != "" || keys.NormalIcons[11] != "" || keys.Ctrl[8] != "" {
				t.Errorf("framework fallbacks shadowed overrides: F9=%q F12=%q Ctrl+F9=%q", keys.Normal[8], keys.Normal[11], keys.Ctrl[8])
			}
			if keys.NormalIcons[3] != "search" || keys.Shift[3] != "" || keys.CtrlShift[8] != "Hex" || keys.CtrlShiftIcons[8] != "binary" {
				t.Fatalf("rebound F4=%q Shift+F4=%q Ctrl+Shift+F9=%q/%q", keys.Normal[3], keys.Shift[3], keys.CtrlShift[8], keys.CtrlShiftIcons[8])
			}
		})
	}
}

func TestMarkdownKeyBarFollowsPreview(t *testing.T) {
	initFrameworkActionTestScreen(t)
	vtui.FrameManager.MenuBar = &vtui.MenuBar{}
	old := semantic.MarkdownViewerEnabled.Swap(true)
	t.Cleanup(func() { semantic.MarkdownViewerEnabled.Store(old) })
	mv := newMarkdownView(nil, "doc.md", []byte("# Heading"))
	vtui.FrameManager.Push(mv)
	keys := mv.GetKeyLabels()
	if keys.Normal[3] != i18n.Msg("KeyBar.ViewerF3") || keys.NormalIcons[6] != "search" ||
		keys.NormalIcons[8] != "menu" || keys.NormalIcons[11] != "panels-top-left" {
		t.Errorf("markdown preview labels = %q, icons = %q", keys.Normal, keys.NormalIcons)
	}
	mv.onSource = func() {}
	semantic.MarkdownViewerEnabled.Store(false)
	keys = mv.GetKeyLabels()
	if keys.Normal[3] != i18n.Msg("Viewer.ModeText") || keys.Normal[6] != "" {
		t.Errorf("markdown source labels = %q", keys.Normal)
	}
}

func TestOfficeKeyBarFollowsSupportedBindings(t *testing.T) {
	initFrameworkActionTestScreen(t)
	vtui.FrameManager.MenuBar = &vtui.MenuBar{}
	old := keymap.GlobalHotkeysMgr
	t.Cleanup(func() { keymap.GlobalHotkeysMgr = old })
	hm := keymap.NewHotkeyManager("")
	keymap.GlobalHotkeysMgr = hm
	v := &viewer.OfficeView{OnSource: func() {}}
	vtui.FrameManager.Push(v)
	keys := v.GetKeyLabels()
	if keys.Normal[3] != i18n.Msg("Viewer.ModeHex") || keys.NormalIcons[8] != "menu" ||
		keys.NormalIcons[11] != "panels-top-left" || keys.ShiftIcons[6] != "search" || keys.Shift[7] != "" {
		t.Errorf("office labels = %q, Shift = %q", keys.Normal, keys.Shift)
	}
	for _, i := range []int{1, 4, 5, 7, 10} {
		if keys.Normal[i] != "" || keys.NormalIcons[i] != "" {
			t.Errorf("unsupported Office F%d advertised as %q", i+1, keys.Normal[i])
		}
	}
	hm.Bind("Viewer", "F9", "Viewer.SearchNext")
	hm.Bind("Viewer", "F7", "None")
	keys = v.GetKeyLabels()
	if keys.NormalIcons[8] != "search" || keys.Normal[6] != "" || !v.ProcessKey(keymap.ParseFarKey("F9")) {
		t.Errorf("office bindings and key bar differ: %q", keys.Normal)
	}
}
