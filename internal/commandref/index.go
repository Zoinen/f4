// Package commandref preserves source-record identities without changing the
// Far-compatible files that contain user menus and file associations.
package commandref

import (
	"crypto/rand"
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync"

	"github.com/unxed/f4/internal/config"
)

type Record struct{ ID, Anchor, Fingerprint string }
type Index map[string][]Record

var indexMu sync.Mutex

func Fingerprint(value string) string { return fmt.Sprintf("%x", sha256.Sum256([]byte(value))) }
func indexPath() string {
	return filepath.Join(config.GetF4ConfigDir(), "settings", "command_ids.json")
}

// Source uses portable locators for profile/executable-owned menus and pins
// other sources to their concrete absolute path.
func Source(path string) string {
	for _, root := range []struct{ prefix, dir string }{{"profile:", config.GetF4ConfigDir()}, {"binary:", executableDir()}} {
		if root.dir == "" {
			continue
		}
		rel, err := filepath.Rel(root.dir, path)
		if err == nil && rel != ".." && !strings.HasPrefix(rel, ".."+string(filepath.Separator)) && !filepath.IsAbs(rel) {
			return root.prefix + filepath.ToSlash(rel)
		}
	}
	return filepath.Clean(path)
}
func executableDir() string {
	exe, err := config.Executable()
	if err != nil {
		return ""
	}
	return filepath.Dir(exe)
}
func Path(source string) string {
	if strings.HasPrefix(source, "profile:") {
		return filepath.Join(config.GetF4ConfigDir(), filepath.FromSlash(strings.TrimPrefix(source, "profile:")))
	}
	if strings.HasPrefix(source, "binary:") {
		return filepath.Join(executableDir(), filepath.FromSlash(strings.TrimPrefix(source, "binary:")))
	}
	return source
}
func sourceKey(source string) string {
	for _, kind := range []string{"menu:", "association:"} {
		if strings.HasPrefix(source, kind) {
			return kind + Source(Path(strings.TrimPrefix(source, kind)))
		}
	}
	return source
}

// Assign reuses explicit IDs and unique source anchors/content fingerprints.
// It never guesses by row number after an external file edit.
func Assign(source string, previous, current []Record) []Record {
	result := append([]Record(nil), current...)
	anchors, fingerprints := map[string]int{}, map[string]int{}
	for _, r := range current {
		anchors[r.Anchor]++
		fingerprints[r.Fingerprint]++
	}
	used := map[string]bool{}
	for i, r := range result {
		if r.ID == "" {
			for _, key := range []string{"anchor", "fingerprint"} {
				var found []Record
				for _, p := range previous {
					if key == "anchor" && anchors[r.Anchor] == 1 && p.Anchor == r.Anchor || key == "fingerprint" && fingerprints[r.Fingerprint] == 1 && p.Fingerprint == r.Fingerprint {
						found = append(found, p)
					}
				}
				if len(found) == 1 && !used[found[0].ID] {
					r.ID = found[0].ID
					break
				}
			}
		}
		if r.ID == "" {
			// An ambiguous record gets an ephemeral identity and cannot silently
			// acquire an old reference after another record is removed/reordered.
			if anchors[r.Anchor] > 1 {
				r.ID = rand.Text()
			} else {
				r.ID = Fingerprint(source + "\x00" + r.Anchor)
			}
		}
		if used[r.ID] {
			r.ID = rand.Text()
		}
		used[r.ID] = true
		result[i] = r
	}
	return result
}

func readIndex() (Index, error) {
	data, err := os.ReadFile(indexPath())
	if os.IsNotExist(err) {
		return Index{}, nil
	}
	if err != nil {
		return nil, err
	}
	var index Index
	err = json.Unmarshal(data, &index)
	if index == nil {
		index = Index{}
	}
	return index, err
}

func Load(source string, current []Record) []Record {
	source = sourceKey(source)
	indexMu.Lock()
	defer indexMu.Unlock()
	index, _ := readIndex()
	return Assign(source, index[source], current)
}

func Save(source string, current []Record) error {
	return save(source, current, false)
}

// Track enrolls a source only when a reference to it is saved. Ordinary source
// edits therefore do not create metadata for unrelated menus or test fixtures.
func Track(source string, current []Record) error { return save(source, current, true) }

func save(source string, current []Record, track bool) error {
	source = sourceKey(source)
	indexMu.Lock()
	defer indexMu.Unlock()
	index, err := readIndex()
	if err != nil {
		return err
	}
	if _, ok := index[source]; !ok && !track {
		return nil
	}
	index[source] = Assign(source, index[source], current)
	data, err := json.MarshalIndent(index, "", "  ")
	if err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(indexPath()), 0700); err != nil {
		return err
	}
	return config.WriteUserFileAtomically(indexPath(), append(data, '\n'), 0600)
}
