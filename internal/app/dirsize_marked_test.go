package app

import (
	"context"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/unxed/f4/internal/editor"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func dirSizeFixture(t *testing.T) (*panel.PanelsFrame, *panel.FileSystemPanel, map[string]*panel.FileEntry) {
	t.Helper()
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	tmp := t.TempDir()
	sizes := map[string]int{"a": 3, "b": 5, "c": 7}
	for name, n := range sizes {
		if err := os.MkdirAll(filepath.Join(tmp, name), 0o700); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(filepath.Join(tmp, name, "f.bin"), make([]byte, n), 0o600); err != nil {
			t.Fatal(err)
		}
	}
	pf := paneltest.SetupMockPanelsFrame(t)
	t.Cleanup(pf.Close)
	vtui.FrameManager.Push(pf) // FindPanelsFrame, which the Enabled predicates use, looks here
	fsp := pf.GetActivePanel()
	fsp.Vfs = vfs.NewOSVFS(tmp)
	if err := fsp.Vfs.SetPath(tmp); err != nil {
		t.Fatal(err)
	}
	entries := map[string]*panel.FileEntry{"..": {VFSItem: vfs.VFSItem{Name: "..", IsDir: true}}}
	list := []*panel.FileEntry{entries[".."]}
	for _, name := range []string{"a", "b", "c"} {
		entries[name] = &panel.FileEntry{VFSItem: vfs.VFSItem{Name: name, IsDir: true}}
		list = append(list, entries[name])
	}
	fsp.Entries = list
	return pf, fsp, entries
}

func pumpSizeTasksUntil(t *testing.T, done func() bool) {
	t.Helper()
	deadline := time.After(10 * time.Second)
	for !done() {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline:
			t.Fatal("the folder sizes were never calculated")
		case <-time.After(20 * time.Millisecond):
		}
	}
}

// f4#1795: with folders marked, F3 sizes the marked ones and leaves the one
// under the cursor alone.
func TestViewOnADirectorySizesTheMarkedOnes(t *testing.T) {
	pf, fsp, e := dirSizeFixture(t)
	e["a"].Selected, e["c"].Selected = true, true
	fsp.SetCursorIndex(2) // b: not marked
	ActionViewFile(pf)
	pumpSizeTasksUntil(t, func() bool { return e["a"].SizeCalculated && e["c"].SizeCalculated })
	if e["a"].Size != 3 || e["c"].Size != 7 {
		t.Errorf("marked sizes = %d and %d, want 3 and 7", e["a"].Size, e["c"].Size)
	}
	if e["b"].SizeCalculated {
		t.Error("the unmarked folder under the cursor was sized as well")
	}
}

// Nothing marked: F3 sizes the folder under the cursor, as before.
func TestViewOnADirectorySizesTheCursorOneWhenNothingIsMarked(t *testing.T) {
	pf, fsp, e := dirSizeFixture(t)
	fsp.SetCursorIndex(2)
	ActionViewFile(pf)
	pumpSizeTasksUntil(t, func() bool { return e["b"].SizeCalculated })
	if e["b"].Size != 5 || e["a"].SizeCalculated || e["c"].SizeCalculated {
		t.Errorf("sizes: b=%d, a calculated=%v, c calculated=%v", e["b"].Size, e["a"].SizeCalculated, e["c"].SizeCalculated)
	}
}

// F3 is live on "..": it sizes the folder the panel shows.
func TestViewIsEnabledOnTheParentRow(t *testing.T) {
	_, fsp, _ := dirSizeFixture(t)
	fsp.SetCursorIndex(0)
	if !viewEnabled() {
		t.Error("F3 is dimmed on \"..\"")
	}
	if cursorEntryEnabled() {
		t.Error("F4 must stay unavailable on \"..\"")
	}
	if viewKeyBarLabel() == "" {
		t.Error("the F3 label on \"..\" is not Size")
	}
}

// exportingVFS hands over folder b as one file, as the registry hands over a
// key as its .reg export (f4#242).
type exportingVFS struct {
	*vfs.OSVFS
}

func (v exportingVFS) TransferContent(_ context.Context, p string, _ vfs.VFS) ([]byte, bool, error) {
	if v.Base(p) != "b" {
		return nil, false, nil
	}
	return []byte("exported b\n"), true, nil
}

// F3 on a folder its file system hands over as one file opens the viewer on
// that file instead of sizing the folder (f4#242: a registry key as .reg).
func TestViewOnADirectoryShowsItsExportedFile(t *testing.T) {
	pf, fsp, e := dirSizeFixture(t)
	fsp.Vfs = exportingVFS{fsp.Vfs.(*vfs.OSVFS)}
	fsp.SetCursorIndex(2) // b
	ActionViewFile(pf)
	deadline := time.After(5 * time.Second)
	for {
		if _, ok := vtui.FrameManager.GetTopFrame().(*viewer.ViewerView); ok {
			break
		}
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline:
			t.Fatal("F3 on the exported folder opened no viewer")
		case <-time.After(10 * time.Millisecond):
		}
	}
	if e["b"].SizeCalculated {
		t.Error("the exported folder was sized instead of viewed")
	}

	// A folder the file system does not hand over is still sized.
	vtui.FrameManager.Pop()
	fsp.SetCursorIndex(1) // a
	ActionViewFile(pf)
	pumpSizeTasksUntil(t, func() bool { return e["a"].SizeCalculated })
}

// importingVFS also takes folder b back after it was edited as one file.
type importingVFS struct {
	exportingVFS
	imported *[]byte
}

func (v importingVFS) ImportContent(_ context.Context, p string, content []byte) error {
	if v.Base(p) != "b" {
		return os.ErrInvalid
	}
	*v.imported = append([]byte(nil), content...)
	return nil
}

// F4 on a folder its file system hands over and takes back opens the editor
// on that file, and saving imports the edited text (f4#242: a registry key
// edited as .reg). Without the importer F4 keeps its old meaning.
func TestEditOnADirectoryEditsItsExportedFile(t *testing.T) {
	pf, fsp, _ := dirSizeFixture(t)
	var imported []byte
	fsp.Vfs = importingVFS{exportingVFS{fsp.Vfs.(*vfs.OSVFS)}, &imported}
	fsp.SetCursorIndex(2) // b
	ActionEditFile(pf)
	deadline := time.After(5 * time.Second)
	var ev *editor.EditorView
	for ev == nil {
		if top, ok := vtui.FrameManager.GetTopFrame().(*editor.EditorView); ok {
			ev = top
			break
		}
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline:
			t.Fatal("F4 on the exported folder opened no editor")
		case <-time.After(10 * time.Millisecond):
		}
	}
	defer vtui.FrameManager.Pop()
	ev.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: '!'})
	ev.SaveToFile(nil)
	for ev.Saving {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline:
			t.Fatal("the save did not finish")
		}
	}
	if string(imported) != "!exported b\n" {
		t.Fatalf("imported %q, want the edited text %q", imported, "!exported b\n")
	}
}
