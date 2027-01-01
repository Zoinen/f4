package panel

import (
	"context"
	"strings"

	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

type treeViewport struct {
	first, count int
	cancel       context.CancelFunc
}

func (v *treeViewport) stop() {
	if v.cancel != nil {
		v.cancel()
		v.cancel = nil
	}
}

// Probe just the visible rows and a short buffer requested by the view.
// Each splice, rescan or scroll invalidates the previous row indices.
func (t *TreePanel) probeVisibleBranches() {
	view := &t.qtViewport
	view.stop()
	type probe struct {
		index       int
		path        string
		hasChildren bool
	}
	var pending []probe
	for i := view.first; i < min(len(t.items), view.first+view.count); i++ {
		item := &t.items[i]
		if item.expandable && !item.childrenKnown {
			pending = append(pending, probe{index: i, path: item.path})
		}
	}
	if len(pending) == 0 {
		return
	}
	ctx, cancel := context.WithCancel(context.Background())
	view.cancel = cancel
	frames := vtui.FrameManager
	go func() {
		results := pending[:0]
		for _, p := range pending {
			if ctx.Err() != nil {
				return
			}
			hasChildren, err := vfs.HasLocalSubdirectory(ctx, p.path)
			if err == nil {
				p.hasChildren = hasChildren
				results = append(results, p)
			}
		}
		frames.PostTaskWithRedrawDecision(func() bool {
			if ctx.Err() != nil {
				return false
			}
			view.stop()
			changed := false
			for _, p := range results {
				if p.index >= len(t.items) || t.items[p.index].path != p.path || t.items[p.index].childrenKnown {
					continue
				}
				item := &t.items[p.index]
				item.childrenKnown = true
				item.expandable = p.hasChildren
				changed = changed || p.hasChildren
			}
			return changed
		})
	}()
}

func (t *TreePanel) semanticModel(side int, active bool) extui.TreePanelModel {
	model := extui.TreePanelModel{
		ID: vtui.SemanticID(t), Side: side, Active: active,
		Title: strings.TrimSpace(i18n.Msg("TreePanel.Title")), Cursor: t.cursorIndex(),
		Rows: make([]extui.TreeRowModel, len(t.items)),
	}
	for i, item := range t.items {
		model.Rows[i] = extui.TreeRowModel{
			Name: item.name, Path: item.path, Depth: item.depth,
			Expandable: item.expandable && item.childrenKnown, Expanded: item.expandable && !item.collapsed,
		}
	}
	return model
}

func (pf *PanelsFrame) handleTreeAction(action map[string]any) bool {
	side := pf.panelIndexForSemanticAction(action)
	if pf.Closed || !pf.ShowPanels || side < 0 {
		return false
	}
	tree, ok := pf.AltPanels[side].(*TreePanel)
	if !ok || semantic.String(action["treeId"]) != vtui.SemanticID(tree) {
		return false
	}
	if semantic.String(action["action"]) == "tree.viewport" {
		tree.qtViewport.first = max(0, min(len(tree.items), semantic.Int(action["first"])))
		tree.qtViewport.count = max(0, min(512, semantic.Int(action["count"])))
		tree.probeVisibleBranches()
		vtui.FrameManager.DeclareCurrentInputUnchanged()
		return true
	}
	path := semantic.String(action["path"])
	if path == "" {
		return false
	}
	toggle := semantic.String(action["action"]) == "tree.toggle"
	if !toggle {
		// In Explorer mode gaining focus can reveal the source path and
		// shift row indices. Arrow clicks only change the tree structure.
		pf.switchActivePanel(side)
		tree.SetFocus(true)
	}
	for i, item := range tree.items {
		if item.path != path {
			continue
		}
		if toggle {
			if !item.expandable {
				return false
			}
			tree.toggleBranch(i)
		} else {
			before := tree.SelectedPath()
			tree.setCursor(i)
			tree.followCursor(before)
		}
		invalidateSemanticSceneUpdate()
		return true
	}
	return false
}
