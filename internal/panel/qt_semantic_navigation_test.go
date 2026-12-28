package panel

import (
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestPanelToolbarNavigation(t *testing.T) {
	root := t.TempDir()
	child := filepath.Join(root, "child")
	if err := os.Mkdir(child, 0700); err != nil {
		t.Fatal(err)
	}
	left := NewFileSystemPanel(0, 0, 40, 12, vfs.NewOSVFS(child))
	right := NewFileSystemPanel(40, 0, 40, 12, vfs.NewOSVFS(root))
	pf := &PanelsFrame{Panels: [2]Panel{left, right}, ActiveIdx: 1, FolderHistoryPos: [2]int{-1, -1}}
	prev := vtui.GlobalHistoryProvider
	hp := history.NewProviderAtPath(filepath.Join(root, "history.json"))
	vtui.GlobalHistoryProvider = hp
	t.Cleanup(func() { vtui.GlobalHistoryProvider = prev; hp.Flush() })
	check := func(side int, back, forward, up bool) {
		t.Helper()
		model := extui.PanelModel{Side: side}
		pf.setPanelNavigation(&model, pf.Panels[side].(*FileSystemPanel))
		m := model.ToMap()
		if m["canGoBack"] != back || m["canGoForward"] != forward || m["canGoUp"] != up {
			t.Fatalf("panel %d back/forward/up = %v/%v/%v", side, model.CanGoBack, model.CanGoForward, model.CanGoUp)
		}
	}
	check(0, false, false, true)
	hp.SaveHistory("folders", []string{child, root})
	check(0, true, false, true)
	check(1, false, true, true)
	for _, step := range []struct{ command, path string }{{"panel.historyBack", root}, {"panel.historyForward", child}, {"panel.goUp", root}} {
		if !pf.HandleSemanticAction(map[string]any{"action": step.command, "side": 0}) {
			t.Fatal(step.command)
		}
		waitForLoad(t, left)
		if left.Vfs.GetPath() != step.path || right.Vfs.GetPath() != root || pf.ActiveIdx != 0 {
			t.Fatalf("%s: paths %s %s, active %d", step.command, left.Vfs.GetPath(), right.Vfs.GetPath(), pf.ActiveIdx)
		}
		if step.command == "panel.historyBack" {
			check(0, false, true, true)
		}
	}
	right.Vfs = vfs.NewOSVFS(filepath.VolumeName(root) + string(os.PathSeparator))
	hp.SaveHistory("folders", nil)
	check(1, false, false, false)
}

func TestPanelToolbarBackAfterUpReturnsToSource(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	root := t.TempDir()
	parent := filepath.Join(root, "parent")
	child := filepath.Join(parent, "child")
	if err := os.MkdirAll(child, 0o700); err != nil {
		t.Fatal(err)
	}
	// A restored tab can start in a folder missing from the shared history.
	prev := vtui.GlobalHistoryProvider
	vtui.GlobalHistoryProvider = stubHistoryProvider{"folders": {root, parent}}
	t.Cleanup(func() { vtui.GlobalHistoryProvider = prev })
	left := NewFileSystemPanel(0, 0, 40, 12, vfs.NewOSVFS(child))
	right := NewFileSystemPanel(40, 0, 40, 12, vfs.NewOSVFS(parent))
	pf := &PanelsFrame{Panels: [2]Panel{left, right}, LastW: 80, LastH: 25}
	waitForLoad(t, left)
	waitForLoad(t, right)
	move := func(side int, command, want string) {
		t.Helper()
		if !pf.HandleSemanticAction(map[string]any{"action": command, "side": side}) {
			t.Fatalf("panel %d rejected %s", side, command)
		}
		fp := pf.Panels[side].(*FileSystemPanel)
		waitForLoad(t, fp)
		if got := fp.Vfs.GetPath(); got != want {
			t.Fatalf("panel %d %s opened %q, want %q", side, command, got, want)
		}
	}
	move(0, "panel.goUp", parent)
	move(0, "panel.historyBack", child)
	move(0, "panel.historyForward", parent)
	move(1, "panel.goUp", root)
	move(0, "panel.historyBack", child)
	move(1, "panel.historyBack", parent)

	// Revisit the parent, then enter the child again. Both occurrences
	// of the child must remain reachable even though the MRU is unique.
	move(0, "panel.goUp", parent)
	if !pf.NavigateToPath(left, child) {
		t.Fatal("could not revisit child")
	}
	waitForLoad(t, left)
	move(0, "panel.historyBack", parent)
	move(0, "panel.historyBack", child)
	move(0, "panel.historyForward", parent)
	move(0, "panel.goUp", root)
	model := extui.PanelModel{Side: 0}
	pf.setPanelNavigation(&model, left)
	if !model.CanGoBack || model.CanGoForward {
		t.Fatalf("after branching: back=%v forward=%v", model.CanGoBack, model.CanGoForward)
	}
	move(0, "panel.historyBack", parent)
	move(0, "panel.historyBack", child)
}

func TestPanelToolbarHistoryStartsAtRestoredFolder(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	root := t.TempDir()
	child := filepath.Join(root, "parent", "child")
	if err := os.MkdirAll(child, 0o700); err != nil {
		t.Fatal(err)
	}
	prev := vtui.GlobalHistoryProvider
	hp := history.NewProviderAtPath(filepath.Join(root, "history.json"))
	vtui.GlobalHistoryProvider = hp
	t.Cleanup(func() {
		vtui.GlobalHistoryProvider = prev
		if err := hp.Close(); err != nil {
			t.Error(err)
		}
	})
	left := NewFileSystemPanel(0, 0, 40, 12, vfs.NewOSVFS(root))
	right := NewFileSystemPanel(40, 0, 40, 12, vfs.NewOSVFS(root))
	pf := &PanelsFrame{Panels: [2]Panel{left, right}}
	waitForLoad(t, left)
	waitForLoad(t, right)
	navigatePanelTo(pf, left, child)
	waitForLoad(t, left)
	check := func(side int, back, forward bool) {
		t.Helper()
		model := extui.PanelModel{Side: side}
		pf.setPanelNavigation(&model, pf.Panels[side].(*FileSystemPanel))
		if model.CanGoBack != back || model.CanGoForward != forward {
			t.Fatalf("panel %d back/forward = %v/%v", side, model.CanGoBack, model.CanGoForward)
		}
	}
	check(0, false, false)
	if !pf.GoToParent(left) {
		t.Fatal("could not navigate up")
	}
	waitForLoad(t, left)
	check(0, true, false)
	check(1, false, false)
	hp.SetHistoryEnabled("folders", false)
	check(0, false, false)
	if pf.MoveFolderHistory(left, -1) {
		t.Fatal("disabled folder history accepted Back")
	}
	hp.SetHistoryEnabled("folders", true)
	if !pf.MoveFolderHistory(left, -1) {
		t.Fatal("could not return to the restored folder")
	}
	waitForLoad(t, left)
	check(0, false, true)
	if got := left.Vfs.GetPath(); got != child {
		t.Fatalf("Back opened %q, want %q", got, child)
	}
}

func TestPanelNavigationMenus(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	root := t.TempDir()
	parent := filepath.Join(root, "a&b")
	child := filepath.Join(parent, "child")
	if err := os.MkdirAll(child, 0700); err != nil {
		t.Fatal(err)
	}
	prev := vtui.GlobalHistoryProvider
	t.Cleanup(func() { vtui.GlobalHistoryProvider = prev })
	folders := []string{child, parent, root}
	vtui.GlobalHistoryProvider = stubHistoryProvider{"folders": folders}
	left := NewFileSystemPanel(0, 0, 40, 12, vfs.NewOSVFS(root))
	right := NewFileSystemPanel(40, 0, 40, 12, vfs.NewOSVFS(child))
	pf := &PanelsFrame{Panels: [2]Panel{left, right}, LastW: 100, LastH: 30}
	open := func(command string, want ...string) *vtui.VMenu {
		t.Helper()
		if !pf.HandleSemanticAction(map[string]any{"action": "panel.navigationMenu", "command": command, "side": 1, "x": 55, "y": 4}) {
			t.Fatal(command)
		}
		menu, ok := vtui.FrameManager.GetTopFrame().(*vtui.VMenu)
		if !ok || len(menu.Items) < len(want) {
			t.Fatalf("missing menu rows for %s", command)
		}
		for i, path := range want {
			text, _, _ := vtui.ParseAmpersandString(menu.Items[i].Text)
			if text != path {
				t.Fatalf("%s item %d: %s, want %s", command, i, text, path)
			}
		}
		return menu
	}
	back := open("panel.historyBack", parent, root)
	if len(back.Items) != 2 || pf.ActiveIdx != 0 {
		t.Fatal("opening history changed focus or included current path")
	}
	back.OnAction(1)
	waitForLoad(t, right)
	if right.Vfs.GetPath() != root || pf.FolderHistoryPos[1] != 2 {
		t.Fatal("back target")
	}
	forward := open("panel.historyForward", parent, child)
	forward.OnAction(1)
	waitForLoad(t, right)
	if right.Vfs.GetPath() != child || pf.FolderHistoryPos[1] != 0 {
		t.Fatal("forward target")
	}
	up := open("panel.goUp", parent, root)
	up.OnAction(1)
	waitForLoad(t, right)
	if right.Vfs.GetPath() != root || left.Vfs.GetPath() != root || pf.ActiveIdx != 1 {
		t.Fatal("wrong parent navigation")
	}
	back = open("panel.historyBack", child, parent, root)
	back.OnAction(2)
	waitForLoad(t, right)
	forward = open("panel.historyForward", parent, child, root)
	forward.OnAction(0)
	waitForLoad(t, right)
	if right.Vfs.GetPath() != parent {
		t.Fatal("forward menu lost the earlier visit to the same folder")
	}
}

type navigationRoot struct {
	vfs.VFS
	parent vfs.VFS
}

func (n navigationRoot) IsAtRoot() bool     { return true }
func (n navigationRoot) ParentVFS() vfs.VFS { return n.parent }

func TestPanelAncestorsContinueThroughMountRoot(t *testing.T) {
	root := t.TempDir()
	parent := filepath.Join(root, "nested")
	mount := navigationRoot{vfs.NewOSVFS(filepath.Join(parent, "files.zip")), vfs.NewOSVFS(parent)}
	paths := panelAncestorPaths(mount)
	if len(paths) < 2 || paths[0] != parent || paths[1] != root {
		t.Fatalf("ancestor paths: %v", paths)
	}
}
