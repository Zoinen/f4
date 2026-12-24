package panel

import (
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/cmdline"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func newHistoryTestFrame(t *testing.T) (*PanelsFrame, *history.F4HistoryProvider) {
	t.Helper()
	oldConfig := config.App
	t.Cleanup(func() { config.App = oldConfig })
	oldHistory := vtui.GlobalHistoryProvider
	t.Cleanup(func() { vtui.GlobalHistoryProvider = oldHistory })
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	hp := history.NewProviderAtPath(filepath.Join(t.TempDir(), "history.json"))
	vtui.GlobalHistoryProvider = hp
	pf := NewPanelsFrame()
	t.Cleanup(pf.Close)
	pf.ResizeConsole(80, 25)
	return pf, hp
}

// The completion menu re-loaded and re-copied the whole history on every
// keystroke. It now keeps the records until the history changes, and must
// see every change: a save through the provider, and vtui.Edit.AddHistory,
// which replaces the line's list without saving.
func TestCommandRecordsAreCachedUntilTheHistoryChanges(t *testing.T) {
	pf, hp := newHistoryTestFrame(t)
	hp.SaveRichHistory("cmdline", []history.HistoryRecord{{Name: "./a.sh"}})
	pf.AttachCommandHistory()

	first := pf.commandRecords()
	if len(first) != 1 || first[0].Name != "./a.sh" {
		t.Fatalf("records = %+v", first)
	}
	if again := pf.commandRecords(); &again[0] != &first[0] {
		t.Fatal("unchanged history was loaded again")
	}

	hp.SaveRichHistory("cmdline", []history.HistoryRecord{{Name: "./b.sh"}, {Name: "./a.sh"}})
	if got := pf.commandRecords(); len(got) != 2 || got[0].Name != "./b.sh" {
		t.Fatalf("after a save, records = %+v", got)
	}

	// No rich bucket: the records come from the line's own list.
	hp.SaveRichHistory("cmdline", nil)
	pf.CmdLine.Edit.History = nil
	pf.CmdLine.Edit.AddHistory("./c.sh")
	if got := pf.commandRecords(); len(got) != 1 || got[0].Name != "./c.sh" {
		t.Fatalf("after AddHistory, records = %+v", got)
	}
	pf.CmdLine.Edit.AddHistory("./d.sh")
	if got := pf.commandRecords(); len(got) != 2 || got[0].Name != "./d.sh" {
		t.Fatalf("after a second AddHistory, records = %+v", got)
	}
}

// In per-category mode history is one category: its rows across both groups
// stay within the configured cap.
func TestCommandHistoryMatchesKeepHistoryWithinItsCap(t *testing.T) {
	pf, hp := newHistoryTestFrame(t)
	cwd := pf.GetActivePanel().Vfs.GetPath()
	hp.SaveRichHistory("cmdline", []history.HistoryRecord{
		{Name: "./h1", Dir: cwd}, {Name: "./h2", Dir: cwd},
		{Name: "./e1"}, {Name: "./e2"},
	})
	pf.AttachCommandHistory()
	config.App.PathHintPerCategory = true
	config.App.PathHintMaxVisible = 3

	rows := 0
	for _, it := range pf.commandHistoryMatches("./") {
		if !it.Separator {
			rows++
		}
	}
	if rows != 3 {
		t.Fatalf("history rows = %d, want the cap of 3", rows)
	}
}

func TestCommandLinePathHintsRequireExactSubstring(t *testing.T) {
	pf, _ := newHistoryTestFrame(t)
	config.App.CommandLineAutoComplete = true
	config.App.PathHintSource = PathHintSourceActive
	dir := t.TempDir()
	if err := os.Mkdir(filepath.Join(dir, "ProjectAlpha"), 0700); err != nil {
		t.Fatal(err)
	}
	pf.GetActivePanel().Vfs = vfs.NewOSVFS(dir)
	vtui.FrameManager.Push(pf)
	edit := pf.CmdLine.Edit
	for _, prefix := range []string{"cd ", "cat ./"} {
		for _, needle := range []string{"alPh", "alXh"} {
			edit.SetText(prefix + needle)
			from, to, word := edit.WordUnderCursor()
			got := PathHintProvider(edit, word, from, to)
			if (needle == "alPh" && len(got) != 1) || (needle == "alXh" && len(got) != 0) {
				t.Errorf("%q matched %+v", edit.GetText(), got)
			}
		}
	}
	// Other edits may opt into strict history while keeping fuzzy path hints.
	dialog := vtui.NewEdit(0, 0, 80, "./alXh")
	dialog.StrictAutoComplete = true
	from, to, word := dialog.WordUnderCursor()
	if got := PathHintProvider(dialog, word, from, to); len(got) != 1 {
		t.Errorf("dialog lost its independent path matching: %+v", got)
	}
}

func TestCommandPreviewClosesOnMismatchOrEscape(t *testing.T) {
	pf, hp := newHistoryTestFrame(t)
	hp.SaveRichHistory("cmdline", []history.HistoryRecord{{Name: "echo project\nsecond"}})
	pf.AttachCommandHistory()
	for _, cancel := range []bool{false, true} {
		pf.CmdLine.Edit.SetText("echo pro")
		menu := cmdline.NewCompletionMenu(pf.CmdLine.Edit)
		menu.Preview(1)
		if menu.Edit.GetText() != "echo project\nsecond" {
			t.Fatal("expected a multiline preview")
		}
		event := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true}
		want := "echo pro"
		if cancel {
			event.VirtualKeyCode = vtinput.VK_ESCAPE
		} else {
			event.Char = 'x'
			want += "x"
		}
		menu.ProcessKey(event)
		if !menu.IsDone() || menu.Edit.GetText() != want {
			t.Fatalf("cancel=%v text=%q done=%v, want %q with menu closed", cancel, menu.Edit.GetText(), menu.IsDone(), want)
		}
	}
}

func TestCommandPreviewArrowKeepsSelection(t *testing.T) {
	pf, hp := newHistoryTestFrame(t)
	const query = "echo"
	const preview = "echo second\nстрока"
	hp.SaveRichHistory("cmdline", []history.HistoryRecord{{Name: "echo first"}, {Name: preview}})
	pf.AttachCommandHistory()
	vtui.FrameManager.Push(pf)
	edit := pf.CmdLine.Edit
	edit.SetText(query)
	edit.InsertString(" ")
	menu := cmdline.NewCompletionMenu(edit)
	vtui.FrameManager.Push(menu)
	action := map[string]any{"action": "command.preview", "menuId": vtui.SemanticID(menu.AutoCompleteMenu),
		"index": 2, "query": "old"}
	pf.HandleSemanticAction(action)
	if edit.GetText() != query+" " {
		t.Errorf("stale preview changed the input to %q", edit.GetText())
	}
	action["query"] = menu.Query()
	if !pf.HandleSemanticAction(action) || edit.GetText() != preview || menu.IsDone() {
		t.Fatalf("preview = %q, want %q with menu open", edit.GetText(), preview)
	}
	menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_SHIFT, ControlKeyState: vtinput.ShiftPressed})
	menu.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_LEFT, ControlKeyState: vtinput.ShiftPressed})
	if !menu.IsDone() || edit.GetText() != preview || edit.CursorPos() != len([]rune(preview))-1 || !pf.CmdLine.HasSelection() {
		t.Fatalf("Shift+Left: text=%q cursor=%d selected=%v done=%v",
			edit.GetText(), edit.CursorPos(), pf.CmdLine.HasSelection(), menu.IsDone())
	}
	if !edit.Undo() || edit.GetText() != query+" " || !edit.Undo() || edit.GetText() != query {
		t.Fatalf("completion did not preserve the preceding undo step: %q", edit.GetText())
	}
}

func TestCommandPreviewDragKeepsSelectionWhenPopupCloses(t *testing.T) {
	pf, hp := newHistoryTestFrame(t)
	config.App.CommandLineMultiline = true
	config.App.NavigationMode = config.NavigationSearchFirst
	const text = "echo 😀\nsecond"
	hp.SaveRichHistory("cmdline", []history.HistoryRecord{{Name: text}})
	pf.AttachCommandHistory()
	vtui.FrameManager.Push(pf)
	pf.ShowPanels = true
	pf.CmdLine.SetVisible(true)
	pf.CmdLine.Edit.SetText("echo")
	menu := cmdline.NewCompletionMenu(pf.CmdLine.Edit)
	vtui.FrameManager.Push(menu)
	menu.Preview(1)
	if !pf.HandleSemanticAction(map[string]any{"action": "commandLine.focus", "cursorPosition": 5}) || !menu.IsDone() {
		t.Fatal("pointer press did not commit the preview")
	}
	if !pf.HandleSemanticAction(map[string]any{"action": "commandLine.select", "anchor": 5, "cursorPosition": 11}) {
		t.Fatal("drag rejected after committing the preview")
	}
	model := pf.CmdLine.SemanticModel(nil)
	if model.Text != text || model.SelectionStart != 5 || model.SelectionEnd != 11 {
		t.Fatalf("drag on %q selected [%d,%d]", model.Text, model.SelectionStart, model.SelectionEnd)
	}
	if !pf.CmdLine.Edit.Undo() || pf.CmdLine.Edit.GetText() != "echo" {
		t.Fatal("undo failed to restore the command after a pointer selection")
	}
}
