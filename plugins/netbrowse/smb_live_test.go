//go:build !windows && !lite

package netbrowse

import (
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/unxed/f4/plugins/netfox"
	"github.com/unxed/f4/vfs"
)

type liveSMBHost struct{ vfs.HostAPI }

func (liveSMBHost) RegisterDrive(string, func() vfs.VFS) {}
func (liveSMBHost) RegisterURIProvider(p vfs.URIProvider) error {
	if p.Scheme() == "smb" {
		return vfs.RegisterURIProvider(p)
	}
	return nil
}

// Read-only check against a specified LAN computer. Use a private profile
// copy so normal NetFox credential migration cannot change the user's file.
func TestLiveNetworkSavedShares(t *testing.T) {
	host, store := os.Getenv("F4_TEST_NETWORK_HOST"), os.Getenv("F4_TEST_NETWORK_STORE")
	if host == "" || store == "" {
		t.Skip("set F4_TEST_NETWORK_HOST and F4_TEST_NETWORK_STORE for a saved SMB host with hidden shares")
	}
	data, err := os.ReadFile(store)
	if err != nil {
		t.Fatal(err)
	}
	previous := vfs.CustomConfigDir
	vfs.CustomConfigDir = t.TempDir()
	t.Cleanup(func() { vfs.CustomConfigDir = previous })
	if err := os.WriteFile(filepath.Join(vfs.CustomConfigDir, "NetFox.json"), data, 0600); err != nil {
		t.Fatal(err)
	}
	plugin := &netfox.NetFoxPlugin{}
	if err := plugin.Init(liveSMBHost{}); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		closeSMBConns()
		vfs.UnregisterURIProvider("smb")
		_ = plugin.Close()
	})
	ips, err := net.LookupHost(host)
	if err != nil {
		t.Fatal(err)
	}
	drive := newNetworkVFS(enumerateNetwork, openShare)
	var servers []vfs.VFSItem
	if err := drive.ReadDir(t.Context(), "/", func(items []vfs.VFSItem) {
		for _, it := range items {
			for _, ip := range ips {
				if it.Name == ip || strings.EqualFold(it.Name, host) {
					servers = append(servers, it)
					break
				}
			}
		}
	}); err != nil {
		t.Fatal(err)
	}
	if len(servers) != 1 {
		t.Fatalf("found %d matching server rows", len(servers))
	}
	if name := os.Getenv("F4_TEST_NETWORK_LABEL"); name != "" && !strings.HasPrefix(servers[0].DisplayName, name+" (") {
		t.Fatal("computer display name missing")
	}
	if err := drive.SetPath("/" + servers[0].Name); err != nil {
		t.Fatal(err)
	}
	hidden, total := 0, 0
	err = drive.ReadDir(t.Context(), drive.GetPath(), func(items []vfs.VFSItem) {
		for _, it := range items {
			total++
			if strings.HasSuffix(it.Name, "$") && it.IsHidden && !strings.EqualFold(it.Name, "IPC$") {
				hidden++
			}
		}
	})
	if err != nil {
		t.Fatal(err)
	}
	t.Logf("one matching computer, %d shares, %d hidden excluding IPC$", total, hidden)
	if hidden == 0 {
		t.Fatal("no hidden disk shares found")
	}
}
