package panel

import (
	"context"
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/vfs"
)

func TestNumericSortPanelSources(t *testing.T) {
	old := config.App.SortNumeric
	oldRows := semantic.SetPanelCatalogRowsEnabled(true)
	t.Cleanup(func() {
		config.App.SortNumeric = old
		semantic.SetPanelCatalogRowsEnabled(oldRows)
	})
	for _, source := range []string{"disk", "temporary", "virtual", "branch"} {
		t.Run(source, func(t *testing.T) {
			config.App.SortNumeric = true
			pf, fp := livePanels(t)
			fp.SortMode, fp.SortReverse = SortName, false
			root := fp.Vfs.GetPath()
			original := []string{"file10.txt", "file1.txt", "file2.txt"}
			for _, name := range original {
				if err := os.WriteFile(filepath.Join(root, name), nil, 0600); err != nil {
					t.Fatal(err)
				}
			}
			switch source {
			case "disk":
				fp.ReadDirectory()
			case "temporary":
				tmp := NewTempPanelVFS(nil, &TempPanelStore{}, 3)
				if err := tmp.AddReferences(t.Context(), fp.Vfs, original); err != nil {
					t.Fatal(err)
				}
				pf.SwitchToVFS(fp, tmp)
			case "branch":
				pf.ToggleBranchView()
			case "virtual":
				// Opaque plugin handles have a different order than their labels.
				fs := &branchTestVFS{VFS: vfs.NewOSVFS(root)}
				fs.read = func(ctx context.Context, path string, send func([]vfs.VFSItem)) error {
					for i, name := range original {
						send([]vfs.VFSItem{{Name: fmt.Sprintf("id%d", i), DisplayName: name}})
					}
					return nil
				}
				pf.SwitchToVFS(fp, fs)
			}
			check := func(stage string, want ...string) {
				t.Helper()
				waitForLoad(t, fp)
				var got []string
				for _, e := range fp.Entries {
					if e.Name != ".." {
						got = append(got, filepath.Base(e.visibleName()))
					}
				}
				if !slices.Equal(got, want) {
					t.Errorf("%s: got %q, want %q", stage, got, want)
				}
			}
			check("open", "file1.txt", "file2.txt", "file10.txt")
			fp.SetSortMode(SortExt)
			check("extension ties", "file1.txt", "file2.txt", "file10.txt")
			fp.SetSortMode(SortName)
			check("manual", "file1.txt", "file2.txt", "file10.txt")
			fp.ReadDirectory()
			check("refresh", "file1.txt", "file2.txt", "file10.txt")
			fp.SetSortMode(SortName)
			check("descending", "file10.txt", "file2.txt", "file1.txt")
			config.App.SortNumeric = false
			fp.SetSortMode(SortName)
			check("disabled", "file1.txt", "file10.txt", "file2.txt")
		})
	}
}

func TestNumericSortCatalogTieBreaks(t *testing.T) {
	old := config.App.SortNumeric
	config.App.SortNumeric = true
	t.Cleanup(func() { config.App.SortNumeric = old })
	for _, size := range []int{2, 9007} {
		for _, mode := range []SortMode{SortName, SortExt, SortSize, SortTime} {
			t.Run(fmt.Sprintf("%d/mode=%d", size, mode), func(t *testing.T) {
				fp := &FileSystemPanel{SortMode: mode}
				rows := make([]*FileEntry, size)
				for i := range rows {
					n := i*7919%size + 2
					if size == 2 && i == 1 {
						n = 10
					}
					name := fmt.Sprintf("item%d.txt", n)
					if mode == SortExt {
						name = fmt.Sprintf("part.%d", n)
					}
					rows[i] = &FileEntry{VFSItem: vfs.VFSItem{Name: name}}
				}
				fp.sortCatalogEntries(rows, time.Now())
				for i, entry := range rows {
					n := i + 2
					if size == 2 && i == 1 {
						n = 10
					}
					want := fmt.Sprintf("item%d.txt", n)
					if mode == SortExt {
						want = fmt.Sprintf("part.%d", n)
					}
					if entry.Name != want {
						t.Fatalf("row %d: %s, want %s", i, entry.Name, want)
					}
				}
			})
		}
	}
}

func TestNumericSortWindowAndCatalogAgree(t *testing.T) {
	old := config.App.SortNumeric
	t.Cleanup(func() { config.App.SortNumeric = old })
	for _, tc := range []struct {
		name  string
		names []string
	}{
		{"ascii", []string{"file8", "file02", "file2", "!1", "_1", "5", "File20", "file2a"}},
		{"unicode", []string{"a10", "Ä2", "é8", "É08", "é8", "ёлка11", "Ёлка2", "文件2", "文件11", "x9"}},
		{"prefix", []string{"Фото 23.jpg", "Фото 10.jpg", "Фото 2.jpg", "Фото 002.jpg", "Фото 2.1.jpg"}},
		{"different prefixes", []string{"file11", "file1", "file10", "file12", "file2", "file"}},
		{"huge", []string{"v" + strings.Repeat("9", 300), "v1" + strings.Repeat("0", 300), "v0001", "v123456789"}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			for _, enabled := range []bool{false, true} {
				config.App.SortNumeric = enabled
				fp := &FileSystemPanel{SortMode: SortName}
				order := fp.sorter()
				key := order.windowNameKey()
				rows := []*FileEntry{{VFSItem: vfs.VFSItem{Name: "..", IsDir: true}}}
				for _, name := range tc.names {
					rows = append(rows, &FileEntry{VFSItem: vfs.VFSItem{Name: name}})
				}
				want := slices.Clone(rows)
				slices.SortFunc(want, order.compareEntryOrder)
				order.sortEntriesByPreparedName(rows)
				if !slices.Equal(rows, want) {
					t.Fatalf("numeric=%t: prepared order differs from direct comparison", enabled)
				}
				for i := 2; i < len(rows); i++ {
					a, b := rows[i-1].Name, rows[i].Name
					if c := strings.Compare(key(a), key(b)); c > 0 || c == 0 && a > b {
						t.Fatalf("numeric=%t: first page reverses %q and %q", enabled, a, b)
					}
				}
			}
		})
	}
}

func TestNumericSortTreeAndHints(t *testing.T) {
	old := config.App.SortNumeric
	t.Cleanup(func() { config.App.SortNumeric = old })
	dir := t.TempDir()
	for _, name := range []string{"dir10", "dir2"} {
		if err := os.Mkdir(filepath.Join(dir, name), 0700); err != nil {
			t.Fatal(err)
		}
	}
	for _, tc := range []struct {
		name    string
		numeric bool
		first   string
	}{{"numeric", true, "dir2"}, {"plain", false, "dir10"}} {
		t.Run(tc.name, func(t *testing.T) {
			config.App.SortNumeric = tc.numeric
			tree := scanChildDirs(dir)
			hints := PathHintItems(vfs.NewOSVFS(dir), "./", 0, 2)
			if len(tree) != 2 || tree[0].Name != tc.first || len(hints) != 2 || hints[0].Text != "./"+tc.first+"/" {
				t.Fatalf("wanted %q first, tree %v, hints %v", tc.first, tree, hints)
			}
		})
	}
}

func TestNumericSortFastFindDigitPrefix(t *testing.T) {
	old := config.App.SortNumeric
	config.App.SortNumeric = true
	t.Cleanup(func() { config.App.SortNumeric = old })
	_, fp := livePanels(t)
	rows := make([]*FileEntry, fastFindBinarySearchMinimumRows+100)
	for i := range rows {
		rows[i] = &FileEntry{VFSItem: vfs.VFSItem{Name: fmt.Sprintf("a%d", i)}}
	}
	fp.setEntries(rows)
	fp.SortMode, fp.SortReverse = SortName, false
	fp.FastFindMode, fp.FastFindStr = true, "a1"
	fp.SetCursorIndex(1)
	fp.doFastFind(1)
	if fp.GetRawSelectedName() != "a10" {
		t.Fatalf("next numeric prefix = %q", fp.GetRawSelectedName())
	}
}
