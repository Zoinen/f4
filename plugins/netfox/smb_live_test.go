//go:build !lite

package netfox

import (
	"context"
	"os"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
)

// TestSMBLiveServer runs against a real SMB server when F4_SMB_TEST_URL names
// one (smb://user:pass@host/share, the share holding a.txt with "hello" in it
// and a subdirectory "sub"); the CI sandbox starts a local Samba for it.
func TestSMBLiveServer(t *testing.T) {
	raw := os.Getenv("F4_SMB_TEST_URL")
	if raw == "" {
		t.Skip("F4_SMB_TEST_URL is not set")
	}
	base, _, _ := strings.Cut(strings.TrimSuffix(raw, "/"), "/f4test")
	ctx := context.Background()

	root, err := protocolURIProvider("smb").OpenURI(ctx, nil, base)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = root.Close() }()
	shares := readAll(t, root, "/")
	found := false
	for _, s := range shares {
		if s.Name == "f4test" {
			found = true
		}
	}
	if !found {
		t.Fatalf("share f4test is not listed: %v", names(shares))
	}

	v, err := protocolURIProvider("smb").OpenURI(ctx, nil, raw)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = v.Close() }()
	if got := v.GetPath(); !strings.HasPrefix(got, "smb://") || !strings.HasSuffix(got, "/f4test") {
		t.Errorf("path after opening the share URL = %q", got)
	}
	listing := readAll(t, v, "/f4test")
	if !strings.Contains(names(listing), "a.txt") {
		t.Fatalf("share listing = %q, want a.txt", names(listing))
	}
	f, err := v.Open(ctx, "/f4test/a.txt")
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = f.Close() }()
	// Write, rename and delete on the live share (the sandbox makes it
	// writable for its user).
	if err := v.MkDir(ctx, "/f4test/newdir"); err != nil {
		t.Fatalf("MkDir: %v", err)
	}
	w, err := v.Create(ctx, "/f4test/newdir/w.txt")
	if err != nil {
		t.Fatalf("Create: %v", err)
	}
	if _, err := w.Write([]byte("written")); err != nil {
		t.Fatal(err)
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	if err := v.Rename(ctx, "/f4test/newdir/w.txt", "/f4test/newdir/r.txt"); err != nil {
		t.Fatalf("Rename: %v", err)
	}
	if got := names(readAll(t, v, "/f4test/newdir")); got != "r.txt" {
		t.Errorf("newdir = %q, want r.txt", got)
	}
	if err := v.Remove(ctx, "/f4test/newdir"); err != nil {
		t.Fatalf("Remove: %v", err)
	}
	if _, err := v.Stat(ctx, "/f4test/newdir"); err == nil {
		t.Error("newdir still there after Remove")
	}

	buf := make([]byte, 16)
	n, _ := f.ReadAt(ctx, buf, 1)
	if got := string(buf[:n]); !strings.HasPrefix(got, "ello") {
		t.Errorf("ReadAt(1) = %q, want ello...", got)
	}
}

// Resolve the normal profile before TestMain isolates the package. Only the
// explicitly requested live check reads this file.
var liveConnectionStore = netFoxConnectionsPath()

// TestSMBLiveSavedFolder exercises read-only navigation and reconnect using a
// private copy of the saved connections. Credential migration touches the copy.
func TestSMBLiveSavedFolder(t *testing.T) {
	raw := os.Getenv("F4_NETFOX_TEST_FOLDER")
	if raw == "" {
		t.Skip("F4_NETFOX_TEST_FOLDER is not set")
	}
	data, err := os.ReadFile(liveConnectionStore)
	if err != nil {
		t.Fatal(err)
	}
	previousDir := vfs.CustomConfigDir
	vfs.CustomConfigDir = t.TempDir()
	t.Cleanup(func() { vfs.CustomConfigDir = previousDir })
	if err := os.WriteFile(netFoxConnectionsPath(), data, 0o600); err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	mount, err := protocolURIProvider("smb").OpenURI(ctx, nil, raw)
	if err != nil {
		t.Fatal(err)
	}
	public := mount.GetPath()
	target, ok := vfs.LocationRestorePath(mount, public)
	err = mount.Close()
	if err != nil || public != raw || !ok || !strings.HasPrefix(target, "net://") {
		t.Fatalf("saved folder %q, has saved profile %v, close %v", public, ok, err)
	}
	reopened, err := (&netURIProvider{}).OpenURI(ctx, nil, target)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = reopened.Close() }()
	if got := reopened.GetPath(); got != public {
		t.Fatalf("reopened %q, want %q", got, public)
	}
	count := 0
	if err := reopened.ReadDir(ctx, public, func(items []vfs.VFSItem) { count += len(items) }); err != nil {
		t.Fatal(err)
	}
	t.Logf("Reopened %s and read %d entries", public, count)
}
