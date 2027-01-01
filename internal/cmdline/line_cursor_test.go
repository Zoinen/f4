package cmdline

import (
	"strings"
	"testing"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestCommandLineMultilineHomeEnd(t *testing.T) {
	previous := config.App
	t.Cleanup(func() { config.App = previous })
	config.App.CommandLineMultiline = true
	config.App.CommandLineWordWrap = true
	for _, tc := range []struct {
		name, text              string
		width, start, home, end int
	}{
		{"first", "one\ntwo\nthree", 80, 2, 0, 3},
		{"middle", "one\ntwo\nthree", 80, 5, 4, 7},
		{"last", "one\ntwo\nthree", 80, 10, 8, 13},
		{"empty", "one\n\nthree", 80, 4, 4, 4},
		{"trailing newline", "one\n", 80, 4, 4, 4},
		{"argument", "tool -one x -two", 80, 7, 5, 11},
		{"wrapped", "abcdefghijk", 5, 6, 4, 7},
		{"cluster", "abc\u0301def", 4, 1, 0, 2},
	} {
		t.Run(tc.name, func(t *testing.T) {
			cl := NewCommandLine("")
			cl.SetPosition(0, 0, tc.width-1, 2)
			cl.Edit.SetText(tc.text)
			cl.Edit.SetCursorPos(tc.start)
			cl.Edit.ClearSelection()
			for _, step := range []struct {
				key  uint16
				want int
			}{{vtinput.VK_HOME, tc.home}, {vtinput.VK_END, tc.end}, {vtinput.VK_END, tc.end}, {vtinput.VK_HOME, tc.home}} {
				if !cl.ProcessKey(plainKey(step.key)) || cl.Edit.CursorPos() != step.want {
					t.Fatalf("key %x: cursor=%d, want %d", step.key, cl.Edit.CursorPos(), step.want)
				}
			}
			if cl.Edit.GetText() != tc.text || cl.HasSelection() {
				t.Fatal("navigation changed the input or selected text")
			}
		})
	}
}

func TestCommandLineMultilineHomeEndSelection(t *testing.T) {
	previous := config.App
	t.Cleanup(func() { config.App = previous })
	config.App.CommandLineMultiline = true
	cl := farKeysLine("one\ntwo\nthree")
	cl.Edit.ClearSelection()
	cl.Edit.SetCursorPos(5)
	for _, step := range []struct {
		key  uint16
		want int
	}{{vtinput.VK_HOME, 4}, {vtinput.VK_END, 7}} {
		key := plainKey(step.key)
		key.ControlKeyState = vtinput.ShiftPressed
		cl.ProcessKey(key)
		node := cl.Edit.SemanticNode(nil)
		if cl.Edit.CursorPos() != step.want || node["selectionStart"] != min(5, step.want) || node["selectionEnd"] != max(5, step.want) {
			t.Fatalf("selection after Shift+%x: %v", step.key, node)
		}
	}
	cl.ProcessKey(ctrlKey(vtinput.VK_HOME))
	if cl.Edit.CursorPos() != 0 || cl.HasSelection() {
		t.Fatal("Ctrl+Home should move to the beginning of the command")
	}
	cl.ProcessKey(ctrlEnd())
	if cl.Edit.CursorPos() != 13 {
		t.Fatal("Ctrl+End should move to the end of the command")
	}
}

func TestCommandLineCaretMatchesInsertionCell(t *testing.T) {
	previousPalette := vtui.Palette
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	t.Cleanup(func() { vtui.Palette = previousPalette })
	previousMode := vtui.DefaultBidiMode
	vtui.DefaultBidiMode = vtui.BidiFull
	t.Cleanup(func() { vtui.DefaultBidiMode = previousMode })
	for _, prompt := range []string{">", "xs@HC C:\\work>", "界>"} {
		t.Run(prompt, func(t *testing.T) {
			cl := NewCommandLine("")
			cells := vtui.StringToCharInfo(prompt, 7)
			cl.SetRichPrompt(cells)
			cl.SetPosition(0, 0, 79, 0)
			scr := vtui.NewSilentScreenBuf()
			scr.AllocBuf(80, 2)
			cl.Edit.SetText("abc")
			cl.Edit.ProcessKey(&vtinput.InputEvent{
				Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_LEFT,
			})
			cl.Show(scr)
			x, y, visible, _ := scr.GetCursorStateForTesting()
			if !visible || x != len(cells)+2 || y != 0 {
				t.Fatalf("caret=(%d,%d), visible=%v, want (%d,0)", x, y, visible, len(cells)+2)
			}
			cl.Edit.InsertString("X")
			if got := cl.Edit.GetText(); got != "abXc" {
				t.Fatalf("inserted text=%q, want abXc", got)
			}
		})
	}
}

func TestCommandLineASCIICaretAfterScrolling(t *testing.T) {
	previousConfig := config.App
	config.App.CommandLineMultiline = false
	config.App.CommandLineWordWrap = false
	t.Cleanup(func() { config.App = previousConfig })
	previousMode, previousPalette := vtui.DefaultBidiMode, vtui.Palette
	vtui.DefaultBidiMode = vtui.BidiFull
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	t.Cleanup(func() {
		vtui.DefaultBidiMode, vtui.Palette = previousMode, previousPalette
	})
	for _, length := range []int{3, 20, 80} {
		for _, left := range []int{0, 1, 2} {
			cl := NewCommandLine(">")
			cl.SetPosition(0, 0, 19, 0)
			scr := vtui.NewSilentScreenBuf()
			scr.AllocBuf(20, 2)
			cl.Edit.SetText(strings.Repeat("a", length))
			cl.Show(scr)
			for i := 0; i < left; i++ {
				cl.Edit.ProcessKey(&vtinput.InputEvent{
					Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_LEFT,
				})
				cl.Show(scr)
			}
			x, _, _, _ := scr.GetCursorStateForTesting()
			cl.Edit.InsertString("X")
			// Display without scrolling again: insertion must paint the cell
			// that the caret occupied, even in an already scrolled viewport.
			cl.Edit.DisplayObject(scr)
			if got := vtui.CellString(scr.GetCell(x, 0).Char); got != "X" {
				t.Errorf("length=%d left=%d: caret cell %d contains %q after insertion", length, left, x, got)
			}
		}
	}
}
