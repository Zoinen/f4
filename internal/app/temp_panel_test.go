package app

import (
	"context"
	"io"
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/dialog"
	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestBranchViewShortcutAndReturn(t *testing.T) {
	oldKeys := keymap.GlobalHotkeysMgr
	t.Cleanup(func() {
		keymap.GlobalHotkeysMgr = oldKeys
	})
	keys := keymap.NewHotkeyManager("")
	keys.InitDefaults()
	keymap.GlobalHotkeysMgr = keys
	for chord, want := range map[string]string{
		"CtrlB":      "Panel.ToggleKeyBar",
		"CtrlShiftB": "Panel.TogglePathBar",
		"CtrlH":      "Panel.ToggleHidden",
		"CtrlAltB":   "Panel.BranchView",
	} {
		if got := keys.GetAction("Shell", chord); got != want {
			t.Errorf("Shell %s = %q, want %q", chord, got, want)
		}
	}

	root := t.TempDir()
	if err := os.Mkdir(filepath.Join(root, "docs"), 0o700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(root, "docs", "one.txt"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	pf := setupComparePanels(t, root, t.TempDir())
	pf.ShowPanels = true
	fsp := pf.GetActivePanel()
	parent := fsp.Vfs
	passive := pf.GetInactivePanel().Vfs
	for i, entry := range fsp.Entries {
		if entry.Name == "docs" {
			fsp.SetCursorIndex(i)
		}
	}
	a, ok := GetAction("Panel.BranchView")
	if !ok || a.MenuPath != "Commands" || !a.Enabled() || a.Checked() {
		t.Fatal("Branch view should be available and unchecked in Commands")
	}
	toggle := func() {
		t.Helper()
		if !pressKey(pf, &vtinput.InputEvent{
			Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_B,
			ControlKeyState: vtinput.LeftCtrlPressed | vtinput.LeftAltPressed,
		}) {
			t.Fatal("Ctrl+Alt+B was not handled")
		}
		paneltest.WaitForLoad(t, fsp)
	}
	toggle()
	if !a.Checked() || !a.Enabled() || len(fsp.Entries) != 2 || fsp.Entries[1].Name != "docs/one.txt" {
		t.Fatalf("Branch view did not list the nested file: %#v", fsp.Entries)
	}
	if fsp.RestorePath() != root || panel.ShouldRecordFolderHistory(fsp, fsp.Vfs.GetPath()) {
		t.Fatal("only the original folder should be persistent")
	}
	if err := os.WriteFile(filepath.Join(root, "second.txt"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	if !RunAction("Panel.Rescan") {
		t.Fatal("rescan action did not run")
	}
	waitForBothPanels(t, pf)
	if len(fsp.Entries) != 3 {
		t.Fatalf("rescan has %d rows, want parent and both files", len(fsp.Entries))
	}
	toggle()
	if a.Checked() || fsp.Vfs != parent || fsp.GetRawSelectedName() != "docs" || pf.GetInactivePanel().Vfs != passive {
		t.Fatalf("return left active panel at %q on %q", fsp.Vfs.GetPath(), fsp.GetRawSelectedName())
	}
}

func TestBranchViewCopyAndReveal(t *testing.T) {
	root, dst := t.TempDir(), t.TempDir()
	src := filepath.Join(root, "docs")
	if err := os.Mkdir(src, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(src, "one.txt"), []byte("nested"), 0o600); err != nil {
		t.Fatal(err)
	}
	pf := setupComparePanels(t, root, dst)
	pf.ShowPanels = true
	pf.ToggleBranchView()
	fsp, passive := pf.GetActivePanel(), pf.GetInactivePanel()
	paneltest.WaitForLoad(t, fsp)
	fsp.SetCursorIndex(1)
	var done bool
	var result error
	// Run directly, since the app test process has no queue worker.
	fileops.ExecuteFileOpWithResult(pf, fsp.Vfs, passive.Vfs, fsp.GetSelectedNames(), dst, false, 2, func(err error) {
		result, done = err, true
	})
	pumpUntil(t, "copying the branch entry", func() bool { return done })
	data, err := os.ReadFile(filepath.Join(dst, "one.txt"))
	if result != nil || err != nil || string(data) != "nested" {
		t.Fatalf("copy returned %v, destination contained %q, err %v", result, data, err)
	}
	waitForBothPanels(t, pf)
	if !pf.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F3,
		ControlKeyState: vtinput.LeftAltPressed | vtinput.ShiftPressed,
	}) {
		t.Fatal("Alt+Shift+F3 was not handled")
	}
	waitForBothPanels(t, pf)
	if !pf.BranchViewActive() || passive.Vfs.GetPath() != src || passive.GetRawSelectedName() != "one.txt" {
		t.Fatalf("reveal left passive panel at %q on %q", passive.Vfs.GetPath(), passive.GetRawSelectedName())
	}
	if !RunAction("Panel.GoParent") {
		t.Fatal("parent action was refused")
	}
	paneltest.WaitForLoad(t, fsp)
	if fsp.Vfs.GetPath() != root || pf.BranchViewActive() {
		t.Fatalf("parent action returned to %q", fsp.Vfs.GetPath())
	}
}

func TestBranchViewRenameDialog(t *testing.T) {
	root := t.TempDir()
	if err := os.Mkdir(filepath.Join(root, "docs"), 0o700); err != nil {
		t.Fatal(err)
	}
	for _, file := range []string{"docs/one.txt", "two.txt"} {
		if err := os.WriteFile(filepath.Join(root, file), []byte(file), 0o600); err != nil {
			t.Fatal(err)
		}
	}
	pf := setupComparePanels(t, root, t.TempDir())
	pf.ShowPanels = true
	pf.ToggleBranchView()
	fsp := pf.GetActivePanel()
	paneltest.WaitForLoad(t, fsp)
	for i, entry := range fsp.Entries {
		if entry.Name == "docs/one.txt" {
			fsp.SetCursorIndex(i)
		}
	}
	ActionRename(pf)
	dlg, ok := vtui.FrameManager.GetTopFrame().(*dialog.FileDialog)
	if !ok {
		t.Fatal("rename dialog did not open")
	}
	edit := dlg.GetChildren()[1].(*vtui.Edit)
	if edit.GetText() != "one.txt" {
		t.Fatalf("rename field = %q, want just the basename", edit.GetText())
	}
	edit.SetText("two.txt")
	dlg.GetChildren()[2].(*vtui.Button).OnClick()
	pumpUntil(t, "rename and reselection", func() bool {
		return !fsp.IsLoading && fsp.GetRawSelectedName() == "docs/two.txt"
	})
	waitForBothPanels(t, pf)
	for name, want := range map[string]string{"docs/two.txt": "docs/one.txt", "two.txt": "two.txt"} {
		data, err := os.ReadFile(filepath.Join(root, name))
		if err != nil || string(data) != want {
			t.Fatalf("renaming a nested file changed %q to %q, err %v", name, data, err)
		}
	}
}

func TestTempPanelVFSStoresReferencesWithoutCopying(t *testing.T) {
	root := t.TempDir()
	FilePath := filepath.Join(root, "one.txt")
	if err := os.WriteFile(FilePath, []byte("temporary reference"), 0600); err != nil {
		t.Fatal(err)
	}

	store := &panel.TempPanelStore{}
	tmp := panel.NewTempPanelVFS(nil, store, 0)
	source := vfs.NewOSVFS(root)
	if err := tmp.AddReferences(context.Background(), source, []string{"one.txt", "one.txt"}); err != nil {
		t.Fatal(err)
	}

	items := readTempPanelItems(t, tmp)
	if len(items) != 1 {
		t.Fatalf("temporary panel has %d items, want one deduplicated reference", len(items))
	}
	if items[0].Name != FilePath {
		t.Fatalf("temporary panel item name = %q, want %q", items[0].Name, FilePath)
	}

	entryPath := tmp.Join(tmp.GetPath(), items[0].Name)
	reader, err := tmp.Open(context.Background(), entryPath)
	if err != nil {
		t.Fatal(err)
	}
	data, err := io.ReadAll(readAtCloserReader{reader})
	_ = reader.Close()
	if err != nil {
		t.Fatal(err)
	}
	if string(data) != "temporary reference" {
		t.Fatalf("temporary panel read %q, want original file contents", data)
	}

	if tmp.HandlePanelAction(nil, vfs.PanelActionCreate, []string{entryPath}) {
		t.Fatal("temporary panel consumed the create action used by Shift+F4")
	}
	tmp.RemovePanelReferences([]string{entryPath})
	if _, err := os.Stat(FilePath); err != nil {
		t.Fatalf("removing a temporary-panel reference touched the source file: %v", err)
	}
	if got := len(readTempPanelItems(t, tmp)); got != 0 {
		t.Fatalf("temporary panel has %d items after removing its reference, want zero", got)
	}
}

func TestTempPanelVFSParentIsRestoredByPanelSwitch(t *testing.T) {
	parent := vfs.NewOSVFS(t.TempDir())
	tmp := panel.NewTempPanelVFS(parent, &panel.TempPanelStore{}, 3)
	if got := tmp.ParentVFS(); got != parent {
		t.Fatalf("ParentVFS() = %T, want the source VFS", got)
	}
	if !tmp.IsAtRoot() {
		t.Fatal("new temporary panel is not at its root")
	}
	if got := tmp.GetPath(); got != "tmp:3" {
		t.Fatalf("temporary panel root = %q, want tmp:3", got)
	}
}

func TestTempPanelVFSCalculateTotalIncludesReferencedDirectoryFiles(t *testing.T) {
	root := t.TempDir()
	if err := os.WriteFile(filepath.Join(root, "top.txt"), []byte("123"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := os.Mkdir(filepath.Join(root, "nested"), 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(root, "nested", "child.txt"), []byte("12345"), 0600); err != nil {
		t.Fatal(err)
	}

	tmp := panel.NewTempPanelVFS(nil, &panel.TempPanelStore{}, 0)
	source := vfs.NewOSVFS(root)
	if err := tmp.AddReferences(context.Background(), source, []string{"top.txt", "nested"}); err != nil {
		t.Fatal(err)
	}
	stats, err := tmp.CalculateTotal(context.Background(), nil)
	if err != nil {
		t.Fatal(err)
	}
	if stats.Bytes != 8 || stats.Files != 2 || stats.Dirs != 1 {
		t.Fatalf("temporary panel total = %#v, want 8 bytes, 2 files and 1 directory", stats)
	}
}

func TestTempPanelStoreReplacesSearchResultsInSelectedSlot(t *testing.T) {
	root := t.TempDir()
	first := filepath.Join(root, "first.txt")
	second := filepath.Join(root, "second.txt")
	for _, name := range []string{first, second} {
		if err := os.WriteFile(name, []byte(name), 0600); err != nil {
			t.Fatal(err)
		}
	}

	store := &panel.TempPanelStore{}
	source := vfs.NewOSVFS(root)
	store.ReplaceWithSearchResults(2, source, []panel.FoundFile{{Path: first, Item: vfs.VFSItem{Name: "first.txt"}}})
	store.ReplaceWithSearchResults(2, source, []panel.FoundFile{{Path: second, Item: vfs.VFSItem{Name: "second.txt"}}})

	tmp := panel.NewTempPanelVFS(nil, store, 2)
	items := readTempPanelItems(t, tmp)
	if len(items) != 1 || items[0].Name != second {
		t.Fatalf("search-result replacement produced %#v, want only %q", items, second)
	}
}

func TestTempPanelVFSDeleteRemovesReferenceAndRealItem(t *testing.T) {
	root := t.TempDir()
	FilePath := filepath.Join(root, "delete.txt")
	if err := os.WriteFile(FilePath, []byte("delete me"), 0600); err != nil {
		t.Fatal(err)
	}

	store := &panel.TempPanelStore{}
	tmp := panel.NewTempPanelVFS(nil, store, 0)
	source := vfs.NewOSVFS(root)
	if err := tmp.AddReferences(context.Background(), source, []string{"delete.txt"}); err != nil {
		t.Fatal(err)
	}
	items := readTempPanelItems(t, tmp)
	if len(items) != 1 {
		t.Fatalf("temporary panel has %d items, want one", len(items))
	}

	entryPath := tmp.Join(tmp.GetPath(), items[0].Name)
	if err := tmp.Remove(context.Background(), entryPath); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(FilePath); !os.IsNotExist(err) {
		t.Fatalf("deleting a temporary-panel item left the real file in place: %v", err)
	}
	if got := len(readTempPanelItems(t, tmp)); got != 0 {
		t.Fatalf("temporary panel has %d items after deletion, want zero", got)
	}
}

type readAtCloserReader struct {
	reader vfs.ReadAtCloser
}

func (r readAtCloserReader) Read(p []byte) (int, error) {
	return r.reader.Read(context.Background(), p)
}

func readTempPanelItems(t *testing.T, tmp *panel.TempPanelVFS) []vfs.VFSItem {
	t.Helper()
	var items []vfs.VFSItem
	if err := tmp.ReadDir(context.Background(), tmp.GetPath(), func(chunk []vfs.VFSItem) {
		items = append(items, chunk...)
	}); err != nil {
		t.Fatal(err)
	}
	return items
}
