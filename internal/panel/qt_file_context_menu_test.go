package panel

import (
	"context"
	"path/filepath"
	"slices"
	"testing"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/vtui"
)

func qtHoldFixture(t *testing.T, marked, other, toggled, single bool) (*PanelsFrame, *FileSystemPanel, map[string]any, <-chan filemenu.Request) {
	t.Helper()
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := NewPanelsFrame()
	t.Cleanup(pf.Close)
	pf.ResizeConsole(80, 25)
	vtui.FrameManager.Push(pf)
	_, fp := menuTestPanels(t)
	pf.Panels[pf.ActiveIdx] = fp
	oldRunner, oldMenu, oldOwner, oldUI := FileMenuRunner, activeFileMenu, activeFileMenuOwner, config.App.FileContextMenuUI
	t.Cleanup(func() {
		FileMenuRunner, activeFileMenu, activeFileMenuOwner, config.App.FileContextMenuUI = oldRunner, oldMenu, oldOwner, oldUI
	})
	config.App.FileContextMenuUI = "f4"
	activeFileMenu = nil
	requests := make(chan filemenu.Request, 2)
	FileMenuRunner = func(_ context.Context, r filemenu.Request) filemenu.Result {
		requests <- r
		return filemenu.Result{Outcome: filemenu.Unavailable}
	}

	fp.SetItemSelected(1, marked)
	fp.SetItemSelected(2, other)
	if toggled {
		fp.ToggleSelection(1)
	}
	fp.updateSemanticRevisions()
	source, _ := fp.semanticSourceInfo()
	id, _ := fp.semanticEntryMetadata(fp.Entries[1], source)
	action := map[string]any{
		"action": "panel.fileContextMenu", "side": pf.ActiveIdx,
		"panelId": vtui.SemanticID(fp), "path": fp.Vfs.GetPath(),
		"entryId": id, "index": 1, "catalogRevision": fp.catalogRevision,
		"selectionRevision": fp.selectionRevision, "sceneX": 325, "sceneY": 171,
		"selectedBeforePress": marked, "singleItem": single,
	}
	return pf, fp, action, requests
}

func TestQtFileMenuHold(t *testing.T) {
	pf, fp, action, requests := qtHoldFixture(t, true, true, true, false)
	source, _ := fp.semanticSourceInfo()
	parent, _ := fp.semanticEntryMetadata(fp.Entries[0], source)
	id := action["entryId"]
	for field, bad := range map[string]any{
		"side": nil, "sceneX": nil, "entryId": "missing", "panelId": "replaced", "path": "elsewhere",
		"catalogRevision": fp.catalogRevision + 1, "selectionRevision": fp.selectionRevision + 1,
		"selectedBeforePress": nil, "singleItem": "false",
	} {
		t.Run(field, func(t *testing.T) {
			original := action[field]
			action[field] = bad
			defer func() { action[field] = original }()
			if pf.HandleSemanticAction(action) || activeFileMenu != nil || fp.Entries[1].Selected {
				t.Fatal("stale request opened menu or changed selection")
			}
		})
	}
	fp.CursorIdx = 0
	action["entryId"], action["index"] = parent, 0
	if pf.HandleSemanticAction(action) {
		t.Fatal("opened on parent")
	}
	action["entryId"], action["index"] = id, 1
	if pf.HandleSemanticAction(action) {
		t.Fatal("opened after cursor moved")
	}
	fp.CursorIdx = 1
	if !pf.HandleSemanticAction(action) || activeFileMenu == nil {
		t.Fatal("valid hold ignored")
	}
	if !fp.Entries[1].Selected || !fp.Entries[2].Selected {
		t.Fatal("hold did not restore both marks before opening")
	}
	menu := activeFileMenu
	defer menu.Close()
	if pending, _ := menu.SemanticMenuControl(); pending != nil {
		t.Fatal("empty pending popup")
	}
	if pf.HandleSemanticAction(action) {
		t.Fatal("duplicate hold accepted through popup")
	}
	runInfoPanelUITasksUntil(t, func() bool { return !menu.pending || menu.IsDone() })
	if visible, _ := menu.SemanticMenuControl(); visible == nil || len(visible.Items) == 0 {
		t.Fatal("missing popup")
	}
	if x, y, ok := menu.SemanticMenuAnchor(); !ok || x != 325 || y != 171 {
		t.Fatalf("wrong anchor: %d %d %v", x, y, ok)
	}
	select {
	case request := <-requests:
		for _, e := range fp.Entries[1:] {
			if !slices.Contains(request.Paths, filepath.Join(fp.Vfs.GetPath(), e.Name)) {
				t.Fatalf("wrong targets %v", request.Paths)
			}
		}
	default:
		t.Fatal("no desktop menu lookup")
	}
}

func TestQtFileMenuHoldTargets(t *testing.T) {
	for _, tc := range []struct {
		name                           string
		marked, other, toggled, single bool
	}{
		{"no marks", false, false, true, true},
		{"unmarked beside marks", false, true, true, true},
		{"marked group", true, true, true, false},
		{"only mark", true, false, true, false},
		{"modified marked row", true, true, true, true},
		{"press without toggle", false, true, false, true},
	} {
		t.Run(tc.name, func(t *testing.T) {
			pf, fp, action, requests := qtHoldFixture(t, tc.marked, tc.other, tc.toggled, tc.single)
			checkMarks := func() {
				t.Helper()
				if fp.Entries[1].Selected != tc.marked || fp.Entries[2].Selected != tc.other {
					t.Fatalf("changed visible marks: %v", fp.GetMarkedNames())
				}
			}
			if !pf.HandleSemanticAction(action) || activeFileMenu == nil {
				t.Fatal("hold ignored")
			}
			menu := activeFileMenu
			defer menu.Close()
			checkMarks()
			visible := fp.GetSelectedNames()
			marks := fp.GetMarkedNames()
			runInfoPanelUITasksUntil(t, func() bool { return !menu.pending || menu.IsDone() })
			checkMarks()
			want := []string{fp.Entries[1].Name}
			if !tc.single && tc.other {
				want = append(want, fp.Entries[2].Name)
			}
			var paths []string
			for _, name := range want {
				paths = append(paths, filepath.Join(fp.Vfs.GetPath(), name))
			}
			if len(requests) == 0 {
				t.Fatal("missing desktop menu lookup")
			}
			for len(requests) > 0 {
				if got := (<-requests).Paths; !slices.Equal(got, paths) {
					t.Fatalf("desktop menu targeted %v, want %v", got, paths)
				}
			}
			old := ContextMenuCommand
			t.Cleanup(func() { ContextMenuCommand = old })
			var targets []string
			ContextMenuCommand = func(owner *PanelsFrame, id string) {
				targets = owner.GetSelectedNames()
				if got := owner.GetMarkedNames(); !slices.Equal(got, want) {
					t.Errorf("plugin marked-name lookup targeted %v, want %v", got, want)
				}
				checkMarks()
			}
			for _, item := range menu.Items {
				if item.Text == fileMenuLabel("copy", "Copy…") {
					item.OnClick()
					break
				}
			}
			runInfoPanelUITasksUntil(t, func() bool { return targets != nil })
			if !slices.Equal(targets, want) {
				t.Fatalf("F4 copy targeted %v, want %v", targets, want)
			}
			checkMarks()
			if got := fp.GetSelectedNames(); !slices.Equal(got, visible) {
				t.Fatalf("menu targets leaked into later commands: %v", got)
			}
			if got := fp.GetMarkedNames(); !slices.Equal(got, marks) {
				t.Fatalf("menu targets leaked into later plugins: %v", got)
			}
		})
	}
}

func TestQtFileMenuHoldSingleTargetStaysBoundToCursor(t *testing.T) {
	pf, fp := menuTestPanels(t)
	fp.SetItemSelected(2, true)
	s := captureFileMenuTargets(pf, true)
	if s == nil || !s.valid() || !slices.Equal(s.subst.Active.Marked, []string{fp.Entries[1].Name}) {
		t.Fatal("custom menu substitution must use the held file")
	}
	fp.CursorIdx = 2
	if s.valid() {
		t.Fatal("moving the cursor while marks stayed the same retargeted a pending command")
	}
	fp.CursorIdx = 1
	fp.SetItemSelected(2, false)
	if s.valid() {
		t.Fatal("ignoring changes to unrelated marks while waiting for the menu")
	}
}

func TestQtFileMenuHoldFolderScope(t *testing.T) {
	pf, fp := menuTestPanels(t)
	fp.Entries[1].IsDir, fp.Entries[2].IsDir = true, true
	fp.SetItemSelected(2, true)
	s := captureFileMenuTargets(pf, true)
	original := fp.GetMarkedFolderPaths()
	func() {
		defer s.bindCommandTarget()()
		want := []string{fp.Vfs.Join(fp.Vfs.GetPath(), fp.Entries[1].Name)}
		if got := fp.GetMarkedFolderPaths(); !slices.Equal(got, want) {
			t.Fatalf("folder command targeted %v, want %v", got, want)
		}
	}()
	if got := fp.GetMarkedFolderPaths(); !slices.Equal(got, original) {
		t.Fatalf("folder command changed subsequent targets to %v", got)
	}
}
