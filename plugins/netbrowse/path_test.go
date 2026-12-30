package netbrowse

import (
	"testing"

	"github.com/unxed/f4/vfs"
)

func TestNetworkPathRoundTrip(t *testing.T) {
	withFakeSMB(t)
	RememberHost("server")
	v := newNetworkVFS(enumerateSMB, openSMBShare)
	const folder = "network://server/C$/[Year 2026]/Тест 100%25 #?"
	if err := v.SetPath(folder); err != nil {
		t.Fatal(err)
	}
	if got := v.GetPath(); got != folder {
		t.Fatalf("path = %q", got)
	}
	file := v.Join(folder, "%20.txt")
	if file != folder+"/%2520.txt" || v.Base(file) != "%20.txt" || v.Dir(file) != folder {
		t.Fatalf("joined %q, base %q, parent %q", file, v.Base(file), v.Dir(file))
	}
	if got, err := v.Abs("../x "); err != nil || got != "network://server/C$/[Year 2026]/x%20" {
		t.Fatalf("Abs = %q, %v", got, err)
	}
	if v.Dir("network://server") != "network://" || v.Join("network://", "server") != "network://server" || v.Dir("network://") != "network://" {
		t.Fatal("lost the scheme at the network root")
	}
	for _, invalid := range []string{"smb://server/C$", "network://server/C$/x%2Fy", "network://server/C$/%5Cx", "network://server/C$/%00", "network://wrong@server"} {
		if err := v.SetPath(invalid); err == nil || v.GetPath() != folder {
			t.Errorf("accepted %q or changed the working directory", invalid)
		}
	}
}

func InstallNetworkForTest(t *testing.T) {
	t.Helper()
	withFakeSMB(t)
	RememberHost("office")
	if err := vfs.RegisterURIProvider(&uriProvider{enum: enumerateSMB, open: openSMBShare}); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { vfs.UnregisterURIProvider("network") })
}
