package filegroups

import (
	"fmt"
	"slices"
	"strings"
	"time"
	"unicode"

	"github.com/unxed/f4/vfs"
)

// IconName is the portable, case-independent filename of a group's artwork.
// Display names remain editable; renderers never derive policy from filenames.
func IconName(name string) string {
	parts := strings.FieldsFunc(strings.ToLower(name), func(r rune) bool {
		return !unicode.IsLetter(r) && !unicode.IsDigit(r)
	})
	return strings.Join(parts, "-")
}

// IconReferences resolves the artwork declared by one group without
// requiring a sample file or evaluating its matching conditions.
func (g Group) IconReferences(themes []ThemeSet) (map[string]IconReference, error) {
	byID := make(map[string]ThemeSet, len(themes))
	for _, set := range themes {
		byID[set.ID] = set
	}
	return groupIconReferences(g, byID)
}

func groupIconReferences(g Group, themes map[string]ThemeSet) (map[string]IconReference, error) {
	icons := make(map[string]IconReference)
	for key, raw := range g.Fields {
		if catalog, ok := strings.CutPrefix(key, "Icon."); ok {
			ref, err := ParseIconReference(raw)
			if err != nil {
				return nil, fmt.Errorf("group %s: %w", g.ID, err)
			}
			icons[catalog] = ref
		}
	}
	if raw := g.Fields["Icon"]; raw != "" {
		if _, found := icons["*"]; !found {
			icons["*"], _ = ParseIconReference(raw)
		}
	}
	addGroupIcons(g, themes, icons)
	return icons, nil
}

func addGroupIcons(g Group, themes map[string]ThemeSet, icons map[string]IconReference) {
	if g.Fields["Icons.Enabled"] == "false" || g.Fields["Icons.Enabled"] == "0" {
		return
	}
	key := IconName(g.Label())
	for _, set := range themes {
		if !booleanValue(set.Fields["GroupIcons"], false) {
			continue
		}
		catalog := set.Catalog()
		if _, canonical := themes[catalog]; canonical && set.ID != catalog {
			continue
		}
		if _, explicit := icons[catalog]; explicit {
			continue
		}
		for _, asset := range strings.Split(set.Fields["CatalogAssets"], ",") {
			if key != "" && asset == key {
				icons[catalog] = IconReference{Kind: "asset", Value: key}
				break
			}
		}
	}
}

func (g compiledGroup) iconsEnabled() bool {
	return g.group.Fields["Enabled"] != "false" && g.group.Fields["Enabled"] != "0" &&
		g.group.Fields["Icons.Enabled"] != "false" && g.group.Fields["Icons.Enabled"] != "0" &&
		(g.group.Enabled("Icons") || len(g.icons) > 0)
}

// ParseIconReference accepts legacy URLs as well as typed references. Keeping
// interpretation here prevents frontends from treating a filename as policy.
func ParseIconReference(raw string) (IconReference, error) {
	if raw == "apk:launcher" || raw == "ipk:launcher" {
		return IconReference{Kind: strings.TrimSuffix(raw, ":launcher"), Value: "launcher"}, nil
	}
	if raw == "system:file" {
		return IconReference{Kind: "system", Value: "file"}, nil
	}
	if raw == "" || raw == "none" {
		return IconReference{Kind: "none"}, nil
	}
	kind, value, found := strings.Cut(raw, ":")
	if found && (kind == "asset" || kind == "native" || kind == "file") {
		if value == "" {
			return IconReference{}, fmt.Errorf("empty %s icon reference", kind)
		}
		return IconReference{Kind: kind, Value: value}, nil
	}
	// Existing highlight.ini icons include local paths and qrc/image URLs.
	return IconReference{Kind: "file", Value: raw}, nil
}

// Insert a package rule once before the navigation/file fallbacks. Keep custom
// rules ahead of it and leave deliberately empty snapshots alone.
func withPackageIcons(groups, defaults []Group, id string) []Group {
	at, enabled := len(groups), false
	for i, g := range groups {
		switch g.ID {
		case id:
			return groups
		case "type.files":
			enabled = g.Enabled("Icons")
			at = min(i, at)
		case "type.parent-folder", "type.folders":
			at = min(i, at)
		}
	}
	if enabled {
		for _, g := range defaults {
			if g.ID == id {
				return slices.Insert(groups, at, g.Clone())
			}
		}
	}
	return groups
}

// IconChoices returns the first applicable choice for each theme independently.
// Masks and references are compiled once; no catalog or filesystem is read.
func (s *Snapshot) IconChoices(item *vfs.VFSItem, known bool, now time.Time) map[string]IconChoice {
	choices := map[string]IconChoice{}
	if s == nil || item == nil {
		return choices
	}
	input := newMatchInput(item)
	for order := range s.groups {
		g := &s.groups[order]
		if !g.useIcons || len(g.icons) == 0 || !g.predicate.match(&input, known, now) {
			continue
		}
		for theme, reference := range g.icons {
			if _, found := choices[theme]; found {
				continue
			}
			choices[theme] = IconChoice{Order: order, GroupID: g.group.ID, Reference: reference, OverrideNative: g.group.Fields["OverrideNativeIcon"] == "true" || g.group.Fields["OverrideNativeIcon"] == "1"}
		}
	}
	return choices
}
