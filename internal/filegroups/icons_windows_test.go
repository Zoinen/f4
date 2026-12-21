package filegroups

import (
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
)

func TestWindowsBinaryIcons(t *testing.T) {
	groups, err := FactoryGroups()
	if err != nil {
		t.Fatal(err)
	}
	s, err := Compile(groups, nil)
	if err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"a.EXE", "b.com", "c.Dll", "d.scr", "e.cpl", "f.ocx", "g.sys"} {
		choice := s.IconChoices(&vfs.VFSItem{Name: name}, true, time.Now())["*"]
		if choice.Reference != (IconReference{Kind: "system", Value: "file"}) || choice.OverrideNative {
			t.Errorf("%s: %+v", name, choice)
		}
	}
	for _, item := range []vfs.VFSItem{{Name: "a.exe", IsDir: true}, {Name: "a.cmd"}, {Name: "a.sh"}, {Name: "a.so"}} {
		if choice := s.IconChoices(&item, true, time.Now())["*"]; choice.Reference.Kind == "system" {
			t.Errorf("unexpected system icon for %s", item.Name)
		}
	}
}

func TestWindowsShortcutIconUpgrade(t *testing.T) {
	store := Store{Path: filepath.Join(t.TempDir(), "highlight.ini")}
	old := "[FileGroups]\nVersion=3\nMode=snapshot\nWindowsBinaryIcons=1\n" +
		"[Group.type.executables]\nIcons.Enabled=true\nMask=*.exe\n" +
		"[Group.type.files]\nIcons.Enabled=true\nMask=*\nIcon.*=asset:files\n"
	if err := os.WriteFile(store.Path, []byte(old), 0600); err != nil {
		t.Fatal(err)
	}
	tx, err := store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	groups := tx.Groups()
	if len(groups) != 3 || groups[1].ID != "type.windows-shortcuts" {
		t.Fatalf("unexpected upgrade: %+v", groups)
	}
	s, err := Compile(groups, nil)
	if err != nil {
		t.Fatal(err)
	}
	for _, item := range []vfs.VFSItem{{Name: "App.LnK"}, {Name: "dir.lnk", IsDir: true}, {Name: "x.lnk.txt"}} {
		choice := s.IconChoices(&item, true, time.Now())["*"]
		if got := choice.Reference == (IconReference{Kind: "system", Value: "file"}); got != (item.Name == "App.LnK") {
			t.Errorf("%s: %+v", item.Name, choice)
		}
	}
	if err := tx.Commit([]Group{groups[0], groups[2]}); err != nil {
		t.Fatal(err)
	}
	tx, err = store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	if len(tx.Groups()) != 2 {
		t.Fatal("deleted shortcut rule restored")
	}
}

func TestWindowsBinaryIconUpgrade(t *testing.T) {
	store := Store{Path: filepath.Join(t.TempDir(), "highlight.ini")}
	old := "[FileGroups]\nVersion=3\nMode=snapshot\n[Group.type.executables]\nIcons.Enabled=true\nMask=*.exe\n"
	if err := os.WriteFile(store.Path, []byte(old), 0600); err != nil {
		t.Fatal(err)
	}
	tx, err := store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	groups := tx.Groups()
	if len(groups) != 2 || groups[0].ID != "type.windows-binaries" {
		t.Fatalf("upgrade: %+v", groups)
	}
	if err := tx.Commit(groups[1:]); err != nil {
		t.Fatal(err)
	}
	if backup, err := os.ReadFile(store.Path + ".pre-filegroups-platform-icons"); err != nil || string(backup) != old {
		t.Fatalf("unexpected migration backup: %q, %v", backup, err)
	}
	tx, err = store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	if len(tx.Groups()) != 1 {
		t.Fatal("deleted rule restored")
	}
}
