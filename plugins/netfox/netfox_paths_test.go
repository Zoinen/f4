package netfox

import (
	"context"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/vfs"
)

func TestNetFoxRootJoinKeepsURIAuthority(t *testing.T) {
	manager := NewNetFoxVFS(t.TempDir() + "/connections.json")
	if got, want := manager.Join(manager.GetPath(), "de_zoin"), "net://de_zoin"; got != want {
		t.Fatalf("manager Join = %q, want %q", got, want)
	}
	if got, want := manager.PanelTitle(manager.GetPath()), "Network"; got != want {
		t.Fatalf("manager PanelTitle = %q, want %q", got, want)
	}
}

func TestNetFoxFishPathsAndCachedPanelInfo(t *testing.T) {
	backend := &FishVFS{path: "/C:/Users"}
	configureConnectionPaths(backend, "HC_SFTP", "fish+", NetFoxConfig{Host: "example.test", User: "user"}, nil)
	const want = "fish+://example.test/C:/Users"
	if got := backend.GetPath(); got != want {
		t.Fatalf("GetPath = %q, want %q", got, want)
	}
	if got, err := backend.Abs("net://HC_SFTP/C%3A/Users"); err != nil || got != want {
		t.Fatalf("legacy Abs = %q, %v", got, err)
	}
	if got := backend.Join(want, "a #?@.txt"); got != want+"/a #?@.txt" {
		t.Fatalf("Join = %q", got)
	}
	if _, err := backend.Abs("net://other/C:/Users"); err == nil {
		t.Fatal("foreign connection URI was accepted")
	}
	snapshot, fresh := backend.CachedPanelInfo(vfs.PanelInfoRequest{Path: want})
	if !fresh || !snapshot.Authoritative || len(snapshot.Sections) != 1 {
		t.Fatalf("cached panel info = %#v, fresh=%t", snapshot, fresh)
	}
}

func TestNetURIProviderRestoresManagerRootWithoutNetworkIO(t *testing.T) {
	t.Setenv("HOME", t.TempDir())
	oldConfigDir := vfs.CustomConfigDir
	vfs.CustomConfigDir = t.TempDir()
	t.Cleanup(func() { vfs.CustomConfigDir = oldConfigDir })

	mounted, err := (&netURIProvider{}).OpenURI(context.Background(), nil, "net://")
	if err != nil {
		t.Fatal(err)
	}
	if got := mounted.GetPath(); got != "net://" {
		t.Fatalf("restored NetFox root = %q", got)
	}
	store := newSettingsProvider().store
	if want := filepath.Join(vfs.CustomConfigDir, "NetFox.json"); store.path != want {
		t.Fatalf("Settings Center connection path = %q, want %q", store.path, want)
	}
	if err := store.SaveConfig("Workspace", NetFoxConfig{Type: "smb", Host: "files.test"}); err != nil {
		t.Fatal(err)
	}
	if _, err := mounted.Stat(t.Context(), "Workspace"); err != nil {
		t.Fatalf("URI manager could not read the connection saved in Settings Center: %v", err)
	}
}

func TestNetFoxManagerUsesSharedPanelInfoCache(t *testing.T) {
	t.Setenv("HOME", t.TempDir())
	manager := NewNetFoxVFS(t.TempDir() + "/connections.json")
	if err := manager.SaveConfig("de_zoin", NetFoxConfig{
		Type: "sftp", Host: "example.test", Port: "22", User: "zoin",
	}); err != nil {
		t.Fatal(err)
	}
	if err := manager.ReadDir(context.Background(), manager.GetPath(), func([]vfs.VFSItem) {}); err != nil {
		t.Fatal(err)
	}
	provider, ok := any(manager).(vfs.PanelInfoProvider)
	if !ok {
		t.Fatal("NetFox manager does not expose panel information")
	}
	req := vfs.PanelInfoRequest{Path: manager.GetPath(), SelectedName: "de_zoin"}
	snapshot, fresh := provider.CachedPanelInfo(req)
	if !fresh || !snapshot.Authoritative || len(snapshot.Sections) != 1 {
		t.Fatalf("manager cached panel info = %#v, fresh=%t", snapshot, fresh)
	}
	if got := snapshot.Sections[0].Fields[0].Value; got != "de_zoin" {
		t.Fatalf("cached connection = %q", got)
	}

	clone := manager.Clone().(*NetFoxVFS)
	cloneSnapshot, cloneFresh := clone.CachedPanelInfo(req)
	if !cloneFresh || cloneSnapshot.Sections[0].Fields[0].Value != "de_zoin" {
		t.Fatalf("clone did not reuse manager cache: %#v, fresh=%t", cloneSnapshot, cloneFresh)
	}
}
