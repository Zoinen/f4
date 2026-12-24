package popupkeys

import (
	"testing"

	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type dialogWithMenu struct {
	*vtui.Window
	menu *vtui.MenuBar
}

func (d *dialogWithMenu) GetMenuBar() *vtui.MenuBar { return d.menu }

func TestFrameworkFunctionKeysFollowDispatch(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm := vtui.FrameManager
	fm.Init(scr)
	oldHelp := vtui.GlobalHelpEngine
	t.Cleanup(func() { vtui.GlobalHelpEngine = oldHelp })
	vtui.GlobalHelpEngine = nil
	menu := vtui.NewMenuBar([]string{"&File"})
	menu.Items[0].SubItems = []vtui.MenuItem{{Text: "First"}}
	fm.MenuBar = menu
	dialog := vtui.NewCenteredDialog(25, 5, "Ordinary dialog")
	fm.Push(dialog)

	verify := func(actions []Action, present, absent []string) {
		t.Helper()
		got := make(map[string]bool)
		for _, a := range actions {
			got[a.Key] = true
		}
		for _, key := range present {
			if !got[key] {
				t.Errorf("missing %s in %v", key, actions)
			}
		}
		for _, key := range absent {
			if got[key] {
				t.Errorf("unexpected %s in %v", key, actions)
			}
		}
	}
	current := func() []Action {
		t.Helper()
		actions, owns := Resolve(fm.GetTopFrame())
		if !owns {
			t.Fatalf("%T does not own the bar", fm.GetTopFrame())
		}
		return actions
	}
	press := func(key uint16) {
		t.Helper()
		fm.InjectEvents([]*vtinput.InputEvent{{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: key}})
		fm.Step(0)
	}
	verify(current(), []string{"F12"}, []string{"F1", "F9"})
	press(vtinput.VK_F12)
	if top := fm.GetTopFrame(); top.GetType() != vtui.TypeMenu {
		t.Fatalf("F12 in ordinary dialog opened %T", top)
	}
	vtui.GlobalHelpEngine = vtui.NewHelpEngine(nil)
	vtui.GlobalHelpEngine.AddTopic(&vtui.HelpTopic{Name: "Contents", Lines: []string{"Help"}})
	verify(current(), []string{"F1", "F9"}, []string{"F12"})
	press(vtinput.VK_F1)
	if _, ok := fm.GetTopFrame().(*vtui.HelpView); !ok {
		t.Fatalf("F1 in standalone menu opened %T", fm.GetTopFrame())
	}
	fm.Pop()
	fm.Pop()

	withMenu := &dialogWithMenu{vtui.NewCenteredDialog(25, 5, "Own menu"), menu}
	fm.Push(withMenu)
	verify(current(), []string{"F1", "F9", "F12"}, nil)
	press(vtinput.VK_F9)
	dropdown, ok := fm.GetTopFrame().(*vtui.VMenu)
	if !ok || !menu.Active {
		t.Fatalf("F9 over a dialog with a menu bar opened %T, active=%v", fm.GetTopFrame(), menu.Active)
	}
	verify(current(), []string{"F10"}, []string{"F1", "F9", "F12"})
	press(vtinput.VK_F1)
	if fm.GetTopFrame() != dropdown {
		t.Fatal("raised menu let dropdown F1 through to global help")
	}

	called := false
	dropdown.OnKeyDown = func(e *vtinput.InputEvent) bool {
		called = e.VirtualKeyCode == vtinput.VK_F1
		return called
	}
	Bind(dropdown, func() []Action { return []Action{{Key: "F1", Label: "Item details", Icon: "info"}} })
	verify(current(), []string{"F1"}, []string{"F9", "F12"})
	press(vtinput.VK_F1)
	if !called {
		t.Fatal("custom dropdown F1 was not dispatched")
	}
	fm.Pop()
	dropdown.Close()
	Prune()
	menu.Active = true
	verify(MenuBarActions(), []string{"F10", "Esc"}, []string{"F1", "F9", "F12"})
	press(vtinput.VK_F10)
	if menu.Active {
		t.Fatal("F10 did not lower the horizontal menu bar")
	}
}

func TestFilteredMenuBlocksF9WhenNothingMatches(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm := vtui.FrameManager
	fm.Init(scr)
	fm.MenuBar = vtui.NewMenuBar([]string{"File"})
	menu := vtui.NewVMenu("Filter")
	menu.AddItem(vtui.MenuItem{Text: "First"})
	menu.FilterOnType = true
	fm.Push(menu)
	if !menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'z', VirtualKeyCode: vtinput.VK_Z}) {
		t.Fatal("filter did not accept text")
	}
	for _, action := range WithFrameworkActions(menu, nil) {
		if action.Key == "F9" && !action.Disabled {
			t.Fatal("F9 is swallowed with no filtered matches")
		}
	}
}
