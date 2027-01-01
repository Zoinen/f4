//go:build !lite

package netfox_test

import (
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/plugins/netfox"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestPanelBackForwardDistinguishesProfilesWithSamePublicPath(t *testing.T) {
	netfox.InstallPhotoShareForTest(t)
	store := netfox.NewNetFoxVFS(filepath.Join(vfs.CustomConfigDir, "NetFox.json"))
	if err := store.SaveConfig("Second", netfox.NetFoxConfig{
		Type: "smb", Host: "192.168.1.2", User: "photographer", Pass: "fixture-password",
	}); err != nil {
		t.Fatal(err)
	}
	hp := history.NewProviderAtPath(filepath.Join(t.TempDir(), "history.json"))
	previous := vtui.GlobalHistoryProvider
	vtui.GlobalHistoryProvider = hp
	t.Cleanup(func() { _ = hp.Close(); vtui.GlobalHistoryProvider = previous })
	frame := paneltest.SetupMockPanelsFrame(t)
	defer frame.Close()
	fp := frame.GetActivePanel()
	check := func(profile string) {
		t.Helper()
		paneltest.WaitForLoad(t, fp)
		if got := fp.PersistentPath(); got != "smb://192.168.1.2/P$" {
			t.Fatalf("public path = %q", got)
		}
		want := "net://" + profile + "/P$"
		if fp.RestorePath() != want || frame.BookmarkForPanel(fp).Path != want {
			t.Fatalf("restored %q, bookmark %q, want %q", fp.RestorePath(), frame.BookmarkForPanel(fp).Path, want)
		}
	}
	for _, profile := range []string{"Photos", "Second", "Photos"} {
		if !frame.NavigateToPath(fp, "net://"+profile+"/P$") {
			t.Fatal("profile navigation refused")
		}
		check(profile)
	}
	// The MRU has two unique locations, while the panel has three visits.
	for i, direction := range []int{-1, -1, 1, 1} {
		if !frame.MoveFolderHistory(fp, direction) {
			t.Fatalf("history step %d refused", i)
		}
		check([]string{"Second", "Photos"}[i%2])
	}
}

func TestPhotoSharePanelHistorySurvivesRestart(t *testing.T) {
	const server = "smb://192.168.1.2/"
	const folder = server + "P$/[Year 2026]"
	netfox.InstallPhotoShareForTest(t)
	historyFile := filepath.Join(t.TempDir(), "history.json")
	hp := history.NewProviderAtPath(historyFile)
	previous := vtui.GlobalHistoryProvider
	vtui.GlobalHistoryProvider = hp
	t.Cleanup(func() { _ = hp.Close(); vtui.GlobalHistoryProvider = previous })

	frame := paneltest.SetupMockPanelsFrame(t)
	defer frame.Close()
	fp := frame.GetActivePanel()
	goTo := func(p string) {
		t.Helper()
		if !frame.NavigateToPath(fp, p) {
			t.Fatalf("navigation refused %q", p)
		}
		paneltest.WaitForLoad(t, fp)
	}
	goTo(server)
	goTo(server + "P$")
	goTo(folder)
	fp.ReadDirectory()
	paneltest.WaitForLoad(t, fp)
	if got := fp.PersistentPath(); got != folder || frame.GetTitle() != "Panels: "+folder {
		t.Fatalf("visible path %q, window title %q", got, frame.GetTitle())
	}
	if got := fp.Vfs.Join(fp.Vfs.GetPath(), "100% #?.jpg"); got != folder+"/100%25 #?.jpg" {
		t.Fatalf("copied file path = %q", got)
	}
	want := []string{"net://Photos/P$/[Year 2026]", "net://Photos/P$", "net://Photos/"}
	check := func() {
		t.Helper()
		records, _ := history.LoadFolderHistoryRecords(hp)
		if len(records) != len(want) || !reflect.DeepEqual(history.FolderTargets(records), want) || records[0].Name != folder || records[0].IsPluginEntry() {
			t.Fatalf("folder history = %#v", records)
		}
	}
	check()
	for _, direction := range []int{-1, 1} {
		if !frame.MoveFolderHistory(fp, direction) {
			t.Fatal("history navigation refused")
		}
		paneltest.WaitForLoad(t, fp)
		expected := folder
		if direction == -1 {
			expected = server + "P$"
		}
		if got := fp.PersistentPath(); got != expected {
			t.Fatalf("history landed at %q, want %q", got, expected)
		}
		check()
	}
	bookmark := frame.BookmarkForPanel(fp)
	if bookmark.Path != want[0] {
		t.Fatalf("bookmark target %q", bookmark.Path)
	}
	goTo("smb://")
	if got := fp.Vfs.GetPath(); got != "net://" {
		t.Fatalf("protocol breadcrumb opened %q", got)
	}
	if err := hp.Close(); err != nil {
		t.Fatal(err)
	}
	hp = history.NewProviderAtPath(historyFile)
	vtui.GlobalHistoryProvider = hp
	check()
	if !frame.NavigateAvailableFolderHistory(fp, hp.LoadHistory("folders"), 0, -1) {
		t.Fatal("closed connection could not be reopened from persisted history")
	}
	paneltest.WaitForLoad(t, fp)
	if got := fp.PersistentPath(); got != folder {
		t.Fatalf("restored %q", got)
	}
	data, err := os.ReadFile(historyFile)
	if err != nil || strings.Contains(string(data), "fixture-password") {
		t.Fatal("invalid or unsanitized history file")
	}
	check()
	if got := panel.CaptureWorkspaceSession(frame); !strings.HasPrefix(got.Right.Path, "net://Photos/") {
		t.Fatalf("workspace saved %q", got.Right.Path)
	}
	if target, _ := vfs.LocationRestorePath(fp.Vfs, folder); target != bookmark.Path {
		t.Fatalf("restored profile %q", target)
	}
}

func TestLegacyNetFoxHistoryKeepsPinnedDigitAndVisitTime(t *testing.T) {
	netfox.InstallPhotoShareForTest(t)
	root := t.TempDir()
	oldConfig := config.UserConfigDir
	config.UserConfigDir = func() (string, error) { return root, nil }
	t.Cleanup(func() { config.UserConfigDir = oldConfig })
	stored := filepath.Join(vfs.CustomConfigDir, "NetFox.json")
	manager := netfox.NewNetFoxVFS(stored)
	cfg := netfox.NetFoxConfig{Type: "ftp", Host: "work.test", User: "reader", Pass: "private"}
	if err := manager.SaveConfig("Work", cfg); err != nil {
		t.Fatal(err)
	}
	const legacy = "reader@work.test:/Folder 2"
	const alias = "net://Work/Folder 2"
	stamp := time.Date(2025, 4, 6, 12, 30, 12, 0, time.UTC)
	unknown := history.HistoryRecord{Name: "other feature", PluginType: "other", PluginRef: "old"}
	old := []history.HistoryRecord{
		{Name: "net://Photos/P$/[Year 2026]", Timestamp: stamp.Add(time.Minute)},
		{Name: legacy, Timestamp: stamp, PluginType: "*netfox.FTPVFS", PluginRef: "{\"title\":\"reader@work.test\",\"path\":\"/Folder 2\"}"},
		{Name: alias, Lock: true, Timestamp: stamp.Add(-time.Hour)},
		unknown,
	}
	path := filepath.Join(root, "history.json")
	hp := history.NewProviderAtPath(path)
	hp.SaveFolderHistory(old)
	var digits panel.BookmarkSet
	digits.SetCurrentDir(7, legacy)
	digits.SetCurrentDir(3, "net://Photos/P%24/[Year%202026]")
	if p := panel.BookmarksFilePath(); !strings.HasPrefix(p, root+string(filepath.Separator)) {
		t.Fatalf("bookmark test profile not isolated: %q", p)
	} else if err := panel.SaveBookmarks(p, digits); err != nil {
		t.Fatal(err)
	}
	resolver := vfs.FindURIProvider("net://").(interface {
		FolderLocationResolver() func(string, string, string) (string, string)
	})
	resolve := resolver.FolderLocationResolver()
	panel.MigrateFolderPins(hp.MigrateFolderLocations(resolve), resolve)
	if err := hp.Close(); err != nil {
		t.Fatal(err)
	}
	reopened := history.NewProviderAtPath(path)
	defer func() { _ = reopened.Close() }()
	records, _ := history.LoadFolderHistoryRecords(reopened)
	if len(records) != 3 || records[0].Name != "smb://192.168.1.2/P$/[Year 2026]" ||
		records[1].Name != "ftp://work.test/Folder 2" || records[1].FolderTarget() != alias ||
		!records[1].Lock || !records[1].Timestamp.Equal(stamp) || records[1].IsPluginEntry() || records[2] != unknown {
		t.Fatalf("migrated folders = %+v", records)
	}
	pins := panel.LoadFolderPins()
	if pins == nil || pins.SlotAt(7) != alias || pins.SlotAt(3) != records[0].FolderTarget() || pins.Reconcile(panel.MergeFolderPins(records, pins)) {
		t.Fatal("pinned digit changed after reopening")
	}
	if err := manager.SaveConfig("Also Work", cfg); err != nil {
		t.Fatal(err)
	}
	if d, _ := resolver.FolderLocationResolver()(legacy, old[1].PluginType, old[1].PluginRef); d != "" {
		t.Fatal("an ambiguous legacy reference was assigned to a profile")
	}
}
