package editor

import (
	"testing"

	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// While autocomplete is active, Esc must dismiss the autocomplete list,
// not close the editor: the frame vetoes hotkey dispatch and handles
// the key in its own ProcessKey.
func TestEditorView_AutocompleteEscVeto(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	Pt := piecetable.New([]byte("foo"))
	ev := NewEditorView(Pt, nil, "test.txt")
	defer ev.Close()
	ev.acEnabled = true
	ev.acMatches = []string{"foobar"}
	ev.acPrefix = "foo"

	testutil.PressKey(ev, &vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_ESCAPE,
	}, nil)

	if ev.acMatches != nil {
		t.Error("Esc should dismiss the autocomplete list")
	}
	if ev.IsDone() {
		t.Error("Editor must stay open after Esc dismissed autocomplete")
	}
}

func TestEditorAutocompleteLeavesSearchShortcutsAvailable(t *testing.T) {
	ev := &EditorView{acEnabled: true, acMatches: []string{"foobar"}}
	event := &vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN,
	}
	if !ev.VetoActionKey(event) {
		t.Fatal("plain Enter should still dismiss autocomplete through the editor")
	}
	for _, modifiers := range []vtinput.ControlKeyState{
		vtinput.LeftCtrlPressed,
		vtinput.LeftCtrlPressed | vtinput.ShiftPressed,
		vtinput.RightCtrlPressed,
		vtinput.RightCtrlPressed | vtinput.ShiftPressed,
	} {
		event.ControlKeyState = modifiers
		if ev.VetoActionKey(event) {
			t.Errorf("autocomplete intercepted Enter with modifiers %v", modifiers)
		}
	}
}
