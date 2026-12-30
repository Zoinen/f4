//go:build !windows

package netbrowse_test

import (
	"testing"

	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/plugins/netbrowse"
)

func TestNetworkUpRestoresServerBeforeRefresh(t *testing.T) {
	netbrowse.InstallNetworkForTest(t)
	frame := paneltest.SetupMockPanelsFrame(t)
	defer frame.Close()
	fp := frame.GetActivePanel()
	const server = "network://office"
	for _, target := range []string{"network://", server, server + "/docs"} {
		if !frame.NavigateToPath(fp, target) {
			t.Fatalf("refused %q", target)
		}
		paneltest.WaitForLoad(t, fp)
	}
	for _, step := range []struct{ path, cursor string }{{server, "docs"}, {"network://", "office"}} {
		if !frame.GoToParent(fp) || fp.Vfs.GetPath() != step.path {
			t.Fatalf("did not return to %q", step.path)
		}
		// No UI tasks from the new ReadDir have run yet.
		if !fp.IsLoading || fp.GetRawSelectedName() != step.cursor {
			t.Fatalf("pending refresh: loading=%t cursor=%q, want %q", fp.IsLoading, fp.GetRawSelectedName(), step.cursor)
		}
		paneltest.WaitForLoad(t, fp)
		if fp.GetRawSelectedName() != step.cursor {
			t.Fatalf("refresh moved cursor to %q", fp.GetRawSelectedName())
		}
	}
}
