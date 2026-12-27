package cmdline

import (
	"fmt"
	"slices"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type completionCommandFrame struct {
	vtui.BaseFrame
	executions        int
	lastModifiedEnter *vtinput.InputEvent
	keys              []vtinput.InputEvent
}

func (frame *completionCommandFrame) ProcessKey(event *vtinput.InputEvent) bool {
	if event.Type == vtinput.FocusEventType {
		frame.SetFocus(event.SetFocus)
	}
	if event.Type == vtinput.KeyEventType && event.KeyDown && event.VirtualKeyCode == vtinput.VK_RETURN {
		frame.keys = append(frame.keys, *event)
		if event.ControlKeyState == 0 {
			frame.executions++
		} else {
			copy := *event
			frame.lastModifiedEnter = &copy
		}
	}
	return true
}

func (frame *completionCommandFrame) Show(*vtui.ScreenBuf)                  {}
func (frame *completionCommandFrame) GetType() vtui.FrameType               { return vtui.TypeUser }
func (frame *completionCommandFrame) ProcessMouse(*vtinput.InputEvent) bool { return false }

func TestCompletionHorizontalArrowsCommitWithoutExecuting(t *testing.T) {
	const selected = "echo second\nстрока"
	end := len([]rune(selected))
	for _, tt := range []struct {
		name   string
		key    uint16
		cursor int
	}{
		{"left", vtinput.VK_LEFT, end - 1},
		{"right", vtinput.VK_RIGHT, end},
	} {
		t.Run(tt.name, func(t *testing.T) {
			t.Cleanup(testutil.SwapFrameManager(t))
			vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
			frame := &completionCommandFrame{}
			vtui.FrameManager.Push(frame)
			cl := NewCommandLine(">")
			cl.Edit.History = []string{"echo first", selected}
			cl.Edit.SetText("echo")
			menu := NewCompletionMenu(cl.Edit)
			vtui.FrameManager.Push(menu)
			for _, key := range []uint16{vtinput.VK_DOWN, vtinput.VK_DOWN, tt.key} {
				if !menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: key}) {
					t.Errorf("key %d escaped the completion menu", key)
				}
			}
			if !menu.IsDone() || cl.Edit.GetText() != selected || cl.Edit.CursorPos() != tt.cursor {
				t.Fatalf("text=%q cursor=%d done=%v, want %q at %d with menu closed",
					cl.Edit.GetText(), cl.Edit.CursorPos(), menu.IsDone(), selected, tt.cursor)
			}
			for range 4 {
				vtui.FrameManager.Step(0)
			}
			if frame.executions != 0 || !cl.Edit.Undo() || cl.Edit.GetText() != "echo" {
				t.Fatalf("executions=%d, after undo=%q", frame.executions, cl.Edit.GetText())
			}
		})
	}
}

func TestCompletionArrowWithoutPickEditsQuery(t *testing.T) {
	cl := NewCommandLine(">")
	cl.Edit.History = []string{"echo command"}
	cl.Edit.SetText("echo")
	menu := NewCompletionMenu(cl.Edit)
	menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_LEFT})
	if !menu.IsDone() || cl.Edit.GetText() != "echo" || cl.Edit.CursorPos() != 3 || cl.Edit.CanUndo() {
		t.Fatalf("untouched list: text=%q cursor=%d done=%v", cl.Edit.GetText(), cl.Edit.CursorPos(), menu.IsDone())
	}
}

// Ctrl+Y with the completion list open closes the list and clears the line in
// one press, as in Far (unxed/f4#2187): the list used to hand the key to
// vtui's edit control, which has no Ctrl+Y, and the line kept its text.
func TestCompletionCtrlYClosesTheListAndClearsTheLine(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	previousPalette := vtui.Palette
	t.Cleanup(func() {
		vtui.Palette = previousPalette
	})
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)
	frame := &completionCommandFrame{}
	vtui.FrameManager.Push(frame)
	cl := NewCommandLine(">")
	cl.SetPosition(0, 23, 79, 23)
	cl.Edit.History = []string{"echo first", "echo second"}
	cl.Edit.SetText("echo")
	cl.Edit.HistoryPos = 1
	menu := NewCompletionMenu(cl.Edit)
	if !menu.HasMatches() {
		t.Fatal("missing suggestions")
	}
	vtui.FrameManager.Push(menu)
	actions, _ := popupkeys.Resolve(menu)
	if slices.ContainsFunc(actions, func(a popupkeys.Action) bool { return a.Key == "CtrlY" }) {
		t.Errorf("clearing the input appeared among the completion actions: %v", actions)
	}

	if !menu.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_Y,
		ControlKeyState: vtinput.LeftCtrlPressed,
	}) {
		t.Fatal("the list did not take Ctrl+Y")
	}
	for range 4 {
		vtui.FrameManager.Step(0)
	}
	if got := cl.Edit.GetText(); got != "" {
		t.Errorf("Ctrl+Y left %q in the command line", got)
	}
	if cl.Edit.HistoryPos != -1 {
		t.Errorf("Ctrl+Y left the history position at %d", cl.Edit.HistoryPos)
	}
	if !menu.IsDone() {
		t.Error("Ctrl+Y left the completion list open")
	}
	if frame.executions != 0 {
		t.Errorf("Ctrl+Y ran %d commands", frame.executions)
	}
}

func TestCompletionEnterPolicy(t *testing.T) {
	previousPalette := vtui.Palette
	t.Cleanup(func() { vtui.Palette = previousPalette })
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	for _, preview := range []bool{false, true} {
		for _, selected := range []bool{false, true} {
			for _, key := range []vtinput.InputEvent{
				{},
				{ControlKeyState: vtinput.ShiftPressed},
				{ControlKeyState: vtinput.LeftCtrlPressed},
				{ControlKeyState: vtinput.RightCtrlPressed},
				{ControlKeyState: vtinput.LeftCtrlPressed | vtinput.ShiftPressed},
			} {
				modifier := key.ControlKeyState
				t.Run(fmt.Sprintf("preview=%v/selected=%v/modifier=%d", preview, selected, modifier), func(t *testing.T) {
					t.Cleanup(testutil.SwapFrameManager(t))
					scr := vtui.NewSilentScreenBuf()
					scr.AllocBuf(80, 25)
					vtui.FrameManager.Init(scr)
					frame := &completionCommandFrame{}
					vtui.FrameManager.Push(frame)
					cl := NewCommandLine(">")
					cl.Edit.AutoCompletePreview = preview
					cl.Edit.AutoCompleteModifiedEnterPassthrough = false
					cl.SetPosition(0, 23, 79, 23)
					cl.Edit.History = []string{"echo first", "echo second"}
					cl.Edit.SetText("echo")
					menu := NewCompletionMenu(cl.Edit)
					if !menu.HasMatches() {
						t.Fatal("missing suggestions")
					}
					vtui.FrameManager.Push(menu)
					want := "echo first"
					if selected {
						menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN})
						menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN})
						want = "echo second"
					}
					ctrl := modifier&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed) != 0
					if !selected && !ctrl {
						want = "echo"
					}
					wantExecutions := 0
					if modifier == 0 {
						wantExecutions = 1
					}
					vtui.FrameManager.PostEvent(vtinput.InputEvent{
						Type: vtinput.KeyEventType, KeyDown: true,
						VirtualKeyCode: vtinput.VK_RETURN, ControlKeyState: modifier,
					})
					for range 8 {
						vtui.FrameManager.Step(time.Millisecond)
					}
					if got := cl.Edit.GetText(); got != want {
						t.Errorf("selected=%v modifier=%d: text=%q, want %q", selected, modifier, got, want)
					}
					if frame.executions != wantExecutions {
						t.Errorf("selected=%v modifier=%d: executed %d commands, want %d", selected, modifier, frame.executions, wantExecutions)
					}
					if !menu.IsDone() {
						t.Error("accepted suggestion did not close the menu")
					}
					if ctrl {
						// Ctrl+Enter accepts the suggestion; the user's next Enter is
						// the only event that should reach the command executor.
						frame.ProcessKey(&vtinput.InputEvent{
							Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN,
						})
						if frame.executions != 1 {
							t.Errorf("selected=%v modifier=%d: after Ctrl+Enter, next Enter executed %d commands, want 1", selected, modifier, frame.executions)
						}
					}
				})
			}

		}
	}
}

func TestCompletionShiftEnterReplaysOriginalKey(t *testing.T) {
	t.Cleanup(testutil.SwapFrameManager(t))
	previousConfig := config.App
	config.App.CommandLineMultiline = true
	t.Cleanup(func() { config.App = previousConfig })
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)
	cl := NewCommandLine(">")
	cl.SetPosition(0, 20, 79, 23)
	cl.Edit.History = []string{"echo first"}
	cl.Edit.SetText("echo")
	frame := &completionCommandFrame{}
	vtui.FrameManager.Push(frame)
	menu := NewCompletionMenu(cl.Edit)
	vtui.FrameManager.Push(menu)
	menu.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN,
	})
	vtui.FrameManager.PostEvent(vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN,
		ControlKeyState: vtinput.ShiftPressed,
	})
	for range 8 {
		vtui.FrameManager.Step(time.Millisecond)
	}
	if got := cl.Edit.GetText(); got != "echo first" {
		t.Fatalf("Shift+Enter lost the current preview: %q", got)
	}
	if event := frame.lastModifiedEnter; event == nil || event.VirtualKeyCode != vtinput.VK_RETURN ||
		event.ControlKeyState != vtinput.ShiftPressed || !event.KeyDown {
		t.Fatalf("Shift+Enter was not replayed to the multiline command handler: %+v", event)
	}
	if frame.executions != 0 || !menu.IsDone() {
		t.Fatalf("Shift+Enter executions=%d menuDone=%v", frame.executions, menu.IsDone())
	}
}

func TestCompletionPanelEnterPassthrough(t *testing.T) {
	previousManager, previousPalette := vtui.FrameManager, vtui.Palette
	t.Cleanup(func() {
		vtui.FrameManager, vtui.Palette = previousManager, previousPalette
	})
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	for _, selected := range []bool{false, true} {
		for _, key := range []vtinput.InputEvent{
			{},
			{ControlKeyState: vtinput.ShiftPressed},
			{ControlKeyState: vtinput.LeftCtrlPressed},
			{ControlKeyState: vtinput.RightCtrlPressed},
			{ControlKeyState: vtinput.LeftCtrlPressed | vtinput.ShiftPressed},
		} {
			modifier := key.ControlKeyState
			t.Cleanup(testutil.SwapFrameManager(t))
			scr := vtui.NewSilentScreenBuf()
			scr.AllocBuf(80, 25)
			vtui.FrameManager.Init(scr)
			frame := &completionCommandFrame{}
			vtui.FrameManager.Push(frame)
			cl := NewCommandLine(">")
			cl.Edit.AutoCompletePreview = false
			cl.SetPosition(0, 23, 79, 23)
			cl.Edit.History = []string{"echo first", "echo second"}
			cl.Edit.SetText("echo")
			menu := NewCompletionMenu(cl.Edit)
			if !menu.HasMatches() {
				t.Fatal("missing suggestions")
			}
			vtui.FrameManager.Push(menu)
			want := "echo"
			if selected {
				menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN})
				menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN})
				if modifier == 0 {
					want = "echo second"
				}
			}
			wantExecutions := 0
			if modifier == 0 {
				wantExecutions = 1
			}
			vtui.FrameManager.InjectEvents([]*vtinput.InputEvent{{
				Type: vtinput.KeyEventType, KeyDown: true,
				VirtualKeyCode: vtinput.VK_RETURN, ControlKeyState: modifier,
			}})
			for range 4 {
				vtui.FrameManager.Step(0)
			}
			if got := cl.Edit.GetText(); got != want {
				t.Errorf("selected=%v modifier=%d: text=%q, want %q", selected, modifier, got, want)
			}
			if frame.executions != wantExecutions {
				t.Errorf("selected=%v modifier=%d: executed %d commands, want %d", selected, modifier, frame.executions, wantExecutions)
			}
			if !menu.IsDone() {
				t.Error("accepted suggestion did not close the menu")
			}
			if modifier != 0 {
				if len(frame.keys) != 1 || frame.keys[0].ControlKeyState != modifier || frame.keys[0].VirtualKeyCode != vtinput.VK_RETURN {
					t.Errorf("selected=%v modifier=%d: underlying frame received keys %#v, want original modified Enter", selected, modifier, frame.keys)
				}
				// After the panel handles the shortcut, the next Enter is
				// the only plain Enter that should reach the command executor.
				vtui.FrameManager.InjectEvents([]*vtinput.InputEvent{{
					Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN,
				}})
				for range 4 {
					vtui.FrameManager.Step(0)
				}
				if frame.executions != 1 {
					t.Errorf("selected=%v modifier=%d: after modified Enter, next Enter executed %d commands, want 1", selected, modifier, frame.executions)
				}
			}
		}
	}
}
