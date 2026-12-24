package panel

import (
	"context"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type previewCountingFS struct {
	vfs.VFS
	bytes, open        atomic.Int64
	block              chan struct{}
	blockPrefix        bool
	started, cancelled chan struct{}
}

func (fs *previewCountingFS) Open(ctx context.Context, path string) (vfs.ReadAtCloser, error) {
	file, err := fs.VFS.Open(ctx, path)
	if err != nil {
		return nil, err
	}
	fs.open.Add(1)
	return &previewCountingFile{file, fs}, nil
}

type previewCountingFile struct {
	vfs.ReadAtCloser
	fs *previewCountingFS
}

func (f *previewCountingFile) ReadAt(ctx context.Context, p []byte, off int64) (int, error) {
	if (off > 0 || f.fs.blockPrefix) && f.fs.block != nil {
		close(f.fs.started)
		select {
		case <-ctx.Done():
			close(f.fs.cancelled)
			return 0, ctx.Err()
		case <-f.fs.block:
		}
	}
	n, err := f.ReadAtCloser.ReadAt(ctx, p, off)
	f.fs.bytes.Add(int64(n))
	return n, err
}

func TestQuickViewNativeToggleCancelsProbeAndReusesGeometry(t *testing.T) {
	defer swapFrameManager(t)()
	quickViewContractScreen(t)
	frame := setupMockPanelsFrame(t)
	defer frame.Close()
	frame.ResizeConsole(100, 30)
	screen := vtui.FrameManager.Screen()
	renderer, presentation := screen.Renderer, config.App.GuiPresentation
	defer func() { screen.Renderer = renderer; config.App.GuiPresentation = presentation }()
	screen.Renderer = galleryMenuRenderer{SurfaceRenderer: renderer, native: true}
	config.App.GuiPresentation = config.GuiPresentationGUI

	dir := t.TempDir()
	data := strings.Repeat("{\"enabled\":true}\n", 5000)
	if err := os.WriteFile(filepath.Join(dir, "test.json"), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	fs := &previewCountingFS{VFS: vfs.NewOSVFS(dir), blockPrefix: true,
		block: make(chan struct{}), started: make(chan struct{}), cancelled: make(chan struct{})}
	src := frame.Panels[1].(*FileSystemPanel)
	src.Vfs = fs
	src.Entries = []*FileEntry{{VFSItem: vfs.VFSItem{Name: "test.json", Size: int64(len(data))}}}
	src.CursorIdx = 0
	toggle := func() {
		frame.ToggleAltPanel("quick_view", func(src *FileSystemPanel) AltPanel {
			return NewQuickViewPanel(src)
		})
	}
	toggle()
	q := frame.AltPanels[0].(*QuickViewPanel)
	if first := q.semanticModel(0, 1, false); first.PreviewKind != "loading" {
		t.Fatalf("Ctrl+Q waited for the initial read: %s (%s)", first.PreviewKind, first.Error)
	}
	select {
	case <-fs.started:
	case <-time.After(time.Second):
		t.Fatal("the first read never started")
	}
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": vtui.SemanticID(q), "columns": 57, "rows": 11})
	toggle()
	select {
	case <-fs.cancelled:
	case <-time.After(time.Second):
		t.Fatal("closing did not cancel the first read")
	}
	src.Vfs = fs.VFS
	toggle()
	reopened := frame.AltPanels[0].(*QuickViewPanel)
	page := waitPreviewWindow(t, reopened, func(page extui.SurfaceModel) bool { return page.Mode == "text" })
	if page.ViewportColumns != 57 || page.ViewportRows != 11 || page.ViewportStart != 0 || len(page.Rows) != 11 {
		t.Fatalf("first page on reopen: %dx%d, offset %d, %d rows", page.ViewportColumns, page.ViewportRows, page.ViewportStart, len(page.Rows))
	}
	toggle()
	if fs.open.Load() != 0 {
		t.Fatal("cancelled prefix read retained the file")
	}
}

func TestQuickViewPagingCancelsReadWhenFileChanges(t *testing.T) {
	dir := t.TempDir()
	data := strings.Repeat("first file\n", 100000)
	if err := os.WriteFile(filepath.Join(dir, "first.txt"), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "next.txt"), []byte("next file"), 0o600); err != nil {
		t.Fatal(err)
	}
	q, panel := quickViewContractFixture(t, dir,
		&FileEntry{VFSItem: vfs.VFSItem{Name: "first.txt", Size: int64(len(data))}},
		&FileEntry{VFSItem: vfs.VFSItem{Name: "next.txt", Size: 9}})
	fs := &previewCountingFS{VFS: panel.Vfs, block: make(chan struct{}), started: make(chan struct{}), cancelled: make(chan struct{})}
	panel.Vfs = fs
	id := vtui.SemanticID(q)
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": 50, "rows": 7})
	first := q.semanticModel(1, 0, true)
	seek := map[string]any{"action": "quickView.scroll", "target": id, "contentKey": first.ContentKey, "offset": 700000, "generation": 61}
	q.HandleSemanticAction(seek)
	// A drag should start the read in the action handler, without first
	// producing a complete scene just to discover that the page is absent.
	select {
	case <-fs.started:
	case <-time.After(2 * time.Second):
		t.Fatal("scroll waited for another scene before starting the read")
	}
	pending := q.semanticModel(1, 0, true).Surface
	if !pending.LayoutPending || pending.ViewportStart != 0 || len(pending.Rows) != 7 || pending.Rows[0].Text != "first file" {
		t.Fatal("a blocked read replaced the committed viewport")
	}
	panel.CursorIdx = 1
	next := q.semanticModel(1, 0, true)
	select {
	case <-fs.cancelled:
	case <-time.After(2 * time.Second):
		t.Fatal("reader not cancelled")
	}
	if fs.open.Load() != 0 || q.HandleSemanticAction(seek) || len(next.Surface.Rows) != 1 || next.Surface.Rows[0].Text != "next file" {
		t.Fatal("a stale file, action or reader survived navigation")
	}
	if pending.WindowRequestGeneration != 61 {
		t.Fatalf("unacknowledged request %d", pending.WindowRequestGeneration)
	}
}

func TestQuickViewPagingUTF16(t *testing.T) {
	dir := t.TempDir()
	const line = "ряд 🌎\r\n"
	raw, err := vfs.EncodeBytes([]byte(strings.Repeat(line, 40000)+"середина\r\n"+strings.Repeat(line, 40000)+"последняя"), 1200)
	if err != nil {
		t.Fatal(err)
	}
	if err = os.WriteFile(filepath.Join(dir, "utf16.txt"), raw, 0o600); err != nil {
		t.Fatal(err)
	}
	q, panel := quickViewContractFixture(t, dir, &FileEntry{VFSItem: vfs.VFSItem{Name: "utf16.txt", Size: int64(len(raw))}})
	fs := &previewCountingFS{VFS: panel.Vfs}
	panel.Vfs = fs
	id := vtui.SemanticID(q)
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": 55, "rows": 6})
	for _, step := range []struct {
		offset int
		want   string
	}{{0, "ряд 🌎"}, {40000*16 + 5, "середина"}, {len(raw), "последняя"}, {0, "ряд 🌎"}} {
		model := q.semanticModel(1, 0, true)
		q.HandleSemanticAction(map[string]any{"action": "quickView.scroll", "target": id, "contentKey": model.ContentKey, "offset": step.offset})
		page := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return len(page.Rows) > 0 })
		row := page.Rows[0]
		if step.offset == len(raw) {
			row = page.Rows[len(page.Rows)-1]
		}
		if row.Text != step.want || row.Offset > int64(step.offset) || row.EndOffset < int64(step.offset) {
			t.Fatalf("at %d wanted %q, got %q at [%d,%d]", step.offset, step.want, row.Text, row.Offset, row.EndOffset)
		}
	}
	if fs.bytes.Load() >= int64(len(raw)) {
		t.Fatal("UTF-16 preview read the whole file")
	}
	q.lastSearch = "СЕРЕДИНА"
	q.repeatSearch(false)
	waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool {
		return len(page.Rows) > 0 && page.Rows[0].Text == "середина"
	})
}

func TestQuickViewPagingSplitUTF8(t *testing.T) {
	dir := t.TempDir()
	data := strings.Repeat("x\n", 8191) + "a🌎b\n" + strings.Repeat("end\n", 6000)
	if err := os.WriteFile(filepath.Join(dir, "split.txt"), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	q, _ := quickViewContractFixture(t, dir, &FileEntry{VFSItem: vfs.VFSItem{Name: "split.txt", Size: int64(len(data))}})
	id := vtui.SemanticID(q)
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": 55, "rows": 6})
	model := q.semanticModel(1, 0, true)
	if model.PreviewKind != "text" || q.cacheCodepage != 65001 {
		t.Fatalf("kind %s codepage %d", model.PreviewKind, q.cacheCodepage)
	}
	q.HandleSemanticAction(map[string]any{"action": "quickView.scroll", "target": id, "contentKey": model.ContentKey, "offset": 16384})
	page := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return len(page.Rows) > 0 })
	if page.Rows[0].Text != "a🌎b" {
		t.Fatalf("split character in %q", page.Rows[0].Text)
	}
}

func TestQuickViewPagingViewportAtProbeBoundary(t *testing.T) {
	dir := t.TempDir()
	data := strings.Repeat(strings.Repeat("x", 199)+"\n", 5000)
	if err := os.WriteFile(filepath.Join(dir, "long.txt"), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	q, _ := quickViewContractFixture(t, dir, &FileEntry{VFSItem: vfs.VFSItem{Name: "long.txt", Size: int64(len(data))}})
	id := vtui.SemanticID(q)
	// With the viewer's four bytes per column the next row is the first
	// cache miss. A ListView with no extra row cannot start a wheel gesture.
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": 200, "rows": 78})
	page := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return len(page.Rows) == 78 })
	if len(page.WindowRows) <= 78 {
		t.Fatalf("no wheel range after the initial %d rows", len(page.Rows))
	}
}

func (f *previewCountingFile) Close() error {
	defer f.fs.open.Add(-1)
	return f.ReadAtCloser.Close()
}

func waitPreviewWindow(t *testing.T, q *QuickViewPanel, done func(extui.SurfaceModel) bool) extui.SurfaceModel {
	t.Helper()
	deadline := time.After(5 * time.Second)
	for {
		page := q.semanticModel(1, 0, true).Surface
		if !page.LayoutPending && done(page) {
			return page
		}
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-time.After(time.Millisecond):
		case <-deadline:
			t.Fatalf("waiting for page: top=%d size=%d pending=%v error=%q", page.ViewportStart, page.ContentExtent, page.LayoutPending, page.LoadError)
		}
	}
}

func TestQuickViewPagesLargeTextByByteOffset(t *testing.T) {
	dir := t.TempDir()
	const count = 100000
	var source strings.Builder
	for i := 0; i < count; i++ {
		fmt.Fprintf(&source, "{\"number\":%06d,\"value\":\"строка\"}\r\n", i)
	}
	const name = "rows.jsonl"
	data := source.String()
	if err := os.WriteFile(filepath.Join(dir, name), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	q, panel := quickViewContractFixture(t, dir, &FileEntry{VFSItem: vfs.VFSItem{Name: name, Size: int64(len(data))}})
	fs := &previewCountingFS{VFS: panel.Vfs}
	panel.Vfs = fs
	q.SetFocus(true)
	id := vtui.SemanticID(q)
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": 54, "rows": 7})
	first := q.semanticModel(1, 0, true)
	if first.Surface.ScrollUnit != "bytes" || first.Surface.ContentExtent != int64(len(data)) {
		t.Fatalf("file size=%d, preview exposes %d %s", len(data), first.Surface.ContentExtent, first.Surface.ScrollUnit)
	}
	if fs.bytes.Load() > 16*1024 || len(first.Surface.Rows) != 7 {
		t.Fatalf("opening a preview read %d bytes for %d rows", fs.bytes.Load(), len(first.Surface.Rows))
	}
	for _, line := range []int{520, 67000, 128, 99999} {
		offset := int64(line*(len(data)/count) + 4)
		if !q.HandleSemanticAction(map[string]any{"target": id, "action": "quickView.scroll", "contentKey": first.ContentKey, "offset": offset}) {
			t.Fatal("scroll rejected")
		}
		needle := fmt.Sprintf("%06d", line)
		page := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool {
			for _, row := range page.Rows {
				if strings.Contains(row.Text, needle) {
					return true
				}
			}
			return false
		})
		if len(page.Rows) != 7 || len(page.WindowRows) > 23 || page.ViewportStart != page.Rows[0].Offset {
			t.Fatalf("line %d, visible=%d buffered=%d top=%d", line, len(page.Rows), len(page.WindowRows), page.ViewportStart)
		}
	}
	q.ProcessKey(&vtinput.InputEvent{VirtualKeyCode: vtinput.VK_HOME, KeyDown: true})
	waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return page.ViewportStart == 0 && len(page.Rows) == 7 })
	q.ProcessKey(&vtinput.InputEvent{VirtualKeyCode: vtinput.VK_END, KeyDown: true})
	waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool {
		return len(page.Rows) == 7 && strings.Contains(page.Rows[6].Text, "099999")
	})
	q.ProcessKey(&vtinput.InputEvent{VirtualKeyCode: vtinput.VK_PRIOR, KeyDown: true})
	up := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return len(page.Rows) == 7 })
	if !strings.Contains(up.Rows[0].Text, "099986") {
		t.Fatalf("PgUp from last page stopped at %q", up.Rows[0].Text)
	}
	if n := fs.bytes.Load(); n >= int64(len(data))/2 {
		t.Fatalf("random navigation read %d of %d bytes", n, len(data))
	}
	q.Close()
	if fs.open.Load() != 0 {
		t.Fatal("reader still open after Quick View closed")
	}
}

func TestQuickViewPagingLongWrappedJSON(t *testing.T) {
	dir := t.TempDir()
	data := "{\"long\":\"" + strings.Repeat("1234567890", 31000) + "tail\"}"
	if err := os.WriteFile(filepath.Join(dir, "long.json"), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	q, _ := quickViewContractFixture(t, dir, &FileEntry{VFSItem: vfs.VFSItem{Name: "long.json", Size: int64(len(data))}})
	q.SetFocus(true)
	id := vtui.SemanticID(q)
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": 55, "rows": 8})
	first := q.semanticModel(1, 0, true)
	for _, step := range []struct {
		offset int
		cols   int
	}{{16400, 55}, {230000, 55}, {230000, 76}, {60982, 76}, {len(data), 76}} {
		q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": step.cols, "rows": 8})
		q.HandleSemanticAction(map[string]any{"action": "quickView.scroll", "target": id, "contentKey": first.ContentKey, "offset": step.offset})
		page := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return len(page.Rows) > 0 })
		if len(page.Rows) != 8 || page.ViewportStart > int64(step.offset) || page.ViewportStart+page.ViewportSpan < int64(step.offset) {
			t.Fatalf("wanted %d, viewport is %d+%d", step.offset, page.ViewportStart, page.ViewportSpan)
		}
		for _, row := range page.Rows {
			if row.Offset%int64(step.cols) != 0 || row.LogicalLine != page.Rows[0].LogicalLine || row.Text != data[row.Offset:row.EndOffset] {
				t.Fatalf("invalid fragment %q at offset %d", row.Text, row.Offset)
			}
		}
	}
}

func TestQuickViewPagingDragWithinWrappedLine(t *testing.T) {
	dir := t.TempDir()
	data := "{\"values\":[" + strings.Repeat("123456789,", 90000) + "0]}"
	if err := os.WriteFile(filepath.Join(dir, "values.json"), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	q, panel := quickViewContractFixture(t, dir, &FileEntry{VFSItem: vfs.VFSItem{Name: "values.json", Size: int64(len(data))}})
	fs := &previewCountingFS{VFS: panel.Vfs}
	panel.Vfs = fs
	id := vtui.SemanticID(q)
	const width = 83
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": id, "columns": width, "rows": 24})
	first := q.semanticModel(1, 0, true)
	drag := func(offset int64) {
		t.Helper()
		if !q.HandleSemanticAction(map[string]any{"action": "quickView.scroll", "target": id, "contentKey": first.ContentKey, "offset": offset}) {
			t.Fatal("scroll rejected")
		}
		page := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return len(page.Rows) > 0 })
		if page.ViewportStart != offset-offset%width || page.Rows[0].Text != data[page.ViewportStart:page.ViewportStart+width] {
			t.Fatalf("seek %d landed at %d", offset, page.ViewportStart)
		}
	}
	drag(520000)
	warm := fs.bytes.Load()
	started := time.Now()
	offsets := []int64{535000, 514000, 530000, 501000, 540000, 510000}
	for _, offset := range offsets {
		drag(offset)
	}
	extra := fs.bytes.Load() - warm
	t.Logf("%d warmed drag steps in %s, %d more bytes read", len(offsets), time.Since(started), extra)
	if extra != 0 {
		t.Fatal("drag within the cached region reread the beginning of a long line")
	}
}

func TestQuickViewPagingSearchAndMarksBeyondProbe(t *testing.T) {
	dir := t.TempDir()
	data := strings.Repeat("before\n", 42000) + "needle 1\n" + strings.Repeat("middle\n", 72000) + "needle 2\n" + strings.Repeat("after\n", 2000)
	if err := os.WriteFile(filepath.Join(dir, "search.txt"), []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	q, _ := quickViewContractFixture(t, dir, &FileEntry{VFSItem: vfs.VFSItem{Name: "search.txt", Size: int64(len(data))}})
	q.SetFocus(true)
	first := q.semanticModel(1, 0, true)
	if first.Surface.ContentExtent != int64(len(data)) || first.Surface.ScrollUnit != "bytes" {
		t.Fatal("initial scene must describe the entire file")
	}
	q.HandleSemanticAction(map[string]any{"action": "quickView.viewport", "target": first.ID, "columns": 55, "rows": 8})
	q.lastSearch = "NEEDLE"
	for i, text := range []string{"needle 1", "needle 2", "needle 1"} {
		q.repeatSearch(false)
		page := waitPreviewWindow(t, q, func(page extui.SurfaceModel) bool { return len(page.Rows) > 0 && page.Rows[0].Text == text })
		q.ProcessKey(&vtinput.InputEvent{VirtualKeyCode: vtinput.VK_INSERT, KeyDown: true})
		if marked, ok := q.textMarks[page.ViewportStart]; (i < 2 && marked != text) || (i == 2 && ok) {
			t.Fatalf("wrong mark on %q", text)
		}
		waitPreviewWindow(t, q, func(next extui.SurfaceModel) bool { return next.ViewportStart > page.ViewportStart })
	}
	if len(q.textMarks) != 1 || q.textMarks[int64(strings.Index(data, "needle 2"))] != "needle 2" {
		t.Fatal("marks must use file positions across pages")
	}
}
