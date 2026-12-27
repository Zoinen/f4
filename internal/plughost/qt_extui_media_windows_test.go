//go:build windows

package plughost

import (
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/unxed/f4/vfs"
)

func newWindowsMediaPreview(t *testing.T, fs vfs.VFS, path string) (*ExtUiMediaBroker, func(int64) string) {
	t.Helper()
	broker, err := NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = broker.Close() })
	return broker, func(revision int64) string {
		t.Helper()
		item, err := fs.Stat(t.Context(), path)
		if err != nil {
			t.Fatal(err)
		}
		d := broker.Register(MediaSourceRegistration{PanelID: "preview", CatalogVersion: revision, FS: fs, Path: path, Item: item})
		broker.CommitPanel("preview", revision, []string{d.ResourceID})
		return d.ResourceID
	}
}

func TestExtUiMediaPreviewDoesNotLockMoveOrReplacement(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "image.png")
	if err := os.WriteFile(path, []byte("old image"), 0600); err != nil {
		t.Fatal(err)
	}
	broker, register := newWindowsMediaPreview(t, vfs.NewOSVFS(dir), path)
	ctx := t.Context()
	old := register(1)
	if data, _, err := broker.ReadRange(ctx, old, 0, 9); err != nil || string(data) != "old image" {
		t.Fatalf("initial preview: %q, %v", data, err)
	}
	moved := filepath.Join(dir, "moved.png")
	if err := os.Rename(path, moved); err != nil {
		t.Fatalf("preview blocks move: %v", err)
	}
	if err := os.Remove(moved); err != nil {
		t.Fatalf("preview blocks removal: %v", err)
	}
	if err := os.WriteFile(path, []byte("replacement image"), 0600); err != nil {
		t.Fatal(err)
	}
	next := register(2)
	if next == old {
		t.Fatal("replacement reused the old content resource")
	}
	if data, _, err := broker.ReadRange(ctx, next, 0, 17); err != nil || string(data) != "replacement image" {
		t.Fatalf("replacement preview: %q, %v", data, err)
	}
}

func TestExtUiMediaPreviewAllowsEditorReplacement(t *testing.T) {
	for _, tc := range []struct {
		name        string
		materialize bool
	}{
		{name: "text thumbnail"},
		{name: "released local preview", materialize: true},
	} {
		t.Run(tc.name, func(t *testing.T) {
			dir := t.TempDir()
			path := filepath.Join(dir, "words.csv")
			const prefix = 4096
			original := strings.Repeat("word,1\r\n", 600)
			if err := os.WriteFile(path, []byte(original), 0o600); err != nil {
				t.Fatal(err)
			}
			const edited = "edited,2\r\n"
			stage := filepath.Join(dir, "words.tmp")
			if err := os.WriteFile(stage, []byte(edited), 0o600); err != nil {
				t.Fatal(err)
			}
			fs := vfs.NewOSVFS(dir)
			broker, register := newWindowsMediaPreview(t, fs, path)
			ctx := t.Context()
			id := register(1)
			if data, _, err := broker.ReadRange(ctx, id, 0, prefix); err != nil || string(data) != original[:prefix] {
				t.Fatalf("thumbnail read %d bytes: %v", len(data), err)
			}
			if tc.materialize {
				_, lease, _, _, err := broker.Materialize(ctx, id)
				if err != nil {
					t.Fatal(err)
				}
				broker.Release(id, lease)
			}

			// F4 saves by renaming the staged file over the existing path.
			// Moving the original away first exercises different Windows sharing rules.
			if err := fs.Rename(vfs.WithDestinationOverwrite(ctx, true), stage, path); err != nil {
				t.Fatalf("preview blocked editor save: %v", err)
			}
			// A cached prefix stays usable for its original revision. A miss
			// must revalidate the path before serving any more bytes.
			if data, _, err := broker.ReadRange(ctx, id, 0, prefix); err != nil || string(data) != original[:prefix] {
				t.Fatalf("lost cached prefix (%d bytes): %v", len(data), err)
			}
			if _, _, err := broker.ReadRange(ctx, id, prefix, 1); !errors.Is(err, errMediaSourceChanged) {
				t.Fatalf("uncached read of replaced source: %v", err)
			}
			if data, _, err := broker.ReadRange(ctx, register(2), 0, prefix); err != nil || string(data) != edited {
				t.Fatalf("updated preview = %q, %v", data, err)
			}
		})
	}
}

func TestExtUiMediaCachedLocalPathAllowsReplacement(t *testing.T) {
	// Gallery retains the path lease across thumbnail and Quick View passes,
	// long after it has closed its own decoder.
	for _, name := range []string{"image.png", "video.mp4"} {
		t.Run(name, func(t *testing.T) {
			dir := t.TempDir()
			path, stage := filepath.Join(dir, name), filepath.Join(dir, "edited.tmp")
			if err := os.WriteFile(path, []byte("original"), 0o600); err != nil {
				t.Fatal(err)
			}
			if err := os.WriteFile(stage, []byte("replacement"), 0o600); err != nil {
				t.Fatal(err)
			}
			fs := vfs.NewOSVFS(dir)
			broker, register := newWindowsMediaPreview(t, fs, path)
			id := register(1)
			local, lease, _, _, err := broker.Materialize(t.Context(), id)
			if err != nil || local == "" || lease == "" {
				t.Fatalf("local preview: %q, lease=%q, err=%v", local, lease, err)
			}
			defer broker.Release(id, lease)
			if err := fs.Rename(vfs.WithDestinationOverwrite(t.Context(), true), stage, path); err != nil {
				t.Fatalf("cached local path blocked save: %v", err)
			}
			if !broker.hasLease(id, lease) {
				t.Fatal("local path lease disappeared")
			}
			if _, _, err := broker.ReadRange(t.Context(), id, 0, 1); !errors.Is(err, errMediaSourceChanged) {
				t.Fatalf("read of stale local source: %v", err)
			}
		})
	}
}
