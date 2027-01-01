package panel

import (
	"context"
	"fmt"
	"os"
	"path/filepath"
	"time"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

var FileMenuInspector = filemenu.Inspect

func resolveCustomMenuEntries(entries []filemenu.Entry, names []string) {
	for i := range entries {
		e := &entries[i]
		if e.Custom != nil {
			label, _, ok := ResolveContextMenuCommand(*e.Custom, names)
			if label != "" && e.Origins["label"] == "" {
				e.Label = label
			}
			e.Disabled = !ok
		}
		resolveCustomMenuEntries(e.Children, names)
	}
}

func composedMenuItems(entries []filemenu.Entry, invoke func(filemenu.Entry)) []vtui.MenuItem {
	var items []vtui.MenuItem
	for _, entry := range entries {
		if entry.Hidden || entry.Pending {
			continue
		}
		e := entry
		item := vtui.MenuItem{Text: e.Label, Icon: fileMenuIcon(e), Disabled: e.Disabled, Separator: e.Separator}
		if len(e.Children) > 0 {
			item.SubItems = composedMenuItems(e.Children, invoke)
		} else if e.ID == "open-with" || e.Custom != nil && e.Custom.Kind == "submenu" {
			continue
		} else {
			item.OnClick = func() { invoke(e) }
		}
		items = append(items, item)
	}
	return items
}

// PreviewContextMenu enumerates the real OS menu but cannot invoke any entry.
// The returned metadata contains no live menu lease; the working menu acquires
// its own shell object for the original selection at invocation time.
func PreviewContextMenu(ctx context.Context, path string) ([]filemenu.Entry, error) {
	info, err := os.Stat(path)
	if err != nil {
		return nil, err
	}
	runner := FileMenuInspector
	if filemenu.Platform == "windows" {
		result := runner(ctx, filemenu.Request{Paths: []string{path}, Operation: "shell-entries"})
		if result.MenuID != 0 {
			cleanup, stop := context.WithTimeout(context.Background(), 5*time.Second)
			runner(cleanup, filemenu.Request{Operation: "shell-close", MenuID: result.MenuID})
			stop()
		}
		if result.Outcome == filemenu.Selected {
			return result.Entries, nil
		}
		if result.Outcome == filemenu.Failed {
			return nil, fmt.Errorf("%s", result.Error)
		}
	}
	fp := &FileSystemPanel{Vfs: vfs.NewOSVFS(filepath.Dir(path)), Entries: []*FileEntry{{VFSItem: vfs.VFSItem{Name: info.Name(), IsDir: info.IsDir()}}}}
	pf := &PanelsFrame{Panels: [2]Panel{fp, fp}, ShowPanels: true}
	s := &fileMenuSelection{owner: pf, panel: fp, filesystem: fp.Vfs, names: []string{info.Name()}, paths: []string{path}}
	entries := s.entries(false, true, false)
	apps := runner(ctx, filemenu.Request{Paths: []string{path}, Operation: "applications"})
	for i := range entries {
		if entries[i].ID == "open-with" {
			entries[i].Children = apps.Entries
		}
	}
	return filemenu.IdentifyFallback(entries), nil
}

// FallbackContextMenuEntries exposes F4's own actions to the rules editor even
// on Windows, where its ordinary local sample uses shell actions instead.
func FallbackContextMenuEntries(path string) ([]filemenu.Entry, error) {
	info, err := os.Stat(path)
	if err != nil {
		return nil, err
	}
	fp := &FileSystemPanel{Vfs: vfs.NewOSVFS(filepath.Dir(path)), Entries: []*FileEntry{{VFSItem: vfs.VFSItem{Name: info.Name(), IsDir: info.IsDir()}}}}
	pf := &PanelsFrame{Panels: [2]Panel{fp, fp}, ShowPanels: true}
	s := &fileMenuSelection{owner: pf, panel: fp, filesystem: fp.Vfs, names: []string{info.Name()}, paths: []string{path}}
	return filemenu.IdentifyFallback(s.entries(false, true, false)), nil
}
