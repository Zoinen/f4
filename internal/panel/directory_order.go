package panel

import (
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/sdk/extui"
)

// A parent directory is usually much smaller than the child. Keep the
// permutation for one large local listing across that round trip. Never
// retain a FileEntry, or replace a new filesystem read with cached rows.
type directoryOrder struct {
	key  directoryOrderKey
	rows []directoryOrderRow
}

type directoryOrderKey struct {
	path, field string
	mode        SortMode
	reverse     bool
	byAction    bool
	numeric     bool
}

type directoryOrderRow struct {
	name     string
	modified time.Time
	size     int64
	sorted   int
	dir      bool
}

// Only a detached, freshly enumerated local catalog has these inputs.
// Loaded file fields, group rules and selections need the full comparator.
func (c *directoryListingCache) sortLocalCatalog(sorter *FileSystemPanel, path string, entries []*FileEntry, now time.Time) {
	if c == nil || len(entries) < 4096 || len(entries) > maxDirectoryCacheItems ||
		sorter.SortMode == SortUnsorted && sorter.FileFieldSort == "" ||
		sorter.GroupBy != GroupNone || sorter.SortSelectedFirst || sorter.sortGroupsActive() {
		sorter.sortCatalogEntries(entries, now)
		return
	}
	key := directoryOrderKey{path, sorter.FileFieldSort, sorter.SortMode, sorter.SortReverse,
		sorter.sortDirectionSetByAction, config.App.SortNumeric}
	c.mu.Lock()
	previous := c.lastOrder
	c.mu.Unlock()
	reuse := previous != nil && previous.key == key && len(previous.rows) == len(entries)
	nameBytes := 0
	for i, entry := range entries {
		nameBytes += len(entry.Name)
		if nameBytes > 8<<20 || entry.DisplayName != "" || entry.sourceOrder != 0 || len(entry.FileFields) != 0 {
			sorter.sortCatalogEntries(entries, now)
			return
		}
		if reuse {
			row := &previous.rows[i]
			reuse = row.name == entry.Name && row.dir == entry.IsDir &&
				(key.mode != SortTime || row.modified == entry.MTime) &&
				(key.mode != SortSize || row.size == entry.Size)
		}
	}
	if reuse {
		result := make([]*FileEntry, len(entries))
		for i, entry := range entries {
			if key.field != "" {
				// sortEntriesAt records arrival order for subsequent grouping.
				entry.sourceOrder = uint64(i + 1)
			}
			result[previous.rows[i].sorted] = entry
		}
		copy(entries, result)
		return
	}

	// The detached entries have no source order yet. Use the same 1-based
	// arrival positions as sortEntriesAt instead of building a pointer map.
	for i, entry := range entries {
		entry.sourceOrder = uint64(i + 1)
	}
	if preparedNamesMatchComparer && key.field != "" && !key.numeric && uniformDirectoryField(entries, key.field) {
		// Each half (directories, files) is tied on this field. The normal
		// tie-breaker is ascending name even for a reverse field sort.
		byName := FileSystemPanel{SortMode: SortName}
		byName.sortEntrySlice(entries)
	} else {
		sorter.sortCatalogEntries(entries, now)
	}
	next := &directoryOrder{key: key, rows: make([]directoryOrderRow, len(entries))}
	for i, entry := range entries {
		next.rows[entry.sourceOrder-1] = directoryOrderRow{entry.Name, entry.MTime, entry.Size, i, entry.IsDir}
		if key.field == "" {
			entry.sourceOrder = 0
		}
	}
	c.mu.Lock()
	c.lastOrder = next
	c.mu.Unlock()
}

// Fresh directories all have unread fields. Files can have a mix of
// missing and unread values depending on their extensions.
func uniformDirectoryField(entries []*FileEntry, field string) bool {
	descriptor, ok := fileFieldDescriptor(field)
	if !ok {
		return true
	}
	var first extui.FileFieldState
	for _, entry := range entries {
		if entry.IsDir || entry.Name == ".." {
			continue
		}
		state := fieldValueForSort(entry, descriptor).State
		if first != "" && first != state {
			return false
		}
		first = state
	}
	return true
}
