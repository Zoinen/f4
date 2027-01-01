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

func TestQtFileMenuHold(t *testing.T) {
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

	// Pressing an already marked row toggled it off. A completed hold must
	// include it alongside the other marks, never target just the other file.
	fp.SetItemSelected(2, true)
	fp.updateSemanticRevisions()
	source, _ := fp.semanticSourceInfo()
	id, _ := fp.semanticEntryMetadata(fp.Entries[1], source)
	parent, _ := fp.semanticEntryMetadata(fp.Entries[0], source)
	action := map[string]any{
		"action": "panel.fileContextMenu", "side": pf.ActiveIdx,
		"panelId": vtui.SemanticID(fp), "path": fp.Vfs.GetPath(),
		"entryId": id, "index": 1, "catalogRevision": fp.catalogRevision,
		"selectionRevision": fp.selectionRevision, "sceneX": 325, "sceneY": 171,
	}
	for field, bad := range map[string]any{
		"side": nil, "sceneX": nil, "entryId": "missing", "panelId": "replaced", "path": "elsewhere",
		"catalogRevision": fp.catalogRevision + 1, "selectionRevision": fp.selectionRevision + 1,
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
