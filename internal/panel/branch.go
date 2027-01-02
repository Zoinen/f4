package panel

import (
	"context"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"time"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// A branch is a private temporary panel. Keep its scanned files separate
// from manually added references, which survive a rescan. The store's lock
// protects both indexes and the set of references removed with F7.
type directoryBranch struct {
	source   vfs.VFS
	root     string
	byName   map[string]uint64
	files    map[uint64]branchFile
	excluded map[string]bool
}

type branchFile struct {
	name string // relative to the branch root, unique even for equal basenames
	path string // native path on the source VFS
}

func (t *TempPanelVFS) branch() *directoryBranch {
	if t == nil || t.store == nil {
		return nil
	}
	return t.store.branch
}

func (fp *FileSystemPanel) isBranchListing() bool {
	t, ok := fp.Vfs.(*TempPanelVFS)
	return ok && t.branch() != nil && t.GetPath() == t.root()
}

// The Path column uses the original folder. For the branch footer, the
// scanner already recorded the path from the starting folder in display.
func (t *TempPanelVFS) referenceParents(name string) (full, relative string) {
	ref, ok := t.store.referenceByDisplay(t.slot, name)
	if !ok {
		return "", ""
	}
	full = ref.Source.Dir(ref.path)
	if ref.inBranch {
		return full, ref.Source.Dir(ref.display)
	}
	if b := t.branch(); b != nil {
		// Manually added references can come from another drive or VFS.
		if _, local := ref.Source.(*vfs.OSVFS); local {
			if dir, err := filepath.Rel(b.root, full); err == nil {
				return full, dir
			}
		}
		return full, full
	}
	return full, ""
}

// Branch labels always use '/' between components, even on Windows. The
// original label remains the identity used by the cursor and file operations.
func branchNameParts(label string) (name, parent string) {
	if i := strings.LastIndexByte(label, '/'); i >= 0 {
		return label[i+1:], label[:i]
	}
	return label, ""
}

func compareBranchNames(left, right string, compare func(string, string) int) int {
	a, parentA := branchNameParts(left)
	b, parentB := branchNameParts(right)
	if n := compare(a, b); n != 0 {
		return n
	}
	return compare(parentA, parentB)
}

func newBranchPanel(source vfs.VFS) *TempPanelVFS {
	store := &TempPanelStore{branch: &directoryBranch{
		source:   source,
		root:     source.GetPath(),
		byName:   make(map[string]uint64),
		files:    make(map[uint64]branchFile),
		excluded: make(map[string]bool),
	}}
	return NewTempPanelVFS(nil, store, 0)
}

func (b *directoryBranch) reference(id uint64) (tempPanelReference, bool) {
	file, ok := b.files[id]
	if !ok {
		return tempPanelReference{}, false
	}
	return tempPanelReference{
		Id: id, Source: b.source, source: b.source, path: file.path, display: file.name, inBranch: true,
	}, true
}

// BranchViewActive reports whether the active file panel is showing a branch.
func (pf *PanelsFrame) BranchViewActive() bool {
	if pf == nil || pf.GetActivePanel() == nil {
		return false
	}
	t, ok := pf.GetActivePanel().Vfs.(*TempPanelVFS)
	return ok && t.branch() != nil
}

// CanToggleBranchView limits recursive enumeration to disk folders. A plugin
// panel may model commands, devices or a graph instead of a directory tree.
func (pf *PanelsFrame) CanToggleBranchView() bool {
	if pf == nil || !pf.ShowPanels || pf.AltPanels[pf.ActiveIdx] != nil || pf.GetActivePanel() == nil {
		return false
	}
	_, disk := pf.GetActivePanel().Vfs.(*vfs.OSVFS)
	return disk || pf.BranchViewActive()
}

// ToggleBranchView preserves the originating panel's cursor just like visiting
// a temporary panel. Leaving also cancels an in-progress directory read.
func (pf *PanelsFrame) ToggleBranchView() {
	if !pf.CanToggleBranchView() {
		return
	}
	fsp := pf.GetActivePanel()
	if pf.BranchViewActive() {
		pf.NavigateToPath(fsp, "..")
		return
	}
	pf.SwitchToVFS(fsp, newBranchPanel(fsp.Vfs))
}

// appendBranchEntries runs on the UI thread. Every row already has a stable
// handle. Let Qt use it immediately, keeping the scan itself cancellable.
func (fp *FileSystemPanel) appendBranchEntries(entries []*FileEntry, first, showUpEntry bool) {
	previous := fp.Entries
	filtered := fp.autoFilterOn || fp.fileFieldFilterActive
	fp.catalogRefreshDelta = nil
	if !first && len(fp.branchRows) != 0 && len(previous) != 0 {
		fp.catalogRefreshDelta = fp.catalogDeltaBase(len(previous))
	}
	path := fp.Vfs.GetPath()
	if len(fp.SelectedItems) != 0 || len(fp.previousSelection) != 0 {
		for _, entry := range entries {
			fp.applyPersistentSelection(entry, fp.Vfs, path)
		}
	}
	if first {
		if semantic.PanelCatalogRowsIsEnabled() && semantic.PanelCatalogDeltaEnabled.Load() {
			fp.branchRows = make(map[*FileEntry]int)
		}
		if showUpEntry {
			up := &FileEntry{VFSItem: vfs.VFSItem{Name: "..", IsDir: true}}
			entries = append([]*FileEntry{up}, entries...)
		}
		fp.setEntries(entries)
		fp.catalogProvisional = false
		fp.catalogInteractive = true
		fp.StopLoadingAnimation()
		fp.updateTitle(nil)
	} else {
		fp.addEntries(entries...)
	}
	// Append in discovery order to avoid moving targets and repeatedly
	// sorting a growing tree. Only grouped panels need ordered ranges now.
	if fp.GroupBy != GroupNone {
		fp.sortEntriesKeepingCursor()
		fp.remapBranchRows()
	} else {
		if fp.catalogRefreshDelta != nil {
			// Only a filter can rebuild the visible prefix on append.
			if (filtered || fp.autoFilterOn || fp.fileFieldFilterActive) &&
				(len(previous) > len(fp.Entries) || !slices.Equal(previous, fp.Entries[:len(previous)])) {
				fp.remapBranchRows()
			} else {
				fp.catalogRefreshDelta["ranges"] = []extui.M{{"oldIndex": 0, "index": 0, "count": len(previous)}}
			}
		}
		fp.markSemanticCatalogMutation()
	}
	if fp.focusDirectoryTarget(fp.PendingSelection) {
		fp.PendingSelection = ""
	}
	fp.Refresh()
}

// Grouping or filtering can move rows between batches. Keep tracking
// surviving pages by identity, including pages away from the cursor.
func (fp *FileSystemPanel) remapBranchRows() {
	if fp.catalogRefreshDelta == nil {
		return
	}
	fp.catalogRefreshDelta["ranges"] = catalogRowRanges(fp.branchRows, fp.Entries)
	next := make(map[*FileEntry]int, len(fp.branchRows))
	for i, entry := range fp.Entries {
		if _, ok := fp.branchRows[entry]; ok {
			next[entry] = i
		}
	}
	fp.branchRows = next
}

// finishBranchListing applies the current panel order to the collected rows
// without moving the cursor to a different file or losing its viewport offset.
func (fp *FileSystemPanel) finishBranchListing() {
	fp.catalogRefreshDelta = nil
	if len(fp.branchRows) != 0 {
		fp.catalogRefreshDelta = fp.catalogDeltaBase(len(fp.Entries))
	}
	if fp.GroupBy == GroupNone {
		focused := fp.GetRawSelectedName()
		offset := fp.GetCursorIndex() - fp.Table.TopPos
		fp.sortCatalogEntries(fp.AllEntries(), time.Now())
		fp.refilterEntries()
		fp.markSemanticCatalogMutation()
		if fp.focusDirectoryTarget(focused) {
			fp.Table.TopPos = max(0, fp.GetCursorIndex()-offset)
		}
	}
	if fp.catalogRefreshDelta != nil {
		fp.catalogRefreshDelta["ranges"] = catalogRowRanges(fp.branchRows, fp.Entries)
	}
}

// Publish the first files immediately. Batch later results for at most one
// refresh interval, even if the next directory read blocks. The timer and the
// reader share a lock so the panel's chunk callback never runs concurrently.
type branchResults struct {
	mu        sync.Mutex
	timer     *time.Timer
	pending   []vfs.VFSItem
	published bool
	send      func([]vfs.VFSItem)
}

func (r *branchResults) flush(ctx context.Context) {
	if ctx.Err() == nil && len(r.pending) > 0 {
		r.send(r.pending)
		r.published = true
	}
	r.pending = nil
}

func (r *branchResults) schedule(ctx context.Context) {
	if len(r.pending) == 0 || r.timer != nil {
		return
	}
	if !r.published {
		r.flush(ctx)
		return
	}
	r.timer = time.AfterFunc(100*time.Millisecond, func() {
		r.mu.Lock()
		defer r.mu.Unlock()
		r.timer = nil
		r.flush(ctx)
	})
}

func (r *branchResults) finish(ctx context.Context) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.timer != nil {
		r.timer.Stop()
	}
	r.flush(ctx)
}

// readBranch runs in the panel's directory worker. Read one directory at a
// time without following directory links or asking for elevated access.
func (s *TempPanelStore) readBranch(ctx context.Context, showHidden bool, onChunk func([]vfs.VFSItem)) error {
	b := s.branch
	ctx = vfs.WithoutElevation(ctx)
	pending := []branchFile{{path: b.root}}
	seen := make(map[uint64]bool)
	results := branchResults{send: onChunk}
	defer results.finish(ctx)
	for len(pending) > 0 {
		if err := ctx.Err(); err != nil {
			return err
		}
		dir := pending[len(pending)-1]
		pending = pending[:len(pending)-1]
		err := b.source.ReadDir(ctx, dir.path, func(items []vfs.VFSItem) {
			results.mu.Lock()
			defer results.mu.Unlock()
			for _, item := range items {
				if ctx.Err() != nil {
					return
				}
				if item.Name == "" || item.Name == "." || item.Name == ".." || (!showHidden && item.IsHidden) {
					continue
				}
				file := branchFile{name: dir.name + item.Name, path: b.source.Join(dir.path, item.Name)}
				if item.IsDir {
					if !item.IsSymlink {
						file.name += "/"
						pending = append(pending, file)
					}
					continue
				}
				id := s.indexBranchFile(file)
				if id == 0 {
					continue
				}
				seen[id] = true
				if onChunk == nil {
					continue
				}
				// Split extensions on the leaf only. In release.1/README the
				// folder's dot must not start a right-aligned extension.
				if _, ext := splitFileExtension(item.Name); ext == "" {
					item.NoExtension = true
				}
				item.DisplayName = item.Name
				item.Name = file.name
				results.pending = append(results.pending, item)
				if len(results.pending) == 16384 || (!results.published && len(results.pending) == 256) {
					results.flush(ctx)
				}
			}
			results.schedule(ctx)
		})
		if err != nil {
			if dir.path == b.root || ctx.Err() != nil {
				return err
			}
			vtui.DebugLog("Branch view: skipping %q: %v", dir.path, err)
		}
	}
	if err := ctx.Err(); err != nil {
		return err
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if err := ctx.Err(); err != nil {
		return err
	}
	for name, id := range b.byName {
		if !seen[id] {
			delete(b.files, id)
			delete(b.byName, name)
		}
	}
	return nil
}

// Publish the handle before the row can reach the UI. Never recycle an ID
// for a different file, even when a refresh changes enumeration order.
func (s *TempPanelStore) indexBranchFile(file branchFile) uint64 {
	s.mu.Lock()
	defer s.mu.Unlock()
	b := s.branch
	if b.excluded[file.name] {
		return 0
	}
	if id := b.byName[file.name]; id != 0 {
		return id
	}
	s.nextID++
	b.byName[file.name] = s.nextID
	b.files[s.nextID] = file
	return s.nextID
}

// BranchRenameParts keeps the directory prefix out of the filename editor.
// The full label still identifies the row for conflict checks and reselection.
func (t *TempPanelVFS) BranchRenameParts(label string) (prefix, name string) {
	if b := t.branch(); b != nil {
		t.store.mu.RLock()
		_, scanned := b.byName[label]
		t.store.mu.RUnlock()
		if scanned {
			i := strings.LastIndexByte(label, '/') + 1
			return label[:i], label[i:]
		}
	}
	return "", label
}

func (t *TempPanelVFS) renameBranchFile(ctx context.Context, ref tempPanelReference, target string) error {
	prefix, _ := t.BranchRenameParts(ref.display)
	name, ok := t.parseNewName(target)
	if !ok {
		dst, _, top, found := t.Resolve(target)
		if !found || !top || !strings.HasPrefix(dst.display, prefix) {
			return os.ErrInvalid
		}
		name = dst.display
	}
	name = strings.TrimPrefix(name, prefix)
	if name == "" || name == "." || name == ".." || ref.Source.Base(name) != name || ref.Source.IsAbs(name) {
		return os.ErrInvalid
	}
	path := ref.Source.Join(ref.Source.Dir(ref.path), name)
	if err := ref.Source.Rename(ctx, ref.path, path); err != nil {
		return err
	}
	t.store.mu.Lock()
	defer t.store.mu.Unlock()
	b := t.branch()
	label := prefix + name
	delete(b.files, b.byName[label])
	delete(b.byName, ref.display)
	delete(b.excluded, label)
	b.byName[label] = ref.Id
	b.files[ref.Id] = branchFile{name: label, path: path}
	return nil
}
