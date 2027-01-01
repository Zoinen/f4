package netfox

import (
	"encoding/json"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"

	"github.com/rogpeppe/go-internal/lockedfile"
	"github.com/unxed/vtui"
)

// The database itself is atomically replaced. A separate lock file keeps
// a login in one F4 instance from overwriting edits made in another.
func lockConnectionStore(path string) (io.Closer, error) {
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return nil, err
	}
	return lockedfile.OpenFile(path+".lock", os.O_CREATE|os.O_RDWR, 0o600)
}

// After a successful login, upgrade only the legacy credentials actually used
// by that connection. Re-read under the writer lock: authentication may have
// taken long enough for the user to edit or remove the profile.
func migrateConnectionPasswords(path, name string, used NetFoxConfig) error {
	lock, err := lockConnectionStore(path)
	if err != nil {
		return err
	}
	defer func() { _ = lock.Close() }()

	data, err := os.ReadFile(path)
	if err != nil {
		return err
	}
	var records map[string]json.RawMessage
	if err := json.Unmarshal(data, &records); err != nil {
		return fmt.Errorf("netfox: read connections for password migration: %w", err)
	}
	record, ok := records[name]
	if !ok {
		return nil
	}
	var fields map[string]json.RawMessage
	if err := json.Unmarshal(record, &fields); err != nil {
		return err
	}

	changed := false
	for field, value := range fields {
		var expected string
		switch {
		case strings.EqualFold(field, "Pass"):
			expected = used.Pass
		case strings.EqualFold(field, "ProxyPass"):
			expected = used.ProxyPass
		default:
			continue
		}
		var stored string
		if expected == "" || json.Unmarshal(value, &stored) != nil {
			continue
		}
		plain, migrate, err := decodeStoredPassword(stored)
		if err != nil || !migrate || plain != expected {
			continue
		}
		upgraded, err := encodeStoredPassword(plain)
		if err != nil {
			return err
		}
		fields[field], err = json.Marshal(upgraded)
		if err != nil {
			return err
		}
		changed = true
	}
	if !changed {
		return nil
	}
	records[name], err = json.Marshal(fields)
	if err != nil {
		return err
	}
	data, err = json.MarshalIndent(records, "", "  ")
	if err != nil {
		return err
	}
	if err := writeNetFoxFile(path, append(data, '\n')); err != nil {
		return err
	}
	vtui.DebugLog("[FIX:netfox-credentials] upgraded saved credentials after successful login")
	return nil
}
