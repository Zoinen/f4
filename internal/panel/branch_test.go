package panel

import (
	"context"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestBranchViewReferences(t *testing.T) {
	root := t.TempDir()
	names := []string{"same.txt", "a/same.txt", "b/deep/same.txt"}
	for _, name := range names {
		path := filepath.Join(root, name)
		if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(name), 0o600); err != nil {
			t.Fatal(err)
		}
	}
	source := vfs.NewOSVFS(root)
	branch := newBranchPanel(source)
	if branch.store == GlobalTempPanelStore || !strings.Contains(branch.PanelTitle(""), root) {
		t.Fatal("expected a private branch titled with the source directory")
	}
	items := readTempPanelItems(t, branch)
	if len(items) != len(names) {
		t.Fatalf("got %d files, want %d", len(items), len(names))
	}
	var bytes int64
	for _, item := range items {
		if item.IsDir || !slices.Contains(names, item.Name) {
			t.Fatalf("unexpected branch entry %q", item.Name)
		}
		bytes += int64(len(item.Name))
		handle := branch.Join(branch.GetPath(), item.Name)
		src, path := branch.TransferIdentity(handle)
		if src != source || path != filepath.Join(root, item.Name) || branch.TransferName(handle, source) != "same.txt" {
			t.Fatalf("incorrect transfer for %q: %T %q", item.Name, src, path)
		}
		reader, err := branch.Open(t.Context(), handle)
		if err != nil {
			t.Fatal(err)
		}
		buf := make([]byte, len(item.Name))
		n, err := reader.Read(t.Context(), buf)
		_ = reader.Close()
		if err != nil || string(buf[:n]) != item.Name {
			t.Fatalf("opened %q, read %q, err %v", item.Name, buf[:n], err)
		}
	}
	stats, err := branch.CalculateTotal(t.Context(), nil)
	if err != nil || stats.Files != 3 || stats.Dirs != 0 || stats.Bytes != bytes {
		t.Fatalf("branch total = %+v, %v", stats, err)
	}
	paths, ok := branch.LocalPaths(names)
	if !ok || len(paths) != len(names) || paths[2] != filepath.Join(root, names[2]) {
		t.Fatalf("drag paths = %v, %v", paths, ok)
	}

	// Copying references to a numbered list must preserve their full identity
	// after the branch closes, even for files with matching names.
	saved := NewTempPanelVFS(nil, &TempPanelStore{}, 4)
	if err := saved.AddReferences(t.Context(), branch, names); err != nil {
		t.Fatal(err)
	}
	top := branch.Join(branch.GetPath(), names[0])
	branch.RemovePanelReferences([]string{top})
	if len(readTempPanelItems(t, branch)) != 2 || len(readTempPanelItems(t, saved)) != 3 {
		t.Fatal("removing a row should only hide it in this branch")
	}
	if _, err := os.Stat(filepath.Join(root, names[0])); err != nil {
		t.Fatal(err)
	}
	nested := branch.Join(branch.GetPath(), names[1])
	if err := branch.Rename(t.Context(), nested, branch.Join(branch.GetPath(), "renamed.txt")); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(root, "a", "renamed.txt")); err != nil {
		t.Fatal(err)
	}
	deep := branch.Join(branch.GetPath(), names[2])
	if err := branch.Remove(t.Context(), deep); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(root, names[2])); !os.IsNotExist(err) {
		t.Fatalf("delete did not remove the nested file: %v", err)
	}
	left := readTempPanelItems(t, branch)
	if len(left) != 1 || left[0].Name != "a/renamed.txt" || branch.Join(branch.GetPath(), left[0].Name) != nested {
		t.Fatalf("after rescan: %v", left)
	}
}

func TestBranchViewAddedReferenceParent(t *testing.T) {
	base := t.TempDir()
	root := filepath.Join(base, "start")
	other := filepath.Join(base, "other")
	for _, dir := range []string{root, other} {
		if err := os.Mkdir(dir, 0o700); err != nil {
			t.Fatal(err)
		}
	}
	file := filepath.Join(other, "report.txt")
	if err := os.WriteFile(file, nil, 0o600); err != nil {
		t.Fatal(err)
	}
	branch := newBranchPanel(vfs.NewOSVFS(root))
	if err := branch.AddReferences(t.Context(), vfs.NewOSVFS(other), []string{"report.txt"}); err != nil {
		t.Fatal(err)
	}
	if full, relative := branch.referenceParents(file); full != other || relative != filepath.Join("..", "other") {
		t.Fatalf("manually added reference: column %q, footer %q", full, relative)
	}
}

type branchTestVFS struct {
	vfs.VFS
	read func(context.Context, string, func([]vfs.VFSItem)) error
}

func (v branchTestVFS) ReadDir(ctx context.Context, path string, cb func([]vfs.VFSItem)) error {
	return v.read(ctx, path, cb)
}

// Neither a small first directory nor a partially full subsequent batch
// should have to wait for a slow descendant to finish before Qt can use it.
func TestBranchViewStreamsWhileSubfolderIsBlocked(t *testing.T) {
	for _, syncLoad := range []bool{false, true} {
		t.Run(fmt.Sprintf("sync=%v", syncLoad), func(t *testing.T) {
			oldSync := config.App.SyncPanelLoad
			oldRows := semantic.SetPanelCatalogRowsEnabled(true)
			oldDelta := semantic.PanelCatalogDeltaEnabled.Swap(true)
			t.Cleanup(func() {
				config.App.SyncPanelLoad = oldSync
				semantic.SetPanelCatalogRowsEnabled(oldRows)
				semantic.PanelCatalogDeltaEnabled.Store(oldDelta)
			})
			config.App.SyncPanelLoad = syncLoad
			pf, fp := livePanels(t)
			fp.SortMode, fp.SortReverse = SortName, false
			root := fp.Vfs.GetPath()
			releaseNext := make(chan struct{})
			releaseLast := make(chan struct{})
			source := branchTestVFS{VFS: fp.Vfs}
			source.read = func(ctx context.Context, path string, send func([]vfs.VFSItem)) error {
				if path == root {
					send([]vfs.VFSItem{{Name: "z.txt"}, {Name: "dir", IsDir: true}})
					return nil
				}
				select {
				case <-releaseNext:
					send([]vfs.VFSItem{{Name: "b.txt"}})
				case <-ctx.Done():
					return ctx.Err()
				}
				select {
				case <-releaseLast:
					send([]vfs.VFSItem{{Name: "a.txt"}})
					return nil
				case <-ctx.Done():
					return ctx.Err()
				}
			}
			pf.SwitchToVFS(fp, newBranchPanel(source))
			t.Cleanup(func() {
				fp.CancelLoad()
				fp.WaitForIdle()
			})
			awaitRows := func(count int) extui.PanelModel {
				t.Helper()
				waitForPanelCondition(t, "branch results before the scan finishes", func() bool {
					return len(fp.Entries) == count
				})
				model := fp.SemanticPanelModel(nil, pf.ActiveIdx, true)
				if !fp.IsLoading || model.Loading || model.CatalogProvisional || len(model.Entries) != count {
					t.Fatalf("scan=%t, Qt loading=%t, provisional=%t, rows=%d, want %d usable rows",
						fp.IsLoading, model.Loading, model.CatalogProvisional, len(model.Entries), count)
				}
				return model
			}
			first := awaitRows(2)
			if fp.Entries[1].Name != "z.txt" {
				t.Fatal("first file not published before descending")
			}
			fp.SetCursorIndex(1)
			fp.SetItemSelected(1, true)
			close(releaseNext)
			second := awaitRows(3)
			if row := second.Entries[2]; row.Name != "b.txt" || row.DisplayFields["branchParent"] != "dir" {
				t.Fatalf("unfinished branch scan sent %q in %v", row.Name, row.DisplayFields)
			}
			if first.CatalogDelta != nil || second.CatalogDelta["baseCatalogRevision"] != first.CatalogRevision ||
				second.Entries[1].EntryID != first.Entries[1].EntryID {
				t.Fatalf("scan replaced the first page: %#v", second.CatalogDelta)
			}
			if fp.GetRawSelectedName() != "z.txt" || !fp.IsNameSelected("z.txt") {
				t.Fatal("incoming files displaced the cursor or lost the selection")
			}
			if syncLoad {
				fp.ToggleAutoFilter()
				fp.FastFindStr = "*dir/"
				fp.updateAutoFilter()
			}
			close(releaseLast)
			waitForLoad(t, fp)
			if fp.branchRows != nil {
				t.Fatal("completed scan retained its page tracking map")
			}
			if syncLoad {
				if len(fp.Entries) != 3 || len(fp.AllEntries()) != 4 || !fp.SelectedItems["z.txt"] {
					t.Fatal("filter lost a matching batch or discarded a hidden mark")
				}
				fp.ExitFastFind()
			}
			if len(fp.Entries) != 4 || fp.Entries[1].Name != "dir/a.txt" || fp.Entries[2].Name != "dir/b.txt" ||
				(!syncLoad && fp.GetRawSelectedName() != "z.txt") || !fp.IsNameSelected("z.txt") {
				t.Fatalf("final sort lost rows, cursor or marks: %v", fp.GetSelectedNames())
			}
		})
	}
}

func TestBranchViewSortsByFilenameThenParent(t *testing.T) {
	pf, fp := livePanels(t)
	root := fp.Vfs.GetPath()
	files := []string{"z/alpha.txt", "a/beta.txt", "report.txt", "a/report.txt", "z/report.txt", "b/gamma.log"}
	for _, name := range files {
		path := filepath.Join(root, name)
		if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, nil, 0o600); err != nil {
			t.Fatal(err)
		}
	}
	check := func(want ...string) {
		t.Helper()
		got := make([]string, len(fp.Entries))
		for i, entry := range fp.Entries {
			got[i] = entry.Name
		}
		if !slices.Equal(got, want) {
			t.Fatalf("branch order = %q, want %q", got, want)
		}
	}
	fp.SortMode, fp.SortReverse = SortExt, false
	pf.ToggleBranchView()
	waitForLoad(t, fp)
	check("..", "b/gamma.log", "z/alpha.txt", "a/beta.txt", "report.txt", "a/report.txt", "z/report.txt")
	fp.SetCursorIndex(5)
	fp.SetItemSelected(5, true)
	fp.SetSortMode(SortName)
	check("..", "z/alpha.txt", "a/beta.txt", "b/gamma.log", "report.txt", "a/report.txt", "z/report.txt")
	fp.SetSortMode(SortName)
	check("..", "z/report.txt", "a/report.txt", "report.txt", "b/gamma.log", "a/beta.txt", "z/alpha.txt")
	if err := os.WriteFile(filepath.Join(root, "a", "zulu.txt"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	fp.ReadDirectory()
	waitForLoad(t, fp)
	check("..", "a/zulu.txt", "z/report.txt", "a/report.txt", "report.txt", "b/gamma.log", "a/beta.txt", "z/alpha.txt")
	if fp.GetRawSelectedName() != "a/report.txt" || !fp.IsNameSelected("a/report.txt") || fp.IsNameSelected("z/report.txt") {
		t.Fatal("sorting or refreshing confused two files with the same name")
	}
}

func TestBranchViewSortSettings(t *testing.T) {
	for _, tc := range []struct {
		name              string
		mode              SortMode
		numeric, selected bool
		group             GroupMode
		want              []int
	}{
		{name: "name", mode: SortName, want: []int{2, 1, 0, 3}},
		{name: "numeric", mode: SortName, numeric: true, want: []int{2, 0, 1, 3}},
		{name: "size", mode: SortSize, want: []int{3, 2, 1, 0}},
		{name: "time", mode: SortTime, want: []int{3, 2, 1, 0}},
		{name: "selected first", mode: SortName, selected: true, want: []int{3, 2, 1, 0}},
		{name: "name groups", mode: SortName, group: GroupName, want: []int{2, 1, 0, 3}},
		{name: "unsorted", mode: SortUnsorted, want: []int{0, 1, 2, 3}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			old := config.App.SortNumeric
			t.Cleanup(func() { config.App.SortNumeric = old })
			config.App.SortNumeric = tc.numeric
			fp := FileSystemPanel{
				Vfs:      newBranchPanel(vfs.NewOSVFS(t.TempDir())),
				SortMode: tc.mode, SortSelectedFirst: tc.selected, GroupBy: tc.group,
				sortDirectionSetByAction: true,
			}
			names := []string{"a/file2.txt", "b/file10.txt", "z/alpha.txt", "c/zulu.txt"}
			entries := make([]*FileEntry, len(names))
			for i, name := range names {
				entries[i] = &FileEntry{VFSItem: vfs.VFSItem{Name: name, Size: 1}}
			}
			entries[3].Selected = true
			entries[3].Size = 2
			entries[3].MTime = time.Unix(100, 0)
			fp.sortCatalogEntries(entries, time.Now())
			for i, index := range tc.want {
				if got := entries[i].Name; got != names[index] {
					t.Fatalf("row %d = %q, want %q", i, got, names[index])
				}
			}
		})
	}
}

func TestBranchViewLargeSortMatchesPanelOrder(t *testing.T) {
	old := config.App.SortNumeric
	t.Cleanup(func() { config.App.SortNumeric = old })
	config.App.SortNumeric = false
	fp := FileSystemPanel{Vfs: newBranchPanel(vfs.NewOSVFS(t.TempDir())), SortMode: SortExt}
	// Each sorted run contains the same filenames under a different parent.
	// The merge has to interleave them, with root files first on a tie.
	const count = 3000
	for _, parent := range []string{"z/", "a/sub/", ""} {
		for i := count - 1; i >= 0; i-- {
			name := fmt.Sprintf("%sfile%04d.txt", parent, i)
			fp.Entries = append(fp.Entries, &FileEntry{VFSItem: vfs.VFSItem{Name: name}})
		}
	}
	fp.sortCatalogEntries(fp.Entries, time.Now())
	for i := range count {
		for j, parent := range []string{"", "a/sub/", "z/"} {
			want := fmt.Sprintf("%sfile%04d.txt", parent, i)
			if got := fp.Entries[3*i+j].Name; got != want {
				t.Fatalf("row %d = %q, want %q", 3*i+j, got, want)
			}
		}
	}
	ascending := slices.Clone(fp.Entries)
	fp.SortReverse = true
	fp.SortEntries()
	slices.Reverse(ascending)
	if !slices.Equal(fp.Entries, ascending) {
		t.Fatal("manual reverse sort disagrees with catalog sort")
	}
}

func TestBranchViewPreservesPublishedRows(t *testing.T) {
	pf, fp := livePanels(t)
	oldRows := semantic.SetPanelCatalogRowsEnabled(true)
	oldDelta := semantic.PanelCatalogDeltaEnabled.Swap(true)
	t.Cleanup(func() {
		semantic.SetPanelCatalogRowsEnabled(oldRows)
		semantic.PanelCatalogDeltaEnabled.Store(oldDelta)
	})
	fp.Vfs = newBranchPanel(fp.Vfs)
	fp.IsLoading, fp.committedListingVFS = true, nil
	fp.SortMode, fp.SortReverse = SortName, false
	entry := func(name string) *FileEntry {
		return &FileEntry{VFSItem: vfs.VFSItem{Name: name}}
	}
	files := make([]*FileEntry, 2*completePanelCatalogRowsLimit)
	for i := range files {
		files[i] = entry(fmt.Sprintf("a/z%04d.txt", i))
	}
	fp.appendBranchEntries(files, true, true)
	fp.SetCursorIndex(len(files) / 2)
	fp.SetItemSelected(fp.GetCursorIndex(), true)
	before := fp.SemanticPanelModel(nil, pf.ActiveIdx, true)
	if !before.CatalogRowsDeferred || before.CatalogDelta != nil || before.DisplayTop == 0 {
		t.Fatal("expected a fresh sparse branch scrolled away from the first page")
	}
	if _, ok := BuildLivePanelCatalogRows(before.ID, before.Path, before.CatalogRevision, 100, 8); !ok {
		t.Fatal("failed to materialize a second page away from the cursor")
	}
	for _, name := range []string{"a.txt", "b.txt", "c.txt"} {
		fp.appendBranchEntries([]*FileEntry{entry(name)}, false, true)
		after := fp.SemanticPanelModel(nil, pf.ActiveIdx, true)
		delta := after.CatalogDelta
		ranges, _ := delta["ranges"].([]extui.M)
		if delta["baseCatalogRevision"] != before.CatalogRevision ||
			delta["baseMetadataRevision"] != before.MetadataRevision ||
			delta["oldTotalCount"] != before.TotalCount || len(ranges) != 1 ||
			ranges[0]["index"] != 0 || ranges[0]["oldIndex"] != 0 || ranges[0]["count"] != before.TotalCount {
			t.Fatalf("append did not retain the entire previous catalog: %#v", delta)
		}
		if after.TotalCount != before.TotalCount+1 || after.CursorEntryID != before.CursorEntryID ||
			after.Cursor != before.Cursor || after.DisplayTop != before.DisplayTop || after.SelectedCount != 1 {
			t.Fatal("append changed the visible position or selection")
		}
		before = after
	}
	fp.finishBranchListing()
	fp.IsLoading = false
	fp.Refresh()
	after := fp.SemanticPanelModel(nil, pf.ActiveIdx, true)
	if after.CursorEntryID != before.CursorEntryID || after.Cursor != before.Cursor+3 ||
		after.DisplayTop != before.DisplayTop+3 || after.CatalogDelta["baseCatalogRevision"] != before.CatalogRevision {
		t.Fatalf("completion lost the focused file, its viewport offset or the previous revision: %#v", after.CatalogDelta)
	}
	moved := map[int]int{}
	for _, span := range after.CatalogDelta["ranges"].([]extui.M) {
		for i := 0; i < span["count"].(int); i++ {
			moved[span["oldIndex"].(int)+i] = span["index"].(int) + i
		}
	}
	if moved[before.Cursor] != after.Cursor || moved[100] != 103 || moved[107] != 110 ||
		len(moved) != len(before.Entries)+8 {
		t.Fatalf("final sort should remap just the materialized pages: %v", moved)
	}
}

func TestBranchViewReturnDoesNotWaitForStalledScan(t *testing.T) {
	pf, fp := livePanels(t)
	parent := fp.Vfs
	stalled, release := make(chan struct{}), make(chan struct{})
	source := branchTestVFS{VFS: parent}
	source.read = func(ctx context.Context, path string, send func([]vfs.VFSItem)) error {
		send([]vfs.VFSItem{{Name: "early"}})
		send([]vfs.VFSItem{{Name: "pending"}})
		close(stalled)
		<-release // Model an OS directory call that has not observed cancellation yet.
		send([]vfs.VFSItem{{Name: "late"}})
		return nil
	}
	defer close(release)
	pf.SwitchToVFS(fp, newBranchPanel(source))
	waitForPanelSignal(t, stalled, "blocked directory read")
	waitForPanelCondition(t, "first file", func() bool { return len(fp.Entries) >= 2 })
	pf.ToggleBranchView()
	waitForLoad(t, fp)
	if fp.Vfs != parent || len(fp.Entries) != 1 || fp.Entries[0].Name != ".." {
		t.Fatal("cancelled scan replaced the parent directory")
	}
}

func TestBranchViewHiddenAndDirectoryLinks(t *testing.T) {
	root := t.TempDir()
	disk := vfs.NewOSVFS(root)
	source := branchTestVFS{VFS: disk}
	source.read = func(ctx context.Context, path string, cb func([]vfs.VFSItem)) error {
		if vfs.ElevationAllowed(ctx) {
			t.Error("recursive scan must not prompt for elevation")
		}
		switch path {
		case root:
			cb([]vfs.VFSItem{
				{Name: ".", IsDir: true}, {Name: "..", IsDir: true},
				{Name: "loop", IsDir: true, IsSymlink: true}, {Name: "locked", IsDir: true},
				{Name: "private", IsDir: true, IsHidden: true}, {Name: "secret", IsHidden: true},
				{Name: "link", IsSymlink: true}, {Name: "visible"},
			})
		case disk.Join(root, "locked"):
			return os.ErrPermission
		case disk.Join(root, "private"):
			cb([]vfs.VFSItem{{Name: "nested"}})
		default:
			t.Fatalf("followed directory link or parent: %q", path)
		}
		return nil
	}
	branch := newBranchPanel(source)
	for _, tc := range []struct {
		hidden bool
		want   []string
	}{
		{false, []string{"link", "visible"}},
		{true, []string{"secret", "link", "visible", "private/nested"}},
		{false, []string{"link", "visible"}},
	} {
		var got []string
		err := branch.readDir(t.Context(), branch.GetPath(), tc.hidden, func(items []vfs.VFSItem) {
			for _, item := range items {
				got = append(got, item.Name)
			}
		})
		if err != nil || !slices.Equal(got, tc.want) {
			t.Fatalf("show hidden %v: got %q, %v, want %q", tc.hidden, got, err, tc.want)
		}
	}
}

func TestBranchViewCancellationAndRefresh(t *testing.T) {
	root := t.TempDir()
	source := branchTestVFS{VFS: vfs.NewOSVFS(root)}
	files := []vfs.VFSItem{{Name: "first"}, {Name: "keep"}}
	source.read = func(ctx context.Context, path string, cb func([]vfs.VFSItem)) error {
		cb(files)
		return ctx.Err()
	}
	branch := newBranchPanel(source)
	readTempPanelItems(t, branch)
	first := branch.Join(branch.GetPath(), "first")
	keep := branch.Join(branch.GetPath(), "keep")
	files = make([]vfs.VFSItem, 1024)
	for i := range files {
		files[i].Name = fmt.Sprintf("file%d", i)
	}
	ctx, cancel := context.WithCancel(t.Context())
	defer cancel()
	count := 0
	err := branch.ReadDir(ctx, branch.GetPath(), func(items []vfs.VFSItem) {
		count += len(items)
		if _, _, _, ok := branch.Resolve(branch.Join(branch.GetPath(), items[0].Name)); !ok {
			t.Fatal("published a file before its handle was available")
		}
		cancel()
	})
	if !errors.Is(err, context.Canceled) || count == 0 || count == len(files) {
		t.Fatalf("cancelled scan published %d files with err %v", count, err)
	}
	files = []vfs.VFSItem{{Name: "keep"}, {Name: "new"}}
	readTempPanelItems(t, branch)
	if _, _, _, ok := branch.Resolve(first); ok || branch.Join(branch.GetPath(), "keep") != keep {
		t.Fatal("rescan recycled a stale handle or changed an unchanged file")
	}
}

func TestBranchViewEmptyParentNavigation(t *testing.T) {
	pf, fsp := livePanels(t)
	parent := fsp.Vfs
	pf.ToggleBranchView()
	waitForLoad(t, fsp)
	if !pf.BranchViewActive() || len(fsp.Entries) != 1 || fsp.GetRawSelectedName() != ".." {
		t.Fatalf("empty branch should offer a parent row: %v", fsp.Entries)
	}
	pf.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN})
	waitForLoad(t, fsp)
	if fsp.Vfs != parent {
		t.Fatal("Enter on .. did not restore the source panel")
	}
}

func TestBranchViewQtCatalog(t *testing.T) {
	pf, fsp := livePanels(t)
	root := fsp.Vfs.GetPath()
	dir := filepath.Join(root, "release.1")
	if err := os.Mkdir(dir, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "README"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	old := config.App.SeparateFileExtensions
	t.Cleanup(func() { config.App.SeparateFileExtensions = old })
	config.App.SeparateFileExtensions = true
	pf.ToggleBranchView()
	waitForLoad(t, fsp)
	model := fsp.SemanticPanelModel(&vtui.SemanticContext{Width: 100, Height: 30}, pf.ActiveIdx, true)
	if !strings.Contains(model.Title, root) || len(model.Entries) != 2 || model.Entries[1].Name != "README" {
		t.Fatalf("Qt branch title %q and rows %v", model.Title, model.Entries)
	}
	base, ext := fsp.Entries[1].catalogNameParts()
	if base != "README" || ext != "" {
		t.Fatalf("directory dot split the filename into %q and extension %q", base, ext)
	}
}

func TestBranchViewFilenameAndParent(t *testing.T) {
	for _, paged := range []bool{false, true} {
		t.Run(fmt.Sprintf("paged=%v", paged), func(t *testing.T) {
			oldRows := semantic.SetPanelCatalogRowsEnabled(paged)
			oldExt := config.App.SeparateFileExtensions
			t.Cleanup(func() {
				semantic.SetPanelCatalogRowsEnabled(oldRows)
				config.App.SeparateFileExtensions = oldExt
			})
			config.App.SeparateFileExtensions = true
			pf, fp := livePanels(t)
			root := fp.Vfs.GetPath()
			dirs := []string{root, filepath.Join(root, "first"), filepath.Join(root, "second", "nested")}
			parents := []string{".", "first", filepath.Join("second", "nested")}
			for _, dir := range dirs {
				if err := os.MkdirAll(dir, 0o700); err != nil {
					t.Fatal(err)
				}
				if err := os.WriteFile(filepath.Join(dir, "report.txt"), nil, 0o600); err != nil {
					t.Fatal(err)
				}
			}
			fp.SortMode, fp.SortReverse = SortName, false
			pf.ToggleBranchView()
			waitForLoad(t, fp)
			fp.SetGalleryLayout(GalleryLayoutDetails, 0)
			model := fp.SemanticPanelModel(nil, pf.ActiveIdx, true)
			for _, col := range model.GalleryColumns {
				if col.ID == "path" {
					t.Fatal("Path must be opt-in")
				}
			}
			if len(model.Entries) != 4 || model.Entries[0].DisplayFields["branchParent"] != nil ||
				model.Entries[0].DisplayFields["path"] != nil {
				t.Fatal("expected a parent navigation row with no file path and three reports")
			}
			seen := map[string]bool{}
			for i, dir := range dirs {
				row := model.Entries[i+1]
				if row.Name != "report.txt" || row.DisplayBaseName != "report" || row.DisplayExtension != "txt" ||
					row.DisplayFields["branchParent"] != parents[i] || row.DisplayFields["path"] != nil {
					t.Errorf("row %d: name=%q split=%q/%q fields=%v, want report.txt in %q",
						i, row.Name, row.DisplayBaseName, row.DisplayExtension, row.DisplayFields, parents[i])
				}
				if row.EntryID == "" || seen[row.EntryID] {
					t.Fatal("duplicate names must retain distinct entry IDs")
				}
				seen[row.EntryID] = true
				_, path, _, ok := fp.Vfs.(*TempPanelVFS).Resolve(row.Path)
				if !ok || path != filepath.Join(dir, "report.txt") {
					t.Fatalf("row %d resolved to %q", i, path)
				}
			}
			fp.SetCursorIndex(3)
			fp.SetItemSelected(2, true)
			if !fp.SetDetailsColumns([]FileFieldColumn{{FieldID: "name"}, {FieldID: "path", Width: 32}}) {
				t.Fatal("rejected Path column")
			}
			after := fp.SemanticPanelModel(nil, pf.ActiveIdx, true)
			if len(after.GalleryColumns) != 2 || after.GalleryColumns[1].Role != "path" || after.GalleryColumns[1].Width != 32 ||
				after.CursorEntryID != model.Entries[3].EntryID || !after.Entries[2].Selected || after.Entries[3].Selected {
				t.Fatal("enabling Path changed cursor or mark, or lost column settings")
			}
			if after.CatalogRevision == model.CatalogRevision {
				t.Fatal("enabling Path must refresh the rows with their full paths")
			}
			for i, dir := range dirs {
				fields := after.Entries[i+1].DisplayFields
				if fields["path"] != dir || fields["branchParent"] != parents[i] {
					t.Errorf("row %d: expected column %q and footer %q, got %v", i, dir, parents[i], fields)
				}
			}
			if paged {
				rows, _, ok := fp.semanticPagedRows(3, 1)
				if !ok || len(rows) != 1 || rows[0].Name != "report.txt" || rows[0].DisplayFields["path"] != dirs[2] ||
					rows[0].DisplayFields["branchParent"] != parents[2] {
					t.Fatal("deferred row lost its filename or parent")
				}
			}
			fp.ToggleAutoFilter()
			fp.FastFindStr = "report"
			fp.updateAutoFilter()
			if len(fp.Entries) != 4 {
				t.Fatal("filename filter did not match all three reports")
			}
			fp.FastFindStr = "*nested"
			fp.updateAutoFilter()
			if len(fp.Entries) != 1 {
				t.Fatal("filename filter matched the hidden directory prefix")
			}
			fp.ExitFastFind()
		})
	}
}
