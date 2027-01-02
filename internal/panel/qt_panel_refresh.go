package panel

import (
	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
	"path/filepath"
	"runtime"
	"slices"
	"strings"
	"time"
)

// Retain entry objects (including calculated metadata and selection) across
// observations of the same directory. The completed listing is authoritative.
func (fp *FileSystemPanel) reconcileDirectoryEntries(next []*FileEntry) bool {
	// Match before sorting or filtering. Those operations can depend on
	// metadata that is only present on the retained entry.
	all := fp.AllEntries()
	previous := make(map[string]*FileEntry, len(all))
	for _, entry := range all {
		previous[entry.Name] = entry
	}
	inPlace := 0
	for i, entry := range next {
		old := previous[entry.Name]
		if old == nil {
			continue
		}
		previousItem := old.VFSItem
		if old.IsDir && old.SizeCalculated {
			previousItem.Size = entry.Size
		}
		if !sameDirectoryItem(previousItem, entry.VFSItem) {
			continue
		}
		if !entry.IsDir && !plughost.HasMediaVersion(entry.VFSItem) {
			continue
		}
		next[i] = old
		if i < len(all) && old == all[i] {
			inPlace++
		}
	}
	// A repeated notification often returns exactly the same enumeration.
	// Do not rebuild sort keys or filtered rows for that case.
	if inPlace == len(next) && len(all) == len(next) {
		return false
	}
	fp.sortCatalogEntries(next, time.Now())
	if slices.Equal(all, next) {
		return false
	}
	// Only a committed change advances the observation epoch. Pin the
	// original generation of surviving sources, including filtered rows.
	for _, entry := range next {
		if previous[entry.Name] == entry && entry.retainedSourceEpoch == 0 {
			entry.retainedSourceEpoch = fp.mediaSourceEpoch
		}
	}
	visible := fp.Entries
	cursor := fp.GetCursorIndex()
	if fp.autoFilterOn || fp.fileFieldFilterActive {
		fp.unfilteredEntries = next
		fp.refilterEntries()
		next = fp.Entries
	}
	if slices.Equal(visible, next) {
		return false
	}
	oldRows := make(map[*FileEntry]int, len(visible))
	for i, entry := range visible {
		oldRows[entry] = i
	}
	nextCursor := min(cursor, max(0, len(next)-1))
	if cursor >= 0 && cursor < len(visible) {
		for i, entry := range next {
			if entry.Name == visible[cursor].Name {
				nextCursor = i
				break
			}
		}
	}
	if fp.sortDirectionSetByAction &&
		(fp.SortMode == SortTime || fp.SortMode == SortSize) {
		mode, direction := "time", "newest-first"
		if fp.SortMode == SortSize {
			mode, direction = "size", "largest-first"
		}
		if fp.SortReverse {
			if fp.SortMode == SortTime {
				direction = "oldest-first"
			} else {
				direction = "smallest-first"
			}
		}
		vtui.DebugLog("[FIX:panel-sort-refresh] mode=%s direction=%s rows=%d->%d",
			mode, direction, len(visible), len(next))
	}
	fp.catalogRefreshDelta = fp.catalogDeltaBase(len(visible))
	if fp.catalogRefreshDelta != nil {
		fp.catalogRefreshDelta["ranges"] = catalogRowRanges(oldRows, next)
	}
	fp.Entries = next
	fp.CursorIdx = nextCursor
	return true
}

func (fp *FileSystemPanel) catalogDeltaBase(count int) extui.M {
	// The mapping describes the immediately preceding projection only.
	// Never reuse it across an unpublished sort, style or source change.
	if fp.semanticCatalogInitialized && (fp.semanticPublishedGeneration != fp.semanticCatalogGeneration ||
		fp.semanticPagedSignature != fp.semanticPagedModelSignature(fp.semanticPagedSourceKind) ||
		fp.semanticPagedMetadataSignature != fp.semanticPagedMetadataModelSignature(fp.semanticPagedSourceKind)) {
		return nil
	}
	return extui.M{"baseCatalogRevision": fp.catalogRevision,
		"baseMetadataRevision": fp.metadataRevision, "oldTotalCount": count}
}

// Compress unchanged runs in the new display order. For sparse catalogs the
// caller only needs to supply identities that were actually sent to Qt.
func catalogRowRanges(oldRows map[*FileEntry]int, next []*FileEntry) []extui.M {
	ranges := []extui.M{}
	var last extui.M
	for i, entry := range next {
		oldRow, ok := oldRows[entry]
		if !ok {
			continue
		}
		if last != nil && last["oldIndex"].(int)+last["count"].(int) == oldRow && last["index"].(int)+last["count"].(int) == i {
			last["count"] = last["count"].(int) + 1
		} else {
			last = extui.M{"oldIndex": oldRow, "index": i, "count": 1}
			ranges = append(ranges, last)
		}
	}
	return ranges
}

func (fp *FileSystemPanel) entrySourceEpoch(entry *FileEntry) int64 {
	if entry.retainedSourceEpoch != 0 {
		return entry.retainedSourceEpoch
	}
	return fp.mediaSourceEpoch
}

func sameDirectoryItem(a, b vfs.VFSItem) bool {
	// Access time can change merely because our preview decoder read a file.
	// It does not change the displayed row or its media version.
	a.ATime, b.ATime = a.MTime, b.MTime
	if !a.MTime.Equal(b.MTime) || !a.CTime.Equal(b.CTime) {
		return false
	}
	b.MTime, b.CTime, b.ATime = a.MTime, a.CTime, a.ATime
	return a == b
}

// Refresh every live view of an affected directory, not every side in the
// workspace. Parent views may show changed directory stats or folder previews.
type panelOperationLocation struct {
	owner      *PanelsFrame
	filesystem vfs.VFS
	directory  string
}

func refreshOperationLocations(owner *PanelsFrame, filesystem vfs.VFS, directory string) {
	refreshOperationViews(panelOperationLocation{owner, filesystem, directory})
}

func refreshOperationViews(locations ...panelOperationLocation) {
	seen := map[*FileSystemPanel]bool{}
	for _, location := range locations {
		owner, filesystem, directory := location.owner, location.filesystem, location.directory
		if filesystem == nil {
			continue
		}
		targetFS, targetPath := fileops.TransferIdentity(filesystem, directory)
		_, localTarget := targetFS.(*vfs.OSVFS)
		normalize := func(path string) string {
			if localTarget {
				path = filepath.Clean(path)
				if runtime.GOOS == "windows" {
					path = strings.ToLower(path)
				}
			}
			return path
		}
		targetPath = normalize(targetPath)
		parentPath := normalize(targetFS.Dir(targetPath))
		visit := func(frame *PanelsFrame) {
			if frame == nil || frame.Closed {
				return
			}
			for _, panel := range frame.Panels {
				fp, ok := panel.(*FileSystemPanel)
				if !ok || fp.Vfs == nil || seen[fp] {
					continue
				}
				candidate, path := fileops.TransferIdentity(fp.Vfs, fp.Vfs.GetPath())
				_, local := candidate.(*vfs.OSVFS)
				if !(local && localTarget) && !vfs.SameSession(candidate, targetFS) {
					continue
				}
				path = normalize(path)
				if path != targetPath && path != parentPath {
					continue
				}
				seen[fp] = true
				fp.ReadDirectory()
			}
		}
		visit(owner)
		if vtui.FrameManager != nil {
			for _, screen := range vtui.FrameManager.Screens {
				if screen == nil {
					continue
				}
				for _, frame := range screen.Frames {
					if pf, ok := frame.(*PanelsFrame); ok {
						visit(pf)
					}
				}
			}
		}
	}
}
