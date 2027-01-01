//go:build darwin

package panel

import (
	"context"
	"errors"
	"fmt"
	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"time"
)

type macOSLocationRow struct {
	ID        string
	Section   string
	Kind      string
	Label     string
	Icon      string
	Color     string
	Path      string
	URI       string
	QueryKind string
	Tag       string
	Action    string
	Order     int
}

var macOSLocationsCache struct {
	sync.RWMutex
	rows []macOSLocationRow
}

func cachedMacOSLocations() []macOSLocationRow {
	macOSLocationsCache.RLock()
	rows := append([]macOSLocationRow(nil), macOSLocationsCache.rows...)
	macOSLocationsCache.RUnlock()
	return rows
}

func storeMacOSLocations(rows []macOSLocationRow) {
	macOSLocationsCache.Lock()
	macOSLocationsCache.rows = append([]macOSLocationRow(nil), rows...)
	macOSLocationsCache.Unlock()
}

func decodeMacOSLocationRow(raw map[string]any) (macOSLocationRow, bool) {
	row := macOSLocationRow{
		ID:        platformAnyString(raw["id"]),
		Section:   platformAnyString(raw["section"]),
		Kind:      platformAnyString(raw["kind"]),
		Label:     platformAnyString(raw["label"]),
		Icon:      platformAnyString(raw["icon"]),
		Color:     platformAnyString(raw["color"]),
		Path:      platformAnyString(raw["path"]),
		URI:       platformAnyString(raw["uri"]),
		QueryKind: platformAnyString(raw["queryKind"]),
		Tag:       platformAnyString(raw["tag"]),
		Action:    platformAnyString(raw["action"]),
		Order:     int(platformInt64(raw["order"])),
	}
	return row, row.ID != "" && row.Label != ""
}

func macOSLocationsMenuItem(pf *PanelsFrame, panelIdx int, parent *vtui.VMenu) (vtui.MenuItem, bool) {
	// Start discovery while the drive menu is opening. A single request serves
	// all hover/leave cycles during this parent menu's lifetime.
	state := &macOSLocationsMenuState{pf: pf, panelIdx: panelIdx, rows: cachedMacOSLocations()}
	client := macOSTagServices()
	// Avoid starting Spotlight for unrelated terminal drive-menu actions.
	_, deferUntilOpen := client.(terminalFinderTags)
	if !deferUntilOpen {
		state.refresh(client)
	}
	parent.OnClose = state.close
	return vtui.MenuItem{
		ID: "macos-locations", Text: i18n.Msg("DiskMenu.MacOSLocations"),
		Icon: "folder", Submenu: func() *vtui.VMenu {
			if deferUntilOpen {
				deferUntilOpen = false
				state.refresh(client)
			}
			return state.open()
		},
	}, true
}

// Only the frame thread touches this state. Once shown, a complete menu keeps
// its geometry and selection until the user opens it again.
type macOSLocationsMenuState struct {
	pf       *PanelsFrame
	panelIdx int
	rows     []macOSLocationRow
	err      error
	cancel   context.CancelFunc
	waiting  *vtui.VMenu
}

func (s *macOSLocationsMenuState) close() {
	if s.cancel != nil {
		s.cancel()
		s.cancel = nil
	}
	s.waiting = nil
}

func (s *macOSLocationsMenuState) open() *vtui.VMenu {
	menu := vtui.NewVMenu(i18n.Msg("MacOSLocations.Title"))
	menu.SetId(fmt.Sprintf("macos-locations-%d", s.panelIdx))
	menu.OnClose = func() {
		if s.waiting == menu {
			s.waiting = nil
		}
	}
	if len(s.rows) == 0 && s.cancel != nil {
		s.waiting = menu
		menu.ReplaceItems([]vtui.MenuItem{{
			ID: "locations-loading", Text: i18n.Msg("DiskMenu.MacOSLoading"),
			Icon: "loader-circle", Disabled: true,
		}})
	} else {
		s.populate(menu)
	}
	return menu
}

func (s *macOSLocationsMenuState) populate(menu *vtui.VMenu) {
	items := macOSLocationMenuItems(s.rows, s.pf, s.panelIdx)
	if s.err != nil {
		items = append(items, vtui.MenuItem{
			ID: "retry", Text: i18n.Msg("Btn.Retry") + " — " + strings.ReplaceAll(s.err.Error(), "&", "&&"),
			Icon: "refresh-cw", KeepOpen: true,
			OnClick: func() {
				if s.cancel == nil {
					s.waiting = menu
					s.refresh(macOSTagServices())
				}
			},
		})
	}
	menu.ReplaceItems(items)
}

func (s *macOSLocationsMenuState) refresh(client plughost.PlatformServices) {
	if client == nil || !client.Available() {
		s.finish(nil, plughost.ErrPlatformServicesUnavailable)
		return
	}
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	s.cancel = cancel
	frames := vtui.FrameManager
	go func() {
		defer cancel()
		var rows []macOSLocationRow
		// Favorites arrive first. Volumes and Spotlight tags arrive later.
		// Publishing a prefix would shrink both the popup and the cache.
		err := client.Request(ctx, "macos.locations", nil, func(response plughost.PlatformResponse) error {
			for _, raw := range platformItems(response.Payload["items"]) {
				if row, ok := decodeMacOSLocationRow(raw); ok {
					rows = append(rows, row)
				}
			}
			return nil
		})
		frames.PostTask(func() {
			if s.cancel != nil {
				s.cancel = nil
				s.finish(rows, err)
			}
		})
	}()
}

func (s *macOSLocationsMenuState) finish(rows []macOSLocationRow, err error) {
	s.err = err
	if err == nil {
		storeMacOSLocations(rows)
		s.rows = rows
	} else if len(s.rows) == 0 {
		s.rows = rows
	}
	if menu := s.waiting; menu != nil {
		s.waiting = nil
		if !menu.IsDone() {
			s.populate(menu)
		}
	}
}

func macOSLocationMenuItems(
	rows []macOSLocationRow, pf *PanelsFrame, panelIdx int,
) []vtui.MenuItem {
	bySection := make(map[string][]macOSLocationRow)
	for _, row := range rows {
		bySection[row.Section] = append(bySection[row.Section], row)
	}
	items := make([]vtui.MenuItem, 0, len(rows)+5)
	sections := []struct {
		id, title string
	}{
		{"top", ""},
		{"favorites", "Favorites"},
		{"locations", "Locations"},
		{"tags", "Tags"},
	}
	for _, section := range sections {
		sectionRows := bySection[section.id]
		if section.id == "tags" {
			sectionRows = append(sectionRows, macOSLocationRow{
				ID: "all-tags", Section: "tags", Kind: "query",
				Label: "All Tags…", Icon: "folder", URI: "macos://tags",
				QueryKind: "allTags", Order: 10000,
			})
		}
		sort.SliceStable(sectionRows, func(i, j int) bool {
			left, right := sectionRows[i].Order, sectionRows[j].Order
			if left == 0 {
				left = int(^uint(0) >> 1)
			}
			if right == 0 {
				right = int(^uint(0) >> 1)
			}
			return left < right
		})
		if len(sectionRows) == 0 {
			continue
		}
		if section.title != "" {
			items = append(items, vtui.MenuItem{
				ID: "header-" + section.id, Text: section.title,
				Header: true, Disabled: true,
			})
		}
		for _, row := range sectionRows {
			row := row
			item := vtui.MenuItem{
				ID: row.ID, Text: row.Label, Icon: row.Icon,
				IconColor: row.Color,
			}
			switch row.Kind {
			case "path":
				item.OnClick = func() {
					fsp, ok := pf.Panels[panelIdx].(*FileSystemPanel)
					if ok {
						pf.SwitchToVFS(fsp, vfs.NewOSVFS(row.Path))
					}
				}
			case "query":
				item.OnClick = func() {
					fsp, ok := pf.Panels[panelIdx].(*FileSystemPanel)
					if !ok || fsp.Vfs == nil {
						return
					}
					parent := fsp.Vfs.Clone()
					query := newMacOSQueryVFS(row.URI, row.QueryKind, row.Tag,
						row.Label, parent)
					pf.SwitchToVFS(fsp, query)
				}
			case "action":
				if row.Action == "airdrop" {
					item.OnClick = func() {
						if fsp, ok := pf.Panels[panelIdx].(*FileSystemPanel); ok {
							pf.startAirDrop(fsp)
						}
					}
				}
			default:
				item.Disabled = true
			}
			items = append(items, item)
		}
	}
	return items
}

func localSelectionPaths(fsp *FileSystemPanel, names []string) ([]string, bool) {
	provider, ok := fsp.Vfs.(vfs.LocalPathProvider)
	if !ok {
		return nil, false
	}
	paths := make([]string, 0, len(names))
	for _, name := range names {
		localPath, err := provider.LocalPath(fsp.Vfs.Join(fsp.Vfs.GetPath(), name))
		if err != nil || localPath == "" {
			return nil, false
		}
		paths = append(paths, localPath)
	}
	return paths, true
}

func (pf *PanelsFrame) startAirDrop(fsp *FileSystemPanel) {
	if fsp == nil || fsp.Vfs == nil {
		return
	}
	names := fsp.GetSelectedNames()
	if len(names) == 0 {
		vtui.ShowMessage(" AirDrop ", "Select a file or folder to share.", []string{"&Ok"})
		return
	}
	if paths, ok := localSelectionPaths(fsp, names); ok {
		pf.requestAirDrop(paths, "")
		return
	}
	tempDir, err := os.MkdirTemp("", "f4-airdrop-*")
	if err != nil {
		vtui.ShowMessage(" AirDrop ", err.Error(), []string{"&Ok"})
		return
	}
	source := fsp.Vfs
	destination := vfs.NewOSVFS(tempDir)
	fileops.ExecuteFileOpWithResult(pf, source, destination, names, tempDir, false, 1, func(copyErr error) {
		if copyErr != nil {
			_ = os.RemoveAll(tempDir)
			return
		}
		entries, readErr := os.ReadDir(tempDir)
		if readErr != nil {
			_ = os.RemoveAll(tempDir)
			return
		}
		paths := make([]string, 0, len(entries))
		for _, entry := range entries {
			paths = append(paths, filepath.Join(tempDir, entry.Name()))
		}
		sort.Strings(paths)
		if len(paths) == 0 {
			_ = os.RemoveAll(tempDir)
			return
		}
		pf.requestAirDrop(paths, tempDir)
	})
}

func (pf *PanelsFrame) requestAirDrop(paths []string, cleanupDir string) {
	client := plughost.CurrentPlatformServices()
	if client == nil || !client.Available() {
		if cleanupDir != "" {
			_ = os.RemoveAll(cleanupDir)
		}
		vtui.ShowMessage(" AirDrop ", plughost.ErrPlatformServicesUnavailable.Error(), []string{"&Ok"})
		return
	}
	frames := vtui.FrameManager
	go func() {
		values := make([]any, len(paths))
		for i := range paths {
			values[i] = paths[i]
		}
		err := client.Request(context.Background(), "macos.airdrop",
			map[string]any{"paths": values}, nil)
		if cleanupDir != "" {
			_ = os.RemoveAll(cleanupDir)
		}
		if err != nil {
			var structured *plughost.PlatformError
			if errors.As(err, &structured) && structured.Cancelled {
				return
			}
			frames.PostTask(func() {
				vtui.ShowMessage(" AirDrop ", strings.TrimSpace(err.Error()), []string{"&Ok"})
			})
		}
	}()
}
