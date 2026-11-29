package panel

import (
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/dialog"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/f4/internal/sysinfo"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// The Tools and Links captions of the drive menu are written into the rules
// that divide the sections, not on rows of their own: the menu is two rows
// shorter and the captions cannot be selected (f4#1148).
func TestDriveMenuCaptionsLiveInTheSeparators(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(80, 25)
	defer sysinfo.SnapshotDrives()()
	sysinfo.SetDrives([]sysinfo.DriveEntry{
		{Name: "Alpha", Factory: func() vfs.VFS { return nil }},
		{Name: "Beta", Factory: func() vfs.VFS { return nil }},
	})
	oldPlatformDrives, oldKind, oldFS := driveMenuPlatformDrives, driveMenuRowKind, driveMenuRowFS
	t.Cleanup(func() {
		driveMenuPlatformDrives, driveMenuRowKind, driveMenuRowFS = oldPlatformDrives, oldKind, oldFS
	})
	driveMenuPlatformDrives = func() []sysinfo.DriveEntry {
		return []sysinfo.DriveEntry{
			{Name: "C:"},
			{Name: "Windows Registry"},
		}
	}
	driveMenuRowKind = func(_, _ string) driveMenuKind { return driveMenuKindFixed }
	driveMenuRowFS = func(string) (sysinfo.FSInfo, bool) {
		return sysinfo.FSInfo{Label: "System", Type: "NTFS", Total: 100, Free: 50}, true
	}

	pf.ShowDriveMenu(0)
	menu, ok := driveMenuFromFrame(vtui.FrameManager.GetTopFrame())
	if !ok {
		t.Fatal("no drive menu on top")
	}

	captions := map[string]int{}
	for i, item := range menu.Items {
		if item.Separator && item.Text != "" {
			captions[item.Text] = i
			if menu.IsSelectable != nil && menu.IsSelectable(i) {
				t.Errorf("the %q rule can be selected", item.Text)
			}
			continue
		}
		if text := strings.ReplaceAll(item.Text, "&", ""); text == i18n.Msg("Drive.Tools") || text == i18n.Msg("Drive.Links") {
			t.Errorf("caption %q still takes a row of its own at %d", text, i)
		}
	}
	tools, ok := captions[i18n.Msg("Drive.Tools")]
	if !ok {
		t.Fatalf("no Tools caption in the rules: %v", captions)
	}
	// The built-in tools come first (Other panel, Temporary panel, and the
	// registry on Windows), then the plugin tools (f4#1148).
	builtin := map[string]bool{
		strings.TrimSpace(strings.ReplaceAll(i18n.Msg("Panel.Other"), "&", "")):     true,
		strings.TrimSpace(strings.ReplaceAll(i18n.Msg("TempPanel.Drive"), "&", "")): true,
		"Windows Registry":      true,
		"Physical Disks (/dev)": true, // a tool since f4#1148
		"Physical Disks":        true,
	}
	// A tool row is just its name; platform-drive columns must not follow the
	// Windows Registry entry after it is moved to the Tools section.
	rowName := func(text string) string {
		name, _, _ := strings.Cut(strings.ReplaceAll(text, "&", ""), "│")
		return strings.TrimSpace(name)
	}
	first := tools + 1
	for first < len(menu.Items) && builtin[rowName(menu.Items[first].Text)] {
		first++
	}
	if first == tools+1 {
		t.Fatalf("the built-in tools are not first under the Tools rule: %q", menu.Items[tools+1].Text)
	}
	for _, item := range menu.Items {
		if rowName(item.Text) == "Windows Registry" && strings.Contains(item.Text, "│") {
			t.Fatalf("Windows Registry tool row includes drive-column separators: %q", item.Text)
		}
	}
	if next := rowName(menu.Items[first].Text); next != "Alpha" {
		t.Fatalf("the row after the built-in tools is %q, want the first plugin tool", next)
	}
	for _, item := range menu.Items {
		clean := strings.ReplaceAll(item.Text, "&", "")
		if clean == "Alpha" || clean == "Beta" {
			if strings.Contains(item.Text, "&") {
				t.Errorf("tool row %q unexpectedly has an automatic hotkey: %q", clean, item.Text)
			}
		}
	}
	if _, ok := captions[i18n.Msg("Drive.Links")]; !ok {
		t.Fatalf("no Links caption in the rules: %v", captions)
	}
}

// f4#1148 (mitek1977-coder): the bookmark slots get their caption in the rule
// above them, like Tools and Links; the slot digit is one space from the path,
// as on the Tools and Links rows; and the bottom line lists Shift+Up/Down
// rather than the second key for Ins.
func TestDriveMenuBookmarksCaptionAndSpacing(t *testing.T) {
	cfg := t.TempDir()
	oldUserConfigDir := config.UserConfigDir
	config.UserConfigDir = func() (string, error) { return cfg, nil }
	t.Cleanup(func() { config.UserConfigDir = oldUserConfigDir })
	if err := os.MkdirAll(filepath.Join(cfg, "f4", "settings"), 0o700); err != nil {
		t.Fatal(err)
	}
	place := t.TempDir()
	if err := os.WriteFile(BookmarksFilePath(),
		[]byte("[3]\nPath="+place+"\nPlugin=\nPluginData=\nPluginFile=\n"), 0o600); err != nil {
		t.Fatal(err)
	}

	oldDrives := driveMenuPlatformDrives
	t.Cleanup(func() { driveMenuPlatformDrives = oldDrives })
	driveMenuPlatformDrives = func() []sysinfo.DriveEntry {
		return []sysinfo.DriveEntry{{Name: "/ Root"}, {Name: "~ Home", UnmountDevice: "test-device"}}
	}

	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(80, 25)
	pf.ShowDriveMenu(0)
	top := vtui.FrameManager.GetTopFrame()
	menu, ok := driveMenuFromFrame(top)
	if !ok {
		t.Fatal("no drive menu on top")
	}

	caption := strings.TrimSpace(i18n.Msg("Bookmarks.Title"))
	row := -1
	for i, item := range menu.Items {
		if strings.HasPrefix(item.Text, "&3") {
			row = i
		}
	}
	if row < 1 {
		t.Fatalf("no row for bookmark slot 3")
	}
	if rule := menu.Items[row-1]; !rule.Separator || rule.Text != caption {
		t.Errorf("the rule above the bookmarks is %+v, want a separator captioned %q", rule, caption)
	}
	// The path is cut to the box (f4#1148), so compare with it cut the same way.
	boxWidth := menu.X2 - menu.X1 + 1
	if want := "&3 " + dialog.EscapeAmpersand(dialog.TruncPathLeft(place, boxWidth-driveMenuBoxChrome-2)); menu.Items[row].Text != want {
		t.Errorf("bookmark row %q, want %q", menu.Items[row].Text, want)
	}

	frame, ok := top.(*DriveMenuFrame)
	if !ok {
		t.Fatalf("top frame is %T", top)
	}
	provider, ok := top.(interface{ SemanticMenuControl() (*vtui.VMenu, string) })
	if !ok {
		t.Fatal("drive menu does not expose its menu to Qt")
	}
	if control, hint := provider.SemanticMenuControl(); control != menu || hint != "" {
		t.Fatalf("Qt drive menu control %p, hint %q", control, hint)
	}

	menu.SetSelectPos(row)
	labels := map[string]string{}
	for _, a := range frame.PopupKeys() {
		if !a.Disabled {
			labels[a.Key] = a.Label
		}
	}
	if labels["F4"] == "" || labels["Del"] == "" || labels["F9"] == "" || labels["F8"] != "" {
		t.Fatalf("bookmark row shortcuts: %v", labels)
	}
	// Changing the selected entity must never change the command layout.
	signature := func() []string {
		commands, _ := popupkeys.ResolveBar(frame)
		var bar popupkeys.Bar
		bar.Update(frame, commands)
		scene := map[string]any{}
		bar.DecorateScene(scene)
		var layout []string
		delCount := 0
		for _, item := range scene["keyBar"].(map[string]any)["items"].([]map[string]any) {
			key := item["key"].(string)
			switch key {
			case "Enter", "VK_BF", "VK_C0", "/", "~":
				t.Fatalf("unexpected drive menu shortcut %s", key)
			case "Del":
				delCount++
				msg, icon := "Menu.Files.Delete", "trash-2"
				if menu.SelectPos == 1 {
					msg, icon = "Drive.Unmount", "log-out"
				}
				label, _, _ := vtui.ParseAmpersandString(i18n.Msg(msg))
				if item["label"] != label || item["icon"] != icon {
					t.Fatalf("row %d Del = %v, want %s", menu.SelectPos, item, label)
				}
				if menu.SelectPos == 0 || menu.SelectPos == 1 || menu.SelectPos == row {
					if disabled := item["disabled"] == true; disabled != (menu.SelectPos == 0) || (item["vk"] == nil) != disabled {
						t.Fatalf("row %d Del availability: %v", menu.SelectPos, item)
					}
				}
				layout = append(layout, key)
				continue
			case "Up", "Down", "Left", "Right", "PgUp", "PgDn", "Home", "End":
				t.Fatalf("ordinary navigation in disk menu: %s", key)
			}
			layout = append(layout, key+" "+item["label"].(string))
		}
		if delCount != 1 {
			t.Fatalf("got %d Del buttons", delCount)
		}
		return layout
	}
	layout := signature()
	assign := popupkeys.Msg("F4", "Plugins.AssignKey", "keyboard")
	seenEnabled, seenDisabled := false, false
	for i, item := range menu.Items {
		if item.Separator {
			continue
		}
		menu.SetSelectPos(i)
		for _, a := range frame.PopupKeys() {
			if a.Key == assign.Key && a.Label == assign.Label {
				seenDisabled = seenDisabled || a.Disabled
				seenEnabled = seenEnabled || !a.Disabled
			}
		}
		if got := signature(); !slices.Equal(got, layout) {
			t.Fatalf("disk menu row %d changed layout: %v vs %v", i, got, layout)
		}
	}
	if !seenDisabled || !seenEnabled {
		t.Fatalf("Assign Key availability across disk menu selections: enabled=%v disabled=%v", seenEnabled, seenDisabled)
	}

}

func TestDriveMenuShortcutIndexUsesFinalRowOrder(t *testing.T) {
	items := []vtui.MenuItem{{Text: "~"}, {Text: "/"}, {Text: "tools", Separator: true}, {Text: "first tool"}, {Text: "bookmarks", Separator: true}, {Text: "/second path"}, {Text: "second tool"}, {Text: "last bookmark"}}
	rows := indexDriveMenuShortcuts(items, map[int]int{5: 3, 7: 9}, map[int]string{3: "a", 6: "b"})
	if rows.home != 0 || rows.root != 1 || len(rows.rank) != 4 || rows.rank[3] != 0 || rows.rank[5] != 0 || rows.rank[6] != 1 || rows.rank[7] != 1 {
		t.Fatalf("unexpected drive shortcut rows: %+v", rows)
	}
	empty := indexDriveMenuShortcuts(nil, nil, nil)
	if empty.home != -1 || empty.root != -1 {
		t.Fatal("empty menu exposes path shortcuts")
	}
}
