package app

import (
	"context"
	runewidth "github.com/mattn/go-runewidth"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/internal/vtvibe"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestAIChatPanel_Resize(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	fp := panel.NewFileSystemPanel(0, 0, 80, 24, vfs.NewNullVFS(0))
	paneltest.WaitForLoad(t, fp)
	cp := NewAIChatPanel(fp)
	cp.SetPosition(0, 0, 79, 23)

	if cp.Input.Y1 != 19 {
		t.Errorf("Expected input Y1 to be 19, got %d", cp.Input.Y1)
	}
	if cp.Input.Y2 != 22 {
		t.Errorf("Expected input Y2 to be 22, got %d", cp.Input.Y2)
	}
	if cp.Kind() != "ai_chat" {
		t.Errorf("Expected Kind 'ai_chat', got '%s'", cp.Kind())
	}
}

func TestAIChatPanel_CellCutChat(t *testing.T) {
	if cut := cellCutChat("hello", 10); cut != 5 {
		t.Errorf("cellCutChat expected 5, got %d", cut)
	}
	if cut := cellCutChat("hello", 2); cut != 2 {
		t.Errorf("cellCutChat expected 2, got %d", cut)
	}
}
func TestFormatAttachedFilesLabel(t *testing.T) {
	files := []string{"app.go", "file_panel.go", "file_panel_test.go", "vtvibe.go"}

	labelShort := formatAttachedFilesLabel(files, 80)
	if !strings.Contains(labelShort, "app.go, file_panel.go") || strings.Contains(labelShort, "...") {
		t.Errorf("expected full label, got %q", labelShort)
	}

	labelTruncated := formatAttachedFilesLabel(files, 25)
	if !strings.Contains(labelTruncated, "...") {
		t.Errorf("expected truncated label with '...', got %q", labelTruncated)
	}
	if runewidth.StringWidth(labelTruncated) > 25 {
		t.Errorf("label width %d exceeds maxW 25: %q", runewidth.StringWidth(labelTruncated), labelTruncated)
	}
}

func TestAIChatPanel_AttachedFilesBarFocusAndNavigation(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	session := vtvibe.NewSession()
	fp := panel.NewFileSystemPanel(0, 0, 80, 24, &aiVFSWrapper{AIVFS: vtvibe.NewVFS(session)})
	paneltest.WaitForLoad(t, fp)
	cp := NewAIChatPanel(fp)
	cp.SetFocus(true)

	// Add file to ctx
	vfsInst := vtvibe.NewVFS(session)
	w, err := vfsInst.Create(context.Background(), "/ctx/main.go")
	if err == nil {
		_, _ = w.Write([]byte("package main"))
		_ = w.Close()
	}

	// Press Up arrow from input row 0 -> should focus Attached Files Bar
	upEvent := &vtinput.InputEvent{
		Type:           vtinput.KeyEventType,
		KeyDown:        true,
		VirtualKeyCode: vtinput.VK_UP,
	}

	if !cp.ProcessKey(upEvent) {
		t.Fatal("Up arrow from input box should be handled")
	}
	if !cp.StatusBarFocused() {
		t.Fatal("expected the Attached Files Bar to have focus")
	}

	// Press Down arrow -> should return focus to input box
	downEvent := &vtinput.InputEvent{
		Type:           vtinput.KeyEventType,
		KeyDown:        true,
		VirtualKeyCode: vtinput.VK_DOWN,
	}
	if !cp.ProcessKey(downEvent) {
		t.Fatal("Down arrow from Attached Files Bar should be handled")
	}
	if cp.StatusBarFocused() || cp.LinkFocused() {
		t.Fatal("expected focus back on the input box")
	}
}
func TestAIChatPanel_TabPassesThroughForPanelSwitching(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	fp := panel.NewFileSystemPanel(0, 0, 80, 24, vfs.NewNullVFS(0))
	paneltest.WaitForLoad(t, fp)
	cp := NewAIChatPanel(fp)
	cp.SetFocus(true)

	// Tab key in ProcessKey must return false so panel.PanelsFrame can switch active panel
	tabEvent := &vtinput.InputEvent{
		Type:           vtinput.KeyEventType,
		KeyDown:        true,
		VirtualKeyCode: vtinput.VK_TAB,
	}

	if cp.ProcessKey(tabEvent) {
		t.Error("AIChatPanel should NOT consume Tab key, so panel switching works")
	}
}
func TestAIChatPanel_RCtrlC_CopiesLastResponse(t *testing.T) {
	session := vtvibe.NewSession()
	fp := panel.NewFileSystemPanel(0, 0, 80, 24, &aiVFSWrapper{AIVFS: vtvibe.NewVFS(session)})
	paneltest.WaitForLoad(t, fp)
	cp := NewAIChatPanel(fp)
	cp.SetFocus(true)

	rCtrlCEvent := &vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		VirtualKeyCode:  vtinput.VK_C,
		ControlKeyState: vtinput.RightCtrlPressed,
	}

	// Should be handled and return true
	if !cp.ProcessKey(rCtrlCEvent) {
		t.Error("AIChatPanel should consume RCtrl+C")
	}
}

func TestAIChatPanel_ContextFilesRenderingAndLinkNavigation(t *testing.T) {
	session := vtvibe.NewSession()
	_ = session.Ask // compile check

	fp := panel.NewFileSystemPanel(0, 0, 80, 24, &aiVFSWrapper{AIVFS: vtvibe.NewVFS(session)})
	paneltest.WaitForLoad(t, fp)
	cp := NewAIChatPanel(fp)
	cp.SetFocus(true)

	// Add file to ctx
	vfsInst := vtvibe.NewVFS(session)
	w, err := vfsInst.Create(context.Background(), "/ctx/app.go")
	if err == nil {
		_, _ = w.Write([]byte("package main"))
		_ = w.Close()
	}

	files := session.ContextFiles()
	if len(files) != 1 || files[0] != "app.go" {
		t.Fatalf("expected ['app.go'], got %v", files)
	}

	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	cp.Show(scr)

	// Check that app.go is rendered on screen
	foundAttached := false
	for y := 0; y < 25; y++ {
		str := testutil.ScreenRow(scr, y, 0, 79)
		if strings.Contains(str, "app.go") {
			foundAttached = true
			break
		}
	}
	if !foundAttached {
		t.Error("Attached file app.go not rendered in AIChatPanel")
	}
}
func TestAIChatPanel_BarKindExcludesApSpec(t *testing.T) {
	session := vtvibe.NewSession()
	fp := panel.NewFileSystemPanel(0, 0, 80, 24, &aiVFSWrapper{AIVFS: vtvibe.NewVFS(session)})
	paneltest.WaitForLoad(t, fp)
	cp := NewAIChatPanel(fp)

	// Case 1: No files
	if k := cp.barKind(); k != aiBarNone {
		t.Errorf("Expected aiBarNone, got %v", k)
	}

	vfsInst := vtvibe.NewVFS(session)

	// Case 2: Only ap.md in ctx
	w, err := vfsInst.Create(context.Background(), "/ctx/ap.md")
	if err == nil {
		_, _ = w.Write([]byte("AP specification content"))
		_ = w.Close()
	}
	if k := cp.barKind(); k != aiBarNone {
		t.Errorf("Expected aiBarNone when only ap.md is attached, got %v", k)
	}

	// Case 3: ap.md + user file in ctx
	w2, err2 := vfsInst.Create(context.Background(), "/ctx/main.go")
	if err2 == nil {
		_, _ = w2.Write([]byte("package main"))
		_ = w2.Close()
	}
	if k := cp.barKind(); k != aiBarFiles {
		t.Errorf("Expected aiBarFiles when a user file is attached, got %v", k)
	}
}

// The focused AI chat takes its keys ahead of the hotkey table
// (panel.PanelsFrame.VetoActionKey): Right Ctrl+C would copy files, F3 on
// the patch bar would view the file under the file panel's cursor.
func TestAIChatOwnsItsKeys(t *testing.T) {
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := paneltest.SetupMockPanelsFrame(t)
	defer pf.Close()
	chat := NewAIChatPanel(pf.GetActivePanel())
	key := func(vk uint16, char rune, mods vtinput.ControlKeyState) *vtinput.InputEvent {
		return &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vk, Char: char, ControlKeyState: mods}
	}
	for _, tc := range []struct {
		name string
		e    *vtinput.InputEvent
		want bool
	}{
		{"Right Ctrl+C", key(vtinput.VK_C, 0, vtinput.RightCtrlPressed), true},
		{"Left Ctrl+C", key(vtinput.VK_C, 0, vtinput.LeftCtrlPressed), false},
		{"Ctrl+Z", key(vtinput.VK_Z, 0, vtinput.LeftCtrlPressed), true},
		{"F3 off the patch bar", key(vtinput.VK_F3, 0, 0), false},
		{"a letter", key('A', 'a', 0), true},
		{"Enter", key(vtinput.VK_RETURN, '\r', 0), true},
		{"F5", key(vtinput.VK_F5, 0, 0), false},
	} {
		if got := chat.OwnsKey(tc.e); got != tc.want {
			t.Errorf("%s: owned %v, want %v", tc.name, got, tc.want)
		}
	}
}
