package filegroups

import (
	"slices"
	"strings"
)

// Record the upgrade even when the user removes the rule before applying.
func markPlatformIcons(meta map[string]string) {
	meta["WindowsBinaryIcons"] = "1"
	meta["WindowsShortcutIcons"] = "1"
}

func withPlatformIcons(groups []Group, meta map[string]string) []Group {
	if meta["WindowsBinaryIcons"] == "" {
		groups = withBinaryIcons(groups)
	}
	if meta["WindowsShortcutIcons"] != "" {
		return groups
	}
	const id = "type.windows-shortcuts"
	at, files := len(groups), -1
	for i, g := range groups {
		switch g.ID {
		case id:
			return groups
		case "type.parent-folder", "type.folders", "type.files":
			at = min(at, i)
			if g.ID == "type.files" {
				files = i
			}
		}
	}
	if files < 0 || !groups[files].Enabled("Icons") {
		return groups
	}
	return slices.Insert(groups, at, systemIconGroup(id, "Windows shortcuts", "*.lnk"))
}

func withBinaryIcons(groups []Group) []Group {
	const id = "type.windows-binaries"
	at := len(groups)
	hasExecutables := false
	for i, g := range groups {
		switch g.ID {
		case id:
			return groups
		case "type.executables", "type.libraries":
			// Keep explicit artwork and disabled groups in saved profiles.
			if !g.Enabled("Icons") || g.Fields["Icon"] != "" {
				return groups
			}
			for key := range g.Fields {
				if strings.HasPrefix(key, "Icon.") {
					return groups
				}
			}
			hasExecutables = hasExecutables || g.ID == "type.executables"
			at = min(at, i)
		}
	}
	if !hasExecutables {
		return groups
	}
	return slices.Insert(groups, at, systemIconGroup(id, "Windows binaries", "*.exe,*.com,*.dll,*.scr,*.cpl,*.ocx,*.sys"))
}

func systemIconGroup(id, name, mask string) Group {
	return Group{ID: id, Fields: map[string]string{
		"Name": name, "Mask": mask,
		"MaskSyntax": "far", "Case": "insensitive", "ExcludeAttributes": "Directory",
		"Factory": "true", "Icons.Enabled": "true", "Icon.*": "system:file",
	}}
}
