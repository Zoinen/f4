package panel

import (
	"fmt"
	"slices"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
)

func directoryOrderFixture(count int) []*FileEntry {
	entries := make([]*FileEntry, count)
	for i := range entries {
		entries[i] = &FileEntry{VFSItem: vfs.VFSItem{
			Name:  fmt.Sprintf("component-common-name-%06d.%d", (i*41)%count, i%5),
			IsDir: i%11 != 0, Size: int64(i % 17), MTime: time.Unix(int64(i%23), 0),
		}}
	}
	return entries
}

func TestDirectoryOrderTiedFieldMatchesConfiguredNameComparer(t *testing.T) {
	wasNumeric := config.App.SortNumeric
	t.Cleanup(func() { config.App.SortNumeric = wasNumeric })
	cache := newDirectoryListingCache()
	sorter := &FileSystemPanel{SortMode: SortName, FileFieldSort: "exif.iso", SortReverse: true}
	now := time.Now()
	for _, numeric := range []bool{false, false, true, true, false} {
		config.App.SortNumeric = numeric
		rows := directoryOrderFixture(4096)
		for i, name := range []string{"..", "ab", "áa", "Я", "A10", "a2", "_a", "中", "é", "é", "🚀"} {
			rows[i].Name = name
			rows[i].IsDir = true
		}
		expected := slices.Clone(rows)
		sorter.sortCatalogEntries(expected, now)
		for _, row := range rows {
			row.sourceOrder = 0
		}
		cache.sortLocalCatalog(sorter.sorter(), "large", rows, now)
		for i, row := range rows {
			if row != expected[i] {
				t.Fatalf("numeric=%t row %d: got %q, want %q", numeric, i, row.Name, expected[i].Name)
			}
		}
	}
}

func TestDirectoryOrderUsesFreshRowsAndRejectsChangedKeys(t *testing.T) {
	const count = 4096
	now := time.Now()
	for _, tc := range []struct {
		name  string
		mode  SortMode
		field string
	}{
		{"name", SortName, ""}, {"extension", SortExt, ""},
		{"time", SortTime, ""}, {"size", SortSize, ""}, {"field", SortName, "exif.iso"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			cache := newDirectoryListingCache()
			sorter := &FileSystemPanel{SortMode: tc.mode, FileFieldSort: tc.field, sortDirectionSetByAction: true}
			check := func(entries []*FileEntry) {
				t.Helper()
				expected := slices.Clone(entries)
				arrival := slices.Clone(entries)
				sorter.sortCatalogEntries(expected, now)
				for _, entry := range entries {
					entry.sourceOrder = 0
				}
				cache.sortLocalCatalog(sorter.sorter(), "large", entries, now)
				if !slices.Equal(entries, expected) {
					t.Fatal("returned stale rows or different order from a fresh sort")
				}
				for i, row := range arrival {
					var want uint64
					if tc.field != "" {
						want = uint64(i + 1)
					}
					if row.sourceOrder != want {
						t.Fatalf("source order = %d, want %d", row.sourceOrder, want)
					}
				}
			}
			check(directoryOrderFixture(count))
			original := cache.lastOrder
			cache.sortLocalCatalog(sorter.sorter(), "parent", directoryOrderFixture(10), now)
			current := directoryOrderFixture(count)
			current[0].IsHidden = true
			check(current)
			if original == nil || original != cache.lastOrder {
				t.Fatal("short round trip did not reuse verified order")
			}
			changed := directoryOrderFixture(count)
			switch tc.mode {
			case SortTime:
				changed[1].MTime = now
			case SortSize:
				changed[1].Size = 1 << 30
			default:
				changed[1].Name = "zz-last"
			}
			check(changed)
			changed = directoryOrderFixture(count)
			changed[count-1].IsDir = !changed[count-1].IsDir
			check(changed)
			sorter.SortReverse = true
			check(directoryOrderFixture(count))
			reversed := directoryOrderFixture(count)
			slices.Reverse(reversed)
			check(reversed)
			if tc.field != "" {
				mixed := directoryOrderFixture(count)
				mixed[0].Name = "aaa.jpg"
				mixed[11].Name = "zzz.txt"
				check(mixed)
				check(directoryOrderFixture(count))
				withFields := directoryOrderFixture(count)
				row := withFields[1]
				row.FileFieldsSourceKey, row.FileFieldsSourceVersion = "key", "v"
				row.FileFields = map[string]extui.FileFieldValue{
					tc.field: {Kind: extui.FileFieldInteger, State: extui.FileFieldKnown, Integer: 800},
				}
				check(withFields)
			}
		})
	}
}

func BenchmarkDirectoryOrderRoundTrip(b *testing.B) {
	original := directoryOrderFixture(32000)
	sorter := &FileSystemPanel{SortMode: SortName}
	for _, reuse := range []bool{false, true} {
		b.Run(fmt.Sprintf("reuse=%t", reuse), func(b *testing.B) {
			var cache *directoryListingCache
			if reuse {
				cache = newDirectoryListingCache()
			}
			now := time.Now()
			rows := slices.Clone(original)
			cache.sortLocalCatalog(sorter.sorter(), "large", rows, now)
			b.ReportAllocs()
			for b.Loop() {
				copy(rows, original)
				cache.sortLocalCatalog(sorter.sorter(), "large", rows, now)
			}
		})
	}
}
