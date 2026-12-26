package panel

import (
	"context"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestQuickViewDocumentSession(t *testing.T) {
	broker, err := plughost.NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	defer broker.Close()
	defer semantic.OfficeViewerEnabled.Store(semantic.OfficeViewerEnabled.Swap(true))
	defer semantic.MarkdownViewerEnabled.Store(semantic.MarkdownViewerEnabled.Swap(true))
	for _, name := range []string{"Guide.MD", "Notes.markdown", "table.CSV", "table.tsv", "table.tab",
		"book.xls", "book.XLSX", "letter.doc", "letter.DOCX"} {
		t.Run(name, func(t *testing.T) {
			mode := "office"
			if viewer.IsMarkdownFile(name) {
				mode = "markdown"
			} else if !viewer.SupportsOffice("table.csv") {
				t.Skip("Office renderer is optional in the terminal-only build")
			}
			if got := quickViewDocumentMode(name); got != mode {
				t.Fatalf("routed %s to %q", name, got)
			}
			q, src, _ := newQuickViewProviderFixture(t, map[string][]byte{name: []byte("# Title\n\nprivate,contents\n")})
			selection, ok := q.prepareSelection()
			if !ok {
				t.Fatal("no selection")
			}
			q.cancelFilePreview()
			request := vfs.QuickViewRequest{VFS: src.Vfs, Path: selection.path, Item: selection.item.VFSItem}
			q.startFilePreview(selection.key, request, nil, documentPreviewLoader(mode, broker))
			// The dock negotiates video playback when its source session
			// attaches, potentially before the document worker finishes.
			q.setNativeVideos(true)
			if _, ok := q.prepareSelection(); !ok || !q.cacheLoading {
				t.Fatal("attaching video playback interrupted the pending document")
			}
			waitForQuickView(t, func() bool { return !q.cacheLoading })
			model := q.presentationModel(1, 0, true)
			frame := model.Surface
			if model.PreviewKind != mode || frame.Mode != mode || frame.DocumentKey == "" ||
				frame.DocumentKey == model.ContentKey || frame.BaseName != name || frame.Path != selection.path ||
				frame.MarkdownSource != nil || len(frame.Rows)+len(frame.WindowRows)+len(model.HeaderRows) != 0 {
				t.Fatalf("expected the native document without inline payload, got %+v", model)
			}
			if again := q.presentationModel(1, 0, false); again.Surface.DocumentKey != frame.DocumentKey || again.Active {
				t.Fatal("focus change reopened the document")
			}
			q.setNativeMedia(true, false)
			if again := q.presentationModel(1, 0, false); again.Surface.DocumentKey != frame.DocumentKey || q.cacheLoading {
				t.Fatal("changing media capabilities reopened the document")
			}
			if mode == "markdown" {
				if fs, path := q.MarkdownPreviewSource(frame.DocumentKey); fs != src.Vfs || path != frame.Path {
					t.Fatal("lost the VFS context for relative links")
				}
				if fs, _ := q.MarkdownPreviewSource("obsolete"); fs != nil {
					t.Fatal("accepted a stale link")
				}
			}
			released := 0
			release := q.nativeDocument.release
			q.nativeDocument.release = func() { released++; release() }
			if !q.showDocumentSource() {
				t.Fatal("F4 did not leave the document reader")
			}
			waitForQuickView(t, func() bool { return !q.cacheLoading })
			plain := q.presentationModel(1, 0, true)
			if mode == "office" && plain.PreviewKind != "hex" || mode == "markdown" && plain.PreviewKind != "text" {
				t.Fatalf("unexpected F4 mode %q", plain.PreviewKind)
			}
			q.Close()
			if released != 1 || q.nativeDocument != nil {
				t.Fatalf("session release count %d", released)
			}
		})
	}
}

func TestQuickViewDocumentCancellation(t *testing.T) {
	q, src, _ := newQuickViewProviderFixture(t, map[string][]byte{"slow.md": []byte("# Hello")})
	selection, _ := q.prepareSelection()
	q.cancelFilePreview()
	released := make(chan struct{})
	request := vfs.QuickViewRequest{VFS: src.Vfs, Path: selection.path, Item: selection.item.VFSItem}
	q.startFilePreview(selection.key, request, nil, func(ctx context.Context, fs vfs.VFS, path string) quickViewFileResult {
		return quickViewFileResult{native: &quickViewDocument{mode: "markdown", key: "obsolete", release: func() { close(released) }}}
	})
	select {
	case apply := <-vtui.FrameManager.TaskChan:
		q.Close()
		apply()
	case <-time.After(time.Second):
		t.Fatal("no asynchronous completion")
	}
	select {
	case <-released:
	default:
		t.Fatal("discarded completion retained its document")
	}
	if q.nativeDocument != nil {
		t.Fatal("closed dock accepted a late preview")
	}
}

func TestQuickViewDocumentFallsBackToPagedText(t *testing.T) {
	broker, err := plughost.NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	defer broker.Close()
	q, src, _ := newQuickViewProviderFixture(t, map[string][]byte{
		"big.md": []byte(strings.Repeat("x\n", viewer.MarkdownViewMaxSize/2+1)),
	})
	defer q.Close()
	result := documentPreviewLoader("markdown", broker)(t.Context(), src.Vfs, src.Vfs.Join(src.Vfs.GetPath(), "big.md"))
	defer result.close()
	if result.Err != nil || result.native != nil || result.document == nil {
		t.Fatalf("oversized Markdown did not use the paged reader: %v", result.Err)
	}
}
