package viewer

import (
	"bytes"
	"context"
	"slices"
	"strings"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/vtui"
)

// Keep the cell-to-byte maps of the published window. A hit on either half
// of a wide glyph, or anywhere inside a tab, addresses the same source byte.
type viewerSelectionRow struct {
	start, end int64
	offsets    []int
}

type viewerUnitSelection struct {
	layout        uint64
	line          bool
	anchor, focus int64
	released      bool
	copyTask      *vtui.TaskContext
}

func (vv *ViewerView) clearUnitSelection() {
	if s := vv.unitSelection; s != nil {
		if s.copyTask != nil {
			s.copyTask.Cancel()
		}
		vv.selectionActive = false
		vv.unitSelection = nil
	}
}

func (vv *ViewerView) beginUnitSelection(offset int64, line bool) {
	vv.clearUnitSelection()
	vv.unitSelection = &viewerUnitSelection{layout: vv.SemanticLayoutRevision, line: line, anchor: offset, focus: offset}
	vv.resolveUnitSelection(false)
}

func (vv *ViewerView) setUnitRange(start, end int64) {
	// The console selection includes its final byte.
	vv.selectionAnchor, vv.selectionCurrent = start, end-1
	vv.selectionActive = start < end
}

func (vv *ViewerView) handleUnitSelection(action map[string]any) {
	phase, unit := semantic.String(action["phase"]), semantic.String(action["unit"])
	if phase == "clear" {
		vv.clearUnitSelection()
		return
	}
	if (phase != "press" && phase != "move" && phase != "release") || (unit != "line" && unit != "word") {
		return
	}
	line := unit == "line"
	s := vv.unitSelection
	if phase != "press" && (s == nil || s.released || s.layout != vv.SemanticLayoutRevision || s.line != line) {
		return
	}
	offset := semantic.Int64(action["rowOffset"])
	for _, row := range vv.selectionRows {
		if row.start != offset {
			continue
		}
		if !line && len(row.offsets) != 0 {
			column := max(0, min(semantic.Int(action["column"]), len(row.offsets)-1))
			offset += int64(row.offsets[column])
		}
		if phase == "press" {
			vv.beginUnitSelection(offset, line)
			return
		}
		s.focus = offset
		s.released = phase == "release"
		vv.resolveUnitSelection(s.released)
		return
	}
}

// Use the editor's word dividers and its convention of including the line
// terminator. The byte at a separator also serves as the preceding word's
// exclusive end. Neither endpoint depends on the number of screen columns.
func unitBounds(data []byte, lo, hi int, line, ansi bool) (int, int, bool, bool) {
	if line {
		left := bytes.LastIndexByte(data[:lo], '\n')
		right := bytes.IndexByte(data[hi:], '\n')
		if right < 0 {
			return left + 1, len(data), left < 0, true
		}
		return left + 1, hi + right + 1, left < 0, false
	}
	var original []int
	if ansi {
		data, original, _ = stripANSI(data)
		lo, _ = slices.BinarySearch(original, lo)
		hi, _ = slices.BinarySearch(original, hi)
	}
	divider := func(r rune) bool { return r == '\r' || r == '\n' || GetCharCategory(r) != CatWord }
	start := bytes.LastIndexFunc(data[:lo], divider) + 1
	end := bytes.IndexFunc(data[hi:], divider)
	if end < 0 {
		end = len(data)
	} else {
		end += hi
	}
	moreLeft, moreRight := start == 0, end == len(data)
	if ansi {
		start, end = original[start], original[end]
		if moreLeft {
			// A chunk consisting entirely of escape codes must still make
			// progress when scanning backwards through the source.
			start = 0
		}
	}
	return start, end, moreLeft, moreRight
}

// A selection usually fits in one already loaded, immutable display buffer.
func (b *ViewerBackend) selectionBuffer(lo, hi int64) (int64, []byte) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if lo >= b.cacheOff && hi < b.cacheOff+int64(len(b.cacheData)) {
		return b.cacheOff, b.cacheData
	}
	if lo >= b.cacheOff2 && hi < b.cacheOff2+int64(len(b.cacheData2)) {
		return b.cacheOff2, b.cacheData2
	}
	return 0, nil
}

func (vv *ViewerView) resolveUnitSelection(copyText bool) {
	s := vv.unitSelection
	lo, hi := min(s.anchor, s.focus), max(s.anchor, s.focus)
	backend, ansi, line := vv.Backend, vv.AnsiMode, s.line
	size := backend.Size()
	base, data := backend.selectionBuffer(lo, hi)
	if len(data) != 0 {
		first, last, left, right := unitBounds(data, int(lo-base), int(hi-base), line, ansi)
		vv.setUnitRange(base+int64(first), base+int64(last))
		if (!left || base == 0) && (!right || base+int64(last) == size) {
			if copyText {
				vv.copyUnitSelection(unitText(data[first:last], ansi))
			}
			return
		}
	} else {
		vv.setUnitRange(lo, hi+1)
	}
	if !copyText || s.copyTask != nil {
		return
	}
	// A minified document can extend past both edges of the cache. Finish
	// the copy off the UI thread, without evicting the displayed window.
	s.copyTask = vtui.RunAsync(func(task *vtui.TaskContext) {
		start, end, text := backend.readSelection(task.Context, lo, hi, line, ansi)
		task.RunOnUI(func() {
			defer task.Cancel()
			s.copyTask = nil
			if task.Err() != nil || vv.unitSelection != s || vv.Backend != backend ||
				s.layout != vv.SemanticLayoutRevision || text == "" {
				return
			}
			vv.setUnitRange(start, end)
			vv.copyUnitSelection(text)
		})
	})
}

// Read each source chunk once, even when both boundaries are far outside
// the viewport. Only the clipboard result needs to span the whole range.
func (b *ViewerBackend) readSelection(ctx context.Context, lo, hi int64, line, ansi bool) (int64, int64, string) {
	const chunk = 64 * 1024
	start, end, size := lo, lo, b.Size()
	var parts [][]byte
	for start > 0 {
		base := max(int64(0), start-chunk)
		data, err := b.readAtWithoutCache(ctx, base, int(start-base))
		if err != nil || len(data) == 0 {
			return 0, 0, ""
		}
		first, _, left, _ := unitBounds(data, len(data), len(data), line, ansi)
		parts = append(parts, data[first:])
		start = base + int64(first)
		if !left {
			break
		}
	}
	slices.Reverse(parts)
	for end < size {
		data, err := b.readAtWithoutCache(ctx, end, int(min(chunk, size-end)))
		if err != nil || len(data) == 0 {
			return 0, 0, ""
		}
		last, right := len(data), true
		if hi < end+int64(last) {
			_, last, _, right = unitBounds(data, 0, int(max(0, hi-end)), line, ansi)
		}
		parts = append(parts, data[:last])
		end += int64(last)
		if !right {
			break
		}
	}
	if ctx.Err() != nil || hi >= size {
		return 0, 0, ""
	}
	if ansi {
		return start, end, unitText(bytes.Join(parts, nil), true)
	}
	var text strings.Builder
	text.Grow(int(end - start))
	for _, part := range parts {
		text.Write(part)
	}
	return start, end, text.String()
}

func unitText(data []byte, ansi bool) string {
	if ansi {
		data, _, _ = stripANSI(data)
	}
	return string(data)
}

func (vv *ViewerView) copyUnitSelection(text string) {
	if text == "" {
		return
	}
	if vv.OnCopySelection != nil {
		vv.OnCopySelection(text)
	} else {
		go vtui.SetClipboard(text)
	}
}

// Project just the two endpoints onto the existing native selection overlay.
// The underlying styled rows and their content keys stay unchanged.
func (vv *ViewerView) projectUnitSelection(surface *extui.SurfaceModel) {
	s := vv.unitSelection
	if s == nil || s.layout != vv.SemanticLayoutRevision || !vv.selectionActive {
		return
	}
	start, end := vv.selectionAnchor, vv.selectionCurrent+1
	for _, row := range vv.selectionRows {
		if row.start >= end || row.end <= start {
			continue
		}
		first, last := len(row.offsets), 0
		for i, off := range row.offsets {
			at := row.start + int64(off)
			if at >= start && at < end {
				first = min(first, i)
				last = i + 1
			}
		}
		if s.line && last == 0 {
			first, last = 0, 1
		}
		if first >= last {
			continue
		}
		if !surface.Selection {
			surface.Selection = true
			surface.SelectionAnchorRow, surface.SelectionAnchorColumn = row.start, first
		}
		surface.CursorAbsoluteRow, surface.CursorAbsoluteColumn = row.start, last
	}
}
