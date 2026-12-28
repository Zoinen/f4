package app

import (
	"testing"
	"time"

	"github.com/unxed/f4/internal/editor"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/macro"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestEditorEnterShortcutsRepeatSearchInEitherDirection(t *testing.T) {
	const text = "abcabcabc"
	initFrameworkActionTestScreen(t)
	ev := editor.NewEditorView(piecetable.New([]byte(text)), nil, "search.csv")
	t.Cleanup(ev.Close)
	ev.SetPosition(0, 0, 79, 24)
	oldHotkeys := keymap.GlobalHotkeysMgr
	oldHistory, oldPasting := vtui.GlobalHistoryProvider, macroPasting
	oldPattern := editor.LastEditorSearch
	oldCase, oldReverse := editor.LastEditorSearchCase, editor.LastEditorSearchReverse
	oldRegexp, oldWord, oldHex := editor.LastEditorSearchRegexp, editor.LastEditorSearchWholeWord, editor.LastEditorSearchHex
	oldSave := editor.SaveSession
	t.Cleanup(func() {
		keymap.GlobalHotkeysMgr = oldHotkeys
		vtui.GlobalHistoryProvider, macroPasting = oldHistory, oldPasting
		editor.LastEditorSearch = oldPattern
		editor.LastEditorSearchCase = oldCase
		editor.LastEditorSearchReverse = oldReverse
		editor.LastEditorSearchRegexp = oldRegexp
		editor.LastEditorSearchWholeWord = oldWord
		editor.LastEditorSearchHex = oldHex
		editor.SaveSession = oldSave
	})
	vtui.GlobalHistoryProvider, macroPasting = nil, false
	editor.SaveSession = func() {}
	editor.LastEditorSearch = ""
	editor.LastEditorSearchCase, editor.LastEditorSearchReverse = true, false
	editor.LastEditorSearchRegexp, editor.LastEditorSearchWholeWord, editor.LastEditorSearchHex = false, false, false
	keymap.GlobalHotkeysMgr = keymap.NewHotkeyManager("")
	manager := &macro.MacroManager{}
	fm := vtui.FrameManager
	fm.EventFilter = func(e *vtinput.InputEvent) bool { return macroFilter(manager, e) }
	fm.EventChan = make(chan *vtinput.InputEvent, 3)
	fm.Push(ev)

	// Qt delivers the entire clipboard in one queue entry between F7 and Enter.
	fm.EventChan <- keymap.ParseFarKey("F7")
	if !fm.QueuePaste(fm.EventChan, "abc") {
		t.Fatal("could not queue search pattern")
	}

	for _, step := range []struct {
		key  string
		from int
	}{
		{key: "Enter", from: 0},
		{key: "CtrlEnter", from: 3},
		{key: "CtrlEnter", from: 6},
		{key: "CtrlShiftEnter", from: 3},
		{key: "CtrlShiftEnter", from: 0},
	} {
		event := keymap.ParseFarKey(step.key)
		event.InputSource, event.Char = "extui", '\r'
		if step.key == "CtrlEnter" {
			event.Char = '\n'
		}
		fm.EventChan <- event
		deadline := time.Now().Add(2 * time.Second)
		for {
			fm.Step(10 * time.Millisecond)
			if ev.Modified {
				t.Fatalf("%s edited the document after pasting the search pattern", step.key)
			}
			start, end := ev.GetSelectionRange()
			if ev.SelActive && start == step.from && end == step.from+len("abc") {
				break
			}
			if time.Now().After(deadline) {
				t.Fatalf("%s selected %d..%d, want match starting at %d", step.key, start, end, step.from)
			}
		}
		if editor.LastEditorSearchReverse {
			t.Fatalf("%s changed the remembered search direction", step.key)
		}
	}
	if data, err := ev.Pt.GetRange(0, len(text)); err != nil || string(data) != text {
		t.Fatalf("document content = %q, err = %v", data, err)
	}
}

// Two editor tests whose subject is the hotkey manager: one asks that a key-bar
// click honours a user binding, the other that the key bar shows the bound
// captions. internal/editor reaches the manager only through its
// editor.KeyBarLabels and editor.LookupHotkey seams, which the root fills in
// here, so the wiring is what these exercise.

// TestEditorView_HexMode_KeyBarClickDispatchesConfiguredAction guards the
// injected-event path used by vtui.KeyBar.ProcessMouse. Real key presses pass
// through macro.MacroMgr.Filter, but a key-bar click calls editor.EditorView.ProcessKey
// directly; Hex mode must still honor a user binding such as F9 -> Hex Mode.
func TestEditorView_HexMode_KeyBarClickDispatchesConfiguredAction(t *testing.T) {
	oldHotkeys := keymap.GlobalHotkeysMgr
	oldMacro := macro.MacroMgr
	keymap.GlobalHotkeysMgr = keymap.NewHotkeyManager("")
	macro.MacroMgr = &macro.MacroManager{}
	t.Cleanup(func() {
		keymap.GlobalHotkeysMgr = oldHotkeys
		macro.MacroMgr = oldMacro
	})

	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	ev := editor.NewEditorView(piecetable.New([]byte("abc")), nil, "")
	defer ev.Close()
	ev.SetPosition(0, 0, 80, 24)
	vtui.FrameManager.Push(ev)

	if !RunAction("Editor.HexMode") {
		t.Fatal("failed to enter Hex mode")
	}
	keymap.GlobalHotkeysMgr.Bind("Editor", "F9", "Editor.HexMode")
	// A second binding must advertise the same next mode as F4.
	if labels := ev.GetKeyLabels(); labels.Normal[8] != "Disasm" || labels.NormalIcons[8] != "file-code" {
		t.Fatalf("F9 key-bar label/icon = %q/%q, want Disasm/file-code", labels.Normal[8], labels.NormalIcons[8])
	}

	// This is the exact key event synthesized for an F9 key-bar click.
	if !ev.ProcessKey(&vtinput.InputEvent{
		Type:           vtinput.KeyEventType,
		KeyDown:        true,
		VirtualKeyCode: vtinput.VK_F9,
	}) {
		t.Fatal("injected F9 key-bar event was not handled")
	}
	if ev.HexMode || !ev.DecodeMode {
		t.Fatalf("injected F9 did not run Editor.HexMode: hex=%v decode=%v", ev.HexMode, ev.DecodeMode)
	}
	if labels := ev.GetKeyLabels(); labels.Normal[8] != "Text" || labels.Normal[3] != "Text" {
		t.Fatalf("mode captions after click = %q/%q, want Text for both", labels.Normal[8], labels.Normal[3])
	}
}

func TestEditorView_Labels(t *testing.T) {
	oldHotkeys := keymap.GlobalHotkeysMgr
	keymap.GlobalHotkeysMgr = keymap.NewHotkeyManager("")
	t.Cleanup(func() { keymap.GlobalHotkeysMgr = oldHotkeys })

	Pt := piecetable.New([]byte(""))
	ev := editor.NewEditorView(Pt, nil, "test.txt")
	defer ev.Close()
	ks := ev.GetKeyLabels()

	if ks == nil {
		t.Fatal("EditorView.GetKeyLabels() returned nil")
	}

	if ks.Normal[1] != "Save" { // F2
		t.Errorf("Expected F2 to be 'Save', got %q", ks.Normal[1])
	}
	if ks.Normal[9] != "Exit" { // F10
		t.Errorf("Expected F10 to be 'Exit', got %q", ks.Normal[9])
	}
}
