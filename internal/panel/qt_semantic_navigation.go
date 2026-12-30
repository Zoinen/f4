package panel

import (
	"strings"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func (pf *PanelsFrame) setPanelNavigation(model *extui.PanelModel, fp *FileSystemPanel) {
	if fp.Vfs == nil {
		return
	}
	model.CanGoUp = !fp.Vfs.IsAtRoot() || hasPanelVFSParent(fp.Vfs)
	path := fp.RestorePath()
	h := fp.navigationHistory()
	_, _, model.CanGoBack = FolderHistoryStep(h.paths, path, h.pos, -1)
	_, _, model.CanGoForward = FolderHistoryStep(h.paths, path, h.pos, 1)
}

type panelAncestor struct {
	fs   vfs.VFS
	path string
}

// Keep each directory paired with its owning mount. A navigation-only
// destination (e.g. a remote device picker) has no writable filesystem.
func panelAncestors(fs vfs.VFS) []panelAncestor {
	var ancestors []panelAncestor
	seen := make(map[string]bool)
	for fs != nil {
		current := fs.GetPath()
		if current == "" || seen[current] {
			break
		}
		if len(seen) > 0 {
			ancestors = append(ancestors, panelAncestor{fs, current})
		}
		seen[current] = true
		remote, rpc := fs.(pluginDirectoryMount)
		if !fs.IsAtRoot() {
			dir := fs.Dir
			if rpc {
				dir = remote.PanelParentPath
			}
			// Archive.Dir(root) crosses the mount boundary. Resume on the
			// parent filesystem instead of passing a host path to the archive.
			archive, insideArchive := fs.(interface{ ArchiveRootPath() string })
			for !insideArchive || current != archive.ArchiveRootPath() {
				parent := dir(current)
				if parent == "" || parent == "." || seen[parent] {
					break
				}
				seen[parent] = true
				ancestors = append(ancestors, panelAncestor{fs, parent})
				current = parent
			}
		}
		if rpc {
			scheme, ok := vfs.URIScheme(current)
			if ok && (scheme == "ios" || scheme == "android") && hasPanelVFSParent(fs) && !seen[scheme+"://"] {
				ancestors = append(ancestors, panelAncestor{path: scheme + "://"})
			}
			break
		}
		fs = fs.ParentVFS()
	}
	return ancestors
}

func panelAncestorPaths(fs vfs.VFS) []string {
	var paths []string
	for _, ancestor := range panelAncestors(fs) {
		paths = append(paths, ancestor.path)
	}
	return paths
}

func (pf *PanelsFrame) showPanelNavigationMenu(action map[string]any) bool {
	side := pf.panelIndexForSemanticAction(action)
	fp := pf.panelForSemanticAction(action)
	if fp == nil || fp.Vfs == nil {
		return false
	}
	command := semantic.String(action["command"])
	var paths []string
	var selectPath func(int)
	switch command {
	case "panel.goUp":
		paths = panelAncestorPaths(fp.Vfs)
		selectPath = func(row int) {
			if row == 0 {
				pf.GoToParent(fp)
				return
			}
			pf.NavigateToPath(fp, paths[row])
		}
	case "panel.historyBack", "panel.historyForward":
		h := fp.navigationHistory()
		step := 1
		if command == "panel.historyForward" {
			step = -1
		}
		start, _, ok := FolderHistoryStep(h.paths, fp.RestorePath(), h.pos, -step)
		if !ok {
			return false
		}
		var positions []int
		for pos := start; pos >= 0 && pos < len(h.paths); pos += step {
			if h.paths[pos] != "" {
				paths = append(paths, vfs.DisplayURI(h.paths[pos]))
				positions = append(positions, pos)
			}
		}
		walk := folderHistoryWalk{paths: h.paths}
		selectPath = func(row int) { walk.navigate(pf, fp, positions[row]) }
	default:
		return false
	}
	if len(paths) == 0 {
		return false
	}
	menu := vtui.NewVMenu("")
	width := 0
	for _, path := range paths {
		width = max(width, vtui.StringWidth(path)+6)
		menu.AddItem(vtui.MenuItem{Text: strings.ReplaceAll(path, "&", "&&"), Icon: "folder"})
	}
	x, y := semantic.Int(action["x"]), semantic.Int(action["y"])
	height := min(len(paths)+2, max(3, pf.LastH-y-1))
	menu.SetPosition(x, y, x+min(width, max(10, pf.LastW-2))-1, y+height-1)
	menu.SetSelectPos(0)
	menu.SemanticItemsRevision = 1
	menu.OnAction = func(row int) {
		menu.Close()
		if row < 0 || row >= len(paths) || pf.Panels[side] != fp {
			return
		}
		pf.switchActivePanel(side)
		fp.clearFastFindForSemanticPointerIntent()
		selectPath(row)
	}
	vtui.FrameManager.PushMenu(menu)
	return true
}
