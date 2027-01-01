package panel

import (
	"context"
	"errors"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
	"os"
	"path/filepath"
	"testing"
	"time"
)

type refreshReadResult struct {
	items []vfs.VFSItem
	err   error
}

type controlledRefreshVFS struct {
	*vfs.NullVFS
	currentPath string
	reads       chan chan refreshReadResult
}

func (v *controlledRefreshVFS) GetPath() string           { return v.currentPath }
func (v *controlledRefreshVFS) SetPath(path string) error { v.currentPath = path; return nil }
func (v *controlledRefreshVFS) IsAtRoot() bool            { return true }
func (v *controlledRefreshVFS) Stat(context.Context, string) (vfs.VFSItem, error) {
	return vfs.VFSItem{Name: "/", IsDir: true}, nil
}
func (v *controlledRefreshVFS) ReadDir(ctx context.Context, _ string, chunk func([]vfs.VFSItem)) error {
	reply := make(chan refreshReadResult, 1)
	select {
	case v.reads <- reply:
	case <-ctx.Done():
		return ctx.Err()
	}
	// Deliberately deliver a late result even when the consumer canceled it.
	result := <-reply
	chunk(result.items)
	return result.err
}

func TestSameDirectoryRefreshRejectsFailedAndSupersededResults(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	fs := &controlledRefreshVFS{NullVFS: vfs.NewNullVFS(0), currentPath: "/same", reads: make(chan chan refreshReadResult, 2)}
	nextRead := func() chan refreshReadResult {
		select {
		case reply := <-fs.reads:
			return reply
		case <-time.After(2 * time.Second):
			t.Fatal("directory read did not start")
			return nil
		}
	}
	result := func(name string, err error) refreshReadResult {
		return refreshReadResult{[]vfs.VFSItem{{Name: name, Revision: "v1"}}, err}
	}
	fp := NewFileSystemPanel(0, 0, 40, 20, fs)
	defer func() {
		if fp.CancelLoad != nil {
			fp.CancelLoad()
		}
	}()
	nextRead() <- result("keep.txt", nil)
	waitForLoad(t, fp)
	old := fp.Entries[0]
	fp.ReadDirectory()
	nextRead() <- result("partial.txt", errors.New("read failed"))
	waitForLoad(t, fp)
	if len(fp.Entries) != 1 || fp.Entries[0] != old {
		t.Fatal("failed refresh replaced the last good listing")
	}
	fp.ReadDirectory()
	stale := nextRead()
	if err := fs.SetPath("/next"); err != nil {
		t.Fatal(err)
	}
	fp.ReadDirectory()
	stale <- result("stale.txt", nil)
	nextRead() <- result("current.txt", nil)
	waitForLoad(t, fp)
	if len(fp.Entries) != 1 || fp.Entries[0].Name != "current.txt" {
		t.Fatalf("superseded result replaced navigation: %+v", fp.Entries)
	}
}

func TestDirectoryReconciliationRetainsUnchangedRows(t *testing.T) {
	a := &FileEntry{VFSItem: vfs.VFSItem{Name: "a", Size: 12, MTime: time.Unix(123, 0)}, Selected: true}
	b := &FileEntry{VFSItem: vfs.VFSItem{Name: "b", Size: 13, MTime: time.Unix(123, 0)}}
	fp := &FileSystemPanel{Entries: []*FileEntry{a, b}, SortMode: SortUnsorted, catalogRevision: 9}
	if fp.reconcileDirectoryEntries([]*FileEntry{{VFSItem: a.VFSItem}, {VFSItem: b.VFSItem}}) {
		t.Fatal("unchanged listing published a mutation")
	}
	if fp.Entries[0] != a || !fp.Entries[0].Selected {
		t.Fatal("lost entry/selection")
	}
	next := []*FileEntry{{VFSItem: vfs.VFSItem{Name: "new", Revision: "v1"}}, {VFSItem: b.VFSItem}}
	if !fp.reconcileDirectoryEntries(next) {
		t.Fatal("changed listing ignored")
	}
	if fp.Entries[1] != b {
		t.Fatal("survivor recreated")
	}
	ranges := fp.catalogRefreshDelta["ranges"].([]extui.M)
	if len(ranges) != 1 || ranges[0]["oldIndex"] != 1 || ranges[0]["index"] != 1 || ranges[0]["count"] != 1 {
		t.Fatalf("bad retained ranges: %#v", ranges)
	}
}

func TestDirectoryReconciliationDetectsOverwriteAndIgnoresAccessTime(t *testing.T) {
	item := vfs.VFSItem{Name: "a.png", Size: 12, MTime: time.Unix(123, 0)}
	accessed := item
	accessed.ATime = time.Now()
	if !sameDirectoryItem(item, accessed) {
		t.Fatal("preview access invalidates listing")
	}
	changed := item
	changed.Size++
	if sameDirectoryItem(item, changed) {
		t.Fatal("size change hidden")
	}
	changed = item
	changed.Revision = "new"
	if sameDirectoryItem(item, changed) {
		t.Fatal("provider content revision hidden")
	}
}

func TestDirectoryReconciliationUnknownVersionsAndCalculatedDirectories(t *testing.T) {
	unknown := &FileEntry{VFSItem: vfs.VFSItem{Name: "unknown.png"}}
	fp := &FileSystemPanel{Entries: []*FileEntry{unknown}}
	if !fp.reconcileDirectoryEntries([]*FileEntry{{VFSItem: unknown.VFSItem}}) {
		t.Fatal("unknown content version was reused across observations")
	}
	if ranges := fp.catalogRefreshDelta["ranges"].([]extui.M); len(ranges) != 0 {
		t.Fatal("unknown content was declared reusable")
	}
	dir := &FileEntry{VFSItem: vfs.VFSItem{Name: "dir", IsDir: true, Size: 1234, MTime: time.Unix(123, 0)}, SizeCalculated: true}
	fp.Entries = []*FileEntry{dir}
	next := dir.VFSItem
	next.Size = 0
	if fp.reconcileDirectoryEntries([]*FileEntry{{VFSItem: next}}) || fp.Entries[0] != dir {
		t.Fatal("unchanged directory lost its calculated size")
	}
}

func TestDirectoryReconciliationPreservesCursorAndClampsDeletedTail(t *testing.T) {
	item := func(name string) *FileEntry {
		return &FileEntry{VFSItem: vfs.VFSItem{Name: name, Revision: "v1"}}
	}
	fp := &FileSystemPanel{Entries: []*FileEntry{item("a"), item("b"), item("c")}, CursorIdx: 1}
	fp.reconcileDirectoryEntries([]*FileEntry{item("b"), item("c")})
	if fp.CursorIdx != 0 {
		t.Fatal("cursor did not follow surviving identity")
	}
	fp.CursorIdx = 1
	fp.reconcileDirectoryEntries([]*FileEntry{item("b")})
	if fp.CursorIdx != 0 {
		t.Fatal("deleted tail did not fall back to previous row")
	}
	fp.reconcileDirectoryEntries(nil)
	if fp.CursorIdx != 0 {
		t.Fatal("empty directory has an invalid cursor")
	}
}

func TestSameDirectoryRefreshKeepsActionDrivenDescendingSort(t *testing.T) {
	base := time.Date(2026, 10, 8, 12, 0, 0, 0, time.UTC)
	for _, test := range []struct {
		name string
		mode SortMode
	}{
		{name: "newest time first", mode: SortTime},
		{name: "largest size first", mode: SortSize},
	} {
		t.Run(test.name, func(t *testing.T) {
			item := func(name string, rank int) vfs.VFSItem {
				value := vfs.VFSItem{Name: name}
				if test.mode == SortTime {
					value.MTime = base.Add(time.Duration(rank) * time.Hour)
				} else {
					value.Size = int64(rank)
				}
				return value
			}
			panel := &FileSystemPanel{
				SortMode:                 test.mode,
				sortDirectionSetByAction: true,
				Entries: []*FileEntry{
					{VFSItem: vfs.VFSItem{Name: "..", IsDir: true}},
					{VFSItem: item("existing.jpg", 2)},
					{VFSItem: item("older.jpg", 1)},
				},
			}
			refreshed := []*FileEntry{
				{VFSItem: item("older.jpg", 1)},
				{VFSItem: item("newest.jpg", 3)},
				{VFSItem: item("existing.jpg", 2)},
				{VFSItem: vfs.VFSItem{Name: "..", IsDir: true}},
			}
			panel.sortCatalogEntries(refreshed, base.Add(3*time.Hour))
			if !panel.reconcileDirectoryEntries(refreshed) {
				t.Fatal("same-directory refresh ignored the inserted file")
			}

			want := []string{"..", "newest.jpg", "existing.jpg", "older.jpg"}
			for index, name := range want {
				if got := panel.Entries[index].Name; got != name {
					t.Fatalf("refreshed row %d = %q, want %q", index, got, name)
				}
			}
		})
	}
}

func TestSameDirectoryRefreshKeepsCatalogDuringReadAndNoOpRevision(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "keep.txt"), []byte("keep"), 0600); err != nil {
		t.Fatal(err)
	}
	fp := NewFileSystemPanel(0, 0, 40, 20, vfs.NewOSVFS(dir))
	defer func() {
		if fp.CancelLoad != nil {
			fp.CancelLoad()
		}
	}()
	waitForLoad(t, fp)
	waitForPanelCondition(t, "initial directory metadata", func() bool {
		for _, entry := range fp.Entries {
			if entry.Name == "keep.txt" {
				return entry.SizeKnown && entry.Size == 4
			}
		}
		return false
	})
	fp.updateSemanticRevisions()
	previous := append([]*FileEntry(nil), fp.Entries...)
	revision := fp.catalogRevision
	fp.ReadDirectory()
	if len(fp.Entries) != len(previous) || fp.catalogProvisional {
		t.Fatal("same-folder refresh exposed a placeholder")
	}
	if !fp.semanticCatalogCanBeDense() || fp.semanticLoading() {
		t.Error("background read downgraded the committed catalog to a loading page")
	}
	for i := range previous {
		if fp.Entries[i] != previous[i] {
			t.Fatal("refresh cleared displayed entries before completion")
		}
	}
	waitForLoad(t, fp)
	fp.updateSemanticRevisions()
	if fp.catalogRevision != revision {
		t.Fatalf("no-op refresh advanced catalog: %d -> %d", revision, fp.catalogRevision)
	}
	for i := range previous {
		if fp.Entries[i] != previous[i] {
			t.Fatalf("no-op refresh recreated entry %d: old=%+v new=%+v", i, previous[i], fp.Entries[i])
		}
	}
	if err := os.WriteFile(filepath.Join(dir, "new.txt"), []byte("new"), 0600); err != nil {
		t.Fatal(err)
	}
	fp.ReadDirectory()
	waitForLoad(t, fp)
	found := false
	for _, entry := range fp.Entries {
		if entry.Name == "new.txt" {
			found = true
		}
	}
	if !found {
		t.Fatal("refresh missed inserted file")
	}
}

func enableRefreshDeltas(t *testing.T) {
	t.Helper()
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	previousRows := semantic.SetPanelCatalogRowsEnabled(true)
	previousDelta := semantic.PanelCatalogDeltaEnabled.Swap(true)
	t.Cleanup(func() {
		semantic.SetPanelCatalogRowsEnabled(previousRows)
		semantic.PanelCatalogDeltaEnabled.Store(previousDelta)
	})
}

func TestSameDirectoryRefreshPublishesOnlyUnchangedFiles(t *testing.T) {
	enableRefreshDeltas(t)
	dir := t.TempDir()
	write := func(name, contents string) {
		t.Helper()
		if err := os.WriteFile(filepath.Join(dir, name), []byte(contents), 0600); err != nil {
			t.Fatal(err)
		}
	}
	write("tool.exe", "first")
	write("log.txt", "log")
	fp := NewFileSystemPanel(0, 0, 40, 20, vfs.NewOSVFS(dir))
	defer func() { fp.CancelLoad(); fp.unpublishSemanticMetadataSnapshot() }()
	waitForLoad(t, fp)
	before := fp.SemanticPanelModel(nil, 1, false)
	for _, changed := range []string{"log.txt", "tool.exe"} {
		old := append([]*FileEntry(nil), fp.Entries...)
		write(changed, "new contents")
		fp.ReadDirectory()
		waitForLoad(t, fp)
		after := fp.SemanticPanelModel(nil, 1, false)
		if after.CatalogDelta["baseCatalogRevision"] != before.CatalogRevision ||
			after.CatalogDelta["baseMetadataRevision"] != before.MetadataRevision {
			t.Fatalf("wrong refresh base for %s: %#v", changed, after.CatalogDelta)
		}
		retained := make(map[int]int)
		for _, span := range after.CatalogDelta["ranges"].([]extui.M) {
			for j := 0; j < span["count"].(int); j++ {
				retained[span["index"].(int)+j] = span["oldIndex"].(int) + j
			}
		}
		if len(fp.Entries) != len(old) || len(retained) != len(old)-1 {
			t.Fatalf("expected just one replacement for %s, retained %v", changed, retained)
		}
		for i, entry := range fp.Entries {
			previous, found := retained[i]
			if found != (entry.Name != changed) || (found && entry != old[previous]) {
				t.Fatalf("incorrect reuse of %s after writing %s", entry.Name, changed)
			}
		}
		before = after
	}
}

func TestRefreshPublishesOnlyVisibleChangesUnderFilter(t *testing.T) {
	enableRefreshDeltas(t)
	fs := &controlledRefreshVFS{NullVFS: vfs.NewNullVFS(0), currentPath: "/same", reads: make(chan chan refreshReadResult, 2)}
	fp := NewFileSystemPanel(0, 0, 40, 20, fs)
	defer func() { fp.CancelLoad(); fp.unpublishSemanticMetadataSnapshot() }()
	finish := func(names ...string) {
		var result refreshReadResult
		for _, name := range names {
			result.items = append(result.items, vfs.VFSItem{Name: name, Revision: "v1"})
		}
		select {
		case ch := <-fs.reads:
			ch <- result
		case <-time.After(2 * time.Second):
			t.Fatal("missing directory read")
		}
		waitForLoad(t, fp)
	}
	finish("app.exe", "other.txt")
	fp.autoFilterMode, fp.FastFindMode, fp.FastFindStr = true, true, "app"
	fp.refilterEntries()
	before := fp.SemanticPanelModel(nil, 1, false)
	old := fp.Entries[0]
	fp.ReadDirectory()
	finish("app.exe", "other2.txt")
	after := fp.SemanticPanelModel(nil, 1, false)
	if len(fp.Entries) != 1 || fp.Entries[0] != old || after.CatalogRevision != before.CatalogRevision ||
		len(fp.AllEntries()) != 2 || fp.AllEntries()[1].Name != "other2.txt" {
		t.Error("a hidden change reset the visible catalog or lost the full listing")
	}
	fp.ReadDirectory()
	finish("app.exe", "app2.exe", "other2.txt")
	after = fp.SemanticPanelModel(nil, 1, false)
	if after.CatalogDelta["baseCatalogRevision"] != before.CatalogRevision || len(fp.Entries) != 2 ||
		fp.Entries[0] != old || after.CatalogDelta["oldTotalCount"] != 1 {
		t.Fatalf("filtered refresh lost the surviving row: %#v", after.CatalogDelta)
	}
}

func TestOperationRefreshTargetsAndDeduplicatesPanels(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	dir, unrelated := t.TempDir(), t.TempDir()
	child := filepath.Join(dir, "test")
	if err := os.Mkdir(child, 0700); err != nil {
		t.Fatal(err)
	}
	pf := &PanelsFrame{}
	left := NewFileSystemPanel(0, 0, 40, 20, vfs.NewOSVFS(dir))
	right := NewFileSystemPanel(40, 0, 40, 20, vfs.NewOSVFS(unrelated))
	pf.Panels[0], pf.Panels[1] = left, right
	defer func() { left.CancelLoad(); right.CancelLoad() }()
	waitForLoad(t, left)
	waitForLoad(t, right)
	l, r := left.loadGeneration, right.loadGeneration
	refreshOperationViews(
		panelOperationLocation{pf, vfs.NewOSVFS(child), child},
		panelOperationLocation{pf, vfs.NewOSVFS(dir), dir},
	)
	if left.loadGeneration != l+1 || right.loadGeneration != r {
		t.Fatalf("expected one affected read and no unrelated read: left=%d right=%d", left.loadGeneration-l, right.loadGeneration-r)
	}
	waitForLoad(t, left)
}
