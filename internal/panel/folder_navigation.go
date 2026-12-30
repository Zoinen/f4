package panel

import (
	"slices"

	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// A visit belongs to one panel. The shared folder MRU removes duplicates
// and mixes panels, so it cannot reconstruct a walk such as A → B → A.
type folderNavigation struct {
	paths []string // newest first, immutable while a menu or mount holds a snapshot
	pos   int
}

func folderNavigationEnabled() bool {
	if vtui.GlobalHistoryProvider == nil {
		return false
	}
	hp, ok := vtui.GlobalHistoryProvider.(*history.F4HistoryProvider)
	return !ok || hp.HistoryEnabled("folders")
}

func (h folderNavigation) visit(path string) folderNavigation {
	const limit = 100
	older := h.paths[h.pos:]
	if len(older) > 0 && fileops.SameFolderHistoryPath(older[0], path) {
		return h
	}
	// A new destination after Back replaces only the forward branch.
	paths := make([]string, min(limit, len(older)+1))
	paths[0] = path
	copy(paths[1:], older)
	return folderNavigation{paths: paths}
}

// Plugin-owned sessions use opaque references. Never interpret a remote
// session's internal path as a local directory.
func (fp *FileSystemPanel) canRevisitFolder(path string) bool {
	_, owned := fp.Vfs.(vfs.HistoryPathProvider)
	if owned {
		// Profile-backed sessions have a stable URI. Other sessions still
		// need their live provider to interpret the opaque history reference.
		_, qualified := vfs.LocationRestorePath(fp.Vfs, fp.Vfs.GetPath())
		return qualified
	}
	return shouldPersistPanelPath(fp, path)
}

// Take a snapshot of the saved history once. Reading the live MRU on every
// click would let navigation in another panel change this panel's arrows.
func initialFolderNavigation(path string) folderNavigation {
	paths := vtui.GlobalHistoryProvider.LoadHistory("folders")
	if pos := folderHistoryPosition(paths, path, -1); pos >= 0 {
		return folderNavigation{paths: paths, pos: pos}
	}
	return folderNavigation{paths: []string{path}}
}

func (fp *FileSystemPanel) recordFolderVisit(path string) {
	if !folderNavigationEnabled() {
		fp.folderVisits = folderNavigation{}
		return
	}
	if !fp.canRevisitFolder(path) {
		return
	}
	if len(fp.folderVisits.paths) == 0 {
		fp.folderVisits = initialFolderNavigation(path)
		return
	}
	fp.folderVisits = fp.folderVisits.visit(path)
}

func (fp *FileSystemPanel) navigationHistory() folderNavigation {
	if !folderNavigationEnabled() {
		return folderNavigation{}
	}
	h := fp.folderVisits
	if len(h.paths) == 0 {
		// The history provider may be attached after the first directory read.
		if path, _ := vfs.LocationRestorePath(fp.Vfs, fp.Vfs.GetPath()); fp.canRevisitFolder(path) {
			h = initialFolderNavigation(path)
		}
	}
	if fp.ProviderOpenTask != nil && fp.ProviderOpenTarget != "" {
		// The pending destination is already visible, but a failed or
		// cancelled mount must leave the committed history unchanged.
		if fp.pendingVisits != nil {
			return *fp.pendingVisits
		}
		return h.visit(fp.ProviderOpenTarget)
	}
	return h
}

type folderHistoryWalk struct {
	paths    []string
	step     int // zero selects an exact toolbar menu entry
	newVisit bool
}

func (w folderHistoryWalk) navigate(pf *PanelsFrame, fp *FileSystemPanel, pos int) bool {
	if fp == nil {
		return false
	}
	for ; pos >= 0 && pos < len(w.paths); pos += w.step {
		if w.paths[pos] != "" && w.open(pf, fp, pos) {
			return true
		}
		if w.step == 0 {
			break
		}
	}
	return false
}

func (w folderHistoryWalk) open(pf *PanelsFrame, fp *FileSystemPanel, pos int) bool {
	path := w.paths[pos]
	fp.ExitFastFind()
	fp.SuppressNextFolderHistory(path)
	// Skip inaccessible paths without stopping the walk on a dialog (#814).
	if !pf.navigateToPath(fp, path, nil) {
		fp.clearFolderHistorySuppression()
		return false
	}
	next := folderNavigation{paths: w.paths, pos: pos}
	if w.newVisit {
		next = fp.folderVisits.visit(path)
	}
	commit := func() {
		fp.folderVisits = next
		idx := pf.folderHistoryPanelIndex(fp)
		if idx >= 0 && idx < len(pf.FolderHistoryPos) {
			pf.FolderHistoryPos[idx] = pos
		}
	}
	if fp.ProviderOpenTask != nil && fileops.SameFolderHistoryPath(fp.ProviderOpenTarget, path) {
		if w.newVisit {
			// The shared history menu owns its list only until it closes.
			w.paths = slices.Clone(w.paths)
		}
		fp.pendingVisits = &next
		fp.providerOpenResult = func(success bool) bool {
			if success {
				commit()
				return false
			}
			fp.clearFolderHistorySuppression()
			return w.step != 0 && w.navigate(pf, fp, pos+w.step)
		}
		return true
	}
	commit()
	return true
}
