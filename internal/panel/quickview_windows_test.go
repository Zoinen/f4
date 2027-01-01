//go:build windows

package panel

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/f4/vfs"
)

func TestQuickViewAllowsLocalReplacement(t *testing.T) {
	broker, err := plughost.NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	defer broker.Close()
	defer semantic.OfficeViewerEnabled.Store(semantic.OfficeViewerEnabled.Swap(true))
	const tail = "last row"
	large := strings.Repeat("sample,123\r\n", 18000) + tail
	for _, tc := range []struct {
		name, mode, text string
	}{
		{"small.txt", "", "abc"},
		{"binary.dat", "", "\x00\x01\x02" + large},
		{"large.json", "", large},
		{"source.csv", "", large},
		{"table.csv", "office", large},
		{"table.tsv", "office", "word\tcount\r\n"},
		{"sheet.xls", "office", "document snapshot"},
		{"sheet.xlsx", "office", "document snapshot"},
		{"document.doc", "office", "document snapshot"},
		{"document.docx", "office", "document snapshot"},
		{"notes.md", "markdown", "# Heading\n" + large},
	} {
		t.Run(tc.name, func(t *testing.T) {
			q, src, _ := newQuickViewProviderFixture(t, map[string][]byte{tc.name: []byte(tc.text)})
			path := filepath.Join(src.Vfs.GetPath(), tc.name)
			ctx := t.Context()
			q.nativeText = true
			load := loadNativeQuickView
			if tc.mode != "" {
				load = documentPreviewLoader(tc.mode, broker)
			}
			if tc.mode == "office" && !viewer.SupportsOffice(path) {
				t.Skip("Office renderer is optional in the terminal-only build")
			}
			open := func() {
				t.Helper()
				result := load(ctx, src.Vfs, path)
				q.applyFilePreview(result)
				if result.Err != nil {
					t.Fatal(result.Err)
				}
				if tc.mode != "" && (result.native == nil || result.native.mode != tc.mode) {
					t.Fatalf("expected %s Quick View", tc.mode)
				}
				if tc.text == large && tc.mode == "" {
					if q.textDocument == nil || q.textDocument.Find(ctx, tail, quickViewProbeBytes, false, 65001) != int64(len(large)-len(tail)) {
						t.Fatal("cannot read beyond the initial probe")
					}
				}
			}
			replace := func(when string) {
				t.Helper()
				stage := path + ".tmp"
				if err := os.WriteFile(stage, []byte(tc.text), 0o600); err != nil {
					t.Fatal(err)
				}
				if err := src.Vfs.Rename(vfs.WithDestinationOverwrite(ctx, true), stage, path); err != nil {
					t.Errorf("replacement %s: %v", when, err)
				}
			}
			open()
			replace("during preview")
			q.cancelFilePreview()
			open()
			q.cancelFilePreview()
			replace("after switching files")
			open()
			q.Close()
			replace("after closing Quick View")
		})
	}
}
