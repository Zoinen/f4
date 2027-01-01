package editor

import (
	"bytes"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// BenchmarkNativeDocument measures the Go side of F3 and F4 up to a usable
// native window, including asynchronous reads for the viewer. F4 starts with
// its normal UTF-8 streaming prefix and scrolls on an already indexed table.
// The Qt compositor, syntax plugins and the background indexing pass are
// outside the measurement.
func BenchmarkNativeDocument(b *testing.B) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	for _, sample := range []struct {
		name string
		line string
		wrap bool
	}{
		{"ascii", "2026-01-02T03:04:05 INFO opened file successfully, source=local\n", false},
		{"unicode", "2026-01-02T03:04:05\tПроверка текста 界\tПуть к файлу\n", false},
		{"wrapped", string(bytes.Repeat([]byte("abcdefghij"), 80)) + "\n", true},
		{"minified", "abcdefghij", true},
	} {
		b.Run(sample.name, func(b *testing.B) {
			dir := b.TempDir()
			path := filepath.Join(dir, "sample.txt")
			data := bytes.Repeat([]byte(sample.line), 1+(4<<20)/len(sample.line))
			if err := os.WriteFile(path, data, 0600); err != nil {
				b.Fatal(err)
			}
			fs := vfs.NewOSVFS(dir)
			const width, height = 160, 40
			stride := len(sample.line)
			if sample.wrap {
				stride = width
			}
			openViewer := func(b *testing.B) *viewer.ViewerView {
				v, err := viewer.NewViewerView(b.Context(), fs, path)
				if err != nil {
					b.Fatal(err)
				}
				v.WrapMode = sample.wrap
				v.SetPosition(0, 0, width, height)
				v.NativeViewportColumns, v.NativeViewportRows, v.NativeViewportRevision = width, height, 1
				v.SetVisible(true)
				return v
			}
			b.Run("F3Open", func(b *testing.B) {
				for b.Loop() {
					v := openViewer(b)
					benchmarkNativeWindow(b, v)
					v.Close()
				}
			})
			b.Run("F3Scroll", func(b *testing.B) {
				v := openViewer(b)
				defer v.Close()
				benchmarkNativeWindow(b, v)
				i := 0
				for b.Loop() {
					pos := int64((128 + i%512) * stride)
					v.HandleSemanticAction(map[string]any{
						"target": vtui.SemanticID(v), "action": "viewer.scrollWindow", "offset": pos,
					})
					benchmarkNativeWindow(b, v)
					if v.TopOffset > pos || v.TopOffset+width < pos {
						b.Fatalf("wanted offset %d, got %d", pos, v.TopOffset)
					}
					i++
				}
			})
			setupEditor := func(e *EditorView) {
				e.WordWrap = sample.wrap
				e.SetPosition(0, 0, width, height)
				e.NativeViewportColumns, e.NativeViewportRows, e.NativeViewportRevision = width, height, 1
				e.SetVisible(true)
			}
			b.Run("F4Open", func(b *testing.B) {
				for b.Loop() {
					f, err := fs.Open(b.Context(), path)
					if err != nil {
						b.Fatal(err)
					}
					header := make([]byte, 16<<10)
					if _, err := fileops.ReadDocumentBytes(b.Context(), f, header, 0); err != nil {
						b.Fatal(err)
					}
					pt, buf, err := NewUTF8PieceTableContext(b.Context(), f, f.Size(), header)
					if err != nil {
						b.Fatal(err)
					}
					e := NewEditorViewIndexedLater(pt, fs, path)
					e.File, e.AsyncBuf = f, buf
					setupEditor(e)
					benchmarkNativeWindow(b, e)
					e.Close()
					select {
					case task := <-vtui.FrameManager.TaskChan:
						task()
					default:
					}
				}
			})
			b.Run("F4Scroll", func(b *testing.B) {
				e := NewEditorView(piecetable.New(data), fs, path)
				defer e.Close()
				setupEditor(e)
				e.EnsureEngineWidth()
				e.Engine.GetTotalVisualRows()
				benchmarkNativeWindow(b, e)
				i := 0
				for b.Loop() {
					top := 128 + i%512
					e.HandleSemanticAction(map[string]any{
						"target": vtui.SemanticID(e), "action": "editor.scroll", "visualRow": top,
					})
					benchmarkNativeWindow(b, e)
					if e.ScrollTopRow != top {
						b.Fatalf("wanted row %d, got %d", top, e.ScrollTopRow)
					}
					i++
				}
			})
		})
	}
}

func benchmarkNativeWindow(b *testing.B, doc interface {
	SemanticNode(*vtui.SemanticContext) map[string]any
}) {
	for {
		node := doc.SemanticNode(nil)
		if !semantic.Bool(node["layoutPending"]) {
			if semantic.Int64(node["viewportSpan"]) <= 0 {
				b.Fatal("empty viewport")
			}
			return
		}
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-time.After(5 * time.Second):
			b.Fatal("timeout waiting for native window")
		}
	}
}
