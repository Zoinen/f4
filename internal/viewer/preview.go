package viewer

import (
	"context"
	"strings"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/vfs"
)

// A docked preview can change files on every pointer movement. Even a local
// cache miss goes through ViewerBackend's cancellable background reader.
type previewFile struct{ vfs.ReadAtCloser }

func (previewFile) ReadAccessProfile() vfs.ReadAccessProfile { return vfs.ReadAccessUnknownExpensive }

// PreviewDocument uses F3's byte-addressed row construction without creating
// a frame, registering Viewer events or saving a standalone reading position.
type PreviewDocument struct {
	view    ViewerView
	source  *ViewerBackend
	decoded *previewDecodedPage
	target  int64
	window  semantic.SemanticSurfaceWindow
	dirty   bool
}

// NewPreviewDocument takes ownership of the sampled file and its prefix.
func NewPreviewDocument(file vfs.ReadAtCloser, prefix []byte) *PreviewDocument {
	start := len(prefix) - len(vfs.StripUTF8BOM(prefix))
	ctx, cancel := context.WithCancel(context.Background())
	backend := &ViewerBackend{
		File: previewFile{file}, size: file.Size() - int64(start), DataOffset: int64(start),
		cacheData: prefix[start:], ctx: ctx, cancelCtx: cancel, codepage: 65001,
		totalLines: -1, totalForSize: -1,
	}
	return &PreviewDocument{
		source: backend,
		// Qt can expose a partial row below the last complete one. Keep
		// another row available for the gesture that triggers prefetch.
		view:  ViewerView{Backend: backend, Codepage: 65001, minimumTrailingRows: 2},
		dirty: true,
	}
}

func (doc *PreviewDocument) Close() {
	doc.view.projectionContinuationPending = false
	_ = doc.source.Close()
}

func (doc *PreviewDocument) Size() int64 { return doc.source.Size() }

// Seek accepts both exact row starts from a wheel gesture and arbitrary
// scrollbar offsets. A distant seek must not scan from the previous page.
func (doc *PreviewDocument) Seek(offset int64) {
	v := &doc.view
	doc.target = max(0, min(offset, doc.Size()-1))
	v.SemanticProjection = nil
	v.semanticLoadError = ""
	v.TopOffset, v.SemanticNeedsReflow = doc.target, true
	if doc.target < doc.window.Start || doc.target >= doc.window.End {
		v.SemanticWrapSeek = SemanticWrapSeekState{}
	}
	doc.dirty = true
}

// Move navigates using the same overscan rows that are visible to Qt.
func (doc *PreviewDocument) Move(delta int) bool {
	window := doc.window
	if !doc.dirty && ((delta < 0 && doc.target == 0) || (delta > 0 && doc.target+window.ViewportSpan == doc.Size())) {
		return false
	}
	before := doc.target
	index := window.ViewportRow + delta
	switch {
	case index < 0 && delta >= -window.ViewportRows && window.Start > 0:
		doc.Seek(window.Start - 1)
	case index < 0:
		doc.Seek(0)
	case index >= len(window.Rows) && delta <= window.ViewportRows:
		doc.Seek(window.End)
	case index >= len(window.Rows):
		doc.Seek(doc.Size())
	default:
		doc.Seek(window.Rows[index].Offset)
	}
	return doc.target != before
}

// CurrentRow is from the committed page even if a different page is loading.
func (doc *PreviewDocument) CurrentRow() (int64, string, bool) {
	if doc.window.ViewportRow >= len(doc.window.Rows) {
		return 0, "", false
	}
	row := doc.window.Rows[doc.window.ViewportRow]
	return row.Offset, row.Text, true
}

// Configure keeps the source anchor across reflow, including encoding changes.
// The panel uses the return value to invalidate actions for an old layout.
func (doc *PreviewDocument) Configure(columns, rows, left, codepage int, wrap bool) bool {
	v := &doc.view
	if v.NativeViewportColumns == columns && v.NativeViewportRows == rows &&
		v.WrapMode == wrap && v.LeftColumn == left && v.layoutTabSize == effectiveViewerTabSize() && v.Codepage == codepage {
		return false
	}
	if v.Codepage != codepage {
		doc.decoded = nil
		v.Backend = doc.source
		v.Codepage = codepage
	}
	v.NativeViewportColumns, v.NativeViewportRows = columns, rows
	v.WrapMode, v.LeftColumn = wrap, left
	v.ensureTextLayoutSettings()
	v.SemanticWrapSeek = SemanticWrapSeekState{}
	// Positions include the tab origin and belong to this exact layout.
	// A transcoded page has its own moving UTF-8 coordinate space.
	v.wrapCheckpoints = nil
	if wrap && codepage == 65001 {
		v.wrapCheckpoints = new(viewerWrapCheckpoints)
	}
	doc.Seek(doc.target)
	return true
}

// Window returns only complete pages. While a cache miss or a bounded
// projection is pending the previous page stays visible, with its own offsets.
func (doc *PreviewDocument) Window() (semantic.SemanticSurfaceWindow, bool) {
	v := &doc.view
	rows := v.NativeViewportRows
	if !doc.dirty {
		return doc.window, true
	}
	if v.SemanticNeedsReflow {
		if v.Codepage != 65001 {
			if err := doc.prepareDecodedPage(); err != nil {
				if viewerProjectionLoading(err) {
					return doc.pending("")
				}
				return doc.pending(err.Error())
			}
		}
		top, ready := v.semanticResolveTextWindowOffset(v.TopOffset)
		if !ready {
			return doc.pending(v.semanticLoadError)
		}
		v.TopOffset, v.SemanticNeedsReflow = top, false
	}
	window := v.semanticWindow()
	if !window.Ready {
		return doc.pending(window.LoadError)
	}
	// At EOF re-anchor construction at the last full page, so PgUp and
	// the first upward wheel gesture still have a viewport of earlier rows.
	if window.End == v.Backend.Size() && window.ViewportRow > 0 && len(window.Rows)-window.ViewportRow < rows {
		v.TopOffset = window.Rows[max(0, len(window.Rows)-rows)].Offset
		window = v.semanticWindow()
		if !window.Ready {
			return doc.pending(window.LoadError)
		}
	}
	if doc.decoded != nil {
		doc.decoded.mapOffsets(&window)
	}
	if window.ViewportRow < len(window.Rows) {
		doc.target = window.Rows[window.ViewportRow].Offset
		last := min(window.ViewportRow+rows, len(window.Rows)) - 1
		window.ViewportSpan = window.Rows[last].EndOffset - doc.target
	}
	line := 0
	for i := range window.Rows {
		row := &window.Rows[i]
		if row.DisplayColumn == 0 {
			line++
		}
		row.LogicalLine = line
		// Quick View uses plain text leaves. Keep the exact source text for
		// ordinary rows and the viewer's expanded cells for tabs and panning.
		if strings.ContainsRune(row.Text, '\t') || v.LeftColumn != 0 {
			var text strings.Builder
			for _, run := range row.Runs {
				text.WriteString(run.Text)
			}
			row.Text = strings.TrimRight(text.String(), " ")
		}
		row.Runs, row.ContentKey = nil, ""
	}
	doc.window, doc.dirty = window, false
	return doc.window, true
}

func (doc *PreviewDocument) pending(message string) (semantic.SemanticSurfaceWindow, bool) {
	window := doc.window
	window.LoadError = message
	return window, false
}
