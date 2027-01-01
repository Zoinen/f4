package terminal

import (
	"github.com/unxed/vtui"
	"strings"
	"testing"
)

func TestTerminalViewPublishesMouseTracking(t *testing.T) {
	tv := NewTerminalView(80, 24)
	defer tv.Close()
	parser := NewAnsiParser(tv, nil)
	parser.Process([]byte("\x1b[?1006h"))
	if !tv.SemanticModel(nil).SelectionEnabled {
		t.Fatal("SGR encoding alone disabled primary-screen text selection")
	}
	parser.Process([]byte("\x1b[?1000h\x1b[?1002h"))
	model := tv.SemanticModel(nil).ToMap()
	if model["mouseTrackingMode"] != 1002 || model["selectionEnabled"] != false {
		t.Fatalf("tracking mode=%v, selection=%v", model["mouseTrackingMode"], model["selectionEnabled"])
	}
	parser.Process([]byte("\x1b[?1002l"))
	if !tv.SemanticModel(nil).SelectionEnabled {
		t.Fatal("resetting the active tracking mode did not restore selection")
	}
}

func TestTerminalViewSemanticModelPrimaryScreen(t *testing.T) {
	tv := NewTerminalView(4, 3)
	defer tv.Close()
	tv.Title = "shell"
	tv.SetVisible(true)
	tv.SetFocus(true)
	tv.SetMuted(true)
	tv.Lines[1][0] = vtui.CharInfo{Char: 'A', Attributes: 1}
	tv.Lines[1][1] = vtui.CharInfo{Char: 'B', Attributes: 2}
	tv.CursorX = 2
	tv.CursorY = 1

	model := tv.SemanticModel(nil)
	if model.Title != "shell" || !model.Visible || !model.Focused || !model.Busy {
		t.Fatalf("unexpected terminal state: %#v", model)
	}
	if model.AltScreen || model.CursorX != 2 || model.CursorY != 2 {
		t.Fatalf("unexpected primary-screen cursor state: %#v", model)
	}
	if len(model.Rows) != 3 || model.Rows[0].Index != 0 || model.Rows[2].Index != 2 {
		t.Fatalf("unexpected primary-screen rows: %#v", model.Rows)
	}
	if len(model.Rows[2].Runs) < 2 || model.Rows[2].Runs[0].Text != "A" || model.Rows[2].Runs[1].Text != "B" {
		t.Fatalf("unexpected semantic runs: %#v", model.Rows[2].Runs)
	}
}

func TestTerminalViewSemanticModelAltScreen(t *testing.T) {
	tv := NewTerminalView(3, 2)
	defer tv.Close()
	tv.UseAltScreen = true
	tv.AltLines[0][0] = vtui.CharInfo{Char: 'X', Attributes: 3}
	tv.CursorX = 1
	tv.CursorY = 0

	model := tv.SemanticModel(nil)
	if !model.AltScreen || model.CursorX != 1 || model.CursorY != 0 {
		t.Fatalf("unexpected alt-screen state: %#v", model)
	}
	if len(model.Rows) != 2 || model.Rows[0].Index != 0 || model.Rows[1].Index != 1 {
		t.Fatalf("unexpected alt-screen rows: %#v", model.Rows)
	}
	if len(model.Rows[0].Runs) == 0 || model.Rows[0].Runs[0].Text != "X" {
		t.Fatalf("unexpected alt-screen runs: %#v", model.Rows[0].Runs)
	}
}

func TestAlternateScreenKeepsMenuDuringNativeResize(t *testing.T) {
	tv := NewTerminalView(80, 25)
	defer tv.Close()
	parser := NewAnsiParser(tv, nil)
	parser.Process([]byte("\x1b[24;1Hprior output\r\nshell> \x1b[?1049h\x1b[HLeft  File  Command"))
	tv.HandleSemanticAction(map[string]any{
		"target": vtui.SemanticID(tv), "action": "terminal.viewport", "rows": 20,
	})
	if model := tv.SemanticModel(nil); model.ViewportStart != 0 ||
		len(model.Rows[0].Runs) == 0 || model.Rows[0].Runs[0].Text != "Left  File  Command" {
		t.Errorf("pending resize cut off menu: top row %d", model.ViewportStart)
	}
	tv.ResizeConPTY(95, 20)
	parser.Process([]byte("\x1b[?1049l"))
	if tv.CursorY >= tv.Height {
		t.Errorf("returned shell cursor outside viewport: %d >= %d", tv.CursorY, tv.Height)
	}
	if got := string(tv.GetAllLogBytes()); !strings.Contains(got, "prior output\nshell>") {
		t.Errorf("resizing an alternate screen erased the underlying prompt: %q", got)
	}
}
