package app

import (
	"testing"

	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestMacQuickViewUsesPhysicalControlAndMenuShortcut(t *testing.T) {
	oldBackend, oldDetails, oldKeys := vtui.ActiveBackend(), vtui.BackendDetails(), keymap.GlobalHotkeysMgr
	t.Cleanup(func() {
		vtui.SetActiveBackend(oldBackend, oldDetails...)
		keymap.GlobalHotkeysMgr = oldKeys
	})
	vtui.SetActiveBackend("qt")
	t.Cleanup(paneltest.SwapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	keys := keymap.NewHotkeyManager("")
	keymap.GlobalHotkeysMgr = keys
	if got := keys.GetAction("Shell", "CtrlQ"); got != "" {
		t.Fatalf("Command+Q must remain available for Quit, got %q", got)
	}
	if got := keys.GetAction("Shell", "RCtrlQ"); got != "Panel.QuickView" {
		t.Fatalf("Control+Q = %q", got)
	}
	pf := paneltest.SetupMockPanelsFrame(t)
	defer pf.Close()
	pf.ResizeConsole(80, 25)
	menuShortcut := func() string {
		for _, category := range BuildMenuBarItems("Shell") {
			for _, item := range category.SubItems {
				if item.UserData == history.MenuHistoryItemKey("Panel.QuickView") {
					return item.Shortcut
				}
			}
		}
		return ""
	}
	if got := menuShortcut(); got != "Ctrl+Q" {
		t.Fatalf("Quick View menu shortcut = %q", got)
	}
	send := func(vk uint16, mods vtinput.ControlKeyState) {
		pressKey(pf, &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true,
			VirtualKeyCode: vk, ControlKeyState: mods})
	}
	send(vtinput.VK_Q, vtinput.RightCtrlPressed)
	if pf.AltPanels[0] == nil {
		t.Fatal("Control+Q did not open Quick View")
	}
	send(vtinput.VK_TAB, 0)
	send(vtinput.VK_Q, vtinput.RightCtrlPressed)
	if pf.AltPanels[0] != nil || pf.AltPanels[1] != nil {
		t.Fatal("Control+Q did not close focused Quick View")
	}
	keys.Bind("Shell", "RCtrlQ", "None")
	if got := menuShortcut(); got != "" {
		t.Fatalf("menu still advertises unbound shortcut %q", got)
	}
}
