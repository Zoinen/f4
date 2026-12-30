package netfox

import (
	"context"
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/unxed/f4/vfs"
)

func TestNetFoxVFS_ConfigPersistence(t *testing.T) {
	t.Setenv("HOME", t.TempDir())
	tmpDir := t.TempDir()
	dbPath := filepath.Join(tmpDir, "test_net.json")
	// Ensure the file is created for consistency in tests
	if err := os.WriteFile(dbPath, []byte("{}"), 0600); err != nil {
		t.Fatal(err)
	}
	nf := NewNetFoxVFS(dbPath)

	// 1. Test Saving
	cfg := NetFoxConfig{Type: "sftp", Host: "1.2.3.4", User: "root", Pass: "plaintext_secret", Timeout: "15"}
	if err := nf.SaveConfig("My Server", cfg); err != nil {
		t.Fatal(err)
	}

	// Check if password was actually encrypted on disk
	rawJSON, _ := os.ReadFile(dbPath)
	if !strings.Contains(string(rawJSON), cryptoPrefix) {
		t.Error("Password was not encrypted on disk")
	}
	if strings.Contains(string(rawJSON), "plaintext_secret") {
		t.Error("Plaintext password leaked into JSON file")
	}

	// 2. Test Loading (via internal helper)
	configs := nf.getConfigs()
	if len(configs) != 1 {
		t.Fatalf("Expected 1 config, got %d", len(configs))
	}
	if configs["My Server"].Host != "1.2.3.4" {
		t.Errorf("Host mismatch. Got %s", configs["My Server"].Host)
	}
	if configs["My Server"].Pass != "plaintext_secret" {
		t.Errorf("Decryption during load failed. Expected 'plaintext_secret', got %q", configs["My Server"].Pass)
	}
	if configs["My Server"].Timeout != "15" {
		t.Errorf("Expected Timeout '15', got %q", configs["My Server"].Timeout)
	}

	// 3. Test ReadDir (visual representation)
	found := false
	if err := nf.ReadDir(context.Background(), "", func(items []vfs.VFSItem) {
		for _, itm := range items {
			if itm.Name == "My Server" {
				found = true
			}
		}
	}); err != nil {
		t.Fatal(err)
	}
	if !found {
		t.Error("ReadDir failed to list saved connection")
	}

	// 4. Test Removal
	if err := nf.Remove(context.Background(), "My Server"); err != nil {
		t.Fatal(err)
	}
	if len(nf.getConfigs()) != 0 {
		t.Error("Config was not removed")
	}
}

func TestNetFoxVFS_DamagedConfigIsNeverOverwritten(t *testing.T) {
	dbPath := filepath.Join(t.TempDir(), "connections.json")
	original := []byte("{not-json\n")
	if err := os.WriteFile(dbPath, original, 0o600); err != nil {
		t.Fatal(err)
	}
	nf := NewNetFoxVFS(dbPath)
	if err := nf.SaveConfig("new", NetFoxConfig{Type: "sftp", Host: "example"}); err == nil {
		t.Fatal("saving over damaged connections file unexpectedly succeeded")
	}
	got, err := os.ReadFile(dbPath)
	if err != nil {
		t.Fatal(err)
	}
	if string(got) != string(original) {
		t.Fatalf("damaged file changed after rejected save: %q", got)
	}
}

func TestUnreadablePasswordsSurviveUnrelatedConnectionEdits(t *testing.T) {
	dir := t.TempDir()
	t.Setenv("HOME", dir)
	db := filepath.Join(dir, "NetFox.json")
	const serverPassword = "~ENC~unreadable-server"
	const proxyPassword = "~ENC~unreadable-proxy"
	const original = `{"Office":{"Type":"smb","Host":"files.test","Pass":"` + serverPassword + `","ProxyPass":"` + proxyPassword + `"}}`
	if err := os.WriteFile(db, []byte(original), 0o600); err != nil {
		t.Fatal(err)
	}
	store := NewNetFoxVFS(db)
	checkStored := func(name, pass, proxy string) {
		t.Helper()
		data, err := os.ReadFile(db)
		if err != nil {
			t.Fatal(err)
		}
		var disk map[string]NetFoxConfig
		if err := json.Unmarshal(data, &disk); err != nil {
			t.Fatal(err)
		}
		if cfg := disk[name]; cfg.Pass != pass || cfg.ProxyPass != proxy {
			t.Fatalf("saving connection metadata changed an unreadable password in %q", name)
		}
	}
	if err := store.SaveConfig("Healthy", NetFoxConfig{Type: "ftp", Pass: "working"}); err != nil {
		t.Fatal(err)
	}
	if store.getConfigs()["Healthy"].Pass != "working" {
		t.Fatal("healthy connection could not be read")
	}
	checkStored("Office", serverPassword, proxyPassword)
	if err := store.Rename(t.Context(), "Office", "Work"); err != nil {
		t.Fatal(err)
	}
	checkStored("Work", serverPassword, proxyPassword)
	writer, err := store.Create(t.Context(), "Work")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := writer.Write([]byte(`{"Type":"smb","Host":"new.test","Pass":"","ProxyPass":""}`)); err != nil {
		t.Fatal(err)
	}
	if err := writer.Close(); err != nil {
		t.Fatal(err)
	}
	checkStored("Work", serverPassword, proxyPassword)
	cfg := store.getConfigs()["Work"]
	if cfg.Pass != "" || cfg.ProxyPass != "" || cfg.Host != "new.test" {
		t.Fatal("edited metadata or hidden passwords were represented incorrectly")
	}
	earlier := cfg
	cfg.Pass = "replacement"
	if err := store.SaveConfig("Work", cfg); err != nil {
		t.Fatal(err)
	}
	if store.getConfigs()["Work"].Pass != cfg.Pass {
		t.Fatal("could not replace the unreadable login password")
	}
	earlier.Path = "/archive"
	if err := NewNetFoxVFS(db).SaveConfig("Work", earlier); err != nil {
		t.Fatal(err)
	}
	if saved := store.getConfigs()["Work"]; saved.Pass != cfg.Pass || saved.Path != earlier.Path {
		t.Fatal("a metadata edit from another instance overwrote the replacement password")
	}
	data, err := os.ReadFile(db)
	if err != nil || !strings.Contains(string(data), proxyPassword) || strings.Contains(string(data), cfg.Pass) {
		t.Fatal("replacing the login password lost the proxy password or stored plaintext")
	}
}

func TestNetFoxVFS_InvalidWriterDoesNotSaveEmptyConfig(t *testing.T) {
	dbPath := filepath.Join(t.TempDir(), "connections.json")
	nf := NewNetFoxVFS(dbPath)
	if err := nf.SaveConfig("existing", NetFoxConfig{Type: "sftp", Host: "example"}); err != nil {
		t.Fatal(err)
	}
	writer, err := nf.Create(context.TODO(), "existing")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := writer.Write([]byte("not-json")); err != nil {
		t.Fatal(err)
	}
	if err := writer.Close(); err == nil {
		t.Fatal("invalid JSON writer unexpectedly succeeded")
	}
	configs := nf.getConfigs()
	if got := configs["existing"].Host; got != "example" {
		t.Fatalf("invalid writer changed existing profile: %q", got)
	}
}
