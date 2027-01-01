package settings

import (
	"context"
	"crypto/sha256"
	"errors"
	"fmt"
	"github.com/unxed/f4/internal/action"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"

	"github.com/unxed/f4/internal/commandref"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/sysinfo"
	"github.com/unxed/f4/sdk/f4settings"
	"github.com/unxed/f4/vfs"
)

type settingsRecordStore struct {
	collection f4settings.Collection
	path       string
	load       func() ([]f4settings.Record, error)
	save       func([]f4settings.Record) error
	revision   func(context.Context) (string, error)
	validate   func([]f4settings.Record) error
	afterSave  func([]f4settings.Record)
}
type coreRecordSettingsProvider struct{ stores []settingsRecordStore }

func recordField(id, label, description string, kind f4settings.Kind) f4settings.Field {
	return f4settings.Field{ID: id, Label: f4settings.Text{English: label, Key: "SettingsCenter." + id + ".Label"}, Description: f4settings.Text{English: description, Key: "SettingsCenter." + id + ".Description"}, Kind: kind, Timing: "Apply"}
}
func recordCollection(id, category, label, description, name string, fields []f4settings.Field) f4settings.Collection {
	return f4settings.Collection{ID: id, Category: category, Group: label, Label: f4settings.Text{English: label}, Description: f4settings.Text{English: description}, NameField: name, Fields: fields, Ordered: true}
}
func settingsFileRevision(path string) (string, error) {
	data, err := os.ReadFile(path)
	if os.IsNotExist(err) {
		return "missing", nil
	}
	if err != nil {
		return "", err
	}
	return fmt.Sprintf("%x", sha256.Sum256(data)), nil
}

func settingsFileRevisionVFS(ctx context.Context, fs vfs.VFS, path string) (string, error) {
	f, err := fs.Open(ctx, path)
	if err != nil {
		if os.IsNotExist(err) {
			return "missing", nil
		}
		return "", err
	}
	defer func() { _ = f.Close() }()
	data := make([]byte, f.Size())
	n, err := f.ReadAt(ctx, data, 0)
	if err != nil && (err != io.EOF || n != len(data)) {
		return "", err
	}
	return fmt.Sprintf("%x", sha256.Sum256(data[:n])), nil
}

func (s settingsRecordStore) fileRevision(ctx context.Context) (string, error) {
	if s.revision != nil {
		return s.revision(ctx)
	}
	return settingsFileRevision(s.path)
}

func newCoreRecordSettingsProvider() coreRecordSettingsProvider {
	p := coreRecordSettingsProvider{}
	// Keep the legacy codec available for import/export tests, but never expose
	// a second writer once the unified runtime owns association dispatch.
	if CommittedFileGroups() == nil {
		assoc := recordCollection("associations", "associations", "File associations", "Ordered filename-mask rules. Changes are staged until Apply.", "assoc.Description", []f4settings.Field{recordField("assoc.Mask", "Filename mask", "Select filenames for which this association is considered.", f4settings.String), recordField("assoc.Description", "Description", "Name shown when several associations match.", f4settings.String)})
		for _, name := range panel.AssocKeyName {
			enabled := recordField("assoc."+name+"Enabled", "Enable "+name, "Enable this association command slot. An empty command is skipped.", f4settings.Boolean)
			command := recordField("assoc."+name, name+" command", "Command dispatched for this slot, using the existing user-menu substitution machinery.", f4settings.Multiline)
			assoc.Fields = append(assoc.Fields, enabled, command)
		}
		path := panel.AssociationsFilePath()
		p.stores = append(p.stores, settingsRecordStore{collection: assoc, path: path, load: func() ([]f4settings.Record, error) {
			items, err := panel.LoadAssociations(path)
			identities := panel.AssociationReferenceIDs(path, items)
			var rows []f4settings.Record
			for i, item := range items {
				values := map[string]string{"assoc.Mask": item.Mask, "assoc.Description": item.Description}
				for j, name := range panel.AssocKeyName {
					values["assoc."+name] = item.Commands[j]
					values["assoc."+name+"Enabled"] = strconv.FormatBool(item.Enabled[j])
				}
				rows = append(rows, f4settings.Record{ID: identities[i].ID, Values: values})
			}
			return rows, err
		}, save: func(rows []f4settings.Record) error {
			var items []panel.FileAssoc
			for _, r := range rows {
				item := panel.FileAssoc{Mask: r.Values["assoc.Mask"], Description: r.Values["assoc.Description"]}
				for i, name := range panel.AssocKeyName {
					item.Commands[i] = r.Values["assoc."+name]
					item.Enabled[i] = r.Values["assoc."+name+"Enabled"] == "true"
				}
				items = append(items, item)
			}
			if err := panel.SaveAssociations(path, items); err != nil {
				return err
			}
			records := panel.AssociationReferenceIDs(path, items)
			for i := range records {
				records[i].ID = rows[i].ID
			}
			return commandref.Save("association:"+path, records)
		}})
	}
	bookmarkPath := panel.BookmarksFilePath()
	bookmarks := recordCollection("bookmarks", "drives", "Folder bookmark slots", "Ten numbered directory slots. Reordering changes the digit shortcut. Existing Far plugin metadata is retained.", "bookmark.Name", []f4settings.Field{recordField("bookmark.Path", "Folder path", "Directory path or expandable path expression for this numbered slot.", f4settings.Path)})
	bookmarks.Fixed = true
	p.stores = append(p.stores, settingsRecordStore{collection: bookmarks, path: bookmarkPath, load: func() ([]f4settings.Record, error) {
		items, err := panel.LoadBookmarks(bookmarkPath)
		var rows []f4settings.Record
		for i, item := range items {
			rows = append(rows, f4settings.Record{ID: fmt.Sprintf("bookmark:%d", i), Values: map[string]string{"bookmark.Name": fmt.Sprintf("%d: %s", i, item.Path), "bookmark.Path": item.Path, "Plugin": item.Plugin, "PluginData": item.PluginData, "PluginFile": item.PluginFile}})
		}
		return rows, err
	}, save: func(rows []f4settings.Record) error {
		if len(rows) != 10 {
			return settingsError("folder bookmarks require ten slots")
		}
		var items panel.BookmarkSet
		for i, r := range rows {
			items[i] = panel.Bookmark{Path: r.Values["bookmark.Path"], Plugin: r.Values["Plugin"], PluginData: r.Values["PluginData"], PluginFile: r.Values["PluginFile"]}
		}
		return panel.SaveBookmarks(bookmarkPath, items)
	}})
	toolVisibilityPath := panel.DriveToolsVisibilityFilePath()
	toolVisibility := recordCollection("drive-tools", "drives", "Tools & Plugins", "Choose which registered drive-menu tools are shown.", "tool.Name", []f4settings.Field{
		recordField("tool.Name", "Tool", "Registered drive-menu tool.", f4settings.String),
		recordField("tool.Enabled", "Enabled", "Show this tool in the drive menu.", f4settings.Boolean),
	})
	toolVisibility.Fixed = true
	toolVisibility.Ordered = false
	p.stores = append(p.stores, settingsRecordStore{collection: toolVisibility, path: toolVisibilityPath, load: func() ([]f4settings.Record, error) {
		disabled, err := panel.LoadDisabledDriveTools(toolVisibilityPath)
		if err != nil {
			return nil, err
		}
		hidden := map[string]bool{}
		for _, name := range disabled {
			hidden[name] = true
		}
		var rows []f4settings.Record
		for i, entry := range sysinfo.DriveRegistrySnapshot() {
			rows = append(rows, f4settings.Record{ID: fmt.Sprintf("drive-tool:%d", i), Values: map[string]string{
				"tool.Name": entry.Name, "tool.Enabled": strconv.FormatBool(!hidden[entry.Name]),
			}})
		}
		return rows, nil
	}, save: func(rows []f4settings.Record) error {
		disabled, err := panel.LoadDisabledDriveTools(toolVisibilityPath)
		if err != nil {
			return err
		}
		hidden := map[string]bool{}
		for _, name := range disabled {
			hidden[name] = true
		}
		for _, row := range rows {
			name := strings.TrimSpace(row.Values["tool.Name"])
			if name == "" {
				continue
			}
			if row.Values["tool.Enabled"] == "true" {
				delete(hidden, name)
			} else {
				hidden[name] = true
			}
		}
		var names []string
		for _, name := range disabled {
			if hidden[name] {
				names = append(names, name)
				delete(hidden, name)
			}
		}
		for _, row := range rows {
			name := strings.TrimSpace(row.Values["tool.Name"])
			if hidden[name] {
				names = append(names, name)
				delete(hidden, name)
			}
		}
		return panel.SaveDisabledDriveTools(toolVisibilityPath, names)
	}})
	menuVisibility := recordCollection("plugin-menu", "plugins", "F11 menu", "Choose which entries of the plugins menu (F11) are shown. A hidden entry keeps its hot key.", "entry.Name", []f4settings.Field{
		recordField("entry.Name", "Entry", "Entry of the F11 menu.", f4settings.String),
		recordField("entry.Enabled", "Shown", "Show this entry in the F11 menu.", f4settings.Boolean),
	})
	menuVisibility.Fixed = true
	menuVisibility.Ordered = false
	p.stores = append(p.stores, settingsRecordStore{collection: menuVisibility, path: panel.PluginMenuVisibilityFilePath(), load: func() ([]f4settings.Record, error) {
		disabled, err := panel.LoadPluginMenuHidden()
		if err != nil {
			return nil, err
		}
		hidden := map[string]bool{}
		for _, name := range disabled {
			hidden[name] = true
		}
		var rows []f4settings.Record
		for i, entry := range panel.PluginMenuEntriesSnapshot() {
			rows = append(rows, f4settings.Record{ID: fmt.Sprintf("plugin-menu:%d", i), Values: map[string]string{
				"entry.Name": action.PlainLabel(entry.Label), "entry.Action": entry.ActionName, "entry.Enabled": strconv.FormatBool(!hidden[entry.ActionName]),
			}})
		}
		return rows, nil
	}, save: func(rows []f4settings.Record) error {
		disabled, err := panel.LoadPluginMenuHidden()
		if err != nil {
			return err
		}
		hidden := map[string]bool{}
		for _, name := range disabled {
			hidden[name] = true
		}
		for _, row := range rows {
			name := strings.TrimSpace(row.Values["entry.Action"])
			if name == "" {
				continue
			}
			if row.Values["entry.Enabled"] == "true" {
				delete(hidden, name)
			} else {
				hidden[name] = true
			}
		}
		// Names already in the file keep their place, new ones follow; names
		// of plugins that are not loaded now stay, so they are still hidden
		// when the plugin returns.
		var names []string
		for _, name := range disabled {
			if hidden[name] {
				names = append(names, name)
				delete(hidden, name)
			}
		}
		for _, row := range rows {
			name := strings.TrimSpace(row.Values["entry.Action"])
			if hidden[name] {
				names = append(names, name)
				delete(hidden, name)
			}
		}
		return panel.SavePluginMenuHidden(names)
	}})
	linkPath := panel.DriveBookmarksFilePath()
	// The global hot key is the key pressed in its field (panel.GlobalHotkeyEdit),
	// as on the drive menu's Links page: typed into a text field, Ctrl+N
	// opened a workspace instead, and Capture took any key without a word.
	globalKey := recordField("link.GlobalHotkey", "Global hot key", "Opens the link from the panels without the drive menu: a key with Ctrl or Alt, or a function key, such as Ctrl+Alt+T.", f4settings.Chord)
	globalKey.InputWidth = driveLinkGlobalHotkeyWidth
	links := recordCollection("drive-links", "drives", "Drive links", "Named links shown in the drive chooser.", "link.Name", []f4settings.Field{
		recordField("link.Name", "Link name", "Display name in the drive chooser.", f4settings.String),
		recordField("link.Path", "Link path", "Directory or provider path opened by the link.", f4settings.Path),
		recordField("link.Hotkey", "Shortcut", "Far-style shortcut spelling, such as Q or CtrlF5. Capture fills it in from a key press.", f4settings.Chord),
		globalKey,
	})
	p.stores = append(p.stores, settingsRecordStore{collection: links, path: linkPath, validate: func(rows []f4settings.Record) error {
		return settingsValidateDriveLinks(linkPath, rows)
	}, load: func() ([]f4settings.Record, error) {
		items, err := panel.LoadDriveBookmarks(linkPath)
		var rows []f4settings.Record
		for i, item := range items {
			rows = append(rows, f4settings.Record{ID: fmt.Sprintf("drive-link:%d", i), Values: map[string]string{"link.Name": item.Name, "link.Path": item.Path, "link.Hotkey": item.Hotkey, "link.GlobalHotkey": item.GlobalHotkey}})
		}
		return rows, err
	}, save: func(rows []f4settings.Record) error {
		var items []panel.DriveBookmark
		for _, r := range rows {
			items = append(items, panel.DriveBookmark{Name: r.Values["link.Name"], Path: r.Values["link.Path"], Hotkey: r.Values["link.Hotkey"], GlobalHotkey: r.Values["link.GlobalHotkey"]})
		}
		return panel.SaveDriveBookmarks(linkPath, items)
	}})
	p.addUserMenuStores()
	return p
}

// settingsDriveLinkCheckedField holds, in a Drive links record, the global hot
// key the Hotkey Configurator page put there (settingsDriveLinkKeys). That
// page opens the link dialog, which checks the key against this window's
// draft of the hotkey table and may take it from a command there, so Apply
// does not refuse the key for a command it still finds in the live table.
// It is not a field: the links file never gets it.
const settingsDriveLinkCheckedField = "link.GlobalHotkeyChecked"

// settingsDriveLinkKeys is the Hotkey Configurator page's store of the
// drive-menu links (f4#2171): the Drive links of this window's draft, so the
// two pages show the same links and Apply writes them with the hotkey table.
type settingsDriveLinkKeys struct{ c *settingsCenter }

func (s settingsDriveLinkKeys) records() []f4settings.Record {
	for _, session := range s.c.sessions {
		if rows, ok := session.draft.Records["drive-links"]; ok {
			return rows
		}
	}
	return nil
}

func (s settingsDriveLinkKeys) DriveLinks() []panel.DriveBookmark {
	var links []panel.DriveBookmark
	for _, r := range s.records() {
		links = append(links, panel.DriveBookmark{Name: r.Values["link.Name"], Path: r.Values["link.Path"], Hotkey: r.Values["link.Hotkey"], GlobalHotkey: r.Values["link.GlobalHotkey"]})
	}
	return links
}

func (s settingsDriveLinkKeys) SetDriveLink(index int, link panel.DriveBookmark) error {
	rows := s.records()
	if index < 0 || index >= len(rows) {
		return nil
	}
	values := rows[index].Values
	if values == nil {
		values = map[string]string{}
		rows[index].Values = values
	}
	values["link.Name"], values["link.Path"], values["link.Hotkey"] = link.Name, link.Path, link.Hotkey
	if values["link.GlobalHotkey"] != link.GlobalHotkey {
		values["link.GlobalHotkey"] = link.GlobalHotkey
		values[settingsDriveLinkCheckedField] = link.GlobalHotkey
	}
	s.c.status = ""
	s.c.updateMatches()
	return nil
}

// settingsValidateShortcut rejects a drive-link shortcut the drive menu
// could never match. The menu compares the stored spelling against
// keymap.EventToHotkeyString of the key that was pressed, so a spelling is
// usable exactly when it survives that round trip; free text such as a
// sentence collapses to its first character and is refused (#1148).
func settingsValidateShortcut(value string) error {
	value = strings.TrimSpace(value)
	if value == "" {
		return nil
	}
	event := keymap.ParseFarKey(value)
	if event == nil || !strings.EqualFold(keymap.EventToHotkeyString(event), value) {
		return settingsError("%s is not a key: use a single key such as Q, or a chord such as CtrlF5", value)
	}
	return nil
}

// settingsValidateDriveLinks checks the links before Apply writes them. A
// global hot key (f4#2171) must be one a link can have and no two links may
// share it. A key that is new to the file must also be free: this window cannot
// ask whether to take it from a command, as the link dialog of the drive menu
// does, so it sends the user there instead. A key the file already has is not
// asked about again, nor one the link dialog of the Hotkey Configurator page
// checked (settingsDriveLinkCheckedField).
func settingsValidateDriveLinks(linkPath string, rows []f4settings.Record) error {
	saved := map[string]bool{}
	if current, err := panel.LoadDriveBookmarks(linkPath); err == nil {
		for _, link := range current {
			if key := strings.TrimSpace(link.GlobalHotkey); key != "" {
				saved[strings.ToLower(key)] = true
			}
		}
	}
	holders := map[string]string{}
	for _, r := range rows {
		if err := settingsValidateShortcut(r.Values["link.Hotkey"]); err != nil {
			return err
		}
		key := strings.TrimSpace(r.Values["link.GlobalHotkey"])
		if key == "" {
			continue
		}
		if err := settingsValidateShortcut(key); err != nil {
			return err
		}
		if !panel.DriveLinkGlobalKeyAllowed(key) {
			return settingsDriveLinkKeyRefusal(key)
		}
		name := strings.TrimSpace(r.Values["link.Name"])
		if other, taken := holders[strings.ToLower(key)]; taken {
			return settingsError("%s is the global hot key of both %q and %q", keymap.FormatKeyForUI(key), other, name)
		}
		holders[strings.ToLower(key)] = name
		if saved[strings.ToLower(key)] || strings.EqualFold(strings.TrimSpace(r.Values[settingsDriveLinkCheckedField]), key) {
			continue
		}
		if err := settingsDriveLinkKeyRefusal(key); err != nil {
			return err
		}
	}
	return nil
}

// settingsDriveLinkKeyRefusal says why key cannot become a link's global hot
// key in this window, or nil when it can: it has to be one a link can have,
// and free, since this window cannot ask whether to take it from what has it.
// Apply asks it, and so does the field the moment a key is pressed in it.
func settingsDriveLinkKeyRefusal(key string) error {
	shown := keymap.FormatKeyForUI(key)
	if !panel.DriveLinkGlobalKeyAllowed(key) {
		return settingsError("%s cannot be a global hot key: it needs Ctrl or Alt, or a function key", shown)
	}
	var names []string
	for _, owner := range panel.DriveLinkGlobalKeyOwners(key) {
		names = append(names, owner.Name)
	}
	if len(names) > 0 {
		return settingsError("%s is already used by %s: give it to the link with Ins or F4 in the drive menu, which can take it, or choose another key", shown, strings.Join(names, ", "))
	}
	return nil
}

func (p *coreRecordSettingsProvider) addUserMenuStores() {
	sources := []settingsMenuSource{{id: "main", label: "Global user menu", path: panel.MainMenuFilePath(), mode: panel.MenuModeMain}}
	if exe, err := os.Executable(); err == nil {
		sources = append(sources, settingsMenuSource{id: "binary", label: "Executable user menu", path: filepath.Join(filepath.Dir(exe), panel.FarMenuFileName), mode: panel.MenuModeFar})
	}
	dir, _ := os.Getwd()
	var localFS vfs.VFS
	if pf := panel.FindPanelsFrameAnyScreen(); pf != nil {
		if fsp, ok := pf.Panels[pf.ActiveIdx].(*panel.FileSystemPanel); ok && fsp.Vfs != nil {
			if _, ok := fsp.Vfs.(*vfs.OSVFS); ok {
				dir = fsp.Vfs.GetPath()
				localFS = fsp.Vfs
			}
		}
	}
	var local string
	var found bool
	if localFS != nil {
		local, found = panel.FindLocalFarMenuVFS(context.Background(), localFS, dir)
	} else {
		local, found = panel.FindLocalFarMenu(dir)
	}
	if !found {
		local = filepath.Join(dir, panel.FarMenuFileName)
	}
	sources = append(sources, settingsMenuSource{id: "local", label: "Local/ancestor user menu", path: local, mode: panel.MenuModeLocal, filesystem: localFS})
	for _, src := range sources {
		p.stores = append(p.stores, newUserMenuSettingsStore(src))
	}
}

type settingsMenuSource struct {
	id, label, path string
	mode            panel.MenuMode
	filesystem      vfs.VFS
}

func newUserMenuSettingsStore(src settingsMenuSource) settingsRecordStore {
	prefix := "menu." + src.id + "."
	fields := []f4settings.Field{recordField(prefix+"Label", "Label", "Visible command or submenu name.", f4settings.String), recordField(prefix+"HotKey", "Activation key", "Menu activation key. Use -- for a separator.", f4settings.String), recordField(prefix+"Submenu", "Is a submenu", "Group child entries under this item instead of executing commands.", f4settings.Boolean), recordField(prefix+"Parent", "Parent entry ID", "Empty places the item at the root. Otherwise select the ID of a submenu entry.", f4settings.String), recordField(prefix+"Commands", "Commands", "Multiline shell commands using existing user-menu substitutions.", f4settings.Multiline)}
	col := recordCollection("usermenu."+src.id, "menus", src.label, "Source: %s. This source is captured when Settings Center opens; changing panels does not redirect saves.", prefix+"Label", fields)
	col.Description.Args = []any{src.path}
	return settingsRecordStore{collection: col, path: src.path, load: func() ([]f4settings.Record, error) {
		var items []panel.UserMenuItem
		var err error
		if src.mode == panel.MenuModeMain {
			items, err = panel.LoadMainMenu(src.path)
		} else if src.filesystem != nil {
			items, err = panel.LoadFarMenuFileVFS(context.Background(), src.filesystem, src.path)
		} else {
			items, err = panel.LoadFarMenuFile(src.path)
		}
		// A user menu file that is not there is an empty menu, whichever way it
		// was looked for: through the panel's file system the error used to
		// reach the Settings window as "open C:\FarMenu.ini: cannot find the
		// file" (f4#1976, mitek1977-coder).
		if src.mode != panel.MenuModeMain && errors.Is(err, os.ErrNotExist) {
			err = nil
		}
		identities := panel.MenuReferenceIDs(src.path, items)
		var rows []f4settings.Record
		var walk func([]panel.UserMenuItem, string)
		walk = func(items []panel.UserMenuItem, parent string) {
			for _, item := range items {
				id := identities[len(rows)].ID
				rows = append(rows, f4settings.Record{ID: id, Values: map[string]string{prefix + "Label": item.Label, prefix + "HotKey": item.HotKey, prefix + "Commands": strings.Join(item.Commands, "\n"), prefix + "Submenu": strconv.FormatBool(item.Submenu != nil), prefix + "Parent": parent}})
				walk(item.Submenu, id)
			}
		}
		walk(items, "")
		return rows, err
	}, revision: func(ctx context.Context) (string, error) {
		if src.mode != panel.MenuModeMain && src.filesystem != nil {
			return settingsFileRevisionVFS(ctx, src.filesystem, src.path)
		}
		return settingsFileRevision(src.path)
	}, validate: func(rows []f4settings.Record) error { _, err := settingsMenuTree(rows, prefix); return err }, save: func(rows []f4settings.Record) error {
		items, err := settingsMenuTree(rows, prefix)
		if err != nil {
			return err
		}
		if src.mode != panel.MenuModeMain && src.filesystem != nil {
			return panel.SaveRootForModeVFS(context.Background(), src.filesystem, src.mode, src.path, items)
		}
		if err := panel.SaveRootForMode(src.mode, src.path, items); err != nil {
			return err
		}
		return commandref.Save("menu:"+src.path, settingsMenuReferenceRecords(rows, prefix))
	}}
}

func settingsMenuTree(rows []f4settings.Record, prefix string) ([]panel.UserMenuItem, error) {
	byID := map[string]f4settings.Record{}
	for _, r := range rows {
		byID[r.ID] = r
	}
	for _, r := range rows {
		seen := map[string]bool{r.ID: true}
		parent := r.Values[prefix+"Parent"]
		for parent != "" {
			p, ok := byID[parent]
			if !ok || p.Values[prefix+"Submenu"] != "true" {
				return nil, settingsError("%s: parent must be an existing submenu", r.Values[prefix+"Label"])
			}
			if seen[parent] {
				return nil, settingsError("submenu cycle")
			}
			seen[parent] = true
			parent = p.Values[prefix+"Parent"]
		}
	}
	var build func(string) []panel.UserMenuItem
	build = func(parent string) []panel.UserMenuItem {
		items := []panel.UserMenuItem{}
		for _, r := range rows {
			if r.Values[prefix+"Parent"] != parent {
				continue
			}
			item := panel.UserMenuItem{Label: r.Values[prefix+"Label"], HotKey: r.Values[prefix+"HotKey"]}
			if r.Values[prefix+"Submenu"] == "true" {
				item.Submenu = build(r.ID)
			} else {
				if commands := r.Values[prefix+"Commands"]; commands != "" {
					item.Commands = strings.Split(commands, "\n")
				}
			}
			items = append(items, item)
		}
		return items
	}
	return build(""), nil
}
func (p coreRecordSettingsProvider) Catalog() f4settings.Catalog {
	c := f4settings.Catalog{ID: "core-records", Categories: Categories, Background: true}
	for _, s := range p.stores {
		c.Collections = append(c.Collections, s.collection)
	}
	return c
}
func (p coreRecordSettingsProvider) Begin(context.Context) (*f4settings.Draft, error) {
	records := map[string][]f4settings.Record{}
	revisions := map[string]string{}
	for _, s := range p.stores {
		rows, err := s.load()
		if err != nil {
			return nil, err
		}
		records[s.collection.ID] = rows
		rev, err := s.fileRevision(context.Background())
		if err != nil {
			return nil, err
		}
		revisions[s.collection.ID] = rev
	}
	d := f4settings.NewDraft(nil, records)
	d.ValidateFunc = func(d *f4settings.Draft) map[string]error {
		failures := map[string]error{}
		for _, s := range p.stores {
			id := s.collection.ID
			if !d.Dirty(id) {
				continue
			}
			revision, err := s.fileRevision(context.Background())
			if err != nil {
				failures[id] = err
			} else if revision != revisions[id] {
				failures[id] = settingsError("source changed outside Settings Center: %s", s.path)
			}
			if s.validate != nil {
				if err := s.validate(d.Records[id]); err != nil {
					failures[id] = err
				}
			}
			for _, r := range d.Records[id] {
				for _, f := range s.collection.Fields {
					if f.Kind != f4settings.Multiline {
						if err := settingsSingleLine(r.Values[f.ID]); err != nil {
							failures[id] = err
						}
					}
				}
			}
		}
		return failures
	}
	d.CommitFunc = func(ctx context.Context, d *f4settings.Draft) f4settings.Result {
		result := f4settings.Result{Errors: d.Validate(), Records: map[string]f4settings.Record{}}
		if len(result.Errors) > 0 {
			return result
		}
		for _, s := range p.stores {
			id := s.collection.ID
			if !d.Dirty(id) {
				continue
			}
			if err := ctx.Err(); err != nil {
				result.Errors[id] = err
				break
			}
			if rev, err := s.fileRevision(ctx); err != nil || rev != revisions[id] {
				if err == nil {
					err = settingsError("source changed before saving: %s", s.path)
				}
				result.Errors[id] = err
				continue
			}
			rows := d.Records[id]
			if strings.HasPrefix(id, "usermenu.") {
				rows = normalizedMenuDraftRows(d, id)
			}
			if err := s.save(rows); err != nil {
				result.Errors[id] = err
				continue
			}
			if s.afterSave != nil {
				RunOnUI(ctx, func() { s.afterSave(rows) })
			}
			for _, row := range rows {
				result.Records[row.ID] = row
			}
			result.Applied = append(result.Applied, id)
			revisions[id], _ = s.fileRevision(ctx)
		}
		return result
	}
	return d, nil
}

func normalizedMenuDraftRows(d *f4settings.Draft, id string) []f4settings.Record {
	rows := f4settings.NewDraft(nil, map[string][]f4settings.Record{id: d.Records[id]}).Records[id]
	old := map[string]f4settings.Record{}
	for _, r := range d.BaselineRecords[id] {
		old[r.ID] = r
	}
	for _, r := range rows {
		for key, value := range r.Values {
			if !strings.HasSuffix(key, ".Commands") || value == old[r.ID].Values[key] {
				continue
			}
			var commands []string
			for _, line := range strings.Split(value, "\n") {
				line = strings.TrimRight(line, " \t\r")
				if line == "" && len(commands) == 0 {
					continue
				}
				commands = append(commands, line)
			}
			for len(commands) > 0 && strings.TrimSpace(commands[len(commands)-1]) == "" {
				commands = commands[:len(commands)-1]
			}
			r.Values[key] = strings.Join(commands, "\n")
		}
	}
	return rows
}
