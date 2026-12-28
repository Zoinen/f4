package panel

import (
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/editor"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestUserMenuFrameAndStateRenderingContracts(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	theme.SetDefaultF4Palette()

	pf := &PanelsFrame{LastW: 80, LastH: 25}
	state := &userMenuState{
		Pf:        pf,
		rootTitle: "Root",
		rootItems: []UserMenuItem{{Label: "&Tools", Submenu: []UserMenuItem{{Label: "&Build"}}}},
		path:      []int{0},
	}
	if got := state.currentTitle(); got != "Root -> Tools" {
		t.Fatalf("currentTitle() = %q", got)
	}
	if got := state.currentItems(); len(got) != 1 || got[0].Label != "&Build" {
		t.Fatalf("currentItems() = %#v", got)
	}
	state.path = []int{9}
	if got := state.currentItems(); got != nil {
		t.Fatalf("invalid currentItems() = %#v, want nil", got)
	}
	if got := state.currentTitle(); got != "Root" {
		t.Fatalf("invalid currentTitle() = %q", got)
	}

	state.path = nil
	state.replaceCurrentItems([]UserMenuItem{{Label: "new root"}})
	if got := state.rootItems[0].Label; got != "new root" {
		t.Fatalf("replaceCurrentItems() = %q", got)
	}

	state.pushLevel([]UserMenuItem{{Label: "Build", HotKey: "F6"}}, "Commands", 0)
	frame := vtui.FrameManager.GetTopFrame().(*UserMenuFrame)
	labels := map[string]string{}
	for _, a := range frame.PopupKeys() {
		labels[a.Key] = a.Label
	}
	if labels["F6"] != "Build" || labels["F4"] == "" || labels["F8"] != "" {
		t.Fatalf("user menu shortcuts: %v", labels)
	}

}

func TestUserMenuModesAndPersistence(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	dir := t.TempDir()
	fsp := &FileSystemPanel{Vfs: vfs.NewOSVFS(dir)}
	pf := &PanelsFrame{ActiveIdx: 0, Panels: [2]Panel{fsp, nil}, LastW: 80, LastH: 25}

	if got := defaultSavePath(pf, MenuModeLocal); got != filepath.Join(dir, FarMenuFileName) {
		t.Fatalf("local defaultSavePath() = %q", got)
	}
	if got := defaultSavePath(pf, MenuModeMain); !strings.HasSuffix(got, filepath.Join("f4", "settings", "user_menu.ini")) {
		t.Fatalf("main defaultSavePath() = %q", got)
	}
	if got := defaultSavePath(pf, MenuMode(99)); got != "" {
		t.Fatalf("unknown defaultSavePath() = %q", got)
	}

	items := []UserMenuItem{{HotKey: "x", Label: "Run", Commands: []string{"echo x"}}}
	localPath := filepath.Join(dir, FarMenuFileName)
	if err := SaveRootForMode(MenuModeLocal, localPath, items); err != nil {
		t.Fatal(err)
	}
	loaded := loadRootForMode(MenuModeLocal, localPath)
	if len(loaded) != 1 || loaded[0].Label != "Run" {
		t.Fatalf("loadRootForMode(local) = %#v", loaded)
	}
	if got := loadRootForMode(MenuModeLocal, filepath.Join(dir, "missing")); got != nil {
		t.Fatalf("missing loadRootForMode() = %#v", got)
	}

	got, title, source, ok := LoadMenuForMode(pf, MenuModeLocal)
	if !ok || len(got) != 1 || title == "" || source != localPath {
		t.Fatalf("LoadMenuForMode(local) = %#v, %q, %q, %v", got, title, source, ok)
	}
	missingPF := &PanelsFrame{ActiveIdx: 0}
	if _, _, _, ok := LoadMenuForMode(missingPF, MenuModeLocal); ok {
		t.Fatal("LoadMenuForMode(nil panel) unexpectedly succeeded")
	}

	state := &userMenuState{mode: MenuModeLocal, SourcePath: localPath, rootItems: items}
	if !state.saveRoot() {
		t.Fatal("saveRoot() failed")
	}
	if (&userMenuState{}).saveRoot() {
		t.Fatal("empty saveRoot() succeeded")
	}

	resolved, _, mode, resolvedPath := resolveMenuStart(pf, MenuModeLocal)
	if mode != MenuModeLocal || resolvedPath != localPath || len(resolved) != 1 {
		t.Fatalf("resolveMenuStart() = %#v, mode %d, path %q", resolved, mode, resolvedPath)
	}
}

func TestUserMenuPushLevelAndKeyboardNavigation(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	theme.SetDefaultF4Palette()

	state := &userMenuState{
		Pf:        &PanelsFrame{LastW: 80, LastH: 25},
		rootTitle: "Root",
		rootItems: []UserMenuItem{
			{HotKey: "F3", Label: "Build", Commands: []string{"echo build"}},
			{HotKey: "s", Label: "&Sub", Submenu: []UserMenuItem{{HotKey: "F4", Label: "Child"}}},
			{HotKey: "--"},
		},
	}
	state.openCurrent(0)
	top, ok := vtui.FrameManager.GetTopFrame().(*UserMenuFrame)
	if !ok || len(top.Items) != 3 {
		t.Fatalf("top menu = %T, items=%d", vtui.FrameManager.GetTopFrame(), func() int {
			if top == nil {
				return 0
			}
			return len(top.Items)
		}())
	}
	if top.Items[0].Text != "F3    Build" || top.Items[1].Shortcut != submenuMarker || !top.Items[2].Separator {
		t.Fatalf("menu items = %#v", top.Items)
	}
	if itemIndexAtUI(top.VMenu, -1) != -1 || itemIndexAtUI(top.VMenu, 99) != -1 {
		t.Fatal("itemIndexAtUI accepted an invalid position")
	}

	top.SetSelectPos(1)
	// UserMenuFrame embeds VMenu; invoke the wrapper's handler directly so
	// this assertion exercises the user-menu contract rather than vtui's
	// frame-identity routing for embedded menus.
	menu := top.VMenu
	if !menu.OnKeyDown(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RIGHT}) {
		t.Fatal("Right did not enter submenu")
	}
	child := waitForUserMenuTitle(t, " Root -> Sub ")
	if !child.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_ESCAPE}) {
		t.Fatal("Escape did not return from submenu")
	}
	waitForUserMenuTitle(t, " Root ")
}

func TestUserMenuEditSourcePublishesFirstEditorWindow(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(80, 25)
	vtui.FrameManager.Init(screen)
	presentation := config.App.GuiPresentation
	t.Cleanup(func() { config.App.GuiPresentation = presentation })
	config.App.GuiPresentation = config.GuiPresentationGUI
	t.Cleanup(semantic.BeginNativeDocumentViewport(true))
	// Qt has already measured the workspace. Opening another tab does not
	// send a second viewport report when the window size stays the same.
	semantic.HandleStandaloneDocumentViewport(map[string]any{
		"action": "document.viewport", "scope": "standalone",
		"columns": 93, "rows": 17, "geometryRevision": 1,
	})

	state := &userMenuState{
		Pf:         &PanelsFrame{LastW: 80, LastH: 25},
		mode:       MenuModeMain,
		SourcePath: filepath.Join(t.TempDir(), "user_menu.ini"),
		rootTitle:  "Main menu",
		rootItems:  []UserMenuItem{{HotKey: "b", Label: "Build", Commands: []string{"echo hello"}}},
	}
	if err := SaveMainMenu(state.SourcePath, state.rootItems); err != nil {
		t.Fatal(err)
	}
	state.openCurrent(0)
	menu := vtui.FrameManager.GetTopFrame().(*UserMenuFrame)
	if !menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_F4, ControlKeyState: vtinput.LeftCtrlPressed}) {
		t.Fatal("user menu did not handle Ctrl+F4")
	}
	testutil.DrainUITasks()
	ev, ok := vtui.FrameManager.GetTopFrame().(*editor.EditorView)
	if !ok {
		t.Fatalf("Ctrl+F4 opened %T", vtui.FrameManager.GetTopFrame())
	}
	defer ev.Close()
	node := ev.SemanticNode(nil)
	rows := semantic.AppMapSlice(node["windowRows"])
	if semantic.Bool(node["layoutPending"]) || len(rows) < 2 || semantic.Int(node["viewportColumns"]) != 93 ||
		semantic.Int(node["viewportRows"]) != 17 {
		t.Fatalf("first editor window: pending=%v viewport=%vx%v rows=%d",
			node["layoutPending"], node["viewportColumns"], node["viewportRows"], len(rows))
	}
	for i, want := range []string{"Build", "echo hello"} {
		line := semantic.String(rows[i]["text"])
		for _, run := range semantic.AppMapSlice(rows[i]["runs"]) {
			line += semantic.String(run["text"])
		}
		if !strings.Contains(line, want) {
			t.Fatalf("editor row %d = %q, want %q", i, line, want)
		}
	}
}

func waitForUserMenuTitle(t *testing.T, want string) *UserMenuFrame {
	t.Helper()
	deadline := time.NewTimer(2 * time.Second)
	defer deadline.Stop()
	for {
		if frame, ok := vtui.FrameManager.GetTopFrame().(*UserMenuFrame); ok && frame.GetTitle() == want {
			return frame
		}
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline.C:
			t.Fatalf("timed out waiting for user-menu title %q; top frame is %T", want, vtui.FrameManager.GetTopFrame())
			return nil
		}
	}
}
