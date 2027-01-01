package panel

import (
	"fmt"
	"path/filepath"
	"strconv"
	"strings"

	"github.com/unxed/f4/internal/action"
	"github.com/unxed/f4/internal/commandref"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/filemask"
	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/vfs"
)

type MenuCommandSource struct {
	Label   string
	Command filemenu.Command
	Records []commandref.Record
}

func saveMenuReferenceIndex(path string, items []UserMenuItem) error {
	return commandref.Save("menu:"+path, menuReferenceRecords(items))
}
func MenuReferenceIDs(path string, items []UserMenuItem) []commandref.Record {
	return commandref.Load("menu:"+path, menuReferenceRecords(items))
}
func AssociationReferenceIDs(path string, items []FileAssoc) []commandref.Record {
	return commandref.Load("association:"+path, associationReferenceRecords(items))
}

func menuReferenceRecords(items []UserMenuItem) []commandref.Record {
	var out []commandref.Record
	var walk func([]UserMenuItem, string)
	walk = func(items []UserMenuItem, parent string) {
		for _, it := range items {
			anchor := parent + "/" + it.HotKey + ":" + it.Label
			out = append(out, commandref.Record{Anchor: anchor, Fingerprint: commandref.Fingerprint(strings.Join(it.Commands, "\n"))})
			walk(it.Submenu, anchor)
		}
	}
	walk(items, "")
	return out
}

func associationReferenceRecords(items []FileAssoc) []commandref.Record {
	var out []commandref.Record
	for _, it := range items {
		out = append(out, commandref.Record{Anchor: it.Mask + ":" + it.Description, Fingerprint: commandref.Fingerprint(strings.Join(it.Commands[:], "\n"))})
	}
	return out
}

// ContextMenuCommandSources lists references, never copied command bodies.
func ContextMenuCommandSources(pf *PanelsFrame) []MenuCommandSource {
	var result []MenuCommandSource
	for _, cmd := range plughost.PluginCommandsSnapshot(vfs.PluginCommandPanel, pf) {
		result = append(result, MenuCommandSource{Label: "Plugin / " + plughost.PluginCommandDisplayLabel(cmd), Command: filemenu.Command{Kind: "plugin", Record: cmd.ID}})
	}
	for _, a := range action.AllSorted() {
		if a.Area != "Shell" && a.Area != "Common" {
			continue
		}
		if a.Visible != nil && !a.Visible() {
			continue
		}
		result = append(result, MenuCommandSource{Label: "F4 / " + a.DisplayLabel(), Command: filemenu.Command{Kind: "action", Record: a.Name}})
	}
	paths := []string{MainMenuFilePath()}
	if exe, err := config.Executable(); err == nil {
		paths = append(paths, filepath.Join(filepath.Dir(exe), FarMenuFileName))
	}
	if pf != nil && pf.GetActivePanel() != nil {
		if local, ok := FindLocalFarMenu(pf.GetActivePanel().Vfs.GetPath()); ok {
			paths = append(paths, local)
		}
	}
	seen := map[string]bool{}
	for _, path := range paths {
		if seen[path] {
			continue
		}
		seen[path] = true
		items, err := loadReferencedMenu(path)
		if err != nil {
			continue
		}
		records := commandref.Load("menu:"+path, menuReferenceRecords(items))
		index := 0
		var walk func([]UserMenuItem)
		walk = func(items []UserMenuItem) {
			for _, it := range items {
				record := records[index]
				index++
				if !it.IsSeparator() && !it.IsSubmenu() {
					result = append(result, MenuCommandSource{Label: "F2 / " + it.Label, Command: filemenu.Command{Kind: "usermenu", Source: commandref.Source(path), Record: record.ID}, Records: records})
				}
				walk(it.Submenu)
			}
		}
		walk(items)
	}
	path := AssociationsFilePath()
	associations, err := LoadAssociations(path)
	if err == nil {
		records := commandref.Load("association:"+path, associationReferenceRecords(associations))
		for i, a := range associations {
			for _, slot := range []AssocKind{AssocExecute, AssocView, AssocEdit} {
				if a.Enabled[slot] && a.Commands[slot] != "" {
					result = append(result, MenuCommandSource{Label: "Association / " + a.Description + " / " + AssocKeyName[slot], Command: filemenu.Command{Kind: "association", Source: commandref.Source(path), Record: records[i].ID, Slot: strconv.Itoa(int(slot))}, Records: records})
				}
			}
		}
	}
	return result
}

func loadReferencedMenu(path string) ([]UserMenuItem, error) {
	if filepath.Clean(path) == filepath.Clean(MainMenuFilePath()) {
		return LoadMainMenu(path)
	}
	return LoadFarMenuFile(path)
}

// ResolveContextMenuCommand reloads the concrete source on every opening.
func ResolveContextMenuCommand(command filemenu.Command, names []string) (string, []string, bool) {
	command.Source = commandref.Path(command.Source)
	switch command.Kind {
	case "plugin":
		pf := FindPanelsFrameAnyScreen()
		if pf == nil {
			return "", nil, false
		}
		for _, cmd := range plughost.PluginCommandsSnapshot(vfs.PluginCommandPanel, pf) {
			if cmd.ID == command.Record {
				return plughost.PluginCommandDisplayLabel(cmd), nil, cmd.Enabled == nil || cmd.Enabled(pf)
			}
		}
	case "inline":
		return "", command.Lines, len(command.Lines) > 0
	case "submenu":
		return "", nil, true
	case "action":
		for _, a := range action.AllSorted() {
			if a.Name == command.Record {
				return a.DisplayLabel(), nil, (a.Visible == nil || a.Visible()) && (a.Enabled == nil || a.Enabled())
			}
		}
	case "usermenu":
		items, err := loadReferencedMenu(command.Source)
		if err != nil {
			return "", nil, false
		}
		records := commandref.Load("menu:"+command.Source, menuReferenceRecords(items))
		index := 0
		var label string
		var lines []string
		found := false
		var walk func([]UserMenuItem)
		walk = func(items []UserMenuItem) {
			for _, it := range items {
				id := records[index].ID
				index++
				if id == command.Record && !it.IsSubmenu() && !it.IsSeparator() {
					label = it.Label
					lines = it.Commands
					found = true
				}
				walk(it.Submenu)
			}
		}
		walk(items)
		return label, lines, found
	case "association":
		items, err := LoadAssociations(command.Source)
		if err != nil {
			return "", nil, false
		}
		records := commandref.Load("association:"+command.Source, associationReferenceRecords(items))
		slot, err := strconv.Atoi(command.Slot)
		if err != nil || slot < 0 || slot >= AssocKindCount {
			return "", nil, false
		}
		for i, it := range items {
			if records[i].ID != command.Record {
				continue
			}
			for _, name := range names {
				if !filemask.Match(name, it.Mask, true) {
					return it.Description, nil, false
				}
			}
			return it.Description, []string{it.Commands[slot]}, it.Enabled[slot] && it.Commands[slot] != ""
		}
	}
	return "", nil, false
}

func TrackContextMenuReference(command filemenu.Command) error {
	command.Source = commandref.Path(command.Source)
	switch command.Kind {
	case "usermenu":
		items, err := loadReferencedMenu(command.Source)
		if err != nil {
			return nil
		}
		return commandref.Track("menu:"+command.Source, menuReferenceRecords(items))
	case "association":
		items, err := LoadAssociations(command.Source)
		if err != nil {
			return nil
		}
		return commandref.Track("association:"+command.Source, associationReferenceRecords(items))
	}
	return nil
}

func (s *fileMenuSelection) invokeCustom(command filemenu.Command) {
	if !s.valid() || !s.activate() {
		return
	}
	s.owner.ActiveIdx = s.index
	defer s.bindCommandTarget()()
	_, lines, ok := ResolveContextMenuCommand(command, s.names)
	if !ok {
		showFileMenuError(fmt.Sprintf("Referenced command is no longer available: %s", command.Record))
		return
	}
	if command.Kind == "action" {
		if a, ok := action.Lookup(command.Record); ok && a.Handler != nil {
			a.Handler()
		}
		return
	}
	if command.Kind == "plugin" {
		plughost.ExecutePluginCommand(vfs.PluginCommandPanel, command.Record, s.owner)
		return
	}
	executeMenuCommandsSnapshot(s.owner, lines, s.subst)
}
