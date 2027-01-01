package panel

import (
	"context"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/vtui"
)

func TestShellMenuItemsRetainStatesAndDispatchSubmenus(t *testing.T) {
	var selected uint32
	items := shellMenuItems([]filemenu.Entry{
		{Separator: true},
		{ID: "1", Label: "Disabled", Disabled: true},
		{Label: "Extensions", Children: []filemenu.Entry{{ID: "23", Label: "Action"}}},
		{Separator: true},
	}, func(id uint32) { selected = id })
	if len(items) != 2 || !items[0].Disabled || len(items[1].SubItems) != 1 {
		t.Fatalf("items: %+v", items)
	}
	items[1].SubItems[0].OnClick()
	if selected != 23 {
		t.Fatal("submenu command was not dispatched")
	}
}

func TestFileContextMenuIconsFollowCommands(t *testing.T) {
	const icon = "shell-rgba:AgH6OCr_AACAgA"
	items := composedMenuItems([]filemenu.Entry{
		{ID: "3", Key: "windows:verb:copy", Label: "Renamed", Icon: icon},
		{ID: "4", Key: "windows:verb:delete", Label: "Localized", Disabled: true},
		{Label: "Extensions", Children: []filemenu.Entry{{ID: "5", Icon: icon, Label: "Child"}}},
		{Separator: true}, {ID: "copy", Key: "f4:copy", Label: "Copy"},
	}, func(filemenu.Entry) {})
	if items[0].Icon != icon || items[1].Icon != "trash-2" || items[2].SubItems[0].Icon != icon ||
		items[3].Icon != "" || items[4].Icon != "copy" {
		t.Fatalf("icons were lost, tinted or assigned by caption: %+v", items)
	}
}

func TestShellMenuDisabledEntriesUseLivePalette(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(50, 20)
	vtui.FrameManager.Init(scr)
	old := append([]uint64(nil), vtui.Palette...)
	t.Cleanup(func() { copy(vtui.Palette, old) })
	menu := vtui.NewVMenu("Shell")
	menu.SetPosition(2, 2, 32, 8)
	for _, item := range shellMenuItems([]filemenu.Entry{{ID: "1", Label: "Open"}, {ID: "2", Label: "Disabled", Disabled: true}}, func(uint32) {}) {
		menu.AddItem(item)
	}
	for _, attr := range []uint64{0x27, 0x4e} {
		vtui.Palette[vtui.ColMenuText] = attr
		menu.Show(scr)
		if got := scr.GetCell(5, 4).Attributes; got != vtui.DimColor(attr) {
			t.Fatalf("disabled color %x, want %x", got, vtui.DimColor(attr))
		}
	}
}

func TestFileContextMenuF4SettingReadsShellAndCleansUp(t *testing.T) {
	if filemenu.Platform != "windows" {
		t.Skip("Windows shell path")
	}
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf, _ := menuTestPanels(t)
	oldUI, oldRun, oldMenu, oldOwner := config.App.FileContextMenuUI, FileMenuRunner, activeFileMenu, activeFileMenuOwner
	t.Cleanup(func() {
		config.App.FileContextMenuUI = oldUI
		FileMenuRunner = oldRun
		activeFileMenu = oldMenu
		activeFileMenuOwner = oldOwner
	})
	config.App.FileContextMenuUI = "f4"
	closed := make(chan uint64, 1)
	FileMenuRunner = func(_ context.Context, r filemenu.Request) filemenu.Result {
		switch r.Operation {
		case "shell-entries":
			return filemenu.Result{Outcome: filemenu.Selected, MenuID: 17, Entries: []filemenu.Entry{{ID: "4", Label: "Shell action"}}}
		case "shell-close":
			closed <- r.MenuID
			return filemenu.Result{Outcome: filemenu.Cancelled}
		default:
			return filemenu.Result{Outcome: filemenu.Failed, Error: "unexpected native popup"}
		}
	}
	ShowFileContextMenuAt(pf, 5, 6, filemenu.Point{X: 100, Y: 150, Valid: true})
	runInfoPanelUITasksUntil(t, func() bool { return !activeFileMenu.pending })
	if len(activeFileMenu.Items) != 1 || activeFileMenu.Items[0].Text != "Shell action" {
		t.Fatal("shell entries were not displayed")
	}
	activeFileMenu.Close()
	select {
	case id := <-closed:
		if id != 17 {
			t.Fatal("closed wrong shell session")
		}
	case <-time.After(2 * time.Second):
		t.Fatal("timed out waiting for shell menu cleanup")
	}
}
