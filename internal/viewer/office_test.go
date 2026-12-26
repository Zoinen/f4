package viewer

import (
	"context"
	"errors"
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/vfs"
)

func TestOfficeSnapshot(t *testing.T) {
	b, err := plughost.NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	defer b.Close()
	dir := t.TempDir()
	path := filepath.Join(dir, "book.XLSX")
	data := make([]byte, 1<<20+1)
	data[len(data)-1] = 77
	if err := os.WriteFile(path, data, 0600); err != nil {
		t.Fatal(err)
	}
	old := officeFactory
	defer func() { officeFactory = old }()
	officeFactory = func(name string, snapshot []byte) (func(context.Context, string) ([]byte, error), func()) {
		if name != "book.XLSX" || len(snapshot) != len(data) || snapshot[len(data)-1] != 77 {
			t.Fatal("broken snapshot")
		}
		return func(context.Context, string) ([]byte, error) { return snapshot, nil }, func() {}
	}
	fs := vfs.NewOSVFS(dir)
	v, err := newOfficeView(t.Context(), fs, path, b)
	if err != nil {
		t.Fatal(err)
	}
	defer v.Close()
	if v.resource == "" || v.resource == path {
		t.Fatal("expected an opaque resource")
	}
	ctx, cancel := context.WithCancel(t.Context())
	cancel()
	if _, err := newOfficeView(ctx, fs, path, b); !errors.Is(err, context.Canceled) {
		t.Fatalf("cancel returned %v", err)
	}
	if err := os.Truncate(path, 0); err != nil {
		t.Fatal(err)
	}
	if _, err := newOfficeView(t.Context(), fs, path, b); err == nil {
		t.Fatal("accepted empty input")
	}
}

func TestOfficeSurfaceAndRelease(t *testing.T) {
	previous := semantic.OfficeViewerEnabled.Swap(false)
	defer semantic.OfficeViewerEnabled.Store(previous)
	if CanViewOffice("book.xlsx") || CanViewOffice("export.csv") {
		t.Fatal("Office enabled without Qt capability")
	}
	calls := 0
	v := &OfficeView{path: "vfs://archive/test.xlsx", name: "test.xlsx", resource: "office-token", release: func() { calls++ }}
	node := v.SemanticNode(nil)
	for k, want := range map[string]string{"mode": "office", "kind": "viewer", "baseName": "test.xlsx", "documentKey": "office-token"} {
		if node[k] != want {
			t.Errorf("%s = %v, want %s", k, node[k], want)
		}
	}
	v.Close()
	v.Close()
	if calls != 1 {
		t.Errorf("%d releases", calls)
	}
}

func TestOfficeDelimitedSnapshot(t *testing.T) {
	b, err := plughost.NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	defer b.Close()
	old := officeFactory
	defer func() { officeFactory = old }()
	dir := t.TempDir()
	fs := vfs.NewOSVFS(dir)
	const text = "Код;Имя\r\n001;Яблоко\r\n"
	for _, file := range []string{"test.CsV", "test.tsv", "test.TAB"} {
		t.Run(file, func(t *testing.T) {
			path := filepath.Join(dir, file)
			if !isOfficeDocument(path) || isOfficeDocument(path+".txt") {
				t.Fatal("wrong file type for Office routing")
			}
			data, err := vfs.EncodeBytes([]byte(text), 1200)
			if err != nil {
				t.Fatal(err)
			}
			if err := os.WriteFile(path, data, 0600); err != nil {
				t.Fatal(err)
			}
			officeFactory = func(name string, snapshot []byte) (func(context.Context, string) ([]byte, error), func()) {
				if name != file || string(snapshot) != text {
					t.Fatalf("snapshot: %s %q", name, snapshot)
				}
				return func(context.Context, string) ([]byte, error) { return snapshot, nil }, func() {}
			}
			v, err := newOfficeView(t.Context(), fs, path, b)
			if err != nil {
				t.Fatal(err)
			}
			defer v.Close()
			if node := v.SemanticNode(nil); node["mode"] != "office" || node["baseName"] != file {
				t.Fatalf("unexpected surface: %v", node)
			}
		})
	}
}
