package panel

import (
	"context"
	"maps"
	"slices"
	"strings"

	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/vtui"
)

func (q *QuickViewPanel) configureTextDocument() (int, int) {
	columns, rows := q.semanticViewport.Columns, q.semanticViewport.Rows
	if columns <= 0 || rows <= 0 {
		// The first scene precedes Qt's measurement. Give it the same
		// byte-based contract so no action can misinterpret rows as bytes.
		columns, rows = max(1, q.X2-q.X1-1), max(1, q.fileViewportRows())
	}
	if q.textDocument.Configure(columns, rows, q.scrollX, q.cacheCodepage, q.Wrap) {
		q.semanticLayoutRevision++
	}
	return columns, rows
}

// textSurface uses source byte offsets for a file-backed document. A
// scrollbar jump can target any part of the file without counting lines.
func (q *QuickViewPanel) textSurface(model extui.QuickViewModel) extui.SurfaceModel {
	columns, rows := q.configureTextDocument()
	window, ready := q.textDocument.Window()
	top := window.ViewportRow
	visible := window.Rows[top:min(len(window.Rows), top+rows)]
	var offset int64
	if len(visible) > 0 {
		offset = visible[0].Offset
	}
	return extui.SurfaceModel{
		ID: model.ID, Kind: "quick_view", Mode: "text",
		Title: model.Title, Path: model.Path, BaseName: model.Name,
		WrapMode: q.Wrap, ScrollLeft: q.scrollX, DocumentKey: model.ContentKey,
		ScrollAction: "quickView.scroll", ScrollUnit: "bytes",
		WindowStart: window.Start, WindowEnd: window.End,
		ViewportStart: offset, ViewportSpan: window.ViewportSpan,
		ContentExtent: q.textDocument.Size(), ContentExtentKnown: true,
		ViewportRow: top, ViewportRows: rows, ViewportColumns: columns,
		WindowGeneration:        q.semanticWindowGeneration,
		WindowRequestGeneration: q.semanticWindowGeneration,
		LayoutRevision:          q.semanticLayoutRevision, LayoutPending: !ready,
		LoadError: window.LoadError, Rows: visible, WindowRows: window.Rows,
	}
}

func (q *QuickViewPanel) toggleTextMark() {
	offset, text, ok := q.textDocument.CurrentRow()
	if !ok {
		return
	}
	if _, marked := q.textMarks[offset]; marked {
		delete(q.textMarks, offset)
		return
	}
	if q.textMarks == nil {
		q.textMarks = make(map[int64]string)
	}
	q.textMarks[offset] = text
}

func (q *QuickViewPanel) copyPagedText() {
	if len(q.textMarks) == 0 {
		if _, text, ok := q.textDocument.CurrentRow(); ok {
			q.copyText(text, 0)
		}
		return
	}
	lines := make([]string, 0, len(q.textMarks))
	for _, offset := range slices.Sorted(maps.Keys(q.textMarks)) {
		lines = append(lines, q.textMarks[offset])
	}
	q.copyText(strings.Join(lines, "\n"), len(lines))
}

func (q *QuickViewPanel) resetTextSearch() {
	if q.searchCancel != nil {
		q.searchCancel()
		q.searchCancel = nil
	}
	q.searchOffset = -1
}

func (q *QuickViewPanel) searchPagedText(reverse bool) {
	doc, pattern, cp := q.textDocument, q.lastSearch, q.cacheCodepage
	start := q.searchOffset + 1
	if reverse {
		start = q.searchOffset
		if start <= 0 {
			start = doc.Size()
		}
	}
	if q.searchCancel != nil {
		q.searchCancel()
	}
	ctx, cancel := context.WithCancel(context.Background())
	q.searchCancel = cancel
	frames := vtui.FrameManager
	go func() {
		match := doc.Find(ctx, pattern, start, reverse, cp)
		if match < 0 && ctx.Err() == nil {
			// Repeat wraps once at EOF, just like the sampled preview.
			wrap := int64(0)
			if reverse {
				wrap = doc.Size()
			}
			if wrap != start {
				match = doc.Find(ctx, pattern, wrap, reverse, cp)
			}
		}
		if ctx.Err() != nil {
			return
		}
		frames.PostTaskWithRedrawDecision(func() bool {
			if ctx.Err() != nil || q.textDocument != doc {
				return false
			}
			cancel()
			q.searchCancel = nil
			if match < 0 {
				return false
			}
			q.searchOffset = match
			doc.Seek(match)
			q.semanticWindowGeneration++
			return true
		})
	}()
}
