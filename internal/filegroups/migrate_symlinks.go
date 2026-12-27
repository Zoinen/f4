package filegroups

import (
	"slices"
	"strings"
)

// Insert the new artwork ahead of the stock folder fallback only. Preserve
// custom icons and the ordering of all user rules.
func withFolderSymlinkIcons(groups, defaults []Group) []Group {
	const id = "type.folder-symlink"
	if slices.ContainsFunc(groups, func(g Group) bool { return g.ID == id }) {
		return groups
	}
	i := slices.IndexFunc(groups, func(g Group) bool { return g.ID == "type.folders" })
	if i < 0 {
		return groups
	}
	folder := groups[i]
	if folder.Fields["Factory"] != "true" || !folder.Enabled("Icons") || folder.Label() != "Folders" ||
		folder.IconTheme() != "" || folder.Fields["Icon"] != "" || folder.Fields["IncludeAttributes"] != "Directory" {
		return groups
	}
	for k := range folder.Fields {
		if strings.HasPrefix(k, "Icon.") {
			return groups
		}
	}
	for _, g := range defaults {
		if g.ID == id {
			return slices.Insert(groups, i, g.Clone())
		}
	}
	return groups
}

// Upgrade both generations of the factory link rule while respecting explicit
// opt-outs and customized predicates.
func migrateSymlinkHighlight(groups []Group, colors, defaults []ColorTheme) bool {
	i := slices.IndexFunc(groups, func(g Group) bool { return g.ID == "attribute.symlink" })
	if i < 0 || len(defaults) == 0 {
		return false
	}
	link := groups[i]
	const toggle = "Highlight.ColorizeFileName"
	const keepIcon = "Highlight.KeepIconColor"
	if _, set := link.Fields[keepIcon]; set || link.Fields["Factory"] != "true" ||
		link.Label() != "Symbolic Links" || link.IconTheme() != "" ||
		!booleanValue(link.Fields["Enabled"], true) || !booleanValue(link.Fields["Highlight.Enabled"], true) ||
		link.Fields["Mark"] != "" || link.Enabled("Icons") || link.Enabled("Sort") || len(link.Commands) != 0 {
		return false
	}
	fields := link.Highlighting("").Fields
	if fields["IncludeAttributes"] != "Symlink" || booleanValue(fields["UseDefaults"], false) ||
		booleanValue(fields["ContinueProcessing"], false) {
		return false
	}
	for _, k := range HighlightConditionKeys {
		if k != "IncludeAttributes" && k != "MaskSyntax" && k != "Case" && fields[k] != "" {
			return false
		}
	}

	const normal = "Color.symbolic-links.NormalColor"
	if value, set := link.Fields[toggle]; set {
		if !booleanValue(value, false) {
			return false
		}
		link.Fields[keepIcon] = "true"
		return true
	}
	updates := make(map[int]string)
	for j, theme := range colors {
		old := theme.Colors(link.Label())
		switch theme.ID {
		case "current":
			// Radiola also provided a marked colour. Keep it intact.
			if len(old) != 4 || old["CursorColor"] != "" || old["SelectedCursorColor"] != "" ||
				(old["SelectedColor"] != "" && old["SelectedColor"] != "foreground:#ec6a2c") ||
				(old["NormalColor"] != "foreground:#66D9EF" && old["NormalColor"] != "foreground:#34E2E2") {
				return false
			}
		case "zoin":
			if len(old) != 0 {
				return false
			}
		default:
			continue
		}
		for _, standard := range defaults {
			if standard.ID == theme.ID && standard.Fields[normal] != "" {
				updates[j] = standard.Fields[normal]
			}
		}
	}
	if len(updates) == 0 {
		return false
	}
	for j, color := range updates {
		colors[j].Fields[normal] = color
	}
	link.Fields[toggle] = "true"
	link.Fields[keepIcon] = "true"

	// Only move from the old factory position. Keep user rules ahead of
	// the type rules and preserve any manually chosen link position.
	if i > 0 && (groups[i-1].ID == "type.scripts" || groups[i-1].ID == "type.ipk-packages") &&
		i+1 < len(groups) && strings.HasPrefix(groups[i+1].ID, "attribute.hidden-") {
		first := i
		for first > 0 && groups[first-1].Fields["Factory"] == "true" && strings.HasPrefix(groups[first-1].ID, "type.") {
			first--
		}
		copy(groups[first+1:i+1], groups[first:i])
		groups[first] = link
	}
	return true
}
