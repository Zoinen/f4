//go:build windows

package vfs

import (
	"context"
	"errors"
	"os"
	"path/filepath"
	"testing"
)

func TestPagedPreviewDoesNotMixReplacedFiles(t *testing.T) {
	dir := t.TempDir()
	path, next := filepath.Join(dir, "text.txt"), filepath.Join(dir, "edit.tmp")
	if err := os.WriteFile(path, []byte("old text"), 0o600); err != nil {
		t.Fatal(err)
	}
	info, err := os.Stat(path)
	if err != nil {
		t.Fatal(err)
	}
	fs := NewOSVFS(dir)
	f, err := fs.Open(t.Context(), path)
	if err != nil {
		t.Fatal(err)
	}
	reader, err := f.(*osFileWrapper).DetachPreview()
	if err != nil {
		_ = f.Close()
		t.Fatal(err)
	}
	defer reader.Close()
	buf := make([]byte, 3)
	if n, err := reader.Read(t.Context(), buf); err != nil || n != 3 || string(buf) != "old" {
		t.Fatalf("first read = %q, %v", buf, err)
	}
	canceled, cancel := context.WithCancel(t.Context())
	cancel()
	if _, err := reader.ReadAt(canceled, buf, 0); !errors.Is(err, context.Canceled) {
		t.Fatalf("canceled read = %v", err)
	}
	if err := os.WriteFile(next, []byte("new text"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Chtimes(next, info.ModTime(), info.ModTime()); err != nil {
		t.Fatal(err)
	}
	if err := fs.Rename(WithDestinationOverwrite(t.Context(), true), next, path); err != nil {
		t.Fatal(err)
	}
	if n, err := reader.ReadAt(t.Context(), buf, 0); err == nil || n != 0 {
		t.Fatalf("old preview returned %d bytes from a different file of the same size and timestamp", n)
	}
}
