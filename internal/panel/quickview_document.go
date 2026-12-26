package panel

import (
	"context"
	"errors"

	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

type quickViewDocument struct {
	mode, key string
	release   func()
}

func quickViewDocumentMode(path string) string {
	switch {
	case viewer.SupportsOffice(path):
		return "office"
	case semantic.MarkdownViewerEnabled.Load() && viewer.IsMarkdownFile(path):
		return "markdown"
	default:
		return ""
	}
}

func (r quickViewFileResult) close() {
	if r.document != nil {
		r.document.Close()
	}
	if r.native != nil {
		r.native.release()
	}
}

// Capture the negotiated mode and broker before leaving the UI goroutine.
// As with F3, inputs outside the reader's limits keep the ordinary viewer.
func documentPreviewLoader(mode string, broker *plughost.ExtUiMediaBroker) func(context.Context, vfs.VFS, string) quickViewFileResult {
	return func(ctx context.Context, fs vfs.VFS, path string) quickViewFileResult {
		doc := &quickViewDocument{mode: mode}
		readCtx := vfs.WithoutElevation(ctx)
		switch mode {
		case "office":
			doc.key, doc.release, _ = viewer.OpenOfficeDocument(readCtx, fs, path, broker)
		case "markdown":
			if raw, err := viewer.ReadMarkdownSource(readCtx, fs, path); err == nil && ctx.Err() == nil {
				source := []byte(viewer.PrepareMarkdown(raw))
				// The range protocol requires at least one byte.
				if len(source) == 0 {
					source = []byte("\n")
				}
				doc.key, doc.release = broker.RegisterDocument(func(ctx context.Context, query string) ([]byte, error) {
					if query != "markdown" {
						return nil, errors.New("unknown Markdown request")
					}
					return source, ctx.Err()
				}, func() {})
			}
		}
		if doc.key != "" {
			return quickViewFileResult{native: doc}
		}
		if err := ctx.Err(); err != nil {
			return quickViewFileResult{Err: err}
		}
		return loadNativeQuickView(ctx, fs, path)
	}
}

// F4 leaves the formatted preview for this selection only.
func (q *QuickViewPanel) showDocumentSource() bool {
	selection, ok := q.prepareSelection()
	if !ok || q.nativeDocument == nil {
		return false
	}
	mode := q.nativeDocument.mode
	q.cancelFilePreview()
	q.bumpSemanticContentKey()
	request := vfs.QuickViewRequest{VFS: q.src.Vfs, Path: selection.path, Item: selection.item.VFSItem}
	q.startFilePreview(selection.key, request, nil, func(ctx context.Context, fs vfs.VFS, path string) quickViewFileResult {
		result := loadNativeQuickView(ctx, fs, path)
		if mode == "office" && result.Err == nil && !result.Binary {
			result.forceHex = true
			result.Lines = hexDumpLines(result.raw)
		}
		return result
	})
	vtui.FrameManager.Redraw()
	return true
}

// MarkdownPreviewSource validates the link's originating resource before a
// relative link is resolved in its original filesystem.
func (q *QuickViewPanel) MarkdownPreviewSource(key string) (vfs.VFS, string) {
	if !q.cacheValid || q.nativeDocument == nil || q.nativeDocument.mode != "markdown" || q.nativeDocument.key != key {
		return nil, ""
	}
	if _, ok := q.prepareSelection(); !ok || q.nativeDocument == nil || q.nativeDocument.key != key {
		return nil, ""
	}
	return q.src.Vfs, q.cachePath
}
