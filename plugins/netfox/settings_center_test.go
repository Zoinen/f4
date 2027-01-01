package netfox

import (
	"context"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/unxed/f4/sdk/f4settings"
)

func TestSettingsCanEditAndReplaceUnreadablePasswords(t *testing.T) {
	dir := t.TempDir()
	t.Setenv("HOME", dir)
	db := filepath.Join(dir, "NetFox.json")
	const locked = "~ENC~unknown-key"
	const stored = `{"Office":{"Type":"smb","Host":"old.test","Pass":"` + locked + `"}}`
	if err := os.WriteFile(db, []byte(stored), 0o600); err != nil {
		t.Fatal(err)
	}
	store := NewNetFoxVFS(db)
	provider := &settingsProvider{store: store}
	draft, err := provider.Begin(t.Context())
	if err != nil {
		t.Fatal(err)
	}
	defer draft.Close()
	change := func(key, value string) {
		t.Helper()
		draft.Records["netfox.connections"][0].Values[key] = value
		if r := draft.Commit(t.Context()); len(r.Errors) != 0 {
			t.Fatal(r.Errors)
		}
	}
	change("netfox.Name", "Renamed")
	data, err := os.ReadFile(db)
	if err != nil || !strings.Contains(string(data), locked) {
		t.Fatal("renaming a profile lost its unreadable password")
	}
	change("netfox.Pass", "replacement")
	change("netfox.Host", "new.test")
	if cfg := store.getConfigs()["Renamed"]; cfg.Host != "new.test" || cfg.Pass != "replacement" {
		t.Fatal("settings changes after replacing a password were lost")
	}
}

func TestSettingsRenamePreservesOptionsAndCredentials(t *testing.T) {
	store := NewNetFoxVFS(filepath.Join(t.TempDir(), "NetFox.json"))
	ctx := context.Background()
	if err := store.SaveConfig("original", NetFoxConfig{Type: "sftp", Host: "example.test", Pass: "secret", Options: map[string]string{"future": "keep"}}); err != nil {
		t.Fatal(err)
	}
	p := &settingsProvider{store: store}
	d, err := p.Begin(ctx)
	if err != nil {
		t.Fatal(err)
	}
	defer d.Close()
	for _, name := range []string{"renamed", "again"} {
		d.Records["netfox.connections"][0].Values["netfox.Name"] = name
		if r := d.Commit(ctx); len(r.Errors) > 0 {
			t.Fatal(r.Errors)
		}
		cfg := store.getConfigs()[name]
		if cfg.Options["future"] != "keep" || cfg.Pass != "secret" {
			t.Fatal("rename lost hidden options or credentials")
		}
	}
	if err := store.SaveConfig("other", NetFoxConfig{Type: "ftp", Host: "elsewhere"}); err != nil {
		t.Fatal(err)
	}
	d.Records["netfox.connections"][0].Values["netfox.Host"] = "changed"
	if r := d.Commit(ctx); len(r.Errors) == 0 || !d.Dirty("netfox.connections") {
		t.Fatal("concurrent update was overwritten")
	}
}

func TestSettingsPreservesBothSSHImportAndSecondHopPreferences(t *testing.T) {
	store := NewNetFoxVFS(filepath.Join(t.TempDir(), "NetFox.json"))
	provider := &settingsProvider{store: store}
	fields := map[string]bool{}
	for _, field := range provider.Catalog().Fields {
		fields[field.ID] = true
	}
	const secondHop = "netfox.AllowServerToServerPasswordAuth"
	if !fields[importSSHProfilesSettingID] || !fields[secondHop] {
		t.Fatalf("missing merged settings: %v", fields)
	}
	draft, err := provider.Begin(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	defer draft.Close()
	for _, values := range [][2]string{{"false", "true"}, {"true", "false"}} {
		draft.Values[importSSHProfilesSettingID] = values[0]
		draft.Values[secondHop] = values[1]
		if result := draft.Commit(context.Background()); len(result.Errors) != 0 {
			t.Fatal(result.Errors)
		}
		fresh, err := provider.Begin(context.Background())
		if err != nil {
			t.Fatal(err)
		}
		func(d *f4settings.Draft) {
			defer d.Close()
			if d.Values[importSSHProfilesSettingID] != values[0] || d.Values[secondHop] != values[1] {
				t.Fatalf("reopened settings = %v, want %v", d.Values, values)
			}
		}(fresh)
	}
}
