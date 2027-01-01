package app

import (
	"github.com/unxed/f4/internal/action"
	"github.com/unxed/f4/internal/cmdline"
	"github.com/unxed/f4/internal/editor"
	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/nativeui"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/settings"
	terminalpkg "github.com/unxed/f4/internal/terminal"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
	"runtime"
	"strings"
	"testing"
	"time"
)

func TestWorkspaceSemanticSwitchUsesExistingScreenModel(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()

	scr := vtui.NewScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)
	vtui.FrameManager.Push(vtui.NewWindow(0, 0, 20, 10, "One"))
	vtui.FrameManager.AddScreen(vtui.NewWindow(0, 0, 20, 10, "Two"))

	if len(vtui.FrameManager.Screens) != 2 {
		t.Fatalf("workspace count = %d, want 2", len(vtui.FrameManager.Screens))
	}
	if got := vtui.FrameManager.Screens[vtui.FrameManager.ActiveIdx].GetTitle(); got != "Two" {
		t.Fatalf("initial active workspace = %q, want Two", got)
	}

	if !HandleSemanticAction(map[string]any{
		"target": "workspace-tab-1",
		"action": "workspace.activate",
		"index":  0,
	}) {
		t.Fatal("workspace switch action was not handled")
	}
	if got := vtui.FrameManager.Screens[vtui.FrameManager.ActiveIdx].GetTitle(); got != "One" {
		t.Fatalf("active workspace after switch = %q, want One", got)
	}

	if HandleSemanticAction(map[string]any{
		"target": "workspace-tab-99",
		"action": "workspace.activate",
		"index":  99,
	}) {
		t.Fatal("out-of-range workspace switch was accepted")
	}
}

func TestToastDismissSemanticAction(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()

	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	vtui.ShowToast("PlugRing: 1 plugin update available!", time.Minute)
	deadline := time.After(time.Second)
	for vtui.FrameManager.GetActiveToast() == "" {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline:
			t.Fatal("toast was not shown")
		}
	}

	if !HandleSemanticAction(map[string]any{
		"action": "toast.dismiss",
		"target": "toast",
	}) {
		t.Fatal("toast dismiss action was not handled")
	}
	if got := vtui.FrameManager.GetActiveToast(); got != "" {
		t.Fatalf("toast remained visible after dismiss: %q", got)
	}
}

func TestMenuBarPointerSelectionRejectsStalePopup(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()

	scr := vtui.NewScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)
	vtui.FrameManager.Push(vtui.NewDesktop())

	menuBar := vtui.NewMenuBar([]string{"&Left", "&Right"})
	menuBar.SetPosition(0, 0, 79, 0)
	menuBar.Items[0].SubItems = []vtui.MenuItem{
		{Text: "First"},
		{Text: "Second"},
	}
	menuBar.Items[1].SubItems = []vtui.MenuItem{
		{Text: "Other first"},
		{Text: "Other second"},
	}
	vtui.FrameManager.MenuBar = menuBar
	menuBar.Active = true
	menuBar.ActivateSubMenu(0)

	frames := vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx)
	firstFrame := frames[len(frames)-1]
	firstMenu, _ := nativeui.FrameVMenu(firstFrame)
	if firstMenu == nil {
		t.Fatal("first menu-bar submenu was not materialized")
	}
	firstID := vtui.SemanticID(firstFrame)
	if !HandleSemanticAction(map[string]any{
		"action":    "menuBar.itemSelect",
		"target":    firstID,
		"menuIndex": 0,
		"index":     1,
	}) {
		t.Fatal("current popup hover was rejected")
	}
	if firstMenu.SelectPos != 1 {
		t.Fatalf("first submenu selection = %d, want 1", firstMenu.SelectPos)
	}

	menuBar.ActivateSubMenu(1)
	frames = vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx)
	secondFrame := frames[len(frames)-1]
	secondMenu, _ := nativeui.FrameVMenu(secondFrame)
	if secondMenu == nil {
		t.Fatal("second menu-bar submenu was not materialized")
	}
	if HandleSemanticAction(map[string]any{
		"action":    "menuBar.itemSelect",
		"target":    firstID,
		"menuIndex": 0,
		"index":     0,
	}) {
		t.Fatal("stale hover action unexpectedly changed the active submenu")
	}
	if menuBar.SelectPos != 1 || secondMenu.SelectPos != 0 {
		t.Fatalf("stale hover mutated active menu: bar=%d row=%d",
			menuBar.SelectPos, secondMenu.SelectPos)
	}
	if HandleSemanticAction(map[string]any{
		"action":    "menuBar.itemSelect",
		"target":    firstID,
		"menuIndex": 1,
		"index":     1,
	}) {
		t.Fatal("hover with a replaced popup id was accepted")
	}
}

func TestSemanticRenderedSurfacePreservesColorsAndCursor(t *testing.T) {
	foreground := uint32(0x12abef)
	background := uint32(0x230f41)
	attr := vtui.SetRGBBoth(vtui.ForegroundIntensity|vtui.CommonLvbUnderscore,
		foreground, background)
	rendered := semantic.SemanticRenderSurface(2, 3, 5, 4, func(scr *vtui.ScreenBuf) {
		scr.FillRect(2, 3, 5, 4, ' ', attr)
		scr.Write(2, 3, vtui.StringToCharInfo("test", attr))
		scr.SetCursorPos(4, 3)
		scr.SetCursorVisible(true)
		scr.SetCursorShape(vtui.CursorShapeBlock)
	})

	if len(rendered.Rows) != 2 || len(rendered.Rows[0]) != 1 {
		t.Fatalf("rendered rows = %#v", rendered.Rows)
	}
	run := rendered.Rows[0][0]
	if run.Foreground != "#12abef" || run.Background != "#230f41" {
		t.Fatalf("run colors = foreground %q background %q", run.Foreground, run.Background)
	}
	if !run.Bold || !run.Underline {
		t.Fatalf("run styles were lost: %#v", run)
	}
	if !rendered.CursorVisible || rendered.CursorX != 2 || rendered.CursorY != 0 || rendered.CursorShape != "block" {
		t.Fatalf("cursor = %#v", rendered)
	}
}

func TestSemanticAttrColorHonorsReverse(t *testing.T) {
	attr := vtui.SetRGBBoth(vtui.CommonLvbReverse, 0x102030, 0xa0b0c0)
	if got := semantic.SemanticAttrColor(attr, true); got != "#a0b0c0" {
		t.Fatalf("reversed foreground = %q", got)
	}
	if got := semantic.SemanticAttrColor(attr, false); got != "#102030" {
		t.Fatalf("reversed background = %q", got)
	}
}

func TestNativeMenuActivatesWithoutOpeningF9Bar(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()
	scr := vtui.NewScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)
	ev := editor.NewEditorView(piecetable.New([]byte("text\n")), nil, "native-menu.txt")
	defer ev.Close()
	ev.SetPosition(0, 1, 79, 23)
	ev.SetVisible(true)
	vtui.FrameManager.Push(ev)
	if !HandleSemanticAction(map[string]any{
		"action": "menuBar.itemActivate", "menuIndex": 0, "index": editorQuitMenuIndex(t, ev),
	}) {
		t.Fatal("native File > Exit was not handled without an F9 submenu")
	}
	for _, frame := range vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx) {
		if frame == ev {
			t.Fatal("editor remained open after native File > Exit")
		}
	}
}

func editorQuitMenuIndex(t *testing.T, ev *editor.EditorView) int {
	t.Helper()
	for index, item := range ev.GetMenuBar().Items[0].SubItems {
		if item.UserData == history.MenuHistoryItemKey("Editor.Quit") {
			return index
		}
	}
	t.Fatal("editor File menu is missing its Quit action")
	return -1
}

func TestPanelMenuIdentitiesReachBothPresentations(t *testing.T) {
	initFrameworkActionTestScreen(t)
	pf := &panel.PanelsFrame{ShowPanels: true}
	bar := vtui.NewMenuBar(nil)
	bar.Items = pf.BuildMenuItems()
	vtui.FrameManager.Push(&frameworkActionTestFrame{menu: bar})
	f9 := semantic.AppMapSlice(semantic.AppMap(vtui.FrameManager.ExportSemanticScene()["menuBar"])["items"])
	if len(f9) != len(bar.Items) || len(f9) < 2 {
		t.Fatalf("missing panel menu categories: %d", len(f9))
	}
	if !HandleSemanticAction(map[string]any{"action": "menuBar.popup"}) {
		t.Fatal("application menu did not open")
	}
	root := vtui.FrameManager.GetTopFrame().(*vtui.VMenu)
	for i, want := range map[int]string{0: "panel-left", len(f9) - 1: "panel-right"} {
		if f9[i]["id"] != want || root.Items[i].ID != want {
			t.Errorf("panel category %d: F9 id %v, application id %q, want %q", i, f9[i]["id"], root.Items[i].ID, want)
		}
	}
}

func TestAppIconMenuUsesVerticalCategoriesAndSharedCommands(t *testing.T) {
	initFrameworkActionTestScreen(t)
	bar := vtui.NewMenuBar([]string{"&Left", "&Files"})
	calls := 0
	bar.Items[0].SubItems = []vtui.MenuItem{{Text: "Details"}}
	bar.Items[1].SubItems = []vtui.MenuItem{
		{Text: "Unavailable", Disabled: true},
		{Separator: true},
		{Text: "&Inspect", Shortcut: "F3", Icon: "images", OnClick: func() { calls++ }},
	}
	vtui.FrameManager.Push(&frameworkActionTestFrame{menu: bar})
	toggle := map[string]any{"action": "menuBar.popup"}
	for _, open := range []string{"menu.openSubmenu", "menu.activate"} {
		if !HandleSemanticAction(toggle) || bar.Active {
			t.Fatal("app icon should open a popup without raising the F9 bar")
		}
		root, ok := vtui.FrameManager.GetTopFrame().(*vtui.VMenu)
		if !ok || root.SemanticPresentation != "applicationMenu" || len(root.Items) != len(bar.Items) {
			t.Fatal("missing application menu categories")
		}
		for i, item := range bar.Items {
			if root.Items[i].Text != item.Label || !root.HasSubmenu(i) {
				t.Fatalf("missing category %q", item.Label)
			}
		}
		if !HandleSemanticAction(map[string]any{"action": open, "target": vtui.SemanticID(root), "index": 1}) {
			t.Fatalf("%s did not open Files", open)
		}
		child, ok := vtui.FrameManager.GetTopFrame().(*vtui.VMenu)
		if !ok || child.ParentMenu() != root || child.ParentIndex() != 1 || len(child.Items) != 3 || bar.Active {
			t.Fatal("Files should open beside the second category")
		}
		if !child.Items[0].Disabled || !child.Items[1].Separator || child.Items[2].Shortcut != "F3" || child.Items[2].Icon != "images" {
			t.Fatal("submenu lost F9 command metadata")
		}
		if open == "menu.openSubmenu" {
			if !HandleSemanticAction(toggle) || !root.IsDone() || vtui.FrameManager.GetTopFrame() == child {
				t.Fatal("clicking the icon again should dismiss the whole cascade")
			}
			continue
		}
		if !HandleSemanticAction(map[string]any{"action": "menu.activate", "target": vtui.SemanticID(child), "index": 2}) ||
			calls != 1 || !root.IsDone() || !child.IsDone() || bar.Active {
			t.Fatal("the command should run once and dismiss both levels")
		}
	}
}

func TestAppIconMenuUsesEditorCommands(t *testing.T) {
	initFrameworkActionTestScreen(t)
	ev := editor.NewEditorView(piecetable.New([]byte("text\n")), nil, "icon-menu.txt")
	defer ev.Close()
	ev.SetPosition(0, 1, 79, 23)
	ev.SetVisible(true)
	vtui.FrameManager.Push(ev)
	quit := editorQuitMenuIndex(t, ev)
	if !HandleSemanticAction(map[string]any{"action": "menuBar.popup"}) {
		t.Fatal("editor application menu did not open")
	}
	activate := func(index int) bool {
		return HandleSemanticAction(map[string]any{
			"target": vtui.SemanticID(vtui.FrameManager.GetTopFrame()), "action": "menu.activate", "index": index,
		})
	}
	if !activate(0) || !activate(quit) || !ev.IsDone() || ev.GetMenuBar().Active {
		t.Fatal("application menu File > Exit did not close the editor")
	}
}

func TestPointerSubmenuSelectionAndSiblingSwitch(t *testing.T) {
	initFrameworkActionTestScreen(t)
	calls := 0
	root := vtui.NewVMenu("Categories")
	for _, label := range []string{"Files", "Commands"} {
		root.AddItem(vtui.MenuItem{Text: label, SubItems: []vtui.MenuItem{
			{Text: "Unavailable", Disabled: true}, {Separator: true},
			{Text: "First", OnClick: func() { calls++ }}, {Text: "Last"},
		}})
	}
	vtui.FrameManager.PushMenu(root)
	open := func(index int) *vtui.VMenu {
		t.Helper()
		if !HandleSemanticAction(map[string]any{
			"target": vtui.SemanticID(root), "action": "menu.openSubmenu", "index": index,
		}) {
			t.Fatal("pointer failed to open submenu")
		}
		child := vtui.FrameManager.GetTopFrame().(*vtui.VMenu)
		state, ok := nativeui.BuildAppMenuState(nil)
		menus := semantic.AppMapSlice(state["menus"])
		if !ok || len(menus) != 2 || menus[0]["selected"] != index || menus[1]["selected"] != -1 {
			t.Fatalf("only the parent should be selected after a pointer open: %#v", menus)
		}
		return child
	}
	key := func(menu *vtui.VMenu, vk uint16) {
		t.Helper()
		if !menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vk}) {
			t.Fatalf("unhandled key %d", vk)
		}
	}
	first := open(0)
	key(first, vtinput.VK_RETURN)
	if calls != 0 || first.IsDone() {
		t.Fatal("Enter invoked a command without a selection")
	}
	second := open(1)
	if !first.IsDone() || second.ParentMenu() != root || second.ParentIndex() != 1 {
		t.Fatal("direct sibling switch left the previous branch open")
	}
	second.ReplaceItems(second.Items)
	key(second, vtinput.VK_DOWN)
	if second.SelectPos != 2 {
		t.Fatalf("first Down after refresh selected %d, want first enabled item", second.SelectPos)
	}
	key(second, vtinput.VK_LEFT)
	key(root, vtinput.VK_RIGHT)
	keyboard := vtui.FrameManager.GetTopFrame().(*vtui.VMenu)
	if keyboard.ParentMenu() != root || keyboard.SelectPos != 2 {
		t.Fatal("keyboard-opened menu should select the first enabled item")
	}
	key(keyboard, vtinput.VK_RETURN)
	if calls != 1 {
		t.Fatalf("keyboard activation count = %d, want 1", calls)
	}
}

func TestEditorMenuBarSemanticClickOpensSubmenu(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()

	scr := vtui.NewScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)

	ev := editor.NewEditorView(piecetable.New([]byte("package main\n")), nil, "main.go")
	defer ev.Close()
	ev.SetPosition(0, 1, 79, 23)
	ev.SetVisible(true)
	vtui.FrameManager.Push(ev)

	if !HandleSemanticAction(map[string]any{
		"action": "menuBar.toggle",
		"index":  0,
	}) {
		t.Fatal("editor menu-bar click was not handled")
	}
	if !semantic.Bool(vtui.FrameManager.ExportSemanticScene()["menuBar"].(map[string]any)["active"]) || semantic.Int(vtui.FrameManager.ExportSemanticScene()["menuBar"].(map[string]any)["selected"]) != 0 {
		t.Fatalf("editor menu bar was not activated: active=%v selected=%d",
			semantic.Bool(vtui.FrameManager.ExportSemanticScene()["menuBar"].(map[string]any)["active"]), semantic.Int(vtui.FrameManager.ExportSemanticScene()["menuBar"].(map[string]any)["selected"]))
	}
	frames := vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx)
	if len(frames) < 2 {
		t.Fatalf("editor submenu was not pushed: %#v", frames)
	}
	if menu, _ := nativeui.FrameVMenu(frames[len(frames)-1]); menu == nil {
		t.Fatalf("top frame is not the editor submenu: %T", frames[len(frames)-1])
	}

	if !HandleSemanticAction(map[string]any{
		"action":    "menuBar.itemActivate",
		"menuIndex": 0,
		// Upstream Markdown preview actions also belong to File. Resolve
		// Quit by identity without assuming its registration position.
		"index": editorQuitMenuIndex(t, ev),
	}) {
		t.Fatal("editor Exit menu item was not activated")
	}
	frames = vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx)
	for _, frame := range frames {
		if frame == ev {
			t.Fatal("editor remained open after activating File > Exit")
		}
	}
}

func TestSettingsSemanticMenuActivationOwnsGoFocusAndScene(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()

	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(100, 42)
	vtui.FrameManager.Init(scr)
	vtui.FrameManager.Push(vtui.NewDesktop())

	// Keep this route free of a ConPTY: Settings does not need a live
	// filesystem or shell, but PanelsFrame's focus contract does require its
	// ordinary command-line and terminal view objects.
	pf := &panel.PanelsFrame{
		ActiveIdx: 1, WidePanel: -1, ShowPanels: true, ShowKeyBar: true,
		ShowLeftPanel: true, ShowRightPanel: true,
	}
	pf.MenuBar = vtui.NewMenuBar(nil)
	pf.MenuBar.SetOwner(pf)
	pf.MenuBar.Items = pf.BuildMenuItems()
	pf.CmdLine = cmdline.NewCommandLine(">")
	pf.KeyBar = vtui.NewKeyBar()
	pf.KeyBar.SetOwner(pf)
	pf.TermView = terminalpkg.NewTerminalView(100, 40)
	vtui.FrameManager.Push(pf)

	panelSettings, ok := GetAction("Settings.Open")
	if !ok {
		t.Fatal("Settings.Open action is not registered")
	}
	wantLabel := action.PlainLabel(panelSettings.DisplayLabel())
	menuIndex, itemIndex := -1, -1
	for topIndex, top := range pf.GetMenuBar().Items {
		for subIndex, sub := range top.SubItems {
			// Registry-generated menu items invoke actions through OnClick rather
			// than the legacy numeric Command field. Match the user-visible action
			// label so the test exercises the same generated menu as Qt.
			gotLabel := action.PlainLabel(strings.TrimSpace(strings.TrimPrefix(sub.Text, "√")))
			if gotLabel == wantLabel {
				menuIndex, itemIndex = topIndex, subIndex
				break
			}
		}
	}
	if menuIndex < 0 || itemIndex < 0 {
		t.Fatal("Options > Settings is absent from the panels menu")
	}
	if !HandleSemanticAction(map[string]any{
		"action": "menuBar.toggle", "index": menuIndex,
	}) {
		t.Fatal("Options menu was not opened through the semantic route")
	}
	if !HandleSemanticAction(map[string]any{
		"action": "menuBar.itemActivate", "menuIndex": menuIndex,
		"index": itemIndex,
	}) {
		t.Fatal("Settings was not activated through the semantic route")
	}

	dialog, ok := vtui.FrameManager.GetTopFrame().(*settings.Center)
	if !HandleSemanticAction(map[string]any{"target": "app", "action": "settings.open"}) {
		t.Fatal("native settings entry point was not handled")
	}
	if vtui.FrameManager.GetTopFrame() != dialog {
		t.Fatal("native settings entry point created a second dialog")
	}
	for _, category := range settings.Categories {
		if category.ID == "gui" {
			t.Fatal("Qt-only preferences leaked into the console catalog")
		}
	}
	if !ok || dialog.GetTitle() != i18n.Msg("SettingsCenter.Title") {
		t.Fatalf("Go top frame = %T %q, want Settings dialog",
			vtui.FrameManager.GetTopFrame(), vtui.FrameManager.GetTopFrame().GetTitle())
	}
	if !dialog.IsFocused() || pf.IsFocused() {
		t.Fatalf("Go focus stayed on panels: dialog=%v panels=%v",
			dialog.IsFocused(), pf.IsFocused())
	}
	focused := dialog.GetFocusedItem()
	if focused == nil || !focused.IsFocused() {
		t.Fatalf("Settings has no focused Go control: %T", focused)
	}
	if _, ok := focused.(*vtui.Edit); !ok {
		t.Fatalf("initial Settings focus = %T, want search edit", focused)
	}

	projected, supported := nativeui.BuildAppIncrementalScene(&vtui.SemanticContext{
		Width: 100, Height: 42, ActiveScreen: 0,
	})
	if !supported || projected == nil {
		t.Fatal("Settings is absent from the bounded Go scene")
	}
	dialogs := semantic.AppMapSlice(projected.Scene["dialogs"])
	if len(dialogs) != 1 || semantic.String(dialogs[0]["title"]) != i18n.Msg("SettingsCenter.Title") {
		t.Fatalf("projected dialogs = %#v", dialogs)
	}
	if !semantic.AppBool(dialogs[0]["settingsGlobal"]) {
		t.Fatal("the general Settings window does not allow frontend pages")
	}
	children := semantic.AppMapSlice(dialogs[0]["children"])
	if len(children) == 0 || !semantic.AppBool(children[0]["focused"]) {
		t.Fatalf("projected Settings focus = %#v", children)
	}
}

func TestCommandLineSemanticModelUsesRenderedRunsAndCursor(t *testing.T) {
	cl := cmdline.NewCommandLine(">")
	cl.SetPosition(0, 0, 19, 0)
	cl.InsertString("abc")

	model := cl.SemanticModel(nil)
	if len(model.Runs) == 0 {
		t.Fatal("command line did not export its rendered color runs")
	}
	if !model.CursorVisible {
		t.Fatal("focused command line did not export a visible cursor")
	}
	if len(model.CursorPrefixRuns) == 0 {
		t.Fatal("command line did not export the rendered prefix used to place its cursor")
	}
	if model.CursorX != 4 {
		t.Fatalf("command cursor x=%d, want prompt width 1 + text width 3", model.CursorX)
	}
	if model.InputX != 1 {
		t.Fatalf("command input x=%d, want prompt width 1", model.InputX)
	}
	if model.CursorPosition != 3 {
		t.Fatalf("command text cursor=%d, want UTF-16 position 3", model.CursorPosition)
	}

	cl.Edit.SetText("a😀b")
	model = cl.SemanticModel(nil)
	if model.CursorPosition != 4 {
		t.Fatalf("unicode command cursor=%d, want UTF-16 position 4", model.CursorPosition)
	}
	cl.ProcessKey(&vtinput.InputEvent{
		Type:           vtinput.KeyEventType,
		KeyDown:        true,
		VirtualKeyCode: vtinput.VK_LEFT,
	})
	model = cl.SemanticModel(nil)
	if model.CursorPosition != 3 {
		t.Fatalf("unicode cursor after Left=%d, want UTF-16 position 3", model.CursorPosition)
	}
}

func TestCommandCompletePreservesTextWithoutExplicitSelection(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	pf := &panel.PanelsFrame{CmdLine: cmdline.NewCommandLine(">")}
	pf.CmdLine.Edit.SetText("git st")
	if !pf.HandleSemanticAction(map[string]any{"action": "command.complete"}) {
		t.Fatal("command.complete was not handled")
	}
	if got := pf.CmdLine.Edit.GetText(); got != "git st" {
		t.Fatalf("untouched completion changed command to %q", got)
	}

	if !pf.HandleSemanticAction(map[string]any{
		"action": "command.complete",
		"text":   "git status",
	}) {
		t.Fatal("explicit command.complete was not handled")
	}
	if got := pf.CmdLine.Edit.GetText(); got != "git status" {
		t.Fatalf("explicit completion produced %q", got)
	}
}

func TestCommandSubmitWritesPTYAndRevealsTerminal(t *testing.T) {
	pf := paneltest.SetupMockPanelsFrame(t)
	defer pf.Close()
	pf.ResizeConsole(100, 30)
	pf.CmdLine.Edit.SetText("ls")
	pty, ok := pf.Pty.(*paneltest.MockPty)
	if !ok {
		t.Fatalf("test PTY has unexpected type %T", pf.Pty)
	}
	pty.Reset()

	if !pf.HandleSemanticAction(map[string]any{"action": "command.submit"}) {
		t.Fatal("command.submit was not handled")
	}
	if !strings.Contains(pty.String(), "ls") {
		t.Fatalf("command was not written to PTY: %q", pty.String())
	}
	if pf.ShowPanels {
		t.Fatal("command submission did not reveal the terminal")
	}
	if !pf.ReturnToPanels {
		t.Fatal("foreground command would not restore panels on completion")
	}
	if !pf.CmdLine.IsEmpty() {
		t.Fatalf("submitted command line was not cleared: %q", pf.CmdLine.Edit.GetText())
	}
	// ConPTY echoes the command; the managed POSIX shell publishes it at OSC C.
	if runtime.GOOS == "windows" {
		pf.Parser.Process([]byte("ls\r\n"))
	} else {
		pf.Parser.Process([]byte("\x1b]133;C\x07"))
	}
	terminal := pf.TermView.SemanticModel(nil)
	var rendered strings.Builder
	for _, row := range terminal.Rows {
		for _, run := range row.Runs {
			rendered.WriteString(run.Text)
		}
	}
	if !strings.Contains(rendered.String(), "ls") {
		t.Fatalf("submitted command was absent from terminal semantic rows: %q",
			rendered.String())
	}
}

func TestTerminalPointerUsesPTYCellsOutsideCommanderGrid(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	pf := paneltest.SetupMockPanelsFrame(t)
	t.Cleanup(pf.Close)
	vtui.FrameManager.Screen().AllocBuf(274, 56)
	vtui.FrameManager.Push(pf)
	pf.ResizeConsole(274, 56)
	pf.ShowPanels = false
	pf.TermView.SetAltScreen(true)
	pf.TermView.Resize(307, 57)
	pf.Parser.Process([]byte("\x1b[?1002;1006h"))
	pty := pf.Pty.(*paneltest.MockPty)
	pty.Reset()
	event := map[string]any{"action": "terminal.pointer", "target": vtui.SemanticID(pf.TermView),
		"column": 299, "row": 56, "button": 1, "mods": 0}
	for _, phase := range []string{"press", "move", "release", "wheel"} {
		event["phase"] = phase
		if phase == "wheel" {
			event["button"], event["direction"] = 0, -1
		}
		if !HandleSemanticAction(event) {
			t.Fatalf("rejected %s at the lower right of the PTY", phase)
		}
	}
	want := "\x1b[<0;300;57M\x1b[<32;300;57M\x1b[<0;300;57m\x1b[<65;300;57M"
	if got := pty.String(); got != want {
		t.Fatalf("PTY input = %q, want %q", got, want)
	}
	event["column"] = 307
	if HandleSemanticAction(event) {
		t.Fatal("pointer outside the terminal was forwarded")
	}
	event["column"], event["target"] = 299, "stale-terminal"
	if HandleSemanticAction(event) {
		t.Fatal("pointer for another terminal was forwarded")
	}
	event["target"] = vtui.SemanticID(pf.TermView)
	// A posted drag only writes input. The child's output drives the
	// next repaint, independently of the input-priority queue.
	event["phase"], event["button"], event["column"], event["row"] = "move", 1, 1, 0
	done := false
	vtui.FrameManager.PostPriorityTask(func() {
		handled := HandleSemanticAction(event)
		if !handled || !vtui.FrameManager.CurrentTaskDeclaredUnchanged() {
			t.Errorf("posted drag handled=%v unchanged=%v", handled, vtui.FrameManager.CurrentTaskDeclaredUnchanged())
		}
		done = true
	})
	deadline := time.Now().Add(time.Second)
	for !done && time.Now().Before(deadline) {
		vtui.FrameManager.Step(time.Millisecond)
	}
	if !done {
		t.Fatal("terminal drag did not run on the UI queue")
	}
	vtui.FrameManager.Push(vtui.NewWindow(0, 0, 30, 8, "overlay"))
	before := pty.String()
	if HandleSemanticAction(event) || pty.String() != before {
		t.Fatal("terminal received input after a dialog took focus")
	}
}

type synchronousCommandEchoPTY struct {
	mockPty
	parser *terminalpkg.AnsiParser
}

func (p *synchronousCommandEchoPTY) Write(data []byte) (int, error) {
	p.mockPty.Write(data)
	// Model the native race: the read goroutine may consume a fragmented shell
	// echo, OSC C, stdout and OSC D before Write returns to PanelsFrame.
	middle := len(data) / 2
	p.parser.Process(data[:middle])
	p.parser.Process(data[middle:])
	p.parser.Process([]byte("\r\n\x1b]133;C\x07F4_OUTPUT_OK\r\n\x1b]133;D\x07"))
	return len(data), nil
}

func TestCommandSubmitPreparesCleanOutputBeforeSynchronousPTYEcho(t *testing.T) {
	path := t.TempDir()
	left := &panel.FileSystemPanel{Vfs: vfs.NewOSVFS(path)}
	right := &panel.FileSystemPanel{Vfs: vfs.NewOSVFS(path)}
	terminal := terminalpkg.NewTerminalView(100, 24)
	pty := &synchronousCommandEchoPTY{}
	parser := terminalpkg.NewAnsiParser(terminal, pty)
	pty.parser = parser
	pf := &panel.PanelsFrame{
		Panels:         [2]panel.Panel{left, right},
		ActiveIdx:      1,
		ShowPanels:     true,
		ShowLeftPanel:  true,
		ShowRightPanel: true,
		CmdLine:        cmdline.NewCommandLine(">"),
		TermView:       terminal,
		Parser:         parser,
		Pty:            pty,
	}
	pf.CmdLine.Edit.SetText("echo F4_USER_COMMAND")

	if !pf.HandleSemanticAction(map[string]any{"action": "command.submit"}) {
		t.Fatal("command.submit was not handled")
	}

	got := string(terminal.GetAllLogBytes())
	if !strings.Contains(got, "echo F4_USER_COMMAND") || !strings.Contains(got, "F4_OUTPUT_OK") {
		t.Fatalf("clean command/output missing after synchronous PTY echo: %q", got)
	}
	for _, technical := range []string{"set +H", "FARVTRESULT", `printf "\033]133`} {
		if strings.Contains(got, technical) {
			t.Fatalf("technical wrapper leaked through pre-Write race (%q): %q", technical, got)
		}
	}
	if terminal.Muted {
		t.Fatalf("managed command did not settle: muted=%v", terminal.Muted)
	}
}

func TestGlobalCommandSubmitBypassesAutocompleteOverlay(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	defer func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	}()
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	pf := paneltest.SetupMockPanelsFrame(t)
	defer pf.Close()
	pf.ResizeConsole(100, 30)
	pf.CmdLine.Edit.SetText("ls")
	pty := pf.Pty.(*paneltest.MockPty)
	pty.Reset()
	vtui.FrameManager.Push(pf)
	autocomplete := vtui.NewAutoCompleteMenu(pf.CmdLine.Edit)
	vtui.FrameManager.Push(autocomplete)

	if !HandleSemanticAction(map[string]any{
		"target": vtui.SemanticID(pf),
		"action": "command.submit",
	}) {
		t.Fatal("global command.submit was not handled")
	}
	if got := pty.String(); !strings.Contains(got, "ls") {
		t.Fatalf("autocomplete overlay intercepted command submission: %q", got)
	}
	if pf.ShowPanels {
		t.Fatal("submitted command did not reveal terminal")
	}
}

func TestCommandSubmitWithoutPTYKeepsCommandAndPanels(t *testing.T) {
	pf := paneltest.SetupMockPanelsFrame(t)
	pf.PtyMutex.Lock()
	oldPTY := pf.Pty
	pf.Pty = nil
	pf.PtyMutex.Unlock()
	defer func() {
		_ = oldPTY.Close()
		pf.Close()
	}()
	pf.CmdLine.Edit.SetText("ls")

	if !pf.HandleSemanticAction(map[string]any{"action": "command.submit"}) {
		t.Fatal("command.submit without PTY was not consumed")
	}
	if !pf.ShowPanels {
		t.Fatal("missing PTY hid the panels")
	}
	if got := pf.CmdLine.Edit.GetText(); got != "ls" {
		t.Fatalf("missing PTY discarded command %q", got)
	}
}

func TestSemanticMenuHoverNotifiesOwner(t *testing.T) {
	oldFM := vtui.FrameManager
	vtui.FrameManager = vtui.NewFrameManager()
	t.Cleanup(func() {
		vtui.FrameManager.Shutdown()
		vtui.FrameManager = oldFM
	})
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(100, 40)
	vtui.FrameManager.Init(scr)
	menu := vtui.NewVMenu("Choices")
	menu.AddItem(vtui.MenuItem{Text: "First"})
	menu.AddItem(vtui.MenuItem{Text: "Second"})
	vtui.FrameManager.Push(menu)
	calls, explained := 0, -1
	menu.OnSelect = func(index int) { calls++; explained = index }
	action := map[string]any{"target": vtui.SemanticID(menu), "action": "menu.select", "index": 1}
	if !HandleSemanticAction(action) || explained != 1 || calls != 1 {
		t.Fatalf("hover did not notify menu owner: explained=%d calls=%d", explained, calls)
	}
	if !HandleSemanticAction(action) || calls != 1 {
		t.Fatal("unchanged hover repeated owner callback")
	}
}

func TestCommandPreviewKeepsAutocompleteAndDoesNotExecute(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := paneltest.SetupMockPanelsFrame(t)
	defer pf.Close()
	pf.CmdLine.Edit.SetText("git st")
	pf.CmdLine.Edit.History = []string{"git status"}
	vtui.FrameManager.Push(pf)
	menu := vtui.NewAutoCompleteMenu(pf.CmdLine.Edit)
	vtui.FrameManager.Push(menu)
	pty := pf.Pty.(*paneltest.MockPty)
	pty.Reset()
	for _, text := range []string{"git status", "git st"} {
		if !HandleSemanticAction(map[string]any{"target": vtui.SemanticID(pf), "action": "command.preview", "text": text}) {
			t.Fatal("preview not handled")
		}
		if pf.CmdLine.Edit.GetText() != text || menu.Query() != "git st" || menu.IsDone() {
			t.Fatal("preview lost prompt or menu")
		}
	}
	if pty.String() != "" {
		t.Fatal("preview executed a command")
	}
}
