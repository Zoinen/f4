package viewer

import (
	"context"
	"errors"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
	"reflect"
	"strings"
	"testing"
)

func TestViewerPlainRowProjectionKeepsSourceOffsets(t *testing.T) {
	for _, line := range []string{"", "\r", "\n", "\r\n", "abc", "ab\r\nnext", "abcd\n", "abcd\r\n", "abcdEFGH", "abcd\u0301ef", "abc\tdef", "ab界cd", "abcd\x00ef", "aאב(b)c"} {
		for _, wrap := range []bool{false, true} {
			got := scanViewerText([]byte(line), 4, wrap, 0, 42, true)
			want := layoutViewerTextRow([]byte(line), 4, effectiveViewerTabSize(), wrap)
			if got.textLen != want.textLen || got.lineLen != want.lineLen || got.newline != want.foundNewline {
				t.Fatalf("wrap=%t source=%q: got %+v, want %+v", wrap, line, got, want)
			}
			cells, offsets := viewerTextCellsAt(line[:got.textLen], 42, effectiveViewerTabSize(), 4, 0)
			if !reflect.DeepEqual(got.cells, cells) || !reflect.DeepEqual(got.cellByteOffsets, offsets) {
				t.Fatalf("wrap=%t source=%q: cells or byte offsets changed", wrap, line)
			}
		}
	}
}

func TestViewerASCIIRowAllocationsAreIndependentOfWidth(t *testing.T) {
	for _, line := range []string{strings.Repeat("x", 160) + "\r\n", strings.Repeat("x", 2048)} {
		data := []byte(line)
		allocs := testing.AllocsPerRun(20, func() {
			row := scanViewerText(data, 160, true, 11, 42, true)
			if len(row.cells) != 160 || len(row.cellByteOffsets) != 160 {
				t.Fatal("incomplete row")
			}
		})
		if allocs > 3 {
			t.Errorf("%d-byte source: %.0f allocations for cells and offsets", len(line), allocs)
		}
	}
}

func TestViewerSeekMatchesPaintedRowAtASCIISeam(t *testing.T) {
	for _, source := range []string{
		"abcdEFGH", "abcd\u0301ef", "abcd\nmore", "abcd\r\nmore", "abcd\tmore",
		"ab\tde", "abc界x", "abc🌎", "abcd", "a\x00cde",
	} {
		data := []byte(source)
		seek := scanViewerText(data, 4, true, 11, 0, false)
		paint := scanViewerText(data, 4, true, 11, 0, true)
		if seek.lineLen != paint.lineLen || seek.textLen != paint.textLen ||
			seek.nextColumn != paint.nextColumn || seek.newline != paint.newline {
			t.Errorf("%q: seek %+v differs from painted row %+v", source, seek, paint)
		}
	}
}

func TestViewerWrappedTabUsesLogicalLineOrigin(t *testing.T) {
	old := config.App.EditorTabSize
	config.App.EditorTabSize = 4
	t.Cleanup(func() { config.App.EditorTabSize = old })
	viewer := cachedSemanticViewer([]byte("123\t\n\tZ"))
	viewer.SetPosition(0, 0, 2, 4)
	window := viewer.semanticWindow()
	if !window.Ready || len(window.Rows) != 4 {
		t.Fatalf("window not coherent: %+v", window)
	}
	wantStarts := []int64{0, 2, 5, 6}
	wantEnds := []int64{2, 5, 6, 7}
	for i, row := range window.Rows {
		if row.Offset != wantStarts[i] || row.EndOffset != wantEnds[i] {
			t.Fatalf("row %d: %+v", i, row)
		}
	}
	row, err := viewer.projectRow(2, 2)
	if err != nil || len(row.cells) != 2 || row.cells[0].Char != '3' || row.cells[1].Char != ' ' || row.nextColumn != 0 {
		t.Fatalf("wrapped tab/newline projected incorrectly: %+v err=%v", row, err)
	}
	if start, ready := viewer.semanticWrappedRowStart(3, 2); !ready || start != 2 || viewer.SemanticWrapSeek.resolvedColumn != 2 {
		t.Fatalf("tab source hit=(%d,%v), column=%d", start, ready, viewer.SemanticWrapSeek.resolvedColumn)
	}
	position, ready := viewer.semanticPreviousTextRowPosition(5, 2)
	if !ready || position.offset != 2 || position.column != 2 {
		t.Fatalf("previous row position=%+v ready=%v", position, ready)
	}
	row, err = viewer.projectRow(5, 2)
	if err != nil || row.end != 6 || row.nextColumn != 4 {
		t.Fatalf("tab after newline retained old origin: %+v %v", row, err)
	}
}

func TestPreviewRowsUseViewerClustersAndTabStops(t *testing.T) {
	old := config.App.EditorTabSize
	config.App.EditorTabSize = 4
	t.Cleanup(func() { config.App.EditorTabSize = old })
	rows := AppendPreviewRows(nil, "123\t", 2, true)
	rows = AppendPreviewRows(rows, "", 2, true)
	rows = AppendPreviewRows(rows, "界e\u0301x", 2, true)
	rows = AppendPreviewRows(rows, "a\tb", 2, false)
	rows = AppendPreviewRows(rows, "ab c!?xy", 2, true)
	rows = AppendPreviewRows(rows, "ab c!", 2, true)
	want := []string{"12", "3 ", "", "界", "e\u0301x", "a   b", "ab", " c", "!?", "xy", "ab", " c", "!"}
	if len(rows) != len(want) {
		t.Fatalf("preview rows: %q, want %q", rows, want)
	}
	for i := range want {
		if rows[i] != want[i] {
			t.Errorf("row %d: %q, want %q", i, rows[i], want[i])
		}
	}
}

func BenchmarkQuickViewReflowASCII(b *testing.B) {
	line := strings.Repeat("0123456789abcdef", 1024)
	rows := make([]string, 0, len(line)/80+1)
	b.ReportAllocs()
	for b.Loop() {
		rows = AppendPreviewRows(rows[:0], line, 80, true)
	}
	if strings.Join(rows, "") != line || len(rows) != 205 {
		b.Fatal("incorrect preview line breaks")
	}
}

func TestViewerTabSettingInvalidatesLayoutAndPendingConstruction(t *testing.T) {
	old := config.App.EditorTabSize
	config.App.EditorTabSize = 4
	t.Cleanup(func() { config.App.EditorTabSize = old })
	viewer := cachedSemanticViewer([]byte("1\t2\t3\n"))
	semantic.ApplyNativeDocumentViewport(viewer, semantic.NativeDocumentGeometry{Columns: 4, Rows: 3, Revision: 1})
	first := viewer.SemanticNode(nil)
	before := viewer.SemanticLayoutRevision
	key := viewer.constructionKey(viewer.TopOffset, 4, 3, 8)
	viewer.SemanticProjection = &viewerWindowConstruction{key: key}
	viewer.ConsoleProjection = &viewerWindowConstruction{key: key}
	viewer.projectionContinuationPending = true
	viewer.SemanticPendingScroll, viewer.SemanticPendingGeneration = true, 7
	config.App.EditorTabSize = 8
	// A coordinate action from the displayed old layout must be rejected even
	// if it arrives before another semantic frame samples the changed setting.
	viewer.HandleSemanticAction(map[string]any{
		"target": vtui.SemanticID(viewer), "action": "viewer.scrollWindow",
		"offset": 4, "generation": uint64(8), "layoutRevision": before,
	})
	if viewer.SemanticLayoutRevision != before+1 || viewer.SemanticPendingScroll ||
		viewer.SemanticProjection != nil || viewer.ConsoleProjection != nil || viewer.projectionContinuationPending {
		t.Fatal("tab setting preserved a stale mapping or unfinished construction")
	}
	if key == viewer.constructionKey(viewer.TopOffset, 4, 3, 8) {
		t.Fatal("construction identity omitted effective tab size")
	}
	second := viewer.SemanticNode(nil)
	if second["layoutPending"] != false || semantic.String(first["windowContentKey"]) == semantic.String(second["windowContentKey"]) {
		t.Fatal("tab change did not publish a coherent new row projection")
	}
	config.App.EditorTabSize = 0 // The fallback is the same effective size, 8.
	viewer.SemanticNode(nil)
	if viewer.SemanticLayoutRevision != before+1 {
		t.Fatal("equivalent default tab size caused unnecessary reflow")
	}
}

func TestViewerProjectionWideAndInvalidBytesShareNavigation(t *testing.T) {
	old := config.App.EditorTabSize
	config.App.EditorTabSize = 4
	t.Cleanup(func() { config.App.EditorTabSize = old })
	viewer := cachedSemanticViewer([]byte("a界\t\xffb\n"))
	first, err := viewer.projectRowAt(0, 3, 0)
	if err != nil || first.end != 4 || first.nextColumn != 3 || first.cells[2].Char != vtui.WideCharFiller {
		t.Fatalf("wide row=%+v err=%v", first, err)
	}
	second, err := viewer.projectRowAt(first.end, 3, first.nextColumn)
	if err != nil || second.end != 8 || second.nextColumn != 0 || second.cells[0].Char != ' ' || second.cells[1].Char != '?' || second.cells[2].Char != 'b' {
		t.Fatalf("invalid-byte/tab row=%+v err=%v", second, err)
	}
	for _, offset := range []int64{1, 2, 3} {
		start, ready := viewer.semanticWrappedRowStart(offset, 3)
		if !ready || start != 0 {
			t.Fatalf("wide source offset %d resolved=(%d,%v)", offset, start, ready)
		}
	}
}

func TestViewerReflowPublishesContainingSourceFragment(t *testing.T) {
	viewer := cachedSemanticViewer([]byte("123456789"))
	semantic.ApplyNativeDocumentViewport(viewer, semantic.NativeDocumentGeometry{Columns: 2, Rows: 2, Revision: 1})
	viewer.TopOffset = 2
	viewer.SemanticNode(nil)
	semantic.ApplyNativeDocumentViewport(viewer, semantic.NativeDocumentGeometry{Columns: 3, Rows: 2, Revision: 2})
	node := viewer.SemanticNode(nil)
	if viewer.TopOffset != 0 || node["layoutPending"] != false {
		t.Fatalf("reflow lost source anchor: top=%d node=%+v", viewer.TopOffset, node)
	}
	rows := semantic.AppMapSlice(node["windowRows"])
	if len(rows) == 0 || semantic.AppInt64(rows[0]["offset"]) != 0 || semantic.AppInt64(rows[0]["endOffset"]) != 3 {
		t.Fatalf("reflow started inside a fragment: %+v", rows)
	}
}

type failingViewerProjectionReader struct{ vfs.ReadAtCloser }

func (failingViewerProjectionReader) ReadAccessProfile() vfs.ReadAccessProfile {
	return vfs.ReadAccessDirectLocal
}
func (failingViewerProjectionReader) ReadAt(context.Context, []byte, int64) (int, error) {
	return 0, errors.New("viewer source disconnected")
}

func TestViewerPermanentSeekErrorNeverAcknowledgesReadyWindow(t *testing.T) {
	viewer := cachedSemanticViewer([]byte("abcdef"))
	viewer.Backend.File = failingViewerProjectionReader{viewer.Backend.File}
	viewer.Backend.cacheData = nil
	viewer.TopOffset = 2
	viewer.SemanticNeedsReflow = true
	node := viewer.SemanticNode(nil)
	if viewer.TopOffset != 2 || node["layoutPending"] != true || semantic.String(node["loadError"]) == "" {
		t.Fatalf("failed source became a ready row: %+v", node)
	}
}

func TestViewerProjectionDecodeMode(t *testing.T) {
	code := []byte{
		0x48, 0x83, 0xec, 0x28, // sub rsp, 0x28
		0xe8, 0x00, 0x00, 0x00, 0x00, // call +0
		0x48, 0x83, 0xc4, 0x28, // add rsp, 0x28
		0xc3, // ret
	}
	viewer := cachedSemanticViewer(code)
	semantic.ApplyNativeDocumentViewport(viewer, semantic.NativeDocumentGeometry{Columns: 80, Rows: 10, Revision: 1})
	viewer.DecodeMode = true
	viewer.DisasmMode = 64

	node := viewer.SemanticNode(nil)
	if node["mode"] != "decode" || node["decodeMode"] != true {
		t.Fatalf("unexpected mode in node: %+v", node)
	}
	rows := semantic.AppMapSlice(node["windowRows"])
	if len(rows) < 4 {
		t.Fatalf("expected at least 4 disassembly rows, got %d", len(rows))
	}
	expectedOffsets := []int64{0, 4, 9, 13}
	expectedEnds := []int64{4, 9, 13, 14}
	for i := 0; i < 4; i++ {
		off := semantic.AppInt64(rows[i]["offset"])
		end := semantic.AppInt64(rows[i]["endOffset"])
		if off != expectedOffsets[i] || end != expectedEnds[i] {
			t.Fatalf("row %d offsets mismatch: got (%d, %d), want (%d, %d)", i, off, end, expectedOffsets[i], expectedEnds[i])
		}
	}
}

func TestViewerDecodeModeScrollWindowAction(t *testing.T) {
	code := []byte{
		0x48, 0x83, 0xec, 0x28, // sub rsp, 0x28 (0..4)
		0xe8, 0x00, 0x00, 0x00, 0x00, // call +0 (4..9)
		0x48, 0x83, 0xc4, 0x28, // add rsp, 0x28 (9..13)
		0xc3, // ret (13..14)
	}
	viewer := cachedSemanticViewer(code)
	semantic.ApplyNativeDocumentViewport(viewer, semantic.NativeDocumentGeometry{Columns: 80, Rows: 10, Revision: 1})
	viewer.DecodeMode = true
	viewer.DisasmMode = 64

	firstNode := viewer.SemanticNode(nil)
	generation := semantic.AppInt64(firstNode["windowGeneration"])

	// Scroll to offset 4 (second instruction)
	viewer.HandleSemanticAction(map[string]any{
		"target":         vtui.SemanticID(viewer),
		"action":         "viewer.scrollWindow",
		"offset":         int64(4),
		"generation":     uint64(generation + 1),
		"layoutRevision": viewer.SemanticLayoutRevision,
	})

	secondNode := viewer.SemanticNode(nil)
	if viewer.TopOffset != 4 {
		t.Fatalf("expected TopOffset 4 after scroll and SemanticNode, got %d", viewer.TopOffset)
	}

	rows := semantic.AppMapSlice(secondNode["windowRows"])
	if len(rows) == 0 || semantic.AppInt64(rows[0]["offset"]) != 0 {
		// Window should include preceding instruction row at offset 0
		t.Fatalf("expected window to contain preceding instruction row at offset 0: %+v", rows[0])
	}
}

func TestSemanticViewerSelectionTextUsesDisplayCells(t *testing.T) {
	got := semanticViewerSelectionText(map[string]any{
		"rows": []any{
			map[string]any{"text": "abcdef", "width": 6, "start": 1, "end": 3},
			map[string]any{"text": "a界bc", "width": 6, "start": 1, "end": 4},
		},
	})
	if want := "bc\n界b"; got != want {
		t.Fatalf("stream selection=%q, want %q", got, want)
	}
	got = semanticViewerSelectionText(map[string]any{
		"block": true,
		"rows": []any{map[string]any{
			"text": "x", "width": 5, "start": 2, "end": 4,
		}},
	})
	if want := "  "; got != want {
		t.Fatalf("padded block selection=%q, want %q", got, want)
	}
	got = semanticViewerSelectionText(map[string]any{
		"rows": []any{
			map[string]any{"text": "1234", "width": 4, "start": 2, "end": 4},
			map[string]any{"text": "56", "width": 4, "start": 0, "end": 4, "continuation": true},
			map[string]any{"text": "78", "width": 4, "start": 0, "end": 1},
		},
	})
	if want := "3456\n7"; got != want {
		t.Fatalf("soft wraps in stream selection=%q, want %q", got, want)
	}
}
