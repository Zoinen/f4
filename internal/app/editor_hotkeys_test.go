package app

import (
	"testing"
	"time"

	"github.com/unxed/f4/internal/editor"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/macro"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestEditorEnterShortcutsRepeatSearchInEitherDirection(t *testing.T) {
	const text = "abcabcabc"
	ev := newActionTestEditor(t, text)
	oldHotkeys := keymap.GlobalHotkeysMgr
	oldPattern := editor.LastEditorSearch
	oldCase, oldReverse := editor.LastEditorSearchCase, editor.LastEditorSearchReverse
	oldRegexp, oldWord, oldHex := editor.LastEditorSearchRegexp, editor.LastEditorSearchWholeWord, editor.LastEditorSearchHex
	oldSave := editor.SaveSession
	t.Cleanup(func() {
		keymap.GlobalHotkeysMgr = oldHotkeys
		editor.LastEditorSearch = oldPattern
		editor.LastEditorSearchCase = oldCase
		editor.LastEditorSearchReverse = oldReverse
		editor.LastEditorSearchRegexp = oldRegexp
		editor.LastEditorSearchWholeWord = oldWord
		editor.LastEditorSearchHex = oldHex
		editor.SaveSession = oldSave
	})
	editor.SaveSession = func() {}
	editor.LastEditorSearch = "abc"
	editor.LastEditorSearchCase, editor.LastEditorSearchReverse = true, false
	editor.LastEditorSearchRegexp, editor.LastEditorSearchWholeWord, editor.LastEditorSearchHex = false, false, false
	keymap.GlobalHotkeysMgr = keymap.NewHotkeyManager("")
	manager := &macro.MacroManager{}
	filter := func(e *vtinput.InputEvent) bool { return macroFilter(manager, e) }
	vtui.FrameManager.Push(ev)
	ev.StartSelection(0)
	ev.CursorPos = 3

	for _, step := range []struct {
		key  string
		from int
	}{
		{key: "CtrlEnter", from: 3},
		{key: "CtrlEnter", from: 6},
		{key: "CtrlShiftEnter", from: 3},
		{key: "CtrlShiftEnter", from: 0},
	} {
		if !testutil.PressKey(ev, keymap.ParseFarKey(step.key), filter) {
			t.Fatalf("%s was not handled", step.key)
		}
		deadline := time.NewTimer(2 * time.Second)
		for {
			start, end := ev.GetSelectionRange()
			if ev.SelActive && start == step.from && end == step.from+len("abc") {
				break
			}
			select {
			case task := <-vtui.FrameManager.TaskChan:
				task()
			case <-deadline.C:
				t.Fatalf("%s selected %d..%d, want match starting at %d", step.key, start, end, step.from)
			}
		}
		deadline.Stop()
		if ev.Modified || editor.LastEditorSearchReverse {
			t.Fatalf("%s changed the buffer or the remembered search direction", step.key)
		}
	}
	if data, err := ev.Pt.GetRange(0, len(text)); err != nil || string(data) != text {
		t.Fatalf("document content = %q, err = %v", data, err)
	}
}

// Two editor tests whose subject is the hotkey manager: one asks that a key-bar
// click honours a user binding, the other that the key bar shows the bound
// captions. internal/editor reaches the manager only through its
// editor.HotkeyAction and editor.KeyBarLabels seams, which the root fills in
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
	// "Hex", not "Hex Mode": f4#1218 added the "Action.Editor.HexMode" i18n
	// key (mirroring Viewer.HexMode's own "&Hex"), so DisplayLabel() now
	// resolves through it instead of silently falling back to the English
	// Action.Label field this assertion used to pin down.
	if labels := ev.GetKeyLabels(); labels.Normal[8] != "Hex" {
		t.Fatalf("F9 key-bar label = %q, want Hex", labels.Normal[8])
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
