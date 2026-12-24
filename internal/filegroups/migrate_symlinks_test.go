package filegroups

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const oldSymlinkProfile = `[FileGroups]
Version = 3
Mode = snapshot
Order = custom,type.video,type.scripts,attribute.symlink,attribute.hidden-files
ColorTheme = zoin
ColorThemeOrder = current,zoin
[Group.custom]
Name = My override
Mask = *.mine
[Group.type.video]
Name = Video
Factory = true
Mask = *.mp4
[Group.type.scripts]
Name = Scripts
Factory = true
Mask = *.sh
[Group.attribute.symlink]
Name = Symbolic Links
Factory = true
IncludeAttributes = Symlink
Highlight.IncludeAttributes = Symlink
Highlight.Enabled = true
[Group.attribute.hidden-files]
Name = Hidden Files
Factory = true
IncludeAttributes = Hidden
[FileColorTheme.current]
Name = Current
Color.symbolic-links.NormalColor = "foreground:#66D9EF"
Color.symbolic-links.SelectedColor = ""
Color.symbolic-links.CursorColor = ""
Color.symbolic-links.SelectedCursorColor = ""
[FileColorTheme.zoin]
Name = Zoin
Color.files.NormalColor = "foreground:#A0A0A0"
`

func TestSymlinkHighlightUpgrade(t *testing.T) {
	store := Store{Path: filepath.Join(t.TempDir(), "highlight.ini"), ColorDefaults: FactoryColorThemes()}
	original := []byte(oldSymlinkProfile)
	if err := os.WriteFile(store.Path, original, 0600); err != nil {
		t.Fatal(err)
	}
	tx, err := store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	assertPaletteFile(t, store.Path, original)
	groups := tx.Groups()
	if !tx.Migrated() || tx.ColorThemeID() != "zoin" || groups[0].ID != "custom" ||
		groups[1].ID != "attribute.symlink" || groups[1].Fields["Highlight.ColorizeFileName"] != "true" {
		t.Fatalf("expected link rule between user and factory type rules: %+v", groups)
	}
	for _, theme := range tx.ColorThemes() {
		if got := theme.Colors("Symbolic Links")["NormalColor"]; got != "foreground:#A6C8F5" {
			t.Errorf("%s link colour = %q", theme.ID, got)
		}
	}
	if err := tx.Commit(groups); err != nil {
		t.Fatal(err)
	}
	assertPaletteFile(t, store.Path+".pre-filegroups-symlinks", original)
	reloaded, err := store.Begin()
	if err != nil || reloaded.Migrated() || reloaded.Groups()[1].Fields["Highlight.ColorizeFileName"] != "true" {
		t.Fatal("saved link defaults did not survive reload", err)
	}
}

func TestSymlinkHighlightKeepsProfileEdits(t *testing.T) {
	for _, edit := range []struct{ name, from, to string }{
		{"disabled", "Highlight.Enabled = true", "Highlight.Enabled = false"},
		{"Qt opt-out", "Highlight.Enabled = true", "Highlight.Enabled = true\nHighlight.ColorizeFileName = false"},
		{"custom match", "Highlight.IncludeAttributes = Symlink", "Highlight.IncludeAttributes = Junction"},
		{"custom colour", "#66D9EF", "#112233"},
		{"cleared colour", "Name = Zoin", "Name = Zoin\nColor.symbolic-links.NormalColor = \"\""},
		{"renamed", "Name = Symbolic Links", "Name = Personal"},
	} {
		t.Run(edit.name, func(t *testing.T) {
			store := Store{Path: filepath.Join(t.TempDir(), "highlight.ini"), ColorDefaults: FactoryColorThemes()}
			data := []byte(strings.Replace(oldSymlinkProfile, edit.from, edit.to, 1))
			if err := os.WriteFile(store.Path, data, 0600); err != nil {
				t.Fatal(err)
			}
			tx, err := store.Begin()
			if err != nil {
				t.Fatal(err)
			}
			if tx.Migrated() || tx.Groups()[3].ID != "attribute.symlink" {
				t.Fatal("edited link rule must keep its appearance and position")
			}
			assertPaletteFile(t, store.Path, data)
		})
	}
}
