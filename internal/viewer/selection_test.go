package viewer

import (
	"context"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestViewerSelectUnit(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	for _, tc := range []struct {
		name, unit, text string
		row, column      int
		want             string
	}{
		{"word", "word", "one foo_bar, done", 0, 6, "foo_bar"},
		{"wide", "word", "界 мир. next", 0, 4, "мир"},
		{"wide-second-cell", "word", "a 界面. next", 0, 3, "界面"},
		{"wrapped-word", "word", "abc verylongword next", 8, 2, "verylongword"},
		{"wrapped-line", "line", "top\r\n0123456789 full\r\nend", 13, 1, "0123456789 full\r\n"},
		{"unterminated", "line", "top\nlast", 4, 6, "last"},
		{"larger-than-window", "line", strings.Repeat("x", 6400), 16, 3, strings.Repeat("x", 6400)},
	} {
		t.Run(tc.name, func(t *testing.T) {
			v := cachedSemanticViewer([]byte(tc.text))
			defer v.Close()
			v.NativeViewportColumns, v.NativeViewportRows, v.NativeViewportRevision = 8, 5, 1
			paintViewerViewportStart(t, v)
			var copied string
			v.OnCopySelection = func(text string) { copied = text }
			action := map[string]any{
				"action": "viewer.selectUnit", "target": vtui.SemanticID(v), "documentKey": vtui.SemanticID(v),
				"unit": tc.unit, "rowOffset": tc.row, "column": tc.column, "layoutRevision": v.SemanticLayoutRevision,
			}
			action["phase"] = "press"
			if !v.HandleSemanticAction(action) {
				t.Fatal("unit selection press was not handled")
			}
			if node := v.SemanticNode(nil); !semantic.Bool(node["selection"]) || copied != "" {
				t.Fatal("press must highlight the unit without copying")
			}
			action["phase"] = "release"
			v.HandleSemanticAction(action)
			if copied != tc.want {
				t.Fatalf("copied %q, want %q", copied, tc.want)
			}
			action["phase"] = "clear"
			v.HandleSemanticAction(action)
			if semantic.Bool(v.SemanticNode(nil)["selection"]) {
				t.Fatal("plain click retained the old selection")
			}
		})
	}
}

func TestViewerUnitDragReversesAcrossAnchor(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	v := cachedSemanticViewer([]byte("one two three four\r\nnext line\r\nlast"))
	defer v.Close()
	v.NativeViewportColumns, v.NativeViewportRows, v.NativeViewportRevision = 24, 5, 1
	paintViewerViewportStart(t, v)
	var copied string
	v.OnCopySelection = func(text string) { copied = text }
	send := func(phase, unit string, offset, col int) {
		t.Helper()
		if !v.HandleSemanticAction(map[string]any{
			"action": "viewer.selectUnit", "target": vtui.SemanticID(v), "phase": phase,
			"unit": unit, "rowOffset": offset, "column": col, "layoutRevision": v.SemanticLayoutRevision,
		}) {
			t.Fatalf("unhandled %s %s", unit, phase)
		}
	}
	send("press", "word", 0, 5)
	send("move", "word", 0, 10)
	node := v.SemanticNode(nil)
	if semantic.Int(node["selectionAnchorColumn"]) != 4 || semantic.Int(node["cursorAbsoluteColumn"]) != 13 {
		t.Fatal("forward drag should select two three")
	}
	send("move", "word", 0, 1)
	send("release", "word", 0, 1)
	if copied != "one two" {
		t.Fatalf("backward drag copied %q", copied)
	}
	send("press", "line", 20, 2)
	send("move", "line", 0, 1)
	send("release", "line", 31, 1)
	if copied != "next line\r\nlast" {
		t.Fatalf("line drag copied %q", copied)
	}
	send("press", "line", 0, 1)
	v.SemanticLayoutRevision++
	send("release", "line", 0, 1)
	if copied != "next line\r\nlast" || semantic.Bool(v.SemanticNode(nil)["selection"]) {
		t.Fatal("selection survived reflow")
	}
}

func TestViewerUnitCopyBeyondDisplayCache(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	line := strings.Repeat("x", 300*1024) + "\r\n"
	v := cachedSemanticViewer([]byte(line + "other"))
	defer v.Close()
	v.NativeViewportColumns, v.NativeViewportRows, v.NativeViewportRevision = 80, 5, 1
	v.Backend.cacheData = v.Backend.cacheData[:4096]
	paintViewerViewportStart(t, v)
	var copied string
	v.OnCopySelection = func(text string) { copied = text }
	for _, phase := range []string{"press", "release"} {
		v.HandleSemanticAction(map[string]any{
			"action": "viewer.selectUnit", "target": vtui.SemanticID(v), "phase": phase,
			"unit": "line", "rowOffset": 80, "column": 5,
		})
	}
	runViewerTasksUntil(t, func() bool { return copied != "" })
	if copied != line || len(v.Backend.cacheData) != 4096 {
		t.Fatalf("copied %d bytes, display cache now %d bytes", len(copied), len(v.Backend.cacheData))
	}
}

func TestViewerMouseSelectsWordsAndLogicalLines(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	v := selectionTestViewer([]byte("one two three\nlast"))
	defer v.Close()
	v.SetPosition(0, 0, 8, 3)
	v.LineOffsets = []int64{0, 8, 14}
	press := func(flags uint32, x, y int16) {
		t.Helper()
		if !v.ProcessMouse(&vtinput.InputEvent{
			Type: vtinput.MouseEventType, MouseEventFlags: flags, KeyDown: true,
			MouseX: x, MouseY: y, ButtonState: vtinput.FromLeft1stButtonPressed,
		}) {
			t.Fatal("mouse press was not handled")
		}
	}
	press(vtinput.DoubleClick, 5, 1)
	if got := v.SelectedText(); got != "two" {
		t.Fatalf("double click selected %q", got)
	}
	press(vtinput.MouseMoved, 2, 2)
	if got := v.SelectedText(); got != "two three" {
		t.Fatalf("word drag selected %q", got)
	}
	press(vtui.TripleClick, 2, 2)
	if got := v.SelectedText(); got != "one two three\n" {
		t.Fatalf("triple click selected %q", got)
	}
}

func selectionTestViewer(data []byte) *ViewerView {
	ctx, cancel := context.WithCancel(context.Background())
	return &ViewerView{Backend: &ViewerBackend{
		File:      &vfs.MemoryReadAtCloser{Data: data},
		size:      int64(len(data)),
		cacheData: data,
		ctx:       ctx,
		cancelCtx: cancel,
	}, WrapMode: true}
}

func TestViewerSelectionStopsOnHoverAfterMouseRelease(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	vv := selectionTestViewer([]byte("first\nsecond\nthird\n"))
	defer func() { _ = vv.Backend.Close() }()
	vv.SetPosition(0, 0, 8, 2)
	vv.LineOffsets = []int64{0, 6}
	vv.selectionActive = true
	vv.selectionDragging = true
	vv.selectionAnchor = 1
	vv.selectionCurrent = 2

	if !vv.ProcessMouse(&vtinput.InputEvent{
		Type:            vtinput.MouseEventType,
		MouseEventFlags: vtinput.MouseMoved,
		MouseX:          3,
		MouseY:          3,
	}) {
		t.Fatal("hover after release should be consumed while ending the drag")
	}
	if vv.selectionDragging {
		t.Fatal("hover after release left the mouse selection active")
	}
	if vv.TopOffset != 0 {
		t.Fatalf("hover after release autoscrolled to %d, want 0", vv.TopOffset)
	}
	if vv.selectionCurrent != 2 {
		t.Fatalf("hover after release moved selection endpoint to %d, want 2", vv.selectionCurrent)
	}
}

func TestViewerSelectionExtendsAndCopiesAcrossScrolledRows(t *testing.T) {
	data := []byte("0123456789\nabcdefghij\nklmnopqrst\n")
	vv := selectionTestViewer(data)
	defer func() { _ = vv.Backend.Close() }()
	vv.SetPosition(0, 0, 8, 2)
	vv.LineOffsets = []int64{0, 11}
	vv.selectionActive = true
	vv.selectionDragging = true
	vv.selectionAnchor = 1

	vv.updateMouseSelection(3, 3) // drag below the viewport
	if vv.TopOffset != 11 {
		t.Fatalf("autoscroll TopOffset = %d, want 11", vv.TopOffset)
	}
	if vv.selectionAnchor != 1 {
		t.Fatalf("drag changed anchor to %d, want 1", vv.selectionAnchor)
	}
	if got, want := vv.SelectedText(), "123456789\nabcd"; got != want {
		t.Fatalf("selected text = %q, want %q", got, want)
	}
}

func TestViewerSelectionStopsAtFileBounds(t *testing.T) {
	vv := selectionTestViewer([]byte("abc\n"))
	defer func() { _ = vv.Backend.Close() }()
	vv.selectionActive = true
	vv.selectionAnchor = 1
	vv.selectionCurrent = 100
	if got, want := vv.SelectedText(), "bc\n"; got != want {
		t.Fatalf("selected text at EOF = %q, want %q", got, want)
	}
}
