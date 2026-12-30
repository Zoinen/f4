//go:build !windows

package netbrowse

import (
	"context"
	"errors"
	"os"
	"slices"
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
)

func TestNetworkNavigationReusesListedShares(t *testing.T) {
	p := withFakeSMB(t)
	RememberHost("office")
	v := newNetworkVFS(enumerateSMB, openSMBShare)
	const server = "network://office"
	const folder = server + "/DOCS/2026/Photos"
	_ = list(t, v, server)
	p.ops = nil
	// An expired discovery window must not stall operations inside a share.
	discovery.at = time.Time{}
	discoverHosts = func() []string {
		t.Error("restarted discovery while browsing a known share")
		return nil
	}
	if err := v.SetPathOptimistic(folder); err != nil || v.GetPath() != folder || len(p.ops) != 0 {
		t.Fatalf("enter = %q, requests %v, error %v", v.GetPath(), p.ops, err)
	}
	view := v.Clone()
	defer view.Close()
	_ = list(t, view, folder)
	for _, dir := range []string{folder, view.Dir(folder)} {
		if _, err := view.Stat(t.Context(), dir); err != nil {
			t.Fatal(err)
		}
	}
	if want := []string{"readdir /docs/2026/Photos", "stat /docs/2026/Photos", "stat /docs/2026"}; !slices.Equal(p.ops, want) {
		t.Fatalf("requests %v, want %v", p.ops, want)
	}
	p.ops = nil
	_ = list(t, v, server)
	if !slices.Equal(p.ops, []string{"readdir /"}) {
		t.Fatalf("server refresh requests = %v", p.ops)
	}
	p.statErr = os.ErrNotExist
	if err := v.SetPath(folder + "/missing"); !errors.Is(err, os.ErrNotExist) || v.GetPath() != folder {
		t.Fatalf("typed path validation = %q, %v", v.GetPath(), err)
	}
}

func TestNetworkDirectorySnapshotsFollowSMBSession(t *testing.T) {
	p := withFakeSMB(t)
	RememberHost("office")
	v := newNetworkVFS(enumerateSMB, openSMBShare)
	if err := v.SetPath("network://office/docs"); err != nil {
		t.Fatal(err)
	}
	key := v.DirectoryCacheKey()
	if key == nil {
		t.Fatal("missing directory cache identity")
	}
	view := v.Clone()
	defer view.Close()
	if view.(vfs.DirectoryCacheKeyProvider).DirectoryCacheKey() != key {
		t.Fatal("cloned view lost session identity")
	}
	p.statErr = context.Canceled
	if _, err := v.Stat(t.Context(), "child"); !errors.Is(err, context.Canceled) || p.closed != 0 || v.DirectoryCacheKey() != key {
		t.Fatalf("canceling navigation dropped the session: %v, closed %d", err, p.closed)
	}
	closeSMBConns()
	if v.DirectoryCacheKey() != nil {
		t.Fatal("stale snapshot available while disconnected")
	}
	p.ops = nil
	_ = list(t, v, v.GetPath())
	if newKey := v.DirectoryCacheKey(); newKey == nil || newKey == key || !slices.Equal(p.ops, []string{"readdir /", "readdir /docs"}) {
		t.Fatalf("reconnected using old session data: key %v, requests %v", newKey, p.ops)
	}
}

type loginProvider struct {
	*fakeSMB
	host  string
	save  func()
	hosts []string
}

func (p *loginProvider) EditSMBConnection(_ vfs.App, host string, save func()) {
	p.host, p.save = host, save
}

func (p *loginProvider) SavedSMBHosts() []string {
	return p.hosts
}

func TestNetworkListsSavedHostsWithoutRepliesOrAutomaticLogin(t *testing.T) {
	p := &loginProvider{fakeSMB: withFakeSMB(t), hosts: []string{"office", "OFFICE", "invalid@server"}}
	vfs.UnregisterURIProvider("smb")
	if err := vfs.RegisterURIProvider(p); err != nil {
		t.Fatal(err)
	}
	top, err := enumerateSMB(nil)
	if err != nil || len(top) != 1 || segmentOf(top[0]) != "office" || len(p.dials) != 0 {
		t.Fatalf("servers %v, error %v, dials %v", top, err, p.dials)
	}
}

type pendingLogin struct {
	vfs.VFS
	closed chan struct{}
}

func (v *pendingLogin) Close() error {
	close(v.closed)
	return nil
}

func TestNetworkLoginReplacesPendingSession(t *testing.T) {
	p := &loginProvider{fakeSMB: withFakeSMB(t)}
	vfs.UnregisterURIProvider("smb")
	if err := vfs.RegisterURIProvider(p); err != nil {
		t.Fatal(err)
	}
	drive := newNetworkVFS(enumerateSMB, openSMBShare)
	if drive.HandlePanelAction(nil, vfs.PanelActionEdit, []string{"/office/docs"}) ||
		!drive.HandlePanelAction(nil, vfs.PanelActionEdit, []string{"network://office"}) ||
		p.host != "office" || p.save == nil {
		t.Fatal("expected F4 to edit only the selected server")
	}
	old := &pendingLogin{closed: make(chan struct{})}
	ready := make(chan struct{})
	smbConns.byHost["office"] = &smbSession{ready: ready, fs: old}
	done := make(chan struct{})
	go func() {
		p.save()
		close(done)
	}()
	select {
	case <-done:
	case <-time.After(time.Second):
		close(ready)
		t.Fatal("saving the new login waited for the previous dial")
	}
	close(ready)
	select {
	case <-old.closed:
	case <-time.After(time.Second):
		t.Fatal("previous session was not closed")
	}
	if _, err := smbConn("office"); err != nil || len(p.dials) != 1 {
		t.Fatalf("expected fresh connection, got %v, %v", p.dials, err)
	}
}

func TestLegacyNetworkPathsOnlyMigrateSavedIPs(t *testing.T) {
	p := &loginProvider{fakeSMB: withFakeSMB(t), hosts: []string{"192.0.2.1", "Users"}}
	vfs.UnregisterURIProvider("smb")
	if err := vfs.RegisterURIProvider(p); err != nil {
		t.Fatal(err)
	}
	resolve := (&uriProvider{}).FolderLocationResolver()
	if resolve == nil {
		t.Fatal("no resolver")
	}
	for _, target := range []string{"/", "/Users/me", "/192.0.2.10/C$", "/192.0.2.1/../etc", "network://192.0.2.1"} {
		if display, _ := resolve(target, "", ""); display != "" {
			t.Fatalf("migrated %q as %q", target, display)
		}
	}
	for _, target := range []string{"/192.0.2.1", "/192.0.2.1/P$/100%"} {
		if display, restore := resolve(target, "", ""); display != networkAddress(target) || restore != display {
			t.Fatalf("migration of %q = %q / %q", target, display, restore)
		}
		if display, _ := resolve(target, "other", "ref"); display != "" {
			t.Fatal("changed another plugin's history")
		}
	}
	if len(p.dials) != 0 {
		t.Fatal("migration opened a connection")
	}
}
