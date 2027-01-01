package panel

import (
	"path/filepath"
	"reflect"
	"testing"

	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// saveEditedMenuItem opens the item editor on items[idx] of the level s is
// on, gives it a new label and presses Save.
func saveEditedMenuItem(t *testing.T, s *userMenuState, idx int, submenu bool, label string) {
	t.Helper()
	showEditItemDialog(s, nil, s.currentItems(), idx, false, submenu)
	dlg, ok := vtui.FrameManager.GetTopFrame().(*userMenuItemDialog)
	if !ok {
		t.Fatal("menu-item editor was not opened")
	}
	dlg.labelEdit.SetText(label)
	for _, child := range dlg.GetChildren() {
		if b, ok := child.(*vtui.Button); ok && b.IsDefault {
			b.OnClick()
			return
		}
	}
	t.Fatal("the editor has no Save button")
}

func TestUserMenuEditingAGroupKeepsItsCommands(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	inner := []UserMenuItem{
		{HotKey: "1", Label: "First", Commands: []string{"echo 1"}},
		{HotKey: "2", Label: "Nested", Submenu: []UserMenuItem{{HotKey: "a", Label: "Deep", Commands: []string{"echo deep"}}}},
	}
	s := &userMenuState{rootItems: []UserMenuItem{
		{HotKey: "g", Label: "Group", Submenu: append([]UserMenuItem(nil), inner...)},
		{HotKey: "c", Label: "Command", Commands: []string{"ls"}},
	}}

	saveEditedMenuItem(t, s, 0, true, "Renamed group")
	if got := s.rootItems[0]; got.Label != "Renamed group" || !reflect.DeepEqual(got.Submenu, inner) {
		t.Fatalf("edited group = %+v, want the new label over the same commands %+v", got, inner)
	}

	s.path = []int{0}
	saveEditedMenuItem(t, s, 1, true, "Renamed nested")
	if got := s.rootItems[0].Submenu[1]; got.Label != "Renamed nested" || !reflect.DeepEqual(got.Submenu, inner[1].Submenu) {
		t.Fatalf("edited nested group = %+v, want its command kept", got)
	}
}

func TestUserMenuF4LeavesMenuBehindEditor(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(80, 25)
	vtui.FrameManager.Init(screen)
	s := &userMenuState{
		Pf:         &PanelsFrame{LastW: 80, LastH: 25},
		SourcePath: filepath.Join(t.TempDir(), FarMenuFileName),
		mode:       MenuModeLocal,
		rootTitle:  "Commands",
		rootItems: []UserMenuItem{
			{Label: "First"},
			{Label: "Second", Commands: []string{"echo second"}},
		},
	}
	s.openCurrent(1)
	menu := vtui.FrameManager.GetTopFrame().(*UserMenuFrame)
	openEditor := func() *userMenuItemDialog {
		t.Helper()
		if !menu.ProcessKey(&vtinput.InputEvent{
			KeyDown: true, Type: vtinput.KeyEventType, VirtualKeyCode: vtinput.VK_F4,
		}) {
			t.Fatal("User Menu did not handle F4")
		}
		testutil.DrainUITasks()
		vtui.FrameManager.Step(0)
		frames := vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx)
		dlg, ok := vtui.FrameManager.GetTopFrame().(*userMenuItemDialog)
		if !ok || len(frames) < 2 || frames[len(frames)-2] != menu {
			t.Fatalf("frame stack = %T, want the same User Menu underneath its editor", vtui.FrameManager.GetTopFrame())
		}
		return dlg
	}

	dlg := openEditor()
	dlg.Close()
	vtui.FrameManager.Step(0)
	if vtui.FrameManager.GetTopFrame() != menu || menu.SelectPos != 1 {
		t.Fatal("closing the editor did not return to the same menu and selection")
	}

	dlg = openEditor()
	dlg.labelEdit.SetText("Updated")
	for _, child := range dlg.GetChildren() {
		if button, ok := child.(*vtui.Button); ok && button.IsDefault {
			button.OnClick()
			break
		}
	}
	testutil.DrainUITasks()
	vtui.FrameManager.Step(0)
	refreshed, ok := vtui.FrameManager.GetTopFrame().(*UserMenuFrame)
	if !ok || refreshed.SelectPos != 1 || s.rootItems[1].Label != "Updated" {
		t.Fatal("saving did not return to the updated User Menu at the edited item")
	}
}
