package settings

import (
	"context"
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/commandref"
	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/panel"
)

func TestFileMenuReferenceTracksUserMenuEditsAndReorder(t *testing.T) {
	dir := fileMenuTestProfile(t)
	path := filepath.Join(dir, "settings", "user_menu.ini")
	items := []panel.UserMenuItem{{Label: "One", HotKey: "1", Commands: []string{"echo old"}}, {Label: "Two", HotKey: "2", Commands: []string{"echo two"}}}
	if err := panel.SaveMainMenu(path, items); err != nil {
		t.Fatal(err)
	}
	ids := panel.MenuReferenceIDs(path, items)
	if err := commandref.Track("menu:"+path, ids); err != nil {
		t.Fatal(err)
	}
	command := filemenu.Command{Kind: "usermenu", Source: commandref.Source(path), Record: ids[0].ID}
	store := newUserMenuSettingsStore(settingsMenuSource{id: "main", label: "Global", path: path, mode: panel.MenuModeMain})
	rows, err := store.load()
	if err != nil {
		t.Fatal(err)
	}
	rows[0].Values["menu.main.Label"] = "Renamed"
	rows[0].Values["menu.main.Commands"] = "echo new"
	rows[0], rows[1] = rows[1], rows[0]
	if err := store.save(rows); err != nil {
		t.Fatal(err)
	}
	label, lines, ok := panel.ResolveContextMenuCommand(command, []string{"a.txt"})
	if !ok || label != "Renamed" || len(lines) != 1 || lines[0] != "echo new" {
		t.Fatalf("reference copied or reassigned: %q %v %v", label, lines, ok)
	}
	if err := panel.SaveMainMenu(path, []panel.UserMenuItem{items[1]}); err != nil {
		t.Fatal(err)
	}
	if _, _, ok := panel.ResolveContextMenuCommand(command, []string{"a.txt"}); ok {
		t.Fatal("deleted reference resolved to another record")
	}
}

func TestFileMenuReferenceTracksAssociationEdits(t *testing.T) {
	dir := fileMenuTestProfile(t)
	path := filepath.Join(dir, "settings", "associations.ini")
	old := panel.AssociationsFilePathFn
	panel.AssociationsFilePathFn = func() string { return path }
	t.Cleanup(func() { panel.AssociationsFilePathFn = old })
	items := []panel.FileAssoc{{Mask: "*.txt", Description: "Text"}, {Mask: "*.png", Description: "Image"}}
	items[0].Enabled[panel.AssocExecute] = true
	items[0].Commands[panel.AssocExecute] = "echo old"
	if err := panel.SaveAssociations(path, items); err != nil {
		t.Fatal(err)
	}
	ids := panel.AssociationReferenceIDs(path, items)
	if err := commandref.Track("association:"+path, ids); err != nil {
		t.Fatal(err)
	}
	command := filemenu.Command{Kind: "association", Source: commandref.Source(path), Record: ids[0].ID, Slot: "0"}
	provider := newCoreRecordSettingsProvider()
	for _, store := range provider.stores {
		if store.collection.ID != "associations" {
			continue
		}
		rows, err := store.load()
		if err != nil {
			t.Fatal(err)
		}
		rows[0].Values["assoc.Description"] = "PNG command"
		rows[0].Values["assoc.Mask"] = "*.png"
		rows[0].Values["assoc.Execute"] = "echo changed"
		rows[0], rows[1] = rows[1], rows[0]
		if err := store.save(rows); err != nil {
			t.Fatal(err)
		}
	}
	label, lines, ok := panel.ResolveContextMenuCommand(command, []string{"a.png"})
	if !ok || label != "PNG command" || len(lines) != 1 || lines[0] != "echo changed" {
		t.Fatalf("association reference lost: %q %v %v", label, lines, ok)
	}
	if _, _, ok := panel.ResolveContextMenuCommand(command, []string{"a.png", "b.txt"}); ok {
		t.Fatal("association ignored selection mask")
	}
}

func TestFileMenuProviderRetainsMissingReferences(t *testing.T) {
	dir := fileMenuTestProfile(t)
	provider := fileMenuSettingsProvider{}
	draft, err := provider.Begin(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	defer draft.Close()
	p := filemenu.DefaultPolicy()
	p.Patch("files", "custom:test").Added = &filemenu.Entry{Key: "custom:test", Label: "Missing", Custom: &filemenu.Command{Kind: "usermenu", Source: filepath.Join(dir, "missing.ini"), Record: "deleted"}}
	draft.Values[fileMenuPolicyField] = fileMenuPolicyValue(p)
	if r := draft.Commit(context.Background()); len(r.Errors) != 0 {
		t.Fatalf("missing link blocked unrelated edits: %v", r.Errors)
	}
	if _, err := os.Stat(filemenu.PolicyPath()); err != nil {
		t.Fatal(err)
	}
}
