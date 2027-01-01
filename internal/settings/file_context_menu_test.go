package settings

import "testing"

func TestFileContextMenuSettingsCategory(t *testing.T) {
	c := (coreSettingsProvider{}).Catalog()
	for _, f := range c.Fields {
		if f.ID != "FileContextMenuUI" {
			continue
		}
		if f.Category != "file-context-menu" || len(f.Choices) != 2 || f.Choices[0].Value != "native" || f.Choices[1].Value != "f4" {
			t.Fatalf("incorrect menu settings: %+v", f)
		}
		for _, category := range c.Categories {
			if category.ID == f.Category {
				return
			}
		}
		t.Fatal("missing file context menu category")
	}
	t.Fatal("missing menu UI setting")
}
