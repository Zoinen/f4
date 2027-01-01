package filemenu

import (
	"encoding/base64"
	"strings"
	"syscall"
	"testing"
	"unsafe"

	"github.com/zzl/go-win32api/v2/win32"
)

func TestShellMenuCopiesReadyBitmapsWithEntries(t *testing.T) {
	// An extension owns the bitmap and can share it across multiple items.
	var bits unsafe.Pointer
	info := win32.BITMAPINFO{BmiHeader: win32.BITMAPINFOHEADER{
		BiSize: uint32(unsafe.Sizeof(win32.BITMAPINFOHEADER{})), BiWidth: 2, BiHeight: -1,
		BiPlanes: 1, BiBitCount: 32, BiCompression: win32.BI_RGB,
	}}
	bitmap, err := win32.CreateDIBSection(0, &info, win32.DIB_RGB_COLORS, unsafe.Pointer(&bits), 0, 0)
	if bitmap == 0 || bits == nil {
		t.Fatal(err)
	}
	defer win32.DeleteObject(win32.HGDIOBJ(bitmap))
	copy(unsafe.Slice((*byte)(bits), 8), []byte{0x2a, 0x38, 0xfa, 0xff, 0x80, 0, 0, 0x80})
	popup, _ := win32.CreatePopupMenu()
	defer win32.DestroyMenu(popup)
	sub, _ := win32.CreatePopupMenu()
	label, _ := syscall.UTF16PtrFromString("Test")
	win32.AppendMenuW(popup, win32.MF_POPUP, uintptr(sub), label)
	win32.AppendMenuW(sub, win32.MF_STRING, 2, label)
	win32.AppendMenuW(sub, win32.MF_STRING, 3, label)
	set := func(menu win32.HMENU, index uint32, item win32.MENUITEMINFOW) {
		item.CbSize = uint32(unsafe.Sizeof(item))
		if ok, err := win32.SetMenuItemInfoW(menu, index, 1, &item); ok == 0 {
			t.Fatal(err)
		}
	}
	set(popup, 0, win32.MENUITEMINFOW{FMask: win32.MIIM_BITMAP, HbmpItem: bitmap})
	set(sub, 0, win32.MENUITEMINFOW{FMask: win32.MIIM_CHECKMARKS, HbmpUnchecked: bitmap})
	set(sub, 1, win32.MENUITEMINFOW{FMask: win32.MIIM_BITMAP, HbmpItem: win32.HBMMENU_CALLBACK})
	entries, commands, readErr := readShellEntries(&shellMenu{popup: popup})
	if readErr != nil || len(entries) != 1 || len(entries[0].Children) != 2 || !commands[2] || !commands[3] {
		t.Fatalf("reading icons changed menu structure or commands: %v %v", readErr, entries)
	}
	want := "shell-rgba:" + base64.RawURLEncoding.EncodeToString([]byte{2, 1, 0xfa, 0x38, 0x2a, 0xff, 0, 0, 0x80, 0x80})
	if entries[0].Icon != want || entries[0].Children[0].Icon != want || strings.HasPrefix(entries[0].Children[1].Icon, "shell-rgba:") {
		t.Fatalf("wrong or missing icon on first reply: %+v", entries)
	}
	// Reusing an HBITMAP avoids a second GDI read, but each occurrence
	// still counts against the encoded size of the reply.
	icons := menuBitmaps{remaining: 2*len(want) - 1, copied: make(map[win32.HBITMAP]string)}
	checked := win32.MENUITEMINFOW{FState: win32.MFS_CHECKED, HbmpChecked: bitmap}
	if icons.read(checked) != want || icons.read(checked) != "" || icons.remaining != len(want)-1 {
		t.Fatal("repeated checkmark bitmap exceeded the per-menu budget")
	}
	if got := copyMenuBitmap(bitmap, len(want)-1); got != "" {
		t.Fatal("copied an image that cannot fit in the reply")
	}
	var bm win32.BITMAP
	if win32.GetObjectW(win32.HGDIOBJ(bitmap), int32(unsafe.Sizeof(bm)), unsafe.Pointer(&bm)) == 0 {
		t.Fatal("helper disposed a borrowed bitmap")
	}
}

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
