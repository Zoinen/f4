//go:build darwin

package panel

import (
	"context"
	"golang.org/x/sys/unix"
	"os"
	"path/filepath"
	"testing"
)

func TestTerminalFinderTags(t *testing.T) {
	file := filepath.Join(t.TempDir(), "sample name")
	if err := os.WriteFile(file, []byte("example"), 0600); err != nil {
		t.Fatal(err)
	}
	data := []byte(`<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><array><string>Green&#10;2</string><string>My * tag&#10;6</string><string>Plain</string></array></plist>`)
	if err := unix.Lsetxattr(file, "com.apple.metadata:_kMDItemUserTags", data, 0); err != nil {
		t.Fatal(err)
	}
	paths := [][]byte{[]byte(file), nil}
	items, err := finderTagItems(context.Background(), paths, "allTags", "")
	if err != nil || len(items) != 3 {
		t.Fatalf("tags: %v, %v", items, err)
	}
	for i, want := range []string{"#3fb950", "#ff7b72", "#b7bac0"} {
		row, ok := decodeMacOSLocationRow(items[i])
		if !ok || row.Color != want || row.Icon != "tag-dot" || row.QueryKind != "tag" {
			t.Fatalf("tag %d: %+v", i, row)
		}
	}
	found, err := finderTagItems(context.Background(), paths, "tag", "My * tag")
	if err != nil || len(found) != 1 || found[0]["path"] != file {
		t.Fatalf("tag results: %v, %v", found, err)
	}
}
