package panel

import (
	"context"
	"strings"
	"time"

	"github.com/unxed/f4/internal/sysinfo"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

const nativeStatusTTL = 5 * time.Second

// Keep one previous path for the common parent/child round trip. Two paths
// on the same VFS can be different mounts, so each needs its own sample.
type capacitySample struct {
	path           string
	free, capacity uint64
	queriedAt      time.Time
}

// Rebuild on catalog/metadata changes; tracked selection changes update totals
// incrementally. Slow filesystem queries never run in a semantic exporter.
type nativePanelStatusCache struct {
	initialized                  bool
	catalog, metadata, selection int64
	files, directories           int
	totalFiles, totalDirectories int
	selectedSize, totalSize      int64
	path, linkPath               string
	free                         uint64
	capacity                     uint64
	source                       vfs.VFS
	freeKnown                    bool
	target                       string
	querying                     bool
	queriedAt                    time.Time
	previous                     capacitySample
}

func (fp *FileSystemPanel) enrichNativePanelStatus(model *extui.PanelModel) {
	if fp == nil || fp.Vfs == nil {
		return
	}
	model.UseSortGroups = fp.UseSortGroups
	if preset := fp.galleryPreset; preset != nil {
		if show := preset.settings.ShowInfoLine; show != nil {
			model.ShowFileInfo = *show
		}
		if i := fp.GetCursorIndex(); model.ShowFileInfo && i >= 0 && i < len(fp.Entries) && len(preset.settings.StatusColumns) > 0 {
			line, _ := fp.formatStatusColumns(fp.Entries[i], preset.settings.StatusColumns, fp.X2-fp.X1-1)
			model.StatusText = strings.TrimSpace(line)
		}
	}
	cache := &fp.nativeStatus
	if !cache.initialized || cache.catalog != fp.catalogRevision || cache.metadata != fp.metadataRevision || cache.selection != fp.selectionRevision {
		cache.initialized = true
		cache.catalog, cache.metadata, cache.selection = fp.catalogRevision, fp.metadataRevision, fp.selectionRevision
		cache.files, cache.directories, cache.selectedSize, cache.totalSize = 0, 0, 0, 0
		cache.totalFiles, cache.totalDirectories = 0, 0
		for _, entry := range fp.Entries {
			if entry == nil || entry.Name == ".." {
				continue
			}
			if !entry.IsDir {
				cache.totalFiles++
				cache.totalSize += max(int64(0), entry.Size)
			} else {
				cache.totalDirectories++
			}
			if !entry.Selected {
				continue
			}
			if entry.IsDir {
				cache.directories++
			} else {
				cache.files++
			}
			if !entry.IsDir || entry.SizeCalculated {
				cache.selectedSize += max(int64(0), entry.Size)
			}
		}
	}
	model.SelectedFiles, model.SelectedDirectories = cache.files, cache.directories
	model.TotalFiles, model.TotalDirectories = cache.totalFiles, cache.totalDirectories
	model.SelectedSize, model.TotalSize = cache.selectedSize, cache.totalSize
	path := fp.Vfs.GetPath()
	linkPath := ""
	if cursor := fp.GetCursorIndex(); cursor >= 0 && cursor < len(fp.Entries) && fp.Entries[cursor].IsSymlink {
		linkPath = fp.Vfs.Join(path, fp.Entries[cursor].Name)
	}
	// Keep the last capacity snapshot visible while navigation refreshes it.
	// A new filesystem source must never inherit another source's capacity.
	if cache.source == fp.Vfs {
		model.FreeSpace, model.FreeSpaceKnown = cache.free, cache.freeKnown
		model.DiskTotalSpace = cache.capacity
		if cache.path == path && cache.linkPath == linkPath {
			model.SymlinkTarget = cache.target
			if time.Since(cache.queriedAt) < nativeStatusTTL {
				return
			}
		} else if prev := cache.previous; linkPath == "" && prev.path == path && time.Since(prev.queriedAt) < nativeStatusTTL {
			model.FreeSpace, model.FreeSpaceKnown, model.DiskTotalSpace = prev.free, true, prev.capacity
			return
		}
	}
	if vtui.ActiveBackend() != "qt" || cache.querying {
		return
	}
	source := fp.Vfs
	_, local := source.(*vfs.OSVFS)
	if !local && linkPath == "" {
		return
	}
	cache.querying = true
	frames := vtui.FrameManager
	go func() {
		var free, capacity uint64
		known := false
		if local {
			if info, ok := sysinfo.FS(path); ok {
				free, known = info.Free, true
				capacity = info.Total
			}
		}
		target := ""
		if linkPath != "" {
			ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
			target, _ = vfs.Readlink(ctx, source, linkPath)
			cancel()
		}
		frames.PostTaskWithRedrawDecision(func() bool {
			return fp.completeNativeStatusQuery(source, path, linkPath, free, capacity, known, target)
		})
	}()
}

// Complete on the UI thread; identical refreshes only advance bookkeeping.
func (fp *FileSystemPanel) completeNativeStatusQuery(source vfs.VFS, path, linkPath string, free, capacity uint64, known bool, target string) bool {
	cache := &fp.nativeStatus
	cache.querying = false
	if fp.Vfs != source || fp.Vfs.GetPath() != path {
		return false
	}
	if cache.source != source {
		cache.previous = capacitySample{}
	} else if cache.path != path && cache.freeKnown {
		cache.previous = capacitySample{cache.path, cache.free, cache.capacity, cache.queriedAt}
	}
	// A navigation already published the previous capacity and cleared any
	// other path's link target. Only redraw if the visible values changed.
	changed := cache.source != source || cache.free != free || cache.capacity != capacity ||
		cache.freeKnown != known || cache.target != target || target != "" && cache.linkPath != linkPath
	cache.path, cache.linkPath, cache.free, cache.freeKnown, cache.target = path, linkPath, free, known, target
	cache.capacity, cache.source = capacity, source
	cache.queriedAt = time.Now()
	if changed {
		vtui.DebugLog("[FIX:panel-status] capacity refresh known=%t free=%d total=%d", known, free, capacity)
	}
	return changed
}

// Keep warm status aggregates O(changed rows), including during held gestures.
// Catalog or metadata invalidation still takes the normal exporter rebuild.
func (fp *FileSystemPanel) updateNativeStatusSelection(entry *FileEntry, selected bool) {
	cache := &fp.nativeStatus
	if !cache.initialized || cache.catalog != fp.catalogRevision || cache.metadata != fp.metadataRevision || cache.selection != fp.selectionRevision {
		return
	}
	delta := 1
	if !selected {
		delta = -1
	}
	if entry.IsDir {
		cache.directories += delta
	} else {
		cache.files += delta
	}
	if !entry.IsDir || entry.SizeCalculated {
		cache.selectedSize += int64(delta) * max(int64(0), entry.Size)
	}
	cache.selection = fp.selectionRevision + 1
}
