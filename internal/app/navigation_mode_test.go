package app

import (
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestPanelNavigationModeConfigRoundTripAndMigration(t *testing.T) {
	tmpDir := t.TempDir()
	iniPath := filepath.Join(tmpDir, "settings.ini")
	origUserPath := config.GetUserConfigIniPath
	origPaths := config.GetConfigIniPaths
	oldCfg := config.App
	defer func() {
		config.GetUserConfigIniPath = origUserPath
		config.GetConfigIniPaths = origPaths
		config.App = oldCfg
	}()
	config.GetUserConfigIniPath = func() string { return iniPath }
	config.GetConfigIniPaths = func() []string { return []string{iniPath} }

	config.App.NavigationMode = config.NavigationSearchFirst
	config.App.SearchCommandStayFocused = true
	config.App.SearchCommandHideUnfocused = true
	config.App.HidePanelPathBar = true
	config.SaveConfig()
	body, err := os.ReadFile(iniPath)
	if err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{"NavigationMode = search", "SearchCommandStayFocused = 1", "SearchCommandHideUnfocused = 1", "HidePanelPathBar = 1", "VimHotkeys = 0"} {
		if !strings.Contains(string(body), want) {
			t.Fatalf("saved config missing %q:\n%s", want, body)
		}
	}

	config.App.NavigationMode = config.NavigationClassic
	config.App.SearchCommandStayFocused = false
	config.App.SearchCommandHideUnfocused = false
	config.App.HidePanelPathBar = false
	config.LoadConfig()
	if config.App.NavigationMode != config.NavigationSearchFirst || !config.App.SearchCommandStayFocused || !config.App.SearchCommandHideUnfocused || !config.App.HidePanelPathBar {
		t.Fatalf("round trip got mode=%v stay=%v", config.App.NavigationMode, config.App.SearchCommandStayFocused)
	}

	if err := os.WriteFile(iniPath, []byte("[Panel]\nVimHotkeys = 1\n"), 0600); err != nil {
		t.Fatal(err)
	}
	config.LoadConfig()
	if config.App.NavigationMode != config.NavigationVim {
		t.Fatalf("legacy VimHotkeys migration got %v", config.App.NavigationMode)
	}

	if err := os.WriteFile(iniPath, []byte("[Panel]\nNavigationMode = classic\nVimHotkeys = 1\n"), 0600); err != nil {
		t.Fatal(err)
	}
	config.LoadConfig()
	if config.App.NavigationMode != config.NavigationClassic {
		t.Fatalf("NavigationMode must override legacy VimHotkeys, got %v", config.App.NavigationMode)
	}
}

func newSearchFirstTestFrame(t *testing.T) (*panel.PanelsFrame, *panel.FileSystemPanel, *panel.FileSystemPanel) {
	t.Helper()
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := panel.NewPanelsFrame()
	t.Cleanup(pf.Close)
	pf.ActiveIdx = 0
	pf.ShowPanels, pf.ShowLeftPanel, pf.ShowRightPanel = true, true, true
	pf.ShowKeyBar = true
	// These routing tests supply their own history, not the persisted provider.
	pf.CmdLine.Edit.HistoryID = ""
	pf.ResizeConsole(80, 25)
	left := pf.Panels[0].(*panel.FileSystemPanel)
	pf.SwitchToVFS(left, vfs.NewOSVFS(t.TempDir()))
	paneltest.WaitForLoad(t, left)
	right := pf.Panels[1].(*panel.FileSystemPanel)
	pf.SwitchToVFS(right, vfs.NewOSVFS(t.TempDir()))
	paneltest.WaitForLoad(t, right)
	left.Entries = []*panel.FileEntry{{VFSItem: vfs.VFSItem{Name: "alpha.txt"}}, {VFSItem: vfs.VFSItem{Name: "beta.txt"}}}
	right.Entries = []*panel.FileEntry{{VFSItem: vfs.VFSItem{Name: "right.txt"}}}
	left.Refresh()
	right.Refresh()
	pf.ApplyNavigationMode()
	return pf, left, right
}

func TestWorkspaceTabBarShortcutTogglesTopInset(t *testing.T) {
	pf, _, _ := newSearchFirstTestFrame(t)
	fm := vtui.FrameManager
	fm.ConfigureWorkspaceTabs(vtui.WorkspaceTabsAlways, vtui.WorkspaceCtrlTabDirect)
	key := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: 'B',
		ControlKeyState: vtinput.LeftCtrlPressed | vtinput.LeftAltPressed | vtinput.ShiftPressed}

	for _, hidden := range []bool{true, false} {
		if !pressKey(pf, key) {
			t.Fatal("Ctrl+Alt+Shift+B was not handled")
		}
		tabs := fm.ExportSemanticScene()["workspaceTabs"].(map[string]any)
		if fm.WorkspaceTabsHidden() != hidden || tabs["hidden"] != hidden || tabs["visible"] != !hidden {
			t.Fatalf("tab state after shortcut = %#v, want hidden=%v", tabs, hidden)
		}
		wantInset := 1
		if hidden {
			wantInset = 0
		}
		if fm.WorkspaceTopInset() != wantInset || fm.WorkspaceTabMode != vtui.WorkspaceTabsAlways {
			t.Fatal("toggle did not preserve the configured mode and update the reserved top row")
		}
	}
}

func TestSearchFirstBackspaceFollowsFocus(t *testing.T) {
	oldCfg := config.App
	t.Cleanup(func() { config.App = oldCfg })
	config.App.NavigationMode = config.NavigationSearchFirst
	config.App.CommandLineAutoComplete = false

	pf, left, _ := newSearchFirstTestFrame(t)
	parent := left.Vfs.GetPath()
	child := filepath.Join(parent, "child")
	if err := os.Mkdir(child, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(child, "example.txt"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := left.SetKnownDirectoryPath(child); err != nil {
		t.Fatal(err)
	}
	left.ReadDirectory()
	paneltest.WaitForLoad(t, left)
	pf.CmdLine.Edit.SetText("draft")

	backspace := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_BACK}
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'e', VirtualKeyCode: 'E'})
	if !left.FastFindMode {
		t.Fatal("typing with panel focus did not start quick search")
	}
	pressKey(pf, backspace)
	if left.FastFindMode || left.Vfs.GetPath() != child {
		t.Fatal("Backspace in quick search should erase the query and stay in the folder")
	}

	pressKey(pf, backspace)
	paneltest.WaitForLoad(t, left)
	if left.Vfs.GetPath() != parent || pf.CmdLine.Edit.GetText() != "draft" {
		t.Fatalf("panel Backspace opened %q and left prompt %q", left.Vfs.GetPath(), pf.CmdLine.Edit.GetText())
	}

	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: '`', VirtualKeyCode: vtinput.VK_OEM_3})
	if !pf.CommandLineFocused {
		t.Fatal("command prompt did not take focus")
	}
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_END})
	pressKey(pf, backspace)
	if left.Vfs.GetPath() != parent || pf.CmdLine.Edit.GetText() != "draf" {
		t.Fatalf("prompt Backspace opened %q and left prompt %q", left.Vfs.GetPath(), pf.CmdLine.Edit.GetText())
	}
}

func TestSearchFirstKeyboardRoutingAndFocusToggle(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst
	config.App.PanelSearchMode = config.PanelSearchFromStart
	config.App.CommandLineAutoComplete = false

	pf, left, _ := newSearchFirstTestFrame(t)
	if pf.CommandLineFocused || pf.CmdLine.IsFocused() || !left.IsFocused() {
		t.Fatal("search-first must start with panel focus")
	}

	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'b', VirtualKeyCode: 'B'})
	if !left.FastFindMode || left.FastFindStr != "b" || left.GetSelectedName() != "beta.txt" {
		t.Fatalf("plain input did not start fast find: mode=%v text=%q selected=%q", left.FastFindMode, left.FastFindStr, left.GetSelectedName())
	}

	grave := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'ё', VirtualKeyCode: vtinput.VK_OEM_3}
	pressKey(pf, grave)
	if !pf.CommandLineFocused || !pf.CmdLine.IsFocused() || left.IsFocused() || left.FastFindMode {
		t.Fatal("grave key did not move focus to command line and close fast find")
	}
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'x', VirtualKeyCode: 'X'})
	if got := pf.CmdLine.Edit.GetText(); got != "x" {
		t.Fatalf("command input got %q, want x", got)
	}

	pressKey(pf, grave)
	if pf.CommandLineFocused || pf.CmdLine.Edit.GetText() != "x" {
		t.Fatal("second grave must return to panel without clearing command text")
	}
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN})
	if got := pf.CmdLine.Edit.GetText(); got != "x" {
		t.Fatalf("panel Enter executed retained command text: %q", got)
	}
}

func TestAutocompleteFocusToggleUsesActiveWorkspace(t *testing.T) {
	oldCfg := config.App
	t.Cleanup(func() { config.App = oldCfg })
	config.App.NavigationMode = config.NavigationSearchFirst
	first, _, _ := newSearchFirstTestFrame(t)
	first.MenuBar, first.KeyBar = vtui.NewMenuBar(nil), vtui.NewKeyBar()
	vtui.FrameManager.Push(first)
	second := paneltest.SetupMockPanelsFrame(t)
	t.Cleanup(second.Close)
	second.ResizeConsole(80, 25)
	vtui.FrameManager.AddScreen(second)
	second.SetCommandLineFocus(true)
	second.CmdLine.Edit.SetText("pending")
	menu := vtui.NewAutoCompleteMenu(second.CmdLine.Edit)
	vtui.FrameManager.Push(menu)
	event := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_OEM_3, Char: '`'}
	if first.HandleAutocompleteFocusToggle(event) {
		t.Fatal("inactive startup workspace consumed active command-line key")
	}
	if !handleActiveAutocompleteFocusToggle(event) {
		t.Fatal("active workspace did not consume grave while autocomplete was open")
	}
	if second.CommandLineFocused || !menu.IsDone() || second.CmdLine.Edit.GetText() != "pending" {
		t.Fatalf("active focus=%v menu done=%v text=%q", second.CommandLineFocused,
			menu.IsDone(), second.CmdLine.Edit.GetText())
	}
	if first.CommandLineFocused {
		t.Fatal("inactive workspace focus changed")
	}
}

func TestSearchFirstFastFindCtrlEnterNavigation(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst
	config.App.PanelSearchMode = config.PanelSearchFromStart
	config.App.CommandLineAutoComplete = false

	pf, left, _ := newSearchFirstTestFrame(t)
	left.Entries = []*panel.FileEntry{
		{VFSItem: vfs.VFSItem{Name: "alpha.txt"}},
		{VFSItem: vfs.VFSItem{Name: "beta.txt"}},
		{VFSItem: vfs.VFSItem{Name: "bravo.txt"}},
	}
	left.Refresh()

	pf.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 'b', VirtualKeyCode: 'B'})
	if got := left.GetSelectedName(); got != "beta.txt" {
		t.Fatalf("initial Fast Find selected %q, want beta.txt", got)
	}

	pf.ProcessKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		VirtualKeyCode:  vtinput.VK_RETURN,
		ControlKeyState: vtinput.LeftCtrlPressed,
	})
	if got := left.GetSelectedName(); got != "bravo.txt" {
		t.Fatalf("Ctrl+Enter selected %q, want bravo.txt", got)
	}
	if !left.FastFindMode || left.FastFindStr != "b" || !pf.CmdLine.IsEmpty() {
		t.Fatal("Ctrl+Enter must keep Fast Find active without changing the command line")
	}

	pf.ProcessKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		VirtualKeyCode:  vtinput.VK_RETURN,
		ControlKeyState: vtinput.LeftCtrlPressed | vtinput.ShiftPressed,
	})
	if got := left.GetSelectedName(); got != "beta.txt" {
		t.Fatalf("Ctrl+Shift+Enter selected %q, want beta.txt", got)
	}

	pf.ProcessKey(&vtinput.InputEvent{
		Type:           vtinput.KeyEventType,
		KeyDown:        true,
		VirtualKeyCode: vtinput.VK_ESCAPE,
	})
	if left.FastFindMode || left.FastFindStr != "" {
		t.Fatal("Esc must close Fast Find")
	}
	if !pf.ShowPanels {
		t.Fatal("Esc used to close Fast Find must not hide the panels")
	}
}

func TestClassicFastFindEscapeDoesNotHidePanels(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationClassic
	config.App.EscTogglePanels = true

	pf, left, _ := newSearchFirstTestFrame(t)
	pf.ProcessKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		Char:            'b',
		VirtualKeyCode:  'B',
		ControlKeyState: vtinput.LeftAltPressed,
	})
	if !left.FastFindMode {
		t.Fatal("Alt+B did not start Fast Find in classic navigation")
	}

	escapeDown := &vtinput.InputEvent{
		Type:           vtinput.KeyEventType,
		KeyDown:        true,
		VirtualKeyCode: vtinput.VK_ESCAPE,
	}
	pf.ProcessKey(escapeDown)
	if left.FastFindMode || left.FastFindStr != "" {
		t.Fatal("Esc did not close classic Fast Find")
	}
	if !pf.ShowPanels {
		t.Fatal("Esc used to close classic Fast Find hid the panels")
	}
}

func TestClassicFastFindF2TogglesAnywhereMatching(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationClassic
	config.App.PanelSearchMode = config.PanelSearchFromStart

	pf, left, _ := newSearchFirstTestFrame(t)
	left.Entries = []*panel.FileEntry{
		{VFSItem: vfs.VFSItem{Name: "inside-target.txt"}},
		{VFSItem: vfs.VFSItem{Name: "target-prefix.txt"}},
	}
	left.Refresh()
	pf.ProcessKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		Char:            't',
		VirtualKeyCode:  'T',
		ControlKeyState: vtinput.LeftAltPressed,
	})
	if got := left.GetSelectedName(); got != "target-prefix.txt" {
		t.Fatalf("prefix Fast Find selected %q, want target-prefix.txt", got)
	}

	f2 := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F2}
	if !pf.ProcessKey(f2) || left.FastFindStr != "*t" {
		t.Fatal("F2 did not enable anywhere matching in Fast Find")
	}
	if got := left.GetSelectedName(); got != "target-prefix.txt" {
		t.Fatalf("anywhere Fast Find moved away from current match to %q", got)
	}
	pf.ProcessKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		VirtualKeyCode:  vtinput.VK_RETURN,
		ControlKeyState: vtinput.LeftCtrlPressed,
	})
	if got := left.GetSelectedName(); got != "inside-target.txt" {
		t.Fatalf("next anywhere match selected %q, want inside-target.txt", got)
	}
	if !pf.ProcessKey(f2) || left.FastFindStr != "t" {
		t.Fatal("second F2 did not restore prefix matching")
	}
	if got := left.GetSelectedName(); got != "target-prefix.txt" {
		t.Fatalf("restored prefix Fast Find selected %q, want target-prefix.txt", got)
	}

	pf.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_ESCAPE})
	left.SetCursorIndex(0)
	pf.ProcessKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		Char:            '*',
		ControlKeyState: vtinput.LeftAltPressed,
	})
	pf.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: 't', VirtualKeyCode: 'T'})
	if left.FastFindStr != "*t" {
		t.Fatalf("manually entered anywhere query = %q, want *t", left.FastFindStr)
	}
	if got := left.GetSelectedName(); got != "inside-target.txt" {
		t.Fatalf("manual leading star selected %q, want inside-target.txt", got)
	}
}

func TestSearchFirstFocusToggleAcceptsGUITextOnlyGraveEvents(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst

	for _, char := range []rune{'`', 'ё'} {
		pf, _, _ := newSearchFirstTestFrame(t)
		event := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: char}
		if !pressKey(pf, event) || !pf.CommandLineFocused {
			t.Fatalf("text-only %q event did not focus command line", char)
		}
		if !pressKey(pf, event) || pf.CommandLineFocused {
			t.Fatalf("second text-only %q event did not restore panel focus", char)
		}
		if !pf.CmdLine.IsEmpty() {
			t.Fatalf("toggle character %q leaked into command line", char)
		}
	}
}

func TestSearchFirstAltGraveInsertsBacktickInCommandFocus(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst

	events := []*vtinput.InputEvent{
		{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_OEM_3, ControlKeyState: vtinput.LeftAltPressed},
		{Type: vtinput.KeyEventType, KeyDown: true, Char: '`', ControlKeyState: vtinput.LeftAltPressed},
		{Type: vtinput.KeyEventType, KeyDown: true, Char: 'ё', ControlKeyState: vtinput.LeftAltPressed},
	}
	for _, event := range events {
		pf, _, _ := newSearchFirstTestFrame(t)
		pf.SetCommandLineFocus(true)
		pf.CmdLine.Edit.SetText("echo ")
		if !pressKey(pf, event) {
			t.Fatalf("Alt+grave event was not handled: %+v", event)
		}
		if got := pf.CmdLine.Edit.GetText(); got != "echo `" {
			t.Fatalf("Alt+grave inserted %q, want %q", got, "echo `")
		}
		if !pf.CommandLineFocused {
			t.Fatal("Alt+grave unexpectedly moved focus out of command line")
		}
	}
}

func TestSearchFirstCommandEnterPolicyAndTab(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst
	config.App.CommandLineAutoComplete = false

	pf, _, _ := newSearchFirstTestFrame(t)
	pf.SetCommandLineFocus(true)
	pf.CmdLine.Edit.SetText("exit")
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN})
	if pf.CommandLineFocused {
		t.Fatal("default Enter policy must return focus to panel")
	}

	config.App.SearchCommandStayFocused = true
	pf.SetCommandLineFocus(true)
	pf.CmdLine.Edit.SetText("exit")
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN})
	if !pf.CommandLineFocused {
		t.Fatal("stay-focused policy lost command-line focus")
	}
	active := pf.ActiveIdx
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_TAB})
	if pf.ActiveIdx != active {
		t.Fatal("Tab in command focus switched panels")
	}
	if pf.CommandLineFocused || pf.CmdLine.IsFocused() {
		t.Fatal("Tab in command focus must return focus to the active panel")
	}
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_TAB})
	if pf.ActiveIdx == active {
		t.Fatal("Tab in panel focus did not switch panels")
	}
}

func TestSearchFirstCtrlEActivatesCommandHistory(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst
	config.App.CommandLineAutoComplete = false
	pf, left, _ := newSearchFirstTestFrame(t)
	pf.CmdLine.Edit.History = []string{"previous command"}
	pf.CmdLine.Edit.HistoryPos = -1
	event := &vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true,
		VirtualKeyCode: vtinput.VK_E, ControlKeyState: vtinput.LeftCtrlPressed,
	}
	if !pressKey(pf, event) {
		t.Fatal("Ctrl+E was not handled")
	}
	if !pf.CommandLineFocused || !pf.CmdLine.IsFocused() || left.IsFocused() {
		t.Fatal("Ctrl+E must focus the command input")
	}
	if got := pf.CmdLine.Edit.GetText(); got != "previous command" {
		t.Fatalf("Ctrl+E recalled %q, want previous command", got)
	}
}

func TestSearchFirstHistoryAndPromptFocusColors(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst

	pf, _, _ := newSearchFirstTestFrame(t)
	inactivePrompt := pf.BuildPrompt()
	if len(inactivePrompt) == 0 {
		t.Fatal("inactive prompt is empty")
	}
	for _, cell := range inactivePrompt {
		if cell.Char != vtui.WideCharFiller && cell.Attributes != vtui.Palette[theme.ColCommandLineInactivePrompt] {
			t.Fatal("panel-focused prompt contains an active color")
		}
	}

	pf.SetCommandLineFocus(true)
	activePrompt := pf.BuildPrompt()
	allInactive := true
	for _, cell := range activePrompt {
		if cell.Char != vtui.WideCharFiller && cell.Attributes != vtui.Palette[theme.ColCommandLineInactivePrompt] {
			allInactive = false
			break
		}
	}
	if allInactive {
		t.Fatal("command-focused prompt did not restore active colors")
	}

	pf.CmdLine.Edit.History = []string{"previous command"}
	pf.CmdLine.Edit.HistoryPos = -1
	pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_UP})
	if got := pf.CmdLine.Edit.GetText(); got != "previous command" {
		t.Fatalf("Up in command focus did not navigate history: %q", got)
	}
}

func TestSearchFirstMouseFocusAndInactiveCursor(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()

	pf, left, _ := newSearchFirstTestFrame(t)
	pf.ProcessMouse(&vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, MouseX: 2, MouseY: 23, ButtonState: vtinput.FromLeft1stButtonPressed})
	if !pf.CommandLineFocused {
		t.Fatal("click on command row did not focus command line")
	}
	pf.ProcessMouse(&vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, MouseX: 2, MouseY: 2, ButtonState: vtinput.FromLeft1stButtonPressed})
	if pf.CommandLineFocused {
		t.Fatal("click on panel did not restore panel focus")
	}

	pf.SetCommandLineFocus(true)
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	left.Show(scr)
	found := false
	for y := left.Y1; y <= left.Y2; y++ {
		for x := left.X1; x <= left.X2; x++ {
			cell := scr.GetCell(x, y)
			if cell.Char == 'a' && vtui.GetRGBBack(cell.Attributes) == vtui.GetRGBBack(vtui.Palette[theme.ColPanelInactiveCursor]) {
				found = true
			}
		}
	}
	if !found {
		t.Fatal("active panel cursor was not rendered with inactive background")
	}
}

func TestDetailedHorizontalArrowsMatchPageNavigationExceptVim(t *testing.T) {
	oldCfg := config.App
	t.Cleanup(func() { config.App = oldCfg })
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	fp := panel.NewFileSystemPanel(0, 0, 50, 20, vfs.NewOSVFS(t.TempDir()))
	t.Cleanup(func() {
		if fp.CancelLoad != nil {
			fp.CancelLoad()
		}
		fp.StopLoadingAnimation()
	})
	paneltest.WaitForLoad(t, fp)
	fp.SetViewMode(panel.ViewModeDetailed)
	fp.Entries = make([]*panel.FileEntry, 60)
	for i := range fp.Entries {
		fp.Entries[i] = &panel.FileEntry{VFSItem: vfs.VFSItem{Name: "item"}}
	}
	fp.Refresh()

	key := func(vk uint16) *vtinput.InputEvent {
		return &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vk}
	}

	config.App.NavigationMode = config.NavigationClassic
	fp.SetCursorIndex(4)
	fp.ProcessKey(key(vtinput.VK_RIGHT))
	rightPos := fp.GetCursorIndex()
	fp.SetCursorIndex(4)
	fp.ProcessKey(key(vtinput.VK_NEXT))
	if got := fp.GetCursorIndex(); rightPos != got {
		t.Fatalf("Detailed Right moved to %d, Page Down moved to %d", rightPos, got)
	}

	fp.SetCursorIndex(40)
	fp.ProcessKey(key(vtinput.VK_LEFT))
	leftPos := fp.GetCursorIndex()
	fp.SetCursorIndex(40)
	fp.ProcessKey(key(vtinput.VK_PRIOR))
	if got := fp.GetCursorIndex(); leftPos != got {
		t.Fatalf("Detailed Left moved to %d, Page Up moved to %d", leftPos, got)
	}

	config.App.NavigationMode = config.NavigationVim
	fp.SetCursorIndex(20)
	if fp.ProcessKey(key(vtinput.VK_RIGHT)) || fp.GetCursorIndex() != 20 {
		t.Fatal("Vim mode must retain the previous Detailed Right behavior")
	}
}

func TestDetailedArrowRoutingByNavigationFocus(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()

	key := func(vk uint16) *vtinput.InputEvent {
		return &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vk}
	}
	typeChar := func(r rune) *vtinput.InputEvent {
		return &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: r, VirtualKeyCode: testutil.Uint16Rune(r)}
	}

	config.App.NavigationMode = config.NavigationClassic
	pf, left, _ := newSearchFirstTestFrame(t)
	left.SetViewMode(panel.ViewModeDetailed)
	left.SetCursorIndex(0)
	pf.CmdLine.Edit.SetText("abcd")
	pressKey(pf, key(vtinput.VK_LEFT))
	pressKey(pf, typeChar('X'))
	if got := pf.CmdLine.Edit.GetText(); got != "abcXd" {
		t.Fatalf("Classic non-empty command line did not own Left: %q", got)
	}
	if left.GetCursorIndex() != 0 {
		t.Fatal("Classic command-line Left moved the panel cursor")
	}

	pf.CmdLine.Clear()
	pressKey(pf, key(vtinput.VK_RIGHT))
	if left.GetCursorIndex() == 0 {
		t.Fatal("Classic empty command line did not page the Detailed panel")
	}

	config.App.NavigationMode = config.NavigationSearchFirst
	pf.ApplyNavigationMode()
	left.SetCursorIndex(0)
	pressKey(pf, key(vtinput.VK_RIGHT))
	if left.GetCursorIndex() == 0 {
		t.Fatal("Search-first panel focus did not page the Detailed panel")
	}

	panelPos := left.GetCursorIndex()
	pf.SetCommandLineFocus(true)
	pf.CmdLine.Edit.SetText("abcd")
	pressKey(pf, key(vtinput.VK_LEFT))
	pressKey(pf, typeChar('X'))
	if got := pf.CmdLine.Edit.GetText(); got != "abcXd" {
		t.Fatalf("Search-first command focus did not own Left: %q", got)
	}
	if left.GetCursorIndex() != panelPos {
		t.Fatal("Search-first command focus moved the panel cursor")
	}
}

type searchFirstActivationRenderer struct {
	calls           int
	side            int
	invalidations   int
	activationMenus int
}

func (*searchFirstActivationRenderer) Render([]vtui.CharInfo, []vtui.CharInfo, int, int, bool) {
}

func (*searchFirstActivationRenderer) SetCursor(int, int, bool, vtui.CursorShape) {}

func (*searchFirstActivationRenderer) SetPalette(*[256]uint32) {}

func (*searchFirstActivationRenderer) SetWindowTitle(string) {}

func (*searchFirstActivationRenderer) Flush() {}

func (r *searchFirstActivationRenderer) QueuePanelActivationState(side int, _ string, _ map[string]any) {
	r.calls++
	r.side = side
}

func (r *searchFirstActivationRenderer) InvalidateSemanticSceneUpdate() {
	r.invalidations++
}

func (r *searchFirstActivationRenderer) AllowSemanticMenuAfterPanelActivation() {
	r.activationMenus++
}

func TestSearchFirstPanelTabQueuesDirectActivation(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst
	config.App.CommandLineAutoComplete = false

	pf, _, _ := newSearchFirstTestFrame(t)
	pf.SetCommandLineFocus(false)
	renderer := &searchFirstActivationRenderer{side: -1}
	vtui.FrameManager.Push(pf)
	vtui.FrameManager.Screen().Renderer = renderer

	if !pf.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_TAB,
	}) {
		t.Fatal("panel-focused search Tab was not handled")
	}
	if renderer.calls != 1 || renderer.side != 1 {
		t.Fatalf("search-mode Tab direct activation = calls %d, side %d; want 1/1",
			renderer.calls, renderer.side)
	}
	if pf.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: false, VirtualKeyCode: vtinput.VK_TAB,
	}) {
		t.Fatal("Tab key-up was handled as another panel activation")
	}
	if pf.ActiveIdx != 1 || renderer.calls != 1 {
		t.Fatalf("Tab key-up changed activation = side %d, calls %d; want 1/1",
			pf.ActiveIdx, renderer.calls)
	}
}

func TestSearchFirstSemanticPanelActivationRestoresPanelFocus(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst

	pf, left, right := newSearchFirstTestFrame(t)
	pf.SetCommandLineFocus(true)
	pf.HandleSemanticAction(map[string]any{"action": "panel.activate", "side": 1})

	if pf.ActiveIdx != 1 || pf.CommandLineFocused || pf.CmdLine.IsFocused() {
		t.Fatalf("semantic activation focus = side %d, command %v/%v; want 1/false/false",
			pf.ActiveIdx, pf.CommandLineFocused, pf.CmdLine.IsFocused())
	}
	if left.IsFocused() || !right.IsFocused() {
		t.Fatalf("semantic activation panel focus = left %v, right %v; want false/true",
			left.IsFocused(), right.IsFocused())
	}
}

func TestSearchFirstSemanticPanelActivationNoopDoesNotRedraw(t *testing.T) {
	oldCfg := config.App
	defer func() { config.App = oldCfg }()
	config.App.NavigationMode = config.NavigationSearchFirst

	pf, left, right := newSearchFirstTestFrame(t)
	for {
		select {
		case <-vtui.FrameManager.RedrawChan:
		default:
			goto drained
		}
	}

drained:
	pf.HandleSemanticAction(map[string]any{"action": "panel.activate", "side": 0})
	select {
	case <-vtui.FrameManager.RedrawChan:
		t.Fatal("same-side semantic activation manufactured a redraw")
	default:
	}
	if pf.ActiveIdx != 0 || pf.CommandLineFocused || !left.IsFocused() || right.IsFocused() {
		t.Fatalf("same-side activation changed focus: side=%d command=%v left=%v right=%v",
			pf.ActiveIdx, pf.CommandLineFocused, left.IsFocused(), right.IsFocused())
	}
}

func TestPanelPathBarShortcutAndSemanticState(t *testing.T) {
	original := config.App
	t.Cleanup(func() { config.App = original })
	a, ok := GetAction("Panel.TogglePathBar")
	if !ok || len(a.DefaultKeys) != 1 || a.DefaultKeys[0] != "CtrlShiftB" {
		t.Fatalf("missing path bar shortcut: %#v", a)
	}
	pf, _, _ := newSearchFirstTestFrame(t)
	for _, hidden := range []bool{false, true, false} {
		config.App.HidePanelPathBar = hidden
		full := pf.SemanticNode(nil)
		if full["hidePanelPathBar"] != hidden {
			t.Fatalf("path bar state lost (hidden=%v)", hidden)
		}
		if a.Checked() == hidden {
			t.Fatal("menu check state is inverted")
		}
	}
}
