package filemenu

import (
	"path/filepath"
	"reflect"
	"testing"
)

func ptr[T any](v T) *T { return &v }
func flattenKeys(entries []Entry) []string {
	var keys []string
	for _, e := range entries {
		keys = append(keys, e.Key)
		keys = append(keys, flattenKeys(e.Children)...)
	}
	return keys
}

func TestPolicyCascadeAndProvenance(t *testing.T) {
	p := DefaultPolicy()
	entries := []Entry{{Key: "properties", ID: "42", Label: "Properties"}, {Key: "open", ID: "2", Label: "Open"}}
	p.DiscoverBase(entries, entries)
	p.Rules = append(p.Rules, Rule{ID: "png", Name: "PNG", Kind: "files", Mask: "*.png", Enabled: true})
	p.Patch("common", "properties").Label = ptr("Attributes")
	p.Patch("files", "properties").Visible = ptr(false)
	p.Patch("png", "properties").Visible = ptr(true)
	p.Patch("png", "properties").Before = ptr("open")
	p.Initialized = true
	got := p.Compose(entries, []Object{{Name: "α.png"}}, false)
	if len(got) != 2 || got[0].Label != "Attributes" || got[0].Owner != "common" || got[0].Origins["visible"] != "png" || got[0].Origins["label"] != "common" {
		t.Fatalf("cascade: %+v", got)
	}
	got = p.Compose(entries, []Object{{Name: "a.png"}, {Name: "b.txt"}}, false)
	if len(got) != 1 || got[0].Key != "open" {
		t.Fatalf("partial selection matched PNG: %+v", got)
	}
	got = p.Compose(entries, []Object{{Name: "folder", Directory: true}, {Name: "a.txt"}}, false)
	if len(got) != 2 {
		t.Fatal("file rule applied to mixed selection")
	}
}

func TestPolicyNewCommandsAndTreeNormalization(t *testing.T) {
	p := DefaultPolicy()
	base := []Entry{{Key: "known", Label: "Known"}}
	p.Observe(base, "files")
	p.Initialized = true
	entries := []Entry{{Separator: true}, {Key: "group", Container: true, Label: "Group", Children: []Entry{{Key: "new", ID: "9", Label: "New"}}}, {Separator: true}, base[0], {Separator: true}}
	got := p.Compose(entries, []Object{{Name: "a.txt"}}, false)
	if !reflect.DeepEqual(flattenKeys(got), []string{"known"}) {
		t.Fatalf("new command leaked: %+v", got)
	}
	preview := p.Compose(entries, []Object{{Name: "a.txt"}}, true)
	if len(preview) != 5 || !preview[1].Pending || !preview[1].Children[0].Pending {
		t.Fatalf("missing pending preview: %+v", preview)
	}
	if len(p.Compose(entries, []Object{{Name: "a.txt"}}, false)) != 1 {
		t.Fatal("preview mutated approval")
	}
}

func TestPolicyReparentCustomActionsAndCycles(t *testing.T) {
	p := DefaultPolicy()
	entries := []Entry{{Key: "open", ID: "1", Label: "Open"}}
	p.Observe(entries, "files")
	p.Patch("files", "tools").Added = &Entry{Key: "tools", Label: "Tools", Custom: &Command{Kind: "submenu"}}
	p.Patch("files", "custom").Added = &Entry{Key: "custom", Label: "Run", Custom: &Command{Kind: "inline", Lines: []string{"echo !.!"}}}
	p.Patch("files", "custom").Parent = ptr("tools")
	p.Patch("files", "open").Parent = ptr("tools")
	if err := p.Validate(); err != nil {
		t.Fatal(err)
	}
	got := p.Compose(entries, []Object{{Name: "a"}}, false)
	if len(got) != 1 || got[0].Key != "tools" || len(got[0].Children) != 2 || got[0].Children[0].ID != "1" {
		t.Fatalf("tree: %+v", got)
	}
	p.Patch("files", "tools").Parent = ptr("custom")
	if p.Validate() == nil {
		t.Fatal("accepted a submenu cycle")
	}
}

func TestPolicyPersistenceAndSessionIndependentIDs(t *testing.T) {
	p := DefaultPolicy()
	p.Observe([]Entry{{Key: "windows:verb:properties", ID: "12", Label: "Properties"}}, "common")
	p.Initialized = true
	p.Patch("common", "windows:verb:properties").Label = ptr("Info")
	path := filepath.Join(t.TempDir(), "rules.json")
	if err := p.Save(path); err != nil {
		t.Fatal(err)
	}
	loaded, err := ReadPolicy(path)
	if err != nil {
		t.Fatal(err)
	}
	got := loaded.Compose([]Entry{{Key: "windows:verb:properties", ID: "78", Label: "Свойства"}}, []Object{{Name: "a"}}, false)
	if len(got) != 1 || got[0].ID != "78" || got[0].Label != "Info" {
		t.Fatalf("stored session ID: %+v", got)
	}
	clone := loaded.Clone()
	clone.Rules[0].Patches[0].Label = ptr("Changed")
	if *loaded.Rules[0].Patches[0].Label != "Info" {
		t.Fatal("draft aliases original")
	}
}

func TestPolicyApprovalIsScopedToMatchingRule(t *testing.T) {
	p := DefaultPolicy()
	p.Initialized = true
	p.Rules = append(p.Rules, Rule{ID: "png", Name: "PNG", Kind: "files", Mask: "*.png", Enabled: true})
	entry := Entry{Key: "image-action", ID: "4", Label: "Image action"}
	p.Observe([]Entry{entry}, "png")
	p.Known[0].Approved = true
	if len(p.Compose([]Entry{entry}, []Object{{Name: "a.png"}}, false)) != 1 {
		t.Fatal("PNG approval did not apply")
	}
	if len(p.Compose([]Entry{entry}, []Object{{Name: "a.txt"}}, false)) != 0 {
		t.Fatal("PNG approval leaked to other files")
	}
	p.Patch("files", entry.Key).Visible = ptr(true)
	if len(p.Compose([]Entry{entry}, []Object{{Name: "a.txt"}}, false)) != 1 {
		t.Fatal("explicit broader override did not apply")
	}
}

func TestIdentityAmbiguityAndFallback(t *testing.T) {
	entries := []Entry{{Key: "verb:open", Label: "Open"}, {Key: "verb:open", Label: "Open"}}
	disambiguate(entries)
	if !entries[0].Ambiguous || !entries[1].Ambiguous {
		t.Fatal("duplicate actions silently matched")
	}
	entries[0].ID = "1"
	entries[1].ID = "9"
	got := DefaultPolicy().Compose(entries, []Object{{Name: "a"}}, false)
	if len(got) != 2 || got[0].ID != "1" || got[1].ID != "9" {
		t.Fatalf("ambiguous actions lost original invocation IDs: %+v", got)
	}
	if captionKey("group", "&Open…") != captionKey("group", "&Open…") {
		t.Fatal("unstable caption")
	}
	if captionKey("one", "Open") == captionKey("two", "Open") {
		t.Fatal("caption ignored submenu ancestry")
	}
}
