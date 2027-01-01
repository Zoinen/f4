package panel

import (
	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtui"
)

// Scene coordinates belong to the Qt window. Native shell helpers use
// desktop coordinates and the terminal fallback uses cells.
type fileMenuSceneAnchor struct{ x, y int }

func (m *fileMenuFrame) SemanticMenuAnchor() (x, y int, ok bool) {
	if m.sceneAnchor == nil {
		return 0, 0, false
	}
	return m.sceneAnchor.x, m.sceneAnchor.y, true
}

// Keep the cancellable frame on the stack while the shell enumerates verbs,
// without flashing an empty popup over the panel or the OS menu.
func (m *fileMenuFrame) SemanticMenuControl() (*vtui.VMenu, string) {
	if m.pending {
		return nil, ""
	}
	return m.VMenu, ""
}

func (pf *PanelsFrame) openSemanticFileMenu(action map[string]any) bool {
	wasSelected, hasSelection := action["selectedBeforePress"].(bool)
	single, hasTarget := action["singleItem"].(bool)
	if !hasSelection || !hasTarget || (!wasSelected && !single) {
		return false
	}
	for _, key := range []string{"side", "catalogRevision", "selectionRevision", "sceneX", "sceneY"} {
		if action[key] == nil {
			return false
		}
	}
	fp := pf.panelForSemanticAction(action)
	if pf.Closed || !pf.ShowPanels || vtui.FrameManager == nil || vtui.FrameManager.GetTopFrame() != pf ||
		fp == nil || fp != pf.GetActivePanel() || fp.ProviderOpenTask != nil ||
		!semanticPanelIdentityMatches(fp, action) || semantic.String(action["entryId"]) == "" {
		return false
	}
	idx, ok := fp.semanticEntryIndex(action)
	if !ok || idx != fp.GetCursorIndex() || fp.Entries[idx].Name == ".." ||
		semantic.Int64(action["selectionRevision"]) != fp.selectionRevision {
		return false
	}
	// Ordinary right clicks take effect on press. Restore only the held
	// row and only if Gallery actually changed it.
	if fp.Entries[idx].Selected != wasSelected {
		fp.SetItemSelected(idx, wasSelected)
		invalidateSemanticSceneUpdate()
	}
	x, y := fileMenuAnchor(fp)
	menu := captureFileMenuTargets(pf, single).showAt(x, y, filemenu.PointerPoint())
	if menu == nil {
		return false
	}
	menu.sceneAnchor = &fileMenuSceneAnchor{semantic.Int(action["sceneX"]), semantic.Int(action["sceneY"])}
	return true
}
