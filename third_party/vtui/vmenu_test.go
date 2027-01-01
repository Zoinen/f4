package vtui

import (
	"testing"
	"time"

	"github.com/unxed/vtinput"
)

func TestVMenu_BoundaryNavigation(t *testing.T) {
	m := NewVMenu("Standalone")
	m.AddItem(MenuItem{Text: "1"})
	m.AddItem(MenuItem{Text: "2"})

	// 1. Default (Wrap=true): Up at top should WRAP, returning true
	m.SetSelectPos(0)
	if !m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_UP}) {
		t.Error("Up at index 0 should wrap and return true by default")
	}
	if m.SelectPos != 1 {
		t.Errorf("Expected wrap to 1, got %d", m.SelectPos)
	}

	// 2. Disable Wrap: Up at top should return false (exit focus)
	m.Wrap = false
	m.SetSelectPos(0)
	if m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_UP}) {
		t.Error("Up at index 0 should return false when Wrap=false")
	}

	// 3. PgDn on a menu shorter than a page still lands on the last item
	m.SetPosition(0, 0, 20, 4) // ViewHeight 3 > 2 items
	m.SetSelectPos(0)
	m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_NEXT})
	if m.SelectPos != 1 {
		t.Error("PgDn failed to reach the last item")
	}

	// 3. Left/Right in standalone menu should return false (boundary exit)
	if m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_LEFT}) {
		t.Error("Left in standalone menu should return false")
	}
}

func TestVMenu_PageNavigation(t *testing.T) {
	key := func(vk uint16) *vtinput.InputEvent {
		return &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vk}
	}

	m := NewVMenu("Page")
	for i := 0; i < 12; i++ {
		m.AddItem(MenuItem{Text: "Item"})
	}
	// 7 rows minus top/bottom margins -> ViewHeight = 5
	m.SetPosition(0, 0, 20, 6)
	if m.ViewHeight != 5 {
		t.Fatalf("test setup: expected ViewHeight 5, got %d", m.ViewHeight)
	}

	m.SetSelectPos(2)

	// PgDn advances selection and view by one page, keeping the cursor row
	if !m.ProcessKey(key(vtinput.VK_NEXT)) {
		t.Fatal("PgDn should be handled")
	}
	if m.SelectPos != 7 || m.TopPos != 5 {
		t.Fatalf("after PgDn expected SelectPos=7 TopPos=5, got %d/%d", m.SelectPos, m.TopPos)
	}

	// Second PgDn clamps at the last item; TopPos clamps at ItemCount-ViewHeight
	m.ProcessKey(key(vtinput.VK_NEXT))
	if m.SelectPos != 11 || m.TopPos != 7 {
		t.Fatalf("after 2nd PgDn expected SelectPos=11 TopPos=7, got %d/%d", m.SelectPos, m.TopPos)
	}

	// PgDn at the end must stay put, not wrap to the top (Wrap is on by default)
	m.ProcessKey(key(vtinput.VK_NEXT))
	if m.SelectPos != 11 || m.TopPos != 7 {
		t.Fatalf("PgDn at end must clamp, got SelectPos=%d TopPos=%d", m.SelectPos, m.TopPos)
	}

	// PgUp mirrors the paging back...
	m.ProcessKey(key(vtinput.VK_PRIOR))
	if m.SelectPos != 6 || m.TopPos != 2 {
		t.Fatalf("after PgUp expected SelectPos=6 TopPos=2, got %d/%d", m.SelectPos, m.TopPos)
	}
	m.ProcessKey(key(vtinput.VK_PRIOR))
	if m.SelectPos != 1 || m.TopPos != 0 {
		t.Fatalf("after 2nd PgUp expected SelectPos=1 TopPos=0, got %d/%d", m.SelectPos, m.TopPos)
	}

	// ...and clamps at item 0 without wrapping to the end
	m.ProcessKey(key(vtinput.VK_PRIOR))
	if m.SelectPos != 0 || m.TopPos != 0 {
		t.Fatalf("PgUp at start must clamp, got SelectPos=%d TopPos=%d", m.SelectPos, m.TopPos)
	}

	// Virtual list: ItemCount set directly with no Items populated (f4-style
	// Find All frame). Paging must not touch len(m.Items).
	v := NewVMenu("Virtual")
	v.ItemCount = 40
	v.SetPosition(0, 0, 20, 6)
	v.SetSelectPos(0)
	v.ProcessKey(key(vtinput.VK_NEXT))
	if v.SelectPos != 5 || v.TopPos != 5 {
		t.Fatalf("virtual PgDn expected SelectPos=5 TopPos=5, got %d/%d", v.SelectPos, v.TopPos)
	}
	v.ProcessKey(key(vtinput.VK_PRIOR))
	if v.SelectPos != 0 || v.TopPos != 0 {
		t.Fatalf("virtual PgUp expected SelectPos=0 TopPos=0, got %d/%d", v.SelectPos, v.TopPos)
	}
}

func TestVMenu_PageSkipsSeparator(t *testing.T) {
	m := NewVMenu("Sep")
	for i := 0; i < 5; i++ {
		m.AddItem(MenuItem{Text: "Item"})
	}
	m.AddSeparator() // index 5
	for i := 0; i < 6; i++ {
		m.AddItem(MenuItem{Text: "Item"})
	}
	m.SetPosition(0, 0, 20, 6) // ViewHeight 5
	m.SetSelectPos(0)

	// PgDn lands on the separator at index 5 and must step past it
	m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_NEXT})
	if m.SelectPos != 6 {
		t.Fatalf("PgDn must skip the separator, expected SelectPos=6, got %d", m.SelectPos)
	}

	// PgUp from 6 lands on index 1; on the way back the separator is not hit,
	// but paging up from 6+... exercise the reverse nudge too: from index 10,
	// PgUp lands on 5 (separator) and must continue upward to 4.
	m.SetSelectPos(10)
	m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_PRIOR})
	if m.SelectPos != 4 {
		t.Fatalf("PgUp must skip the separator, expected SelectPos=4, got %d", m.SelectPos)
	}
}

func TestVMenu_WheelAtEdgeClampsInsteadOfWrapping(t *testing.T) {
	m := NewVMenu("Wheel")
	for i := 0; i < 12; i++ {
		m.AddItem(MenuItem{Text: "Item"})
	}
	m.SetPosition(0, 0, 20, 6) // ViewHeight 5
	m.SetSelectPos(11)         // bottom: TopPos 7

	handled := m.ProcessMouse(&vtinput.InputEvent{Type: vtinput.MouseEventType, WheelDirection: -1})
	if !handled {
		t.Fatal("wheel scroll should be handled")
	}
	if m.SelectPos != 11 || m.TopPos != 7 {
		t.Fatalf("wheel down at bottom must clamp, not wrap to top: SelectPos=%d TopPos=%d", m.SelectPos, m.TopPos)
	}

	m.SetSelectPos(0)
	m.ProcessMouse(&vtinput.InputEvent{Type: vtinput.MouseEventType, WheelDirection: 1})
	if m.SelectPos != 0 || m.TopPos != 0 {
		t.Fatalf("wheel up at top must clamp, not wrap to bottom: SelectPos=%d TopPos=%d", m.SelectPos, m.TopPos)
	}
}

func TestVMenu_VirtualListEnterAndHoverDoNotPanic(t *testing.T) {
	m := NewVMenu("Virtual")
	m.ItemCount = 40 // no Items populated
	m.SetPosition(0, 0, 20, 6)
	m.SetSelectPos(3)

	confirmed := -1
	m.OnAction = func(i int) { confirmed = i }

	// Enter on a virtual row: no item command to fire, but the selection is
	// confirmed and the menu closes with it.
	m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN})
	if confirmed != 3 {
		t.Fatalf("Enter on a virtual row should confirm via OnAction, got %d", confirmed)
	}
	if !m.IsDone() || m.exitCode != 3 {
		t.Fatalf("Enter on a virtual row should close with its index, done=%v exit=%d", m.IsDone(), m.exitCode)
	}

	// Hover over a virtual row selects it
	m.ClearDone()
	handled := m.ProcessMouse(&vtinput.InputEvent{
		Type:            vtinput.MouseEventType,
		MouseX:          5,
		MouseY:          2, // row 1 of content -> index TopPos+1
		MouseEventFlags: vtinput.MouseMoved,
	})
	if !handled {
		t.Fatal("hover over a virtual row should be handled")
	}
	if m.SelectPos != m.TopPos+1 {
		t.Fatalf("hover should select the virtual row, expected %d, got %d", m.TopPos+1, m.SelectPos)
	}

	// Click on a virtual row confirms it
	confirmed = -1
	clickIdx := m.TopPos + 2
	m.ProcessMouse(&vtinput.InputEvent{
		Type:        vtinput.MouseEventType,
		MouseX:      5,
		MouseY:      3,
		ButtonState: vtinput.FromLeft1stButtonPressed,
		KeyDown:     true,
	})
	if confirmed != clickIdx {
		t.Fatalf("click on a virtual row should confirm via OnAction, expected %d, got %d", clickIdx, confirmed)
	}
}

func TestVMenu_FocusVisualization(t *testing.T) {
	SetDefaultPalette()
	scr := NewSilentScreenBuf()
	scr.AllocBuf(20, 5)
	m := NewVMenu("Menu")
	m.SetPosition(0, 0, 10, 4)

	// 1. Inactive state
	m.SetFocus(false)
	m.Show(scr)
	// Title " Menu " should use ColMenuTitle
	checkCell(t, scr, 3, 0, 'M', Palette[ColMenuTitle])

	// 2. Focused state: the title stays on ColMenuTitle, as in far2l
	m.SetFocus(true)
	m.Show(scr)
	checkCell(t, scr, 3, 0, 'M', Palette[ColMenuTitle])
}

func TestVMenu_OnKeyDownHook(t *testing.T) {
	m := NewVMenu("Hook Test")
	m.AddItem(MenuItem{Text: "Item 1"})

	m.AddItem(MenuItem{Text: "Item 2"})

	hookCalled := false
	m.OnKeyDown = func(e *vtinput.InputEvent) bool {
		if e.VirtualKeyCode == vtinput.VK_F5 {
			hookCalled = true
			return true // Swallowed
		}
		return false
	}

	// 1. Test intercepting key
	handled := m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F5})
	if !handled || !hookCalled {
		t.Error("OnKeyDown hook was not called or did not swallow the event")
	}

	// 2. Test falling through for other keys
	handled = m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN})
	if !handled {
		t.Error("Standard navigation should still work if hook returns false")
	}
}

func TestVMenu_MouseMoveSelectsItemWithoutActivatingIt(t *testing.T) {
	m := NewVMenu("Menu")
	m.AddItem(MenuItem{Text: "First"})
	m.AddSeparator()
	m.AddItem(MenuItem{Text: "Third"})
	m.SetPosition(10, 5, 30, 9)
	m.SetSelectPos(0)

	actions := 0
	m.OnAction = func(int) { actions++ }

	handled := m.ProcessMouse(&vtinput.InputEvent{
		Type:            vtinput.MouseEventType,
		MouseX:          15,
		MouseY:          8,
		MouseEventFlags: vtinput.MouseMoved,
	})
	if !handled {
		t.Fatal("mouse move over a menu item should be handled")
	}
	if m.SelectPos != 2 {
		t.Fatalf("expected hovered item 2 to be selected, got %d", m.SelectPos)
	}
	if actions != 0 || m.IsDone() {
		t.Fatal("hovering must not activate an item or close the menu")
	}
}

func TestVMenu_MouseMoveIgnoresSeparatorAndOutside(t *testing.T) {
	m := NewVMenu("Menu")
	m.AddItem(MenuItem{Text: "First"})
	m.AddSeparator()
	m.AddItem(MenuItem{Text: "Third"})
	m.SetPosition(10, 5, 30, 9)
	m.SetSelectPos(2)

	separatorHandled := m.ProcessMouse(&vtinput.InputEvent{
		Type:            vtinput.MouseEventType,
		MouseX:          15,
		MouseY:          7,
		MouseEventFlags: vtinput.MouseMoved,
	})
	if !separatorHandled {
		t.Fatal("mouse move over a separator inside the menu should be consumed")
	}
	if m.SelectPos != 2 {
		t.Fatalf("separator must not become selected, got %d", m.SelectPos)
	}

	outsideHandled := m.ProcessMouse(&vtinput.InputEvent{
		Type:            vtinput.MouseEventType,
		MouseX:          9,
		MouseY:          6,
		MouseEventFlags: vtinput.MouseMoved,
	})
	if outsideHandled {
		t.Fatal("mouse move outside the menu content should not be handled")
	}
	if m.SelectPos != 2 {
		t.Fatalf("outside movement must not change selection, got %d", m.SelectPos)
	}
}

func TestVMenuNestedKeyboardOpenCloseAndEdgePlacement(t *testing.T) {
	previous := FrameManager
	fm := &frameManager{}
	scr := NewSilentScreenBuf()
	scr.AllocBuf(40, 12)
	fm.Init(scr)
	FrameManager = fm
	defer func() { FrameManager = previous }()
	fm.Push(NewDesktop())

	root := NewVMenu("Root")
	root.SetPosition(30, 8, 39, 11)
	root.AddItem(MenuItem{
		ID: "locations", Text: "Locations",
		Submenu: func() *VMenu {
			child := NewVMenu("Child")
			child.AddItem(MenuItem{ID: "header", Text: "Favorites", Header: true})
			child.AddItem(MenuItem{ID: "home", Text: "Home"})
			return child
		},
	})
	fm.PushMenu(root)

	fm.dispatchEvent(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_RIGHT,
	}, false)
	if len(fm.frames) != 3 {
		t.Fatalf("frame stack after opening child = %d, want 3", len(fm.frames))
	}
	child, ok := fm.GetTopFrame().(*VMenu)
	if !ok || child.ParentMenu() != root || child.ParentIndex() != 0 {
		t.Fatalf("nested relationship was not retained: %#v", fm.GetTopFrame())
	}
	if child.SelectPos != 1 {
		t.Fatalf("nonselectable header received focus; selected = %d", child.SelectPos)
	}
	x1, y1, x2, y2 := child.GetPosition()
	if x1 < 0 || y1 < 0 || x2 >= 40 || y2 >= 12 || x1 >= root.X1 {
		t.Fatalf("edge-flipped child position = (%d,%d)-(%d,%d)", x1, y1, x2, y2)
	}

	fm.dispatchEvent(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_LEFT,
	}, false)
	if fm.GetTopFrame() != root || root.childMenu != nil {
		t.Fatalf("Left did not restore the parent menu; top=%T child=%p",
			fm.GetTopFrame(), root.childMenu)
	}
}

func TestVMenuReplaceItemsPreservesStableSelection(t *testing.T) {
	menu := NewVMenu("Dynamic")
	menu.ReplaceItems([]MenuItem{
		{ID: "header", Text: "Locations", Header: true},
		{ID: "home", Text: "Home"},
		{ID: "volume", Text: "Volume"},
	})
	menu.SetSelectPos(2)
	menu.TopPos = 1
	menu.ReplaceItems([]MenuItem{
		{ID: "header", Text: "Locations", Header: true},
		{ID: "cloud", Text: "Cloud"},
		{ID: "volume", Text: "Renamed volume"},
		{ID: "home", Text: "Home"},
	})
	if menu.SelectPos != 2 || menu.Items[menu.SelectPos].ID != "volume" {
		t.Fatalf("selection was not preserved by ID: pos=%d item=%#v",
			menu.SelectPos, menu.Items[menu.SelectPos])
	}
	menu.ReplaceItems([]MenuItem{{ID: "header", Text: "Tags", Header: true},
		{ID: "all", Text: "All Tags"}})
	if menu.SelectPos != 1 {
		t.Fatalf("missing selection did not fall back to first selectable row: %d",
			menu.SelectPos)
	}
}

func TestVMenuHoverOpensSubmenuAfterDelay(t *testing.T) {
	previous := FrameManager
	fm := &frameManager{}
	scr := NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm.Init(scr)
	FrameManager = fm
	defer func() { FrameManager = previous }()
	fm.Push(NewDesktop())

	root := NewVMenu("Root")
	root.SetPosition(10, 5, 30, 9)
	root.AddItem(MenuItem{
		ID: "locations", Text: "Locations",
		Submenu: func() *VMenu {
			child := NewVMenu("Child")
			child.AddItem(MenuItem{ID: "home", Text: "Home"})
			return child
		},
	})
	fm.PushMenu(root)

	if !root.ProcessMouse(&vtinput.InputEvent{
		Type:            vtinput.MouseEventType,
		MouseX:          15,
		MouseY:          6,
		MouseEventFlags: vtinput.MouseMoved,
	}) {
		t.Fatal("hover over submenu row was not handled")
	}

	select {
	case task := <-fm.TaskChan:
		task()
	case <-time.After(time.Second):
		t.Fatal("submenu hover did not post an opening task")
	}
	if root.childMenu == nil || fm.GetTopFrame() != root.childMenu {
		t.Fatalf("hover did not open the anchored child: child=%p top=%T",
			root.childMenu, fm.GetTopFrame())
	}
	root.CloseChain()
}

func TestVMenuReplaceItemsRetainsOpenChildByStableID(t *testing.T) {
	previous := FrameManager
	fm := &frameManager{}
	scr := NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm.Init(scr)
	FrameManager = fm
	defer func() { FrameManager = previous }()
	fm.Push(NewDesktop())

	submenuFactory := func() *VMenu {
		child := NewVMenu("Child")
		child.AddItem(MenuItem{ID: "home", Text: "Home"})
		return child
	}
	root := NewVMenu("Root")
	root.SetPosition(10, 4, 30, 12)
	root.ReplaceItems([]MenuItem{
		{ID: "first", Text: "First"},
		{ID: "locations", Text: "Locations", Submenu: submenuFactory},
	})
	fm.PushMenu(root)
	if !root.OpenSubmenu(1) {
		t.Fatal("failed to open initial child")
	}
	child := root.childMenu
	_, oldY, _, _ := child.GetPosition()

	root.ReplaceItems([]MenuItem{
		{ID: "header", Text: "Places", Header: true},
		{ID: "first", Text: "First"},
		{ID: "locations", Text: "Locations", Submenu: submenuFactory},
	})
	_, newY, _, _ := child.GetPosition()
	if root.childMenu != child || fm.GetTopFrame() != child {
		t.Fatal("asynchronous replacement discarded the open child")
	}
	if root.childIndex != 2 || child.ParentIndex() != 2 {
		t.Fatalf("child anchor after replacement = root %d / child %d, want 2",
			root.childIndex, child.ParentIndex())
	}
	if newY != oldY+1 {
		t.Fatalf("child was not repositioned with its stable row: y %d -> %d",
			oldY, newY)
	}
	root.CloseChain()
}

func TestVMenuOutsideClickClosesNestedChain(t *testing.T) {
	previous := FrameManager
	fm := &frameManager{}
	scr := NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm.Init(scr)
	FrameManager = fm
	defer func() { FrameManager = previous }()
	fm.Push(NewDesktop())

	root := NewVMenu("Root")
	root.SetPosition(10, 5, 30, 12)
	root.AddItem(MenuItem{
		ID: "locations", Text: "Locations",
		Submenu: func() *VMenu {
			child := NewVMenu("Child")
			child.AddItem(MenuItem{ID: "home", Text: "Home"})
			return child
		},
	})
	fm.PushMenu(root)
	if !root.OpenSubmenu(0) {
		t.Fatal("failed to open nested menu")
	}
	child := root.childMenu

	fm.dispatchEvent(&vtinput.InputEvent{
		Type:        vtinput.MouseEventType,
		KeyDown:     true,
		MouseX:      2,
		MouseY:      2,
		ButtonState: vtinput.FromLeft1stButtonPressed,
	}, false)
	if !root.IsDone() || !child.IsDone() {
		t.Fatalf("outside click left menu chain open: root=%v child=%v",
			root.IsDone(), child.IsDone())
	}
	if root.childMenu != nil {
		t.Fatal("outside click retained the nested relationship")
	}
}

func TestVMenuCloseChainNotifiesEachMenuExactlyOnce(t *testing.T) {
	previous := FrameManager
	fm := &frameManager{}
	scr := NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm.Init(scr)
	FrameManager = fm
	defer func() { FrameManager = previous }()
	fm.Push(NewDesktop())

	rootClosed := 0
	childClosed := 0
	root := NewVMenu("Root")
	root.OnClose = func() { rootClosed++ }
	root.AddItem(MenuItem{
		ID: "dynamic", Text: "Dynamic",
		Submenu: func() *VMenu {
			child := NewVMenu("Child")
			child.OnClose = func() { childClosed++ }
			child.AddItem(MenuItem{ID: "loading", Text: "Loading", Disabled: true})
			return child
		},
	})
	fm.PushMenu(root)
	if !root.OpenSubmenu(0) {
		t.Fatal("failed to open child")
	}
	root.CloseChain()
	root.CloseChain()
	if rootClosed != 1 || childClosed != 1 {
		t.Fatalf("close callbacks = root %d, child %d; want one each",
			rootClosed, childClosed)
	}
}

type wrappedVMenuTestFrame struct {
	*VMenu
}

func TestVMenuCustomSubmenuFrameLifecycle(t *testing.T) {
	previous := FrameManager
	fm := &frameManager{}
	scr := NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm.Init(scr)
	FrameManager = fm
	defer func() { FrameManager = previous }()
	fm.Push(NewDesktop())

	rootMenu := NewVMenu("Root")
	rootMenu.SetPosition(10, 5, 30, 12)
	rootFrame := &wrappedVMenuTestFrame{VMenu: rootMenu}
	closed := 0
	var children []*wrappedVMenuTestFrame
	submenuFactory := func() Frame {
		childMenu := NewVMenu("Child")
		childMenu.AddItem(MenuItem{ID: "home", Text: "Home"})
		childMenu.OnClose = func() { closed++ }
		child := &wrappedVMenuTestFrame{VMenu: childMenu}
		children = append(children, child)
		return child
	}
	rootMenu.AddItem(MenuItem{
		ID: "locations", Text: "Locations", SubmenuFrame: submenuFactory,
	})
	fm.PushMenu(rootFrame)

	if rootFrame.MenuControl() != rootMenu || !rootMenu.HasSubmenu(0) {
		t.Fatal("custom menu-frame provider or submenu capability was not retained")
	}
	rootMenu.Show(scr)
	if got := rune(scr.GetCell(rootMenu.X2-2, rootMenu.Y1+1).Char); got != '▶' {
		t.Fatalf("custom submenu indicator = %q, want right chevron", got)
	}
	if !rootMenu.OpenSubmenu(0) || len(children) != 1 {
		t.Fatal("failed to open custom submenu frame")
	}
	first := children[0]
	if fm.GetTopFrame() != first || rootMenu.childFrame != first {
		t.Fatalf("custom wrapper was not pushed as the actual frame: top=%T child=%T",
			fm.GetTopFrame(), rootMenu.childFrame)
	}
	if first.ParentMenu() != rootMenu || first.ParentFrame() != rootFrame ||
		first.ParentIndex() != 0 {
		t.Fatalf("custom child relationship = menu %p frame %T index %d",
			first.ParentMenu(), first.ParentFrame(), first.ParentIndex())
	}

	if !first.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_LEFT,
	}) {
		t.Fatal("Left was not handled by custom child")
	}
	if fm.GetTopFrame() != rootFrame || rootMenu.IsDone() || !first.IsDone() ||
		rootMenu.childMenu != nil || rootMenu.childFrame != nil || closed != 1 {
		t.Fatalf("Left lifecycle: top=%T rootDone=%v childDone=%v child=%p frame=%T closed=%d",
			fm.GetTopFrame(), rootMenu.IsDone(), first.IsDone(), rootMenu.childMenu,
			rootMenu.childFrame, closed)
	}

	if !rootMenu.OpenSubmenu(0) || len(children) != 2 {
		t.Fatal("failed to reopen custom submenu frame")
	}
	second := children[1]
	if !second.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_ESCAPE,
	}) {
		t.Fatal("Escape was not handled by custom child")
	}
	if fm.GetTopFrame() != rootFrame || rootMenu.IsDone() || !second.IsDone() || closed != 2 {
		t.Fatalf("Escape lifecycle: top=%T rootDone=%v childDone=%v closed=%d",
			fm.GetTopFrame(), rootMenu.IsDone(), second.IsDone(), closed)
	}

	if !rootMenu.OpenSubmenu(0) || len(children) != 3 {
		t.Fatal("failed to open custom child for replacement")
	}
	third := children[2]
	_, oldY, _, _ := third.GetPosition()
	rootMenu.ReplaceItems([]MenuItem{
		{ID: "header", Text: "Places", Header: true},
		{ID: "locations", Text: "Locations", SubmenuFrame: submenuFactory},
	})
	_, newY, _, _ := third.GetPosition()
	if rootMenu.childMenu != third.VMenu || rootMenu.childFrame != third ||
		fm.GetTopFrame() != third || third.ParentIndex() != 1 ||
		third.ParentFrame() != rootFrame || newY != oldY+1 {
		t.Fatalf("replacement lost custom child: menu=%p frame=%T top=%T parent=%T index=%d y=%d->%d",
			rootMenu.childMenu, rootMenu.childFrame, fm.GetTopFrame(), third.ParentFrame(),
			third.ParentIndex(), oldY, newY)
	}
	rootMenu.SetPosition(20, 8, 40, 15)
	third.RepositionSubmenu()
	repositionedX, repositionedY, _, _ := third.GetPosition()
	if repositionedX != 41 || repositionedY != 10 {
		t.Fatalf("custom child explicit reposition = (%d,%d), want (41,10)",
			repositionedX, repositionedY)
	}

	rootMenu.CloseSubmenu()
	rootMenu.CloseSubmenu()
	if fm.GetTopFrame() != rootFrame || rootMenu.IsDone() || !third.IsDone() || closed != 3 {
		t.Fatalf("explicit close lifecycle: top=%T rootDone=%v childDone=%v closed=%d",
			fm.GetTopFrame(), rootMenu.IsDone(), third.IsDone(), closed)
	}

	if !rootMenu.OpenSubmenu(1) || len(children) != 4 {
		t.Fatal("failed to open custom child for chain close")
	}
	fourth := children[3]
	rootMenu.CloseChain()
	rootMenu.CloseChain()
	if !rootMenu.IsDone() || !fourth.IsDone() || rootMenu.childFrame != nil || closed != 4 {
		t.Fatalf("chain close lifecycle: rootDone=%v childDone=%v frame=%T closed=%d",
			rootMenu.IsDone(), fourth.IsDone(), rootMenu.childFrame, closed)
	}
	for _, frame := range fm.frames {
		if frame == fourth {
			t.Fatal("chain close left the custom child wrapper in the frame stack")
		}
	}
}

// f4 #452: with far2l's "Loop list scrolling" off, a held arrow stops at the
// first or last item, while a separate press still wraps (Far Manager 3).
// The keys go through dispatchEvent so the repeat detection is exercised too.
func TestVMenu_HeldArrowStopsAtEdgeWithoutLoopScroll(t *testing.T) {
	oldFM := FrameManager
	fm := &frameManager{}
	fm.Init(NewSilentScreenBuf())
	FrameManager = fm
	defer func() { FrameManager = oldFM }()
	defer SetMenuLoopScroll(MenuLoopScroll())

	fm.Push(newMockFrame(0, 0, 40, 20, false))
	menu := NewVMenu("Menu")
	menu.AddItem(MenuItem{Text: "One"})
	menu.AddItem(MenuItem{Text: "Two"})
	menu.AddItem(MenuItem{Text: "Three"})
	menu.SetPosition(10, 5, 30, 9)
	menu.SetSelectPos(1)
	fm.Push(menu)

	send := func(vk uint16, down, legacy bool) {
		fm.dispatchEvent(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: down, VirtualKeyCode: vk, IsLegacy: legacy}, false)
	}
	expect := func(step string, want int) {
		t.Helper()
		if menu.SelectPos != want {
			t.Fatalf("%s: SelectPos = %d, want %d", step, menu.SelectPos, want)
		}
		if !menu.Wrap {
			t.Fatalf("%s: Wrap was left off", step)
		}
	}

	SetMenuLoopScroll(false)
	send(vtinput.VK_DOWN, true, false)
	expect("press Down", 2)
	send(vtinput.VK_DOWN, true, false)
	expect("hold Down on the last item", 2)
	send(vtinput.VK_DOWN, true, false)
	expect("keep holding Down", 2)
	send(vtinput.VK_DOWN, false, false)
	send(vtinput.VK_DOWN, true, false)
	expect("release and press Down again wraps", 0)
	send(vtinput.VK_DOWN, false, false)

	send(vtinput.VK_UP, true, false)
	expect("press Up on the first item wraps", 2)
	send(vtinput.VK_UP, true, false)
	expect("hold Up", 1)
	send(vtinput.VK_UP, true, false)
	expect("hold Up", 0)
	send(vtinput.VK_UP, true, false)
	expect("hold Up on the first item", 0)
	send(vtinput.VK_UP, false, false)

	// A legacy terminal reports no releases, so no press counts as held.
	send(vtinput.VK_UP, true, true)
	expect("legacy Up wraps", 2)
	send(vtinput.VK_DOWN, true, true)
	expect("legacy Down wraps", 0)
	send(vtinput.VK_DOWN, true, true)
	expect("legacy Down", 1)
	send(vtinput.VK_DOWN, true, true)
	expect("legacy Down", 2)
	send(vtinput.VK_DOWN, true, true)
	expect("legacy Down on the last item wraps", 0)

	// With the option on, the default, a held arrow loops as before.
	SetMenuLoopScroll(true)
	send(vtinput.VK_UP, true, false)
	expect("press Up wraps", 2)
	send(vtinput.VK_UP, true, false)
	expect("hold Up", 1)
	send(vtinput.VK_UP, true, false)
	expect("hold Up", 0)
	send(vtinput.VK_UP, true, false)
	expect("hold Up on the first item loops", 2)
}

// A menu scrollbar sits on the menu frame, so it must follow the menu palette
// rather than the shared list scrollbar color (f4 issue #261).
func TestVMenu_ScrollBarUsesMenuScrollbarColor(t *testing.T) {
	SetDefaultPalette()
	Palette[ColScrollBar] = SetRGBBoth(0, 0xC0C0C0, 0x0000A0)
	Palette[ColMenuScrollbar] = SetRGBBoth(0, 0x123456, 0xABCDEF)
	t.Cleanup(SetDefaultPalette)

	m := NewVMenu("Long")
	for i := 0; i < 30; i++ {
		m.AddItem(MenuItem{Text: "item"})
	}
	m.SetPosition(0, 0, 20, 10)

	scr := NewSilentScreenBuf()
	scr.AllocBuf(22, 12)
	m.Show(scr)

	checkCell(t, scr, 20, 1, ScrollUpArrow, Palette[ColMenuScrollbar])
}

func TestVMenuTagDotPreservesRowColors(t *testing.T) {
	SetDefaultPalette()
	m := NewVMenu("Tags")
	m.AddItem(MenuItem{Text: "Green", Icon: "tag-dot", IconColor: "#3fb950"})
	m.AddItem(MenuItem{Text: "Red", Icon: "tag-dot", IconColor: "#ff7b72"})
	m.AddItem(MenuItem{Text: "Plain", Icon: "tag-dot", IconColor: "#oops"})
	m.SetPosition(0, 0, 20, 6)
	m.SetSelectPos(0)
	scr := NewSilentScreenBuf()
	scr.AllocBuf(22, 8)
	m.Show(scr)
	checkCell(t, scr, 2, 1, '●', SetRGBFore(Palette[m.ColorSelectedTextIdx], 0x3fb950))
	checkCell(t, scr, 4, 1, 'G', Palette[m.ColorSelectedTextIdx])
	checkCell(t, scr, 2, 2, '●', SetRGBFore(Palette[m.ColorTextIdx], 0xff7b72))
	checkCell(t, scr, 4, 2, 'R', Palette[m.ColorTextIdx])
	checkCell(t, scr, 2, 3, '●', Palette[m.ColorHighlightIdx])
}
