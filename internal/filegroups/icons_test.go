package filegroups

import (
	"fmt"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
)

func TestIconChoicesPreserveCaseSemantics(t *testing.T) {
	s, err := Compile([]Group{
		{ID: "omit", Fields: map[string]string{"Mask": "*.pdf | *-черновик.pdf", "Icon.zoin": "asset:omit"}},
		{ID: "case", Fields: map[string]string{"Mask": "*.pdf", "Case": "sensitive", "Icon.zoin": "asset:lower"}},
		{ID: "mixed", Fields: map[string]string{"Mask": "*.jpg,/(?-i:Отчёт).*PDF$/", "Icon.zoin": "asset:exact"}},
		{ID: "any", Fields: map[string]string{"Mask": "*.zip,*.pdf", "Icon.zoin": "asset:other"}},
		{ID: "legacy", Fields: map[string]string{"Mask": "*.PDF", "MaskSyntax": "legacy-glob", "Icon.other": "asset:legacy"}},
	})
	if err != nil {
		t.Fatal(err)
	}
	for name, want := range map[string]string{
		"Отчёт-ЧЕРНОВИК.PDF": "exact", "отчёт-ЧЕРНОВИК.PDF": "other",
		"Отчёт-ЧЕРНОВИК.pdf": "lower", "Отчёт.PDF": "omit",
	} {
		choices := s.IconChoices(&vfs.VFSItem{Name: name}, true, time.Time{})
		if choices["zoin"].Reference.Value != want || choices["other"].Reference.Value != "legacy" {
			t.Errorf("%q: got %+v, want %s and legacy", name, choices, want)
		}
	}
}

func BenchmarkIconChoices(b *testing.B) {
	var groups []Group
	for i := 0; i < 100; i++ {
		groups = append(groups, Group{ID: fmt.Sprintf("rule-%d", i), Fields: map[string]string{
			"Mask": fmt.Sprintf("*.x%d,*.y%d,*.z%d,*.w%d", i, i, i, i), "Icon.zoin": "asset:document",
		}})
	}
	s, err := Compile(groups)
	if err != nil {
		b.Fatal(err)
	}
	item := &vfs.VFSItem{Name: "Отчёт за Декабрь 2026 - final version.W99"}
	for b.Loop() {
		if len(s.IconChoices(item, true, time.Time{})) != 1 {
			b.Fatal("missing icon")
		}
	}
}

func TestPackageIconSnapshotUpgrade(t *testing.T) {
	defaults, err := FactoryGroups()
	if err != nil {
		t.Fatal(err)
	}
	store := Store{Path: filepath.Join(t.TempDir(), "highlight.ini"), Defaults: defaults}
	old := "[FileGroups]\nVersion=3\nMode=snapshot\nWindowsShortcutIcons=1\n" +
		"[Group.custom]\nMask=custom.apk,custom.ipk\nIcons.Enabled=true\nIcon.*=none\n" +
		"[Group.type.files]\nIcons.Enabled=true\nMask=*\nIcon.*=asset:files\n"
	if err := os.WriteFile(store.Path, []byte(old), 0600); err != nil {
		t.Fatal(err)
	}
	tx, err := store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	groups := tx.Groups()
	if len(groups) != 4 || groups[1].ID != "type.android-packages" || groups[2].ID != "type.ipk-packages" {
		t.Fatalf("unexpected launcher upgrade: %+v", groups)
	}
	s, err := Compile(groups)
	if err != nil {
		t.Fatal(err)
	}
	for name, want := range map[string]string{"custom.apk": "none", "sample.APK": "apk", "sample.apk.zip": "asset",
		"custom.ipk": "none", "sample.IpK": "ipk", "sample.ipk.zip": "asset"} {
		got := s.IconChoices(&vfs.VFSItem{Name: name}, true, time.Now())["*"]
		if got.Reference.Kind != want {
			t.Errorf("%s: %+v, want %s", name, got, want)
		}
	}
	if err := tx.Commit([]Group{groups[0], groups[3]}); err != nil {
		t.Fatal(err)
	}
	tx, err = store.Begin()
	if err != nil || len(tx.Groups()) != 2 {
		t.Fatalf("launcher rule deletion did not persist: %v", err)
	}
}

func TestIPKUpgradeHonorsEarlierAPKRemoval(t *testing.T) {
	defaults, err := FactoryGroups()
	if err != nil {
		t.Fatal(err)
	}
	store := Store{Path: filepath.Join(t.TempDir(), "highlight.ini"), Defaults: defaults}
	old := "[FileGroups]\nVersion=3\nMode=snapshot\nWindowsShortcutIcons=1\nAPKLauncherIcons=1\n" +
		"[Group.type.files]\nIcons.Enabled=true\nMask=*\nIcon.*=asset:files\n"
	if err := os.WriteFile(store.Path, []byte(old), 0600); err != nil {
		t.Fatal(err)
	}
	tx, err := store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	if groups := tx.Groups(); len(groups) != 2 || groups[0].ID != "type.ipk-packages" {
		t.Fatalf("unexpected icon rules: %+v", groups)
	}
}

func TestCatalogsUseSharedGroupNamesWithoutRules(t *testing.T) {
	data, err := os.ReadFile("../../qt/host/icons/filegroups.default.ini")
	if err != nil {
		t.Fatal(err)
	}
	contribution, err := ParseContribution(data)
	if err != nil {
		t.Fatal(err)
	}
	if len(contribution.Groups) != 0 {
		t.Fatal("icon catalogs must not supply matching rules")
	}
	groups, err := FactoryGroups()
	if err != nil {
		t.Fatal(err)
	}
	names := map[string]bool{}
	for _, group := range groups {
		names[IconName(group.Label())] = true
	}
	for _, catalog := range contribution.Themes {
		for _, asset := range catalog.Assets {
			if !names[asset] {
				t.Errorf("catalog %s has artwork without a shared group: %s", catalog.ID, asset)
			}
		}
	}
	snapshot, err := Compile(groups, contribution.ThemeSets)
	if err != nil {
		t.Fatal(err)
	}
	for _, tc := range []struct{ name, catalog, asset string }{
		{"test.go", "zoin", "go-source"}, {"test.go", "lucide", "source-code"},
		{"test.zip", "zoin", "archives"}, {"test.zip", "lucide", "archives"},
		{"test.unrecognized", "zoin", "files"}, {"test.unrecognized", "lucide", "files"},
		{"settings.yaml", "zoin", "yaml"}, {"settings.yml", "zoin", "yaml"},
		{"table.csv", "zoin", "tables"}, {"drawing.svg", "zoin", "vector-images"},
		{"settings.cfg", "lucide", "configuration"},
	} {
		t.Run(tc.name+"/"+tc.catalog, func(t *testing.T) {
			choice := snapshot.ForIconTheme(tc.catalog).IconChoices(&vfs.VFSItem{Name: tc.name}, true, time.Now())[tc.catalog]
			if choice.Reference.Value != tc.asset {
				t.Fatalf("got %+v want %s", choice, tc.asset)
			}
		})
	}
}

func TestImplicitGroupIconsRespectRenameAndOptOut(t *testing.T) {
	groups := []Group{{ID: "custom", Fields: map[string]string{"Name": "Images", "Mask": "*.png", "Highlight.Enabled": "true"}}}
	sets := []ThemeSet{{ID: "zoin", Fields: map[string]string{"IconCatalog": "zoin", "GroupIcons": "true", "CatalogAssets": "images,files"}}}
	item := &vfs.VFSItem{Name: "sample.png"}
	snapshot, err := Compile(groups, sets)
	if err != nil {
		t.Fatal(err)
	}
	if snapshot.IconChoices(item, true, time.Now())["zoin"].Reference.Value != "images" {
		t.Fatal("normal group did not supply its named artwork")
	}
	groups[0].Fields["Name"] = "Unknown"
	changed, err := Compile(groups, sets)
	if err != nil {
		t.Fatal(err)
	}
	if len(changed.IconChoices(item, true, time.Now())) != 0 {
		t.Fatal("rename retained old artwork")
	}
	groups[0].Fields["Name"] = "Images"
	groups[0].Fields["Icons.Enabled"] = "false"
	disabled, err := Compile(groups, sets)
	if err != nil {
		t.Fatal(err)
	}
	if len(disabled.IconChoices(item, true, time.Now())) != 0 {
		t.Fatal("explicit opt-out ignored")
	}
}

func TestIconRulesSeparateFromHighlightAndCommands(t *testing.T) {
	s, err := Compile([]Group{
		{ID: "icons", Fields: map[string]string{"Mask": "*.go", "Icons.Enabled": "true", "Icon.zoin": "asset:code", "OverrideNativeIcon": "true"}},
		{ID: "color", Fields: map[string]string{"Highlight.Enabled": "true"}},
	})
	if err != nil {
		t.Fatal(err)
	}
	item := &vfs.VFSItem{Name: "main.go"}
	choice := s.IconChoices(item, true, time.Now())["zoin"]
	if choice.Reference.Value != "code" || !choice.OverrideNative || choice.GroupID != "icons" {
		t.Fatalf("%+v", choice)
	}
	if len(s.Matching(item, true, "Highlight", time.Now())) != 1 || len(s.Matching(item, true, "Associations", time.Now())) != 0 {
		t.Fatal("facets coupled")
	}
}
