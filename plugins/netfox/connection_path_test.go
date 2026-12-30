package netfox

import (
	"context"
	"os"
	"strings"
	"testing"

	"github.com/unxed/f4/vfs"
)

func TestConnectionPathsRoundTrip(t *testing.T) {
	for _, tc := range []struct{ protocol, host, port, root string }{
		{"ftp", "files.test", "", "ftp://files.test/"},
		{"sftp", "[2001:db8::8]", "2222", "sftp://[2001:db8::8]:2222/"},
		{"scp", "2001:db8::8", "", "scp://[2001:db8::8]/"},
		{"smb", "192.168.1.2", "", "smb://192.168.1.2/"},
		{"fish", "files.test", "22", "fish+://files.test/"},
		{"wsl", "Debian Work", "", "wsl://Debian Work/"},
	} {
		t.Run(tc.protocol, func(t *testing.T) {
			cfg := NetFoxConfig{Type: tc.protocol, Host: tc.host, Port: tc.port, User: "reader"}
			d := pathsFor("Saved profile", cfg, tc.protocol, nil)
			const native = "/P$/[Год 2026]/100% #?@/C:/literal%3A/back\\slash"
			const tail = "P$/[Год 2026]/100%25 #?@/C:/literal%253A/back%5Cslash"
			public := d.Public(native)
			if public != tc.root+tail {
				t.Fatalf("public = %q", public)
			}
			restored := d.RestorePath(public)
			if !strings.HasPrefix(restored, "net://Saved profile/") {
				t.Fatalf("saved target = %q", restored)
			}
			for _, input := range []string{native, public, restored, d.Join(d.Dir(public), "back\\slash")} {
				if got, err := d.Remote("/", input); err != nil || got != native {
					t.Fatalf("remote(%q) = %q, %v", input, got, err)
				}
			}
			if _, err := d.Remote("/", "net://another/documents"); err == nil {
				t.Fatal("accepted another saved profile")
			}
		})
	}
}

func TestAccountQualifiedPathsAndMatching(t *testing.T) {
	guest := NetFoxConfig{Type: "fish+", Host: "example.test"}
	reader := NetFoxConfig{Type: "fish+", Host: "EXAMPLE.test", Port: "22", User: "Reader@team", Pass: "private"}
	otherPort := NetFoxConfig{Type: "fish+", Host: "example.test", Port: "2222", User: "Other"}
	profiles := map[string]NetFoxConfig{"guest": guest, "reader": reader, "other port": otherPort}
	for _, tc := range []struct {
		profile string
		cfg     NetFoxConfig
		public  string
	}{
		{"guest", guest, "fish+://@example.test/folder"},
		{"reader", reader, "fish+://Reader%40team@EXAMPLE.test/folder"},
		{"other port", otherPort, "fish+://example.test:2222/folder"},
	} {
		d := pathsFor(tc.profile, tc.cfg, tc.cfg.Type, profiles)
		if got := d.Public("/folder"); got != tc.public {
			t.Fatalf("public %q", got)
		}
		cfg, _, user, err := parseAddress(tc.public)
		if err != nil {
			t.Fatal(err)
		}
		name, err := matchingProfile(endpointFor(cfg, cfg.Type), user != nil, profiles)
		if name != tc.profile || err != nil {
			t.Fatalf("match = %q, %v", name, err)
		}
	}
	if _, err := matchingProfile(endpointFor(guest, "fish+"), false, profiles); err == nil ||
		!strings.Contains(err.Error(), "Reader%40team@") || strings.Contains(err.Error(), reader.Pass) {
		t.Fatalf("ambiguous address: %v", err)
	}
	d := pathsFor("", reader, "fish+", nil)
	if got := d.Public("/folder"); got != "fish+://EXAMPLE.test/folder" {
		t.Fatalf("single account = %s", got)
	}
	raw := "fish+://Reader%40team:private@EXAMPLE.test/folder"
	target := d.RestorePath(d.Public("/folder"))
	if target != vfs.WithoutURIPassword(raw) {
		t.Fatalf("direct restore = %s", target)
	}
	for _, foreign := range []string{raw, "fish+://@EXAMPLE.test/folder", "fish+://reader%40team@EXAMPLE.test/folder", "fish+://example.test:2222/folder"} {
		if _, err := d.Remote("/", foreign); err == nil {
			t.Fatal("accepted a different login, port, or supplied password")
		}
	}
}

// FTP can CWD into a directory that its parent does not list, including "/".
type unlistedFolder struct {
	vfs.VFS
	dir string
}

func (f *unlistedFolder) SetPath(p string) error { f.dir = p; return nil }
func (*unlistedFolder) Close() error             { return nil }
func (*unlistedFolder) Stat(context.Context, string) (vfs.VFSItem, error) {
	return vfs.VFSItem{}, os.ErrNotExist
}

func TestSavedFolderCanOpenWithoutParentListing(t *testing.T) {
	f := &unlistedFolder{}
	enterBookmarkFolder(t.Context(), f, "/")
	if f.dir != "/" {
		t.Fatalf("restore into %q", f.dir)
	}
}

func TestSavedConnectionAndExplicitRootStayDistinct(t *testing.T) {
	cfg := NetFoxConfig{Type: "sftp", Host: "server"}
	d := pathsFor("Team/Work", cfg, "sftp", nil)
	connection := netConnectionAddress(d.profile)
	if _, err := d.Remote("/dir", connection); err == nil {
		t.Fatal("a connection bookmark must go through the saved start folder")
	}
	if dir, err := d.Remote("/dir", connection+"/"); err != nil || dir != "/" {
		t.Fatalf("explicit root = %q, %v", dir, err)
	}
	const original = "/reports/discount 50%/literal%23 #?"
	target := d.RestorePath(d.Public(original))
	if name, folder, err := parseNetURI(target); err != nil || name != d.profile || folder != original {
		t.Fatalf("reopened %q as %q, %q, %v", target, name, folder, err)
	}
}

type oldFileBookmark struct{ unlistedFolder }

func (f *oldFileBookmark) SetPath(p string) error {
	if p == "/folder" {
		f.dir = p
		return nil
	}
	return os.ErrInvalid
}

func (*oldFileBookmark) Stat(context.Context, string) (vfs.VFSItem, error) {
	return vfs.VFSItem{Name: "file"}, nil
}

func (*oldFileBookmark) Dir(string) string { return "/folder" }

func TestOldFileBookmarkOpensContainingFolder(t *testing.T) {
	f := &oldFileBookmark{}
	enterBookmarkFolder(t.Context(), f, "/folder/file")
	if f.dir != "/folder" {
		t.Fatalf("opened %q", f.dir)
	}
}

type defaultDistro struct{ ProtocolHandler }

func (defaultDistro) defaultHost() string { return "Ubuntu" }

func TestDefaultWSLProfileMatchesNamedDistribution(t *testing.T) {
	original, present := handlers["wsl"]
	handlers["wsl"] = defaultDistro{}
	t.Cleanup(func() {
		if present {
			handlers["wsl"] = original
		} else {
			delete(handlers, "wsl")
		}
	})
	cfg := NetFoxConfig{Type: "wsl"}
	store := map[string]NetFoxConfig{"default WSL": cfg}
	d := pathsFor("default WSL", cfg, "wsl", store)
	if p := d.Public("/home"); p != "wsl://Ubuntu/home" || d.RestorePath(p) != "net://default WSL/home" {
		t.Fatalf("default distribution path = %q", p)
	}
	name, err := matchingProfile(endpoint{scheme: "wsl", host: "Ubuntu"}, false, store)
	if name != "default WSL" || err != nil {
		t.Fatalf("matching profile = %q, %v", name, err)
	}
}
