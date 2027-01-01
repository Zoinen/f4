package netbrowse_test

import (
	"path/filepath"
	"slices"
	"testing"

	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/plugins/netbrowse"
	"github.com/unxed/vtui"
)

func TestNetworkPanelHistorySurvivesRestart(t *testing.T) {
	netbrowse.InstallNetworkForTest(t)
	store := filepath.Join(t.TempDir(), "history.json")
	hp := history.NewProviderAtPath(store)
	old := vtui.GlobalHistoryProvider
	vtui.GlobalHistoryProvider = hp
	t.Cleanup(func() { _ = hp.Close(); vtui.GlobalHistoryProvider = old })
	frame := paneltest.SetupMockPanelsFrame(t)
	defer frame.Close()
	fp := frame.GetActivePanel()
	const root = "network://"
	const server = root + "office"
	const share = server + "/C$"
	const folder = share + "/[Year 2026]"
	check := func(want string) {
		t.Helper()
		paneltest.WaitForLoad(t, fp)
		if fp.PersistentPath() != want || fp.RestorePath() != want || frame.BookmarkForPanel(fp).Path != want {
			t.Fatalf("public %q, restore %q, bookmark %q, want %q", fp.PersistentPath(), fp.RestorePath(), frame.BookmarkForPanel(fp).Path, want)
		}
	}
	for _, target := range []string{root, server, share, folder} {
		if !frame.NavigateToPath(fp, target) {
			t.Fatalf("refused %q", target)
		}
		check(target)
	}
	if got := panel.CaptureWorkspaceSession(frame); got.Right.Path != folder {
		t.Fatalf("workspace path %q", got.Right.Path)
	}
	if !frame.NavigateToPath(fp, "..") {
		t.Fatal("up refused")
	}
	check(share)
	for i, dir := range []int{-1, 1, -1} {
		if !frame.MoveFolderHistory(fp, dir) {
			t.Fatalf("step %d refused", i)
		}
		check([]string{folder, share, folder}[i])
	}
	if err := hp.Close(); err != nil {
		t.Fatal(err)
	}
	hp = history.NewProviderAtPath(store)
	vtui.GlobalHistoryProvider = hp
	paths := hp.LoadHistory("folders")
	for _, want := range []string{root, server, share, folder} {
		if !slices.Contains(paths, want) {
			t.Fatalf("missing %q in %q", want, paths)
		}
	}
	local := t.TempDir()
	if !frame.NavigateToPath(fp, local) {
		t.Fatal("local navigation refused")
	}
	check(local)
	if !frame.NavigateAvailableFolderHistory(fp, paths, slices.Index(paths, folder), -1) {
		t.Fatal("history reopen refused")
	}
	check(folder)
}
