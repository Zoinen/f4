//go:build integration

package app

import (
	"archive/zip"
	"os"
	"path/filepath"
	"slices"
	"testing"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	archiveplugin "github.com/unxed/f4/plugins/archive"
)

// Both sides must pick up a global settings change, including an archive
// whose member order on disk happens to match the old text sort.
func TestNumericSortArchiveAndDisk(t *testing.T) {
	old := config.App.SortNumeric
	t.Cleanup(func() { config.App.SortNumeric = old })
	config.App.SortNumeric = false
	root := t.TempDir()
	path := filepath.Join(t.TempDir(), "sample.zip")
	f, err := os.Create(path)
	if err != nil {
		t.Fatal(err)
	}
	w := zip.NewWriter(f)
	for _, name := range []string{"part1", "part10", "part2"} {
		if _, err := w.Create(name); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(filepath.Join(root, name), nil, 0600); err != nil {
			t.Fatal(err)
		}
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	if err := f.Close(); err != nil {
		t.Fatal(err)
	}

	pf := setupComparePanels(t, root, root)
	active, passive := pf.GetActivePanel(), pf.GetInactivePanel()
	fs, err := archiveplugin.NewArchiveVFS(active.Vfs, path)
	if err != nil {
		t.Fatal(err)
	}
	pf.SwitchToVFS(active, fs)
	paneltest.WaitForLoad(t, active)
	for _, fp := range []*panel.FileSystemPanel{active, passive} {
		fp.SortMode, fp.SortReverse = panel.SortName, false
	}
	check := func(want ...string) {
		t.Helper()
		for _, fp := range []*panel.FileSystemPanel{active, passive} {
			paneltest.WaitForLoad(t, fp)
			var got []string
			for _, e := range fp.Entries {
				if e.Name != ".." {
					got = append(got, e.Name)
				}
			}
			if !slices.Equal(got, want) {
				t.Errorf("%T: got %q, want %q", fp.Vfs, got, want)
			}
		}
	}
	check("part1", "part10", "part2")
	for _, enabled := range []bool{true, false} {
		before := config.App
		config.App.SortNumeric = enabled
		settingsHost{}.ApplyRuntime(before, []string{"SortNumeric"})
		if enabled {
			check("part1", "part2", "part10")
		} else {
			check("part1", "part10", "part2")
		}
	}
}
