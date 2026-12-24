package panel

import (
	"fmt"
	"testing"

	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type navigationRenderer struct {
	searchFirstActivationRenderer
}

func (*navigationRenderer) BeginSemanticSceneUpdate()             {}
func (*navigationRenderer) EndSemanticSceneUpdate()               {}
func (*navigationRenderer) EndSemanticSceneUpdateUnchanged() bool { return true }

type navigationFrame struct {
	*PanelsFrame
	shown int
}

func (frame *navigationFrame) Show(*vtui.ScreenBuf) { frame.shown++ }

type navigationPTY struct {
	mockPty
	redraw func()
}

func (pty *navigationPTY) Write(data []byte) (int, error) {
	if pty.redraw != nil {
		pty.redraw()
	}
	return pty.mockPty.Write(data)
}

func TestAlternateTerminalNavigationRendersOnlyOnOutputOrLocalChange(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	fm := vtui.FrameManager
	screen := vtui.NewSilentScreenBuf()
	screen.Renderer = &navigationRenderer{}
	screen.AllocBuf(80, 24)
	fm.Init(screen)
	frame := &navigationFrame{PanelsFrame: newPanelsFrame(false)}
	pty := &navigationPTY{}
	frame.Pty = pty
	frame.ShowPanels = false
	frame.TermView.UseAltScreen = true
	fm.Push(frame)
	fm.Step(0)
	for _, tc := range []struct {
		name             string
		down             bool
		ptyRedraw        bool
		selection        bool
		wantFrames       int
		modifiers        vtinput.ControlKeyState
		legacy           bool
		redrawAfterInput bool
	}{
		{name: "press", down: true},
		{name: "Win32 release"},
		{name: "PTY response during press", down: true, ptyRedraw: true, wantFrames: 1},
		{name: "PTY response during release", ptyRedraw: true, wantFrames: 1},
		{name: "press clears local selection", down: true, selection: true, wantFrames: 1},
		{name: "modified press", down: true, modifiers: vtinput.ShiftPressed, wantFrames: 1},
		{name: "legacy release", legacy: true},
		{name: "PTY response after legacy release", legacy: true, redrawAfterInput: true, wantFrames: 1},
	} {
		t.Run(tc.name, func(t *testing.T) {
			frame.TermView.Win32InputMode = !tc.legacy
			pty.Reset()
			pty.redraw = nil
			if tc.ptyRedraw {
				pty.redraw = fm.Redraw
			}
			if tc.selection {
				frame.TermView.StartSelection(0, 0, false)
			}
			before := frame.shown
			flags := tc.modifiers | vtinput.EnhancedKey
			fm.PostEvent(vtinput.InputEvent{Type: vtinput.KeyEventType,
				KeyDown: tc.down, VirtualKeyCode: vtinput.VK_DOWN, ControlKeyState: flags, RepeatCount: 1})
			fm.Step(0)
			if tc.redrawAfterInput {
				fm.Redraw()
			}
			fm.Step(0)
			keyState := 0
			if tc.down {
				keyState = 1
			}
			want := fmt.Sprintf("\x1b[40;0;0;%d;%d;1_", keyState, flags)
			if tc.legacy {
				want = ""
			}
			if got := pty.String(); got != want {
				t.Fatalf("PTY received %q, want %q", got, want)
			}
			if frames := frame.shown - before; frames != tc.wantFrames {
				t.Fatalf("Frame.Show ran %d times, want %d", frames, tc.wantFrames)
			}
		})
	}
}
