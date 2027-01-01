package netfox

import (
	"context"
	"maps"
	"path/filepath"
	"reflect"
	"sort"
	"strconv"
	"strings"

	"github.com/unxed/f4/sdk/f4settings"
)

type settingsProvider struct{ store *NetFoxVFS }

// Rewrapping a password or replacing previously unreadable bytes updates
// storage bookkeeping. Compare the settings and any still-unreadable bytes.
func equalConnectionSettings(a, b NetFoxConfig) bool {
	settings := func(c NetFoxConfig) NetFoxConfig {
		c.needsPasswordMigration = false
		if c.Pass != "" {
			c.unreadablePass = ""
		}
		if c.ProxyPass != "" {
			c.unreadableProxyPass = ""
		}
		return c
	}
	return reflect.DeepEqual(settings(a), settings(b))
}

func newSettingsProvider() *settingsProvider {
	return &settingsProvider{store: NewNetFoxVFS(netFoxConnectionsPath())}
}
func (p *settingsProvider) Catalog() f4settings.Catalog {
	defs := []struct {
		name, label, description string
		kind                     f4settings.Kind
	}{
		{"Name", "Connection name", "Name shown in the NetFox connection list.", f4settings.String},
		{"Type", "Protocol", "FTP, SFTP or FISH connection protocol.", f4settings.ChoiceKind},
		{"Host", "Server", "Hostname or address of the remote server.", f4settings.String},
		{"Port", "Port", "Server port; an empty value uses the protocol default.", f4settings.String},
		{"User", "Username", "Login name sent to the server.", f4settings.String},
		{"Pass", "Password", "Server login password. Values are excluded from search.", f4settings.Secret},
		{"KeyPath", "SSH private key", "Private-key file used for SFTP or FISH authentication.", f4settings.Path},
		{"Path", "Start folder", "Folder on the server the connection opens in. Empty: the home folder.", f4settings.String},
		{"Timeout", "Connection timeout (seconds)", "Connection timeout in seconds; the default is 15.", f4settings.String},
		{"Codepage", "Filename encoding", "Filename codepage used by FTP and SFTP. FISH does not consume this field.", f4settings.String},
		{"Passive", "FTP passive mode", "Use passive FTP data connections instead of active connections.", f4settings.Boolean},
		{"ProxyMode", "Connection proxy", "Inherit f4's global proxy or override it for this connection.", f4settings.ChoiceKind},
		{"ProxyHost", "Proxy host", "Hostname or address of this connection's explicit proxy.", f4settings.String},
		{"ProxyPort", "Proxy port", "Port of this connection's explicit proxy.", f4settings.String},
		{"ProxyUser", "Proxy username", "Username for proxy authentication.", f4settings.String},
		{"ProxyPass", "Proxy password", "Password for proxy authentication; excluded from search.", f4settings.Secret},
	}
	var fields []f4settings.Field
	for _, def := range defs {
		f := f4settings.Scalar("netfox."+def.name, "network", "NetFox connections", def.label, def.description, def.kind)
		switch def.name {
		case "Port", "ProxyPort":
			f.InputWidth = 6
		case "Type":
			// Filtered by what registry.go actually has a handler for, not
			// hardcoded: a lite build (f4#1178, part 3) registers fish+
			// alone, and offering FTP or SFTP as a choice there would save
			// a connection nothing can open.
			var specs []string
			if _, ok := handlers["ftp"]; ok {
				specs = append(specs, "ftp:FTP")
			}
			if _, ok := handlers["sftp"]; ok {
				specs = append(specs, "sftp:SFTP")
			}
			if _, ok := handlers["scp"]; ok {
				specs = append(specs, "scp:SCP")
			}
			if _, ok := handlers["smb"]; ok {
				specs = append(specs, "smb:SMB")
			}
			if _, ok := handlers["fish+"]; ok {
				specs = append(specs, "fish:FISH")
			}
			f.Choices = f4settings.Choices(specs...)
		case "ProxyMode":
			f.Choices = f4settings.Choices("0:Inherit f4", "1:System", "2:Direct", "3:HTTP", "4:SOCKS5")
		case "Codepage":
			f.Default = "65001"
			f.InputWidth = 6
		case "Timeout":
			f.Default = "15"
			f.InputWidth = 10
		case "Passive":
			f.Default = "true"
		}
		fields = append(fields, f)
	}
	allowS2SPassword := f4settings.Scalar("netfox.AllowServerToServerPasswordAuth",
		"network", "NetFox connections",
		"Password auth for server-to-server transfers",
		"Let f4 use a saved connection's password to authenticate the second hop of a server-to-server copy or move, instead of requiring SSH keys or agent access. Off by default: this exposes that password to the other server.",
		f4settings.Boolean)
	return f4settings.Catalog{
		ID:         "netfox",
		Categories: []f4settings.Category{{ID: "network", Label: f4settings.Text{English: "Network & connections"}}},
		Fields: []f4settings.Field{{
			ID:          importSSHProfilesSettingID,
			Category:    "network",
			Group:       "NetFox",
			Label:       f4settings.Text{English: "Import OpenSSH profiles"},
			Description: f4settings.Text{English: "Show named profiles from ~/.ssh/config in the NetFox connection list and use their host, user, port, and identity settings."},
			Kind:        f4settings.Boolean,
			Default:     "true",
			Timing:      "Apply",
		}, allowS2SPassword},
		Collections: []f4settings.Collection{{ID: "netfox.connections", Category: "network", Group: "NetFox connections", Label: f4settings.Text{English: "NetFox connections"}, Description: f4settings.Text{English: "Saved FTP, SFTP and FISH connections. Proxy overrides are edited inline. Apply saves; opening a connection remains a separate command."}, Fields: fields, NameField: "netfox.Name"}},
	}
}
func (p *settingsProvider) Begin(context.Context) (*f4settings.Draft, error) {
	p.store.mu.Lock()
	initial, err := p.store.readConfigsLocked()
	preferences, preferencesErr := p.store.readPreferencesLocked()
	p.store.mu.Unlock()
	if err != nil {
		return nil, err
	}
	if preferencesErr != nil {
		return nil, preferencesErr
	}
	initialImportSSHProfiles := true
	if preferences.ImportSSHProfiles != nil {
		initialImportSSHProfiles = *preferences.ImportSSHProfiles
	}
	// Derived from p.store's own path, rather than the global
	// vfs.CustomConfigDir, so a test that hands settingsProvider a
	// throwaway store (see settings_center_test.go) gets an equally
	// isolated behavior file for free.
	behaviorPath := filepath.Join(filepath.Dir(p.store.path), "NetFoxBehavior.json")
	initialBehavior := readS2SBehaviorSettingsAt(behaviorPath)
	catalog := p.Catalog()
	fields := catalog.Collections[0].Fields
	var names []string
	for name := range initial {
		names = append(names, name)
	}
	sort.Strings(names)
	records := []f4settings.Record{}
	for _, name := range names {
		cfg := initial[name]
		values := map[string]string{}
		for _, f := range fields {
			if f.ID != "netfox.Name" && f.ID != "netfox.Passive" {
				values[f.ID] = f4settings.StructValue(cfg, f.ID)
			}
		}
		values["netfox.Name"] = name
		values["netfox.Passive"] = "true"
		if cfg.Options["Passive"] == "false" {
			values["netfox.Passive"] = "false"
		}
		records = append(records, f4settings.Record{ID: name, Values: values})
	}
	d := f4settings.NewDraft(map[string]string{
		importSSHProfilesSettingID:               strconv.FormatBool(initialImportSSHProfiles),
		"netfox.AllowServerToServerPasswordAuth": strconv.FormatBool(initialBehavior.AllowServerToServerPasswordAuth),
	}, map[string][]f4settings.Record{"netfox.connections": records})
	readImportSSHProfiles := func() (bool, error) {
		value, ok := d.Values[importSSHProfilesSettingID]
		if !ok {
			return initialImportSSHProfiles, nil
		}
		return strconv.ParseBool(value)
	}
	build := func() (map[string]NetFoxConfig, error) {
		result := map[string]NetFoxConfig{}
		for _, r := range d.Records["netfox.connections"] {
			name := strings.TrimSpace(r.Values["netfox.Name"])
			if name == "" || strings.ContainsAny(name, "/\\\r\n") {
				return nil, f4settings.Error("enter a valid connection name")
			}
			if _, ok := result[name]; ok {
				return nil, f4settings.Error("duplicate connection name %s", name)
			}
			oldName := r.ID
			for _, old := range d.BaselineRecords["netfox.connections"] {
				if old.ID == r.ID {
					oldName = old.Values["netfox.Name"]
					break
				}
			}
			cfg := initial[oldName]
			opts := map[string]string{}
			for k, v := range cfg.Options {
				opts[k] = v
			}
			cfg.Options = opts
			for _, f := range fields {
				if f.ID == "netfox.Name" || f.ID == "netfox.Passive" {
					continue
				}
				if err := f4settings.SetStructValue(&cfg, f.ID, r.Values[f.ID]); err != nil {
					return nil, err
				}
			}
			cfg.Options["Passive"] = r.Values["netfox.Passive"]
			result[name] = cfg
		}
		return result, nil
	}
	d.ValidateFunc = func(*f4settings.Draft) map[string]error {
		_, err := build()
		if _, settingsErr := readImportSSHProfiles(); err == nil {
			err = settingsErr
		}
		if err != nil {
			return map[string]error{"netfox.connections": err}
		}
		return nil
	}
	d.CommitFunc = func(ctx context.Context, d *f4settings.Draft) f4settings.Result {
		var applied []string
		if d.Dirty("netfox.AllowServerToServerPasswordAuth") {
			current := readS2SBehaviorSettingsAt(behaviorPath)
			if current != initialBehavior {
				return f4settings.Result{Errors: map[string]error{
					"netfox.AllowServerToServerPasswordAuth": f4settings.Error("NetFox behavior changed outside Settings Center; reopen before saving"),
				}}
			}
			next := current
			next.AllowServerToServerPasswordAuth = d.Values["netfox.AllowServerToServerPasswordAuth"] == "true"
			if err := writeS2SBehaviorSettingsAt(behaviorPath, next); err != nil {
				return f4settings.Result{Errors: map[string]error{"netfox.AllowServerToServerPasswordAuth": err}}
			}
			initialBehavior = next
			applied = append(applied, "netfox.AllowServerToServerPasswordAuth")
		}
		next, err := build()
		nextImportSSHProfiles, settingsErr := readImportSSHProfiles()
		if err == nil {
			err = settingsErr
		}
		if err == nil {
			err = ctx.Err()
		}
		if err == nil {
			p.store.mu.Lock()
			currentPreferences, preferencesErr := p.store.readPreferencesLocked()
			p.store.mu.Unlock()
			if preferencesErr != nil {
				err = preferencesErr
			} else {
				currentImportSSHProfiles := true
				if currentPreferences.ImportSSHProfiles != nil {
					currentImportSSHProfiles = *currentPreferences.ImportSSHProfiles
				}
				if currentImportSSHProfiles != initialImportSSHProfiles && currentImportSSHProfiles != nextImportSSHProfiles {
					err = f4settings.Error("OpenSSH profile import changed outside Settings Center; reopen before saving")
				}
			}
		}
		if err == nil && (d.Dirty(importSSHProfilesSettingID) || nextImportSSHProfiles != initialImportSSHProfiles) {
			err = p.store.savePreferences(netFoxPreferences{ImportSSHProfiles: &nextImportSSHProfiles})
		}
		if err == nil {
			err = p.store.updateConfigs(func(current map[string]NetFoxConfig) error {
				if !maps.EqualFunc(current, initial, equalConnectionSettings) {
					return f4settings.Error("connections changed outside Settings Center; reopen before saving")
				}
				for k := range current {
					delete(current, k)
				}
				for k, v := range next {
					current[k] = v
				}
				return nil
			})
		}
		if err != nil {
			return f4settings.Result{Errors: map[string]error{"netfox.connections": err}}
		}
		initial = next
		initialImportSSHProfiles = nextImportSSHProfiles
		if d.Dirty(importSSHProfilesSettingID) {
			applied = append(applied, importSSHProfilesSettingID)
		}
		if d.Dirty("netfox.connections") {
			applied = append(applied, "netfox.connections")
		}
		return f4settings.Result{Applied: applied}
	}
	return d, nil
}
