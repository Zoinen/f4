package app

import (
	"testing"

	"github.com/unxed/f4/internal/nativeui"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// Native rendering can publish a scene between input events without ever
// drawing the terminal grid. Both exporters must resolve the top popup there.
func TestPopupKeyBarNativeSceneFollowsTopFrameWithoutPaint(t *testing.T) {
	defer paneltest.SwapFrameManager(t)()
	fm := vtui.FrameManager
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm.Init(scr)
	fm.KeyBar = vtui.NewKeyBar()
	fm.KeyBar.SetVisible(true)
	fm.KeyBar.Normal[2] = "View"
	installPopupBar()

	check := func(want string) {
		t.Helper()
		state, ok := nativeui.BuildAppMenuState(nil)
		if !ok {
			t.Fatal("menu projection unavailable")
		}
		legacy := fm.ExportSemanticScene()
		for _, scene := range []map[string]any{legacy, nativeui.BuildAppSceneFromLegacy(nil, legacy), state} {
			keyBar, ok := scene["keyBar"].(map[string]any)
			if !ok {
				t.Fatalf("missing bar: %#v", scene)
			}
			if got := semantic.AppBool(keyBar["popup"]); got != (want != "") {
				t.Fatalf("popup state = %v when expecting %q", got, want)
			}
			if want == "" {
				continue
			}
			_, separate := keyBar["shortcuts"]
			if separate || keyBar["y"] != 24 || keyBar["h"] != 1 {
				t.Fatalf("popup should occupy just the bottom row: %#v", keyBar)
			}
			items := semantic.AppMapSlice(keyBar["items"])
			byKey := make(map[string]map[string]any, len(items))
			for index, item := range items {
				key := semantic.String(item["key"])
				if key == "" || item["text"] == "" || item["index"] != index {
					t.Fatalf("empty or misplaced shortcut at %d: %#v", index, item)
				}
				byKey[key] = item
			}
			if byKey["F4"]["disabled"] != true || semantic.Int(byKey["F4"]["vk"]) != 0 {
				t.Fatalf("disabled command changed during projection: %#v", byKey["F4"])
			}
			if byKey["F10"]["shortcutHint"] != "Esc" || byKey["Esc"] != nil {
				t.Fatalf("Close aliases lost in native scene: %#v", items)
			}
			if _, found := byKey["AltД"]; found {
				t.Fatal("menu item mnemonic leaked into the popup bar")
			}
			for _, key := range []string{"Enter", "Space", "CtrlX", "CtrlV", "CtrlA", "Tab", "ShiftTab"} {
				if _, found := byKey[key]; found {
					t.Fatalf("field shortcut %s appeared in the popup bar", key)
				}
			}
			for key, label := range map[string]string{"F3": want, "ShiftF6": want + " (modified)", "AltK": want + " (other)", "CtrlC": "Copy record"} {
				item := byKey[key]
				if item["text"] != label || item["label"] != label || semantic.Int(item["vk"]) == 0 {
					t.Fatalf("missing shortcut %s for %q: %#v", key, want, items)
				}
			}
		}
	}
	bind := func(frame vtui.Frame, name, icon string) {
		popupkeys.Bind(frame, func() []popupkeys.Action {
			return []popupkeys.Action{
				{Key: "F3", Label: name, Icon: icon},
				{Key: "F4", Label: "Assign key", Icon: "keyboard", Disabled: true},
				{Key: "ShiftF6", Label: name + " (modified)", Icon: icon},
				{Key: "AltK", Label: name + " (other)", Icon: icon},
				{Key: "CtrlC", Label: "Copy record", Icon: "copy"},
			}
		})
	}
	check("")
	parent := vtui.NewVMenu("Outer")
	parent.AddItem(vtui.MenuItem{Text: "&Далее"})
	fm.PushMenu(parent)
	bind(parent, "Outer action", "search")
	check("Outer action")
	child := vtui.NewCenteredDialog(36, 8, "Inner")
	field := vtui.NewEdit(2, 2, 20, "record name")
	child.AddItem(field)
	child.AddItem(vtui.NewButton(2, 4, "OK"))
	fm.Push(child)
	child.SetFocusedItem(field)
	field.SelectAll()
	bind(child, "Inner action", "pencil")
	check("Inner action")
	fm.Pop()
	check("Outer action")
	fm.Pop()
	check("")
}

type countedPanelLabels struct {
	*panel.PanelsFrame
	calls int
}

func (p *countedPanelLabels) GetKeyLabels() *vtui.KeySet {
	p.calls++
	return p.PanelsFrame.GetKeyLabels()
}

func TestDriveMenuNavigationRetainsRowsAndSkipsPanelLabels(t *testing.T) {
	defer paneltest.SwapFrameManager(t)()
	fm := vtui.FrameManager
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(100, 40)
	fm.Init(scr)
	p := &countedPanelLabels{PanelsFrame: panel.NewPanelsFrame()}
	defer p.Close()
	fm.Push(p)
	p.ResizeConsole(100, 40)
	installPopupBar()
	p.ShowDriveMenu(0)
	frame := fm.GetTopFrame().(*panel.DriveMenuFrame)
	previous, _ := nativeui.BuildAppMenuState(nil)
	p.calls = 0
	var moves int
	for i := 0; i < 40; i++ {
		frame.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN})
		next, _ := nativeui.BuildAppMenuState(nil, previous)
		set, _ := semantic.SemanticPatchChangedKeys(previous, next, semantic.SemanticMenuStateRootPatchKeys)
		wire := semantic.CompactMenuRows(previous, set)
		for _, menu := range semantic.AppMapSlice(wire["menus"]) {
			if menu["items"] != nil || menu["itemsUnchanged"] != true || semantic.Int(menu["selected"]) != frame.SelectPos {
				t.Fatal("expected a selection update retaining the drive rows")
			}
			moves++
		}
		previous = next
	}
	if moves == 0 || p.calls != 0 {
		t.Fatalf("received %d selection updates and resolved background labels %d times", moves, p.calls)
	}
}
