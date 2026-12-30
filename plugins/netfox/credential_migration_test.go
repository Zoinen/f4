//go:build !lite

package netfox

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestIndependentConnectionStoresPreserveConcurrentSaves(t *testing.T) {
	path := filepath.Join(t.TempDir(), "NetFox.json")
	const count = 8
	start := make(chan struct{})
	results := make(chan error, count)
	for i := range count {
		go func() {
			store := NewNetFoxVFS(path)
			<-start
			results <- store.SaveConfig(fmt.Sprintf("profile-%d", i), NetFoxConfig{Pass: "synthetic"})
		}()
	}
	close(start)
	for range count {
		if err := <-results; err != nil {
			t.Fatal(err)
		}
	}
	entries, err := NewNetFoxVFS(path).readConfigsLocked()
	if err != nil || len(entries) != count {
		t.Fatalf("saved %d of %d profiles: %v", len(entries), count, err)
	}
	for _, cfg := range entries {
		if cfg.Pass != "synthetic" {
			t.Fatal("a concurrent save lost a credential")
		}
	}
}

func TestSavedSMBLoginUpgradesLegacyPasswords(t *testing.T) {
	if !stablePasswordKeySupported {
		t.Skip("hardware-bound password format is used on macOS")
	}
	InstallPhotoShareForTest(t)
	host, aliases := legacyHostname, legacyHostAliases
	t.Cleanup(func() { legacyHostname, legacyHostAliases = host, aliases })
	legacyHostname = func() (string, error) { return "guest-network", nil }
	legacyHostAliases = func() []string { return []string{"example-mac.local"} }

	original := legacyPasswordFixture(t, "example-mac.local", "fixture-password")
	proxy := legacyPasswordFixture(t, "example-mac.local", "proxy-fixture")
	locked := legacyPasswordFixture(t, "other-machine.invalid", "unrelated-secret")
	records := map[string]map[string]string{
		"Photos": {"Type": "smb", "Host": "192.168.1.2", "User": "photographer", "Pass": original, "ProxyPass": proxy, "FutureField": "keep"},
		"Other":  {"Type": "ftp", "Pass": locked, "FutureField": "also keep"},
	}
	path := netFoxConnectionsPath()
	input, err := json.Marshal(records)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, input, 0o600); err != nil {
		t.Fatal(err)
	}

	saved := &netURIProvider{}
	mounted, err := saved.OpenURI(t.Context(), nil, "net://Photos/P$/[Year 2026]")
	if err != nil {
		t.Fatalf("first login with recovered credentials: %v", err)
	}
	_ = mounted.Close()

	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	var after map[string]map[string]string
	if err := json.Unmarshal(data, &after); err != nil {
		t.Fatal(err)
	}
	for _, field := range []string{"Pass", "ProxyPass"} {
		if !strings.HasPrefix(after["Photos"][field], stablePasswordPrefix) {
			t.Fatalf("%s was not upgraded after login", field)
		}
	}
	if after["Other"]["Pass"] != locked || after["Photos"]["FutureField"] != "keep" || after["Other"]["FutureField"] != "also keep" {
		t.Fatal("migration changed unrelated settings or credentials")
	}

	legacyHostAliases = func() []string { return nil }
	legacyHostname = func() (string, error) { return "another-network", nil }
	mounted, err = protocolURIProvider("smb").OpenURI(t.Context(), nil, "smb://192.168.1.2/P$/[Year 2026]")
	if err != nil {
		t.Fatalf("fresh restore after hostname change: %v", err)
	}
	_ = mounted.Close()
	unchanged, err := os.ReadFile(path)
	if err != nil || string(unchanged) != string(data) {
		t.Fatal("opening an upgraded connection rewrote its profile")
	}

	// A login that began before another process changed the password must
	// leave the new credential alone, even if it is also in the old format.
	otherLegacy := legacyPasswordFixture(t, "another-network", "newer-fixture")
	records["Photos"]["Pass"] = otherLegacy
	edited, err := json.Marshal(records)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, edited, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := migrateConnectionPasswords(path, "Photos", NetFoxConfig{Pass: "fixture-password"}); err != nil {
		t.Fatal(err)
	}
	unchanged, err = os.ReadFile(path)
	if err != nil || string(unchanged) != string(edited) {
		t.Fatal("a delayed migration rewrote the edited credential")
	}
}
