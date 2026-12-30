// Package devicenames persists local device nicknames in the active F4 profile.
package devicenames

import (
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"

	"github.com/rogpeppe/go-internal/lockedfile"
	"github.com/unxed/f4/internal/config"
)

type Store struct{ path string }

func New(dir, filename string) Store {
	if dir == "" {
		base, err := os.UserConfigDir()
		if err != nil {
			return Store{}
		}
		dir = filepath.Join(base, "f4")
	}
	return Store{filepath.Join(dir, filename)}
}

func (s Store) Read() (map[string]string, error) {
	names := map[string]string{}
	if s.path == "" {
		return names, nil
	}
	data, err := os.ReadFile(s.path)
	if errors.Is(err, os.ErrNotExist) {
		return names, nil
	}
	if err != nil {
		return nil, err
	}
	if err = json.Unmarshal(data, &names); err != nil {
		return nil, err
	}
	if names == nil {
		return nil, errors.New("invalid device nickname file")
	}
	return names, nil
}

func (s Store) Save(identity, name string) error {
	if identity == "" {
		return errors.New("cannot identify this device; connect and authorize it before renaming")
	}
	if s.path == "" {
		return errors.New("user configuration directory unavailable")
	}
	if err := os.MkdirAll(filepath.Dir(s.path), 0700); err != nil {
		return err
	}
	lock, err := lockedfile.OpenFile(s.path+".lock", os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return err
	}
	defer lock.Close()
	names, err := s.Read()
	if err != nil {
		return err
	}
	for id, n := range names {
		if id != identity && strings.EqualFold(name, n) {
			return fmt.Errorf("nickname %q is already used", name)
		}
	}
	names[identity] = name
	data, err := json.MarshalIndent(names, "", "  ")
	if err != nil {
		return err
	}
	return config.WriteUserFileAtomically(s.path, append(data, '\n'), 0600)
}
