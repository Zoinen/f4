package app

import (
	"bytes"
	"context"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/nativeui"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestMarkdownDocumentLinks(t *testing.T) {
	dir := t.TempDir()
	v := vfs.NewOSVFS(dir)
	from := filepath.Join(dir, "readme.md")
	path, anchor, ok := markdownLinkTarget(v, from, "docs/a%20b.md#%D1%8F")
	if !ok || path != filepath.Join(dir, "docs", "a b.md") || anchor != "я" {
		t.Fatalf("link became %q %q, ok=%v", path, anchor, ok)
	}
	for _, href := range []string{"file:///test.md", "//share/test.md", "a.exe", "https://example.com/a.md", "%5C%5Chost/test.md"} {
		if _, _, ok := markdownLinkTarget(v, from, href); ok {
			t.Errorf("dispatched a non-document link %q", href)
		}
	}
}

func TestNativeMarkdownSurface(t *testing.T) {
	vtui.SetDefaultPalette()
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	before := semantic.MarkdownViewerEnabled.Swap(true)
	t.Cleanup(func() { semantic.MarkdownViewerEnabled.Store(before) })
	dir := t.TempDir()
	path := filepath.Join(dir, "Guide.MD")
	for _, source := range []string{"", "# Заметки\r\n\r\n**Hello** $\\alpha$ [Link](#api)\r\n"} {
		mv := newMarkdownView(vfs.NewOSVFS(dir), path, []byte(source))
		mv.ResizeConsole(80, 24)
		vtui.FrameManager.AddScreen(mv)
		scene := nativeui.BuildAppSceneFromLegacy(nil, map[string]any{"frames": []map[string]any{mv.SemanticNode(nil)}})
		surface := semantic.AppMap(scene["surface"])
		if surface["kind"] != "viewer" || surface["baseName"] != "Guide.MD" ||
			surface["documentKey"] != vtui.SemanticID(mv) || surface["localPath"] != path {
			t.Fatalf("unexpected Markdown surface: %#v", surface)
		}
		want := strings.ReplaceAll(strings.ReplaceAll(source, "\r\n", "\n"), "$\\alpha$", "α")
		if surface["markdownSource"] != want {
			t.Fatalf("got source %#v, want %q", surface["markdownSource"], want)
		}
		if len(semantic.AppMapSlice(scene["dialogs"])) != 0 {
			t.Fatal("the document also opened as a help dialog")
		}
		if _, ok := surface["viewerModes"]; ok {
			t.Fatal("an editor snapshot should not offer to reopen the file on disk")
		}
		mv.Close()
	}
	semantic.MarkdownViewerEnabled.Store(false)
	if got := newMarkdownView(nil, path, []byte("# Test")).SemanticNode(nil); got["layout"] != "help" {
		t.Fatalf("older hosts lost the help viewer: %v", got)
	}
}

func TestIsMarkdownFile(t *testing.T) {
	for name, want := range map[string]bool{
		"README.md":      true,
		"notes.MD":       true,
		"doc.markdown":   true,
		"a.mdown":        true,
		"b.mkd":          true,
		"main.go":        false,
		"md":             false,
		"archive.md.zip": false,
	} {
		if got := viewer.IsMarkdownFile(name); got != want {
			t.Errorf("viewer.IsMarkdownFile(%q) = %v, want %v", name, got, want)
		}
	}
}

func TestReadMarkdownSource(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "README.md")
	if err := os.WriteFile(path, []byte("# Title\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	v := vfs.NewOSVFS(dir)
	got, err := viewer.ReadMarkdownSource(context.Background(), v, path)
	if err != nil || string(got) != "# Title\n" {
		t.Fatalf("viewer.ReadMarkdownSource = %q, %v", got, err)
	}

	big := filepath.Join(dir, "big.md")
	if err := os.WriteFile(big, make([]byte, viewer.MarkdownViewMaxSize+1), 0o600); err != nil {
		t.Fatal(err)
	}
	if _, err := viewer.ReadMarkdownSource(context.Background(), v, big); !errors.Is(err, viewer.ErrMarkdownTooLarge) {
		t.Fatalf("large file: err = %v, want viewer.ErrMarkdownTooLarge", err)
	}
}

func TestMarkdownViewRendersFormattedAndF4GoesToSource(t *testing.T) {
	vtui.SetDefaultPalette()
	screen := vtui.NewSilentScreenBuf()
	vtui.FrameManager.Init(screen)
	screen.AllocBuf(80, 20)

	dir := t.TempDir()
	path := filepath.Join(dir, "README.md")
	source := "# f4 notes\r\n\r\nThis is **important** text.\r\n\r\nSee [the docs](https://example.com/docs).\r\n"
	mv := newMarkdownView(vfs.NewOSVFS(dir), path, []byte(source))
	sourceOpened := 0
	mv.onSource = func() { sourceOpened++ }
	mv.ResizeConsole(80, 20)
	mv.Show(screen)

	var dump bytes.Buffer
	screen.Dump(&dump)
	text := dump.String()
	t.Logf("formatted view:\n%s", text[:strings.Index(text, "--- CELL METADATA")])
	for _, want := range []string{" README.md ", "f4 notes", "This is important text.", "See the docs."} {
		if !strings.Contains(text, want) {
			t.Errorf("screen lacks %q", want)
		}
	}
	for _, markup := range []string{"# f4", "**", "](", "\r"} {
		if strings.Contains(text, markup) {
			t.Errorf("screen still shows Markdown markup %q", markup)
		}
	}
	if x1, y1, x2, y2 := mv.GetPosition(); x1 != 0 || x2 != 79 || y2 != 18 || y1 != vtui.FrameManager.WorkspaceTopInset() {
		t.Errorf("position = %d,%d-%d,%d, want the whole workspace above the key bar", x1, y1, x2, y2)
	}
	if mv.IsModal() {
		t.Error("the Markdown view is modal; a file viewer must not be")
	}
	labels := mv.GetKeyLabels()
	if labels.Normal[3] == "" || labels.Normal[2] == "" || labels.Normal[9] == "" {
		t.Errorf("key bar = %q, want F3, F4 and F10 labelled", labels.Normal)
	}

	mv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F4})
	if sourceOpened != 1 || mv.IsDone() {
		t.Fatalf("F4: source opened %d time(s), done = %v; keep Markdown visible while opening", sourceOpened, mv.IsDone())
	}
	mv.Close()
}

func TestMarkdownViewF3Closes(t *testing.T) {
	vtui.SetDefaultPalette()
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	for _, vk := range []uint16{vtinput.VK_F3, vtinput.VK_NUMPAD5, vtinput.VK_CLEAR} {
		mv := newMarkdownView(nil, "/tmp/x.md", []byte("text"))
		mv.onSource = func() { t.Fatal("F3 opened the source") }
		mv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vk})
		if !mv.IsDone() {
			t.Fatalf("key %d did not close the Markdown view", vk)
		}
	}
}

// TestActionSwitchViewerToMarkdownAndBack is the reverse leg of
// TestMarkdownViewRendersFormattedAndF4GoesToSource: from the plain text
// viewer on a Markdown file, Shift+F3 (Viewer.MarkdownFormatted) goes back to
// the formatted view, closing the text viewer behind it (f4#1625 step 2).
func TestActionSwitchViewerToMarkdownAndBack(t *testing.T) {
	vtui.SetDefaultPalette()
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)

	dir := t.TempDir()
	path := filepath.Join(dir, "README.md")
	if err := os.WriteFile(path, []byte("# Title\n\nBody text.\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	v := vfs.NewOSVFS(dir)

	pf := panel.NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(80, 25)
	vtui.FrameManager.Push(pf)

	// Open the plain text/hex viewer directly, bypassing the "open as
	// formatted" path -- the situation Shift+F3 exists for.
	openPlainViewer(pf, v, path, false)

	var vv *viewer.ViewerView
	timeout := time.After(2 * time.Second)
	for vv == nil {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-timeout:
			t.Fatal("timeout waiting for the text viewer to open")
		}
		if top, ok := vtui.FrameManager.GetTopFrame().(*viewer.ViewerView); ok {
			vv = top
		}
	}

	if !RunAction("Viewer.MarkdownFormatted") {
		t.Fatal("Viewer.MarkdownFormatted failed to run")
	}

	var mv *markdownView
	timeout = time.After(2 * time.Second)
	for mv == nil {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-timeout:
			t.Fatal("timeout waiting for the formatted view to reopen")
		}
		if top, ok := vtui.FrameManager.GetTopFrame().(*markdownView); ok {
			mv = top
		}
	}
	defer mv.Close()

	if !vv.IsDone() {
		t.Error("the text viewer is still open after switching back to the formatted view")
	}
}

// TestActionSwitchViewerToMarkdownDisabledForOrdinaryFiles keeps Shift+F3 a
// no-op (dimmed, per f4#1356's Enabled convention) outside a Markdown file:
// there is no formatted view to switch to.
func TestActionSwitchViewerToMarkdownDisabledForOrdinaryFiles(t *testing.T) {
	vtui.SetDefaultPalette()
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)

	dir := t.TempDir()
	path := filepath.Join(dir, "notes.txt")
	if err := os.WriteFile(path, []byte("plain text\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	v := vfs.NewOSVFS(dir)

	pf := panel.NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(80, 25)
	vtui.FrameManager.Push(pf)

	openPlainViewer(pf, v, path, false)

	var vv *viewer.ViewerView
	timeout := time.After(2 * time.Second)
	for vv == nil {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-timeout:
			t.Fatal("timeout waiting for the text viewer to open")
		}
		if top, ok := vtui.FrameManager.GetTopFrame().(*viewer.ViewerView); ok {
			vv = top
		}
	}
	defer vv.Close()

	if RunAction("Viewer.MarkdownFormatted") {
		t.Fatal("Viewer.MarkdownFormatted ran for a non-Markdown file, want it disabled")
	}
	if _, ok := vtui.FrameManager.GetTopFrame().(*viewer.ViewerView); !ok {
		t.Fatal("the text viewer is no longer the top frame after the disabled action")
	}
}

func TestViewerSwitchKeepsDocumentUntilReplacement(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.SetDefaultPalette()
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm := vtui.FrameManager
	fm.Init(scr)
	before := semantic.MarkdownViewerEnabled.Swap(true)
	t.Cleanup(func() { semantic.MarkdownViewerEnabled.Store(before) })
	dir := t.TempDir()
	path := filepath.Join(dir, "notes.txt")
	if err := os.WriteFile(path, []byte("# Test\n"), 0600); err != nil {
		t.Fatal(err)
	}
	pf := panel.NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(80, 25)
	fm.Push(pf)
	mv := showMarkdownView(pf, vfs.NewOSVFS(dir), path, []byte("# Test\n"))
	var closed vtui.Frame
	mv.OnDocumentClose = func(frame vtui.Frame) { closed = frame }
	tab, count := activeAppScreen(), len(fm.Screens)
	defer func() {
		if top := fm.GetTopFrame(); top != nil && top != pf && !top.IsDone() {
			top.Close()
		}
	}()
	await := func(old vtui.Frame) vtui.Frame {
		t.Helper()
		timeout := time.After(3 * time.Second)
		for fm.GetTopFrame() == old {
			if old.IsDone() || activeAppScreen() != tab || len(fm.Screens) != count {
				t.Fatal("viewer left its tab before the replacement was ready")
			}
			select {
			case task := <-fm.TaskChan:
				task()
			case <-timeout:
				t.Fatal("viewer did not switch")
			}
		}
		if !old.IsDone() || closed != nil || activeAppScreen() != tab || len(fm.Screens) != count {
			t.Fatal("viewer was not replaced in the same tab")
		}
		if fm.GetTopFrame().GetWindowNumber() != old.GetWindowNumber() {
			t.Fatal("switching readers changed the document window number")
		}
		return fm.GetTopFrame()
	}
	choose := func(frame vtui.Frame, mode string) bool {
		return HandleSemanticAction(map[string]any{"action": "viewer.setMode", "target": vtui.SemanticID(frame), "mode": mode})
	}
	key := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F4}
	mv.ProcessKey(key)
	mv.ProcessKey(key)
	vv := await(mv).(*viewer.ViewerView)
	if vv.HexMode || vv.DecodeMode || vv.Path != path {
		t.Fatal("F4 did not select the source text")
	}
	scene := nativeui.BuildAppSceneFromLegacy(nil, fm.ExportSemanticScene())
	modes := semantic.AppMapSlice(semantic.AppMap(scene["surface"])["viewerModes"])
	available := make(map[string]bool)
	for _, mode := range modes {
		available[semantic.String(mode["id"])] = true
	}
	for _, mode := range []string{"text", "hex", "decode", "markdown"} {
		if !available[mode] {
			t.Fatalf("missing viewer option %s in %v", mode, modes)
		}
	}
	if choose(mv, "hex") || choose(vv, "unknown") || vv.HexMode {
		t.Fatal("accepted stale or invalid choice")
	}
	for _, mode := range []string{"decode", "hex", "text"} {
		if !choose(vv, mode) || vv.HexMode != (mode == "hex") || vv.DecodeMode != (mode == "decode") || fm.GetTopFrame() != vv {
			t.Fatalf("failed direct selection of %s", mode)
		}
	}
	if !choose(vv, "markdown") {
		t.Fatal("cannot force Markdown on a .txt file")
	}
	mv = await(vv).(*markdownView)
	if mv.source != "# Test\n" || !choose(mv, "hex") {
		t.Fatal("could not return from formatted mode to hex")
	}
	vv = await(mv).(*viewer.ViewerView)
	if !vv.HexMode || vv.Path != path {
		t.Fatal("expected hex on the original file")
	}
	vv.Close()
	if closed != vv {
		t.Fatal("the final reader lost the original document close hook")
	}
}

func TestViewerSwitchCloseDuringRemoteOpen(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	fm := vtui.FrameManager
	fm.Init(vtui.NewSilentScreenBuf())
	fs := &cancellationIgnoringDocumentVFS{
		mockSlowVFS: &mockSlowVFS{VFS: vfs.NewOSVFS(t.TempDir())},
		started:     make(chan struct{}),
		release:     make(chan struct{}),
		file:        &documentRangeReader{data: []byte("# Remote\n")},
	}
	mv := newFileMarkdownView(fs, "/mock/readme.md", fs.file.data)
	fm.Push(mv)
	closes := 0
	mv.OnClose = func() { closes++ }
	mv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F4})
	select {
	case <-fs.started:
	case <-time.After(3 * time.Second):
		close(fs.release)
		t.Fatal("remote read never started")
	}
	mv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_ESCAPE})
	fm.RemoveFrame(mv)
	close(fs.release)
	select {
	case task := <-fm.TaskChan:
		task()
	case <-time.After(3 * time.Second):
		t.Fatal("late remote read did not finish")
	}
	if !mv.IsDone() || closes != 1 || fm.GetTopFrame() != nil || fs.file.closes.Load() != 1 {
		t.Fatalf("late switch after close: done=%v hooks=%d top=%T file closes=%d",
			mv.IsDone(), closes, fm.GetTopFrame(), fs.file.closes.Load())
	}
}
