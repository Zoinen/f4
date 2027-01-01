package theme

import (
	"encoding/xml"
	"io"
	"os"
	"path/filepath"
	"reflect"
	"regexp"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/filegroups"
)

func readFileColorThemeData(t *testing.T) *filegroups.Document {
	t.Helper()
	data, err := os.ReadFile("../filegroups/colors.default.ini")
	if err != nil {
		t.Fatal(err)
	}
	document, err := filegroups.Parse(data)
	if err != nil {
		t.Fatal(err)
	}
	return document
}

func TestZoinIsTheOnlyFactoryFileColorTheme(t *testing.T) {
	store := filegroups.Store{ColorDefaults: filegroups.FactoryColorThemes(), Defaults: FileGroupDefaults(), ColorStyle: "Modern"}
	tx, err := store.Begin()
	if err != nil {
		t.Fatal(err)
	}
	if colors := tx.ColorThemes(); len(colors) != 1 || colors[0].ID != "zoin" || colors[0].Name() != "Zoin" || tx.ColorThemeID() != "zoin" {
		t.Fatalf("factory themes = %d, selected %q", len(colors), tx.ColorThemeID())
	}
}

func TestZoinFileColorThemeEverySVG(t *testing.T) {
	paths, err := filepath.Glob("../../qt/host/icons/zoin/*.svg")
	if err != nil {
		t.Fatal(err)
	}
	if len(paths) == 0 {
		t.Fatal("no Zoin SVGs found; artwork coverage must not silently pass")
	}
	// Symbolic links keep their file-type artwork and have a separate text colour.
	want := map[string]string{"Name": "Zoin", "Color.symbolic-links.NormalColor": "foreground:#A6C8F5"}
	hexColor := regexp.MustCompile(`#[[:xdigit:]]{3,8}\b`)
	for _, path := range paths {
		t.Run(filepath.Base(path), func(t *testing.T) {
			data, err := os.ReadFile(path)
			if err != nil {
				t.Fatal(err)
			}
			decoder := xml.NewDecoder(strings.NewReader(string(data)))
			for {
				_, err := decoder.Token()
				if err == io.EOF {
					break
				}
				if err != nil {
					t.Fatal(err)
				}
			}
			colors := map[string]bool{}
			for _, color := range hexColor.FindAllString(string(data), -1) {
				colors[opaqueSVGColor(t, color)] = true
			}
			if len(colors) != 1 {
				t.Fatalf("multiple or missing hues require an extraction decision: %v", colors)
			}
			name := strings.TrimSuffix(filepath.Base(path), ".svg")
			if name != filegroups.IconName(name) {
				t.Fatalf("SVG basename is not a normalized group name: %s", name)
			}
			for color := range colors {
				want["Color."+name+".NormalColor"] = "foreground:" + color
			}
		})
	}
	got := readFileColorThemeData(t).Section("FileColorTheme.zoin")
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("Zoin data differs from every SVG's base RGB\ngot: %#v\nwant: %#v", got, want)
	}
}

func opaqueSVGColor(t *testing.T, raw string) string {
	t.Helper()
	color := strings.ToUpper(strings.TrimPrefix(raw, "#"))
	switch len(color) {
	case 3, 4:
		color = string([]byte{color[0], color[0], color[1], color[1], color[2], color[2]})
	case 6, 8:
		color = color[:6]
	default:
		t.Fatalf("unsupported SVG colour %q", raw)
	}
	return "#" + color
}

func TestFileColorThemesContainOnlyGroupColors(t *testing.T) {
	document := readFileColorThemeData(t)
	if got := document.Section("FileGroups"); !reflect.DeepEqual(got, map[string]string{"Version": "3"}) {
		t.Fatal(got)
	}
	allowed := map[string]bool{"NormalColor": true, "SelectedColor": true, "CursorColor": true, "SelectedCursorColor": true}
	sections := document.SectionNames()
	if len(sections) != 2 {
		t.Fatal("unexpected sections", sections)
	}
	for key := range document.Section("FileColorTheme.zoin") {
		if key == "Name" {
			continue
		}
		parts := strings.Split(key, ".")
		if len(parts) != 3 || parts[0] != "Color" || parts[1] != filegroups.IconName(parts[1]) || !allowed[parts[2]] {
			t.Fatalf("non-colour theme field: %s", key)
		}
	}
}
