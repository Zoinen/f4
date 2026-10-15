package filemenu

import (
	"syscall"
	"testing"

	"github.com/zzl/go-win32api/v2/win32"
)

func TestShellEntriesReadSubmenusAndStates(t *testing.T) {
	popup, _ := win32.CreatePopupMenu()
	defer win32.DestroyMenu(popup)
	sub, _ := win32.CreatePopupMenu()
	appendItem := func(menu win32.HMENU, flags win32.MENU_ITEM_FLAGS, id uintptr, label string) {
		t.Helper()
		text, _ := syscall.UTF16PtrFromString(label)
		if ok, _ := win32.AppendMenuW(menu, flags, id, text); ok == 0 {
			t.Fatal("AppendMenu failed")
		}
	}
	appendItem(popup, win32.MF_STRING, 1, "&Open\tEnter")
	appendItem(popup, win32.MF_SEPARATOR, 0, "")
	appendItem(sub, win32.MF_STRING|win32.MF_CHECKED, 2, "Unicode α & Ω")
	appendItem(sub, win32.MF_STRING|win32.MF_GRAYED, 3, "Disabled")
	appendItem(popup, win32.MF_POPUP, uintptr(sub), "Extensions")
	entries, commands, err := readShellEntries(&shellMenu{popup: popup})
	if err != nil {
		t.Fatal(err)
	}
	if len(entries) != 3 || entries[0].Label != "&Open" || !entries[1].Separator || len(entries[2].Children) != 2 {
		t.Fatalf("incorrect shell entries: %+v", entries)
	}
	children := entries[2].Children
	if children[0].Label != "[x] Unicode α & Ω" || !children[1].Disabled || !commands[1] || !commands[2] || commands[3] {
		t.Fatalf("incorrect states/commands: %+v / %+v", children, commands)
	}
}

func TestShellMenuRejectsStaleOrUnknownCommand(t *testing.T) {
	s := &shellSession{textMenuID: 2, textMenu: &shellMenu{}, textCommands: map[uint32]bool{1: true}}
	for _, r := range []Request{
		{Operation: "shell-invoke", MenuID: 1, Command: 1},
		{Operation: "shell-invoke", MenuID: 2, Command: 9},
	} {
		if got := s.run(r); got.Outcome != Failed {
			t.Fatalf("invoked stale/unknown command: %+v", got)
		}
	}
	s.run(Request{Operation: "shell-close", MenuID: 1})
	if s.textMenu == nil {
		t.Fatal("stale cleanup closed current menu")
	}
	s.run(Request{Operation: "shell-close", MenuID: 2})
	if s.textMenu != nil {
		t.Fatal("menu was not released")
	}
}
