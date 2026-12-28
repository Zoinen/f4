package panel

import (
	"context"
	"fmt"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

type quickViewLookupVFS struct {
	vfs.VFS
	lookups int
}

func (fs *quickViewLookupVFS) PanelEntryPath(directory, name string) string {
	fs.lookups++
	return fs.Join(directory, name)
}

func pagedVideoPreview(t testing.TB, count int) (*QuickViewPanel, *quickViewLookupVFS, map[string]any) {
	t.Helper()
	previous := semantic.SetPanelCatalogRowsEnabled(true)
	t.Cleanup(func() { semantic.SetPanelCatalogRowsEnabled(previous) })
	fs := &quickViewLookupVFS{VFS: vfs.NewOSVFS(t.TempDir())}
	source := &FileSystemPanel{Vfs: fs, Entries: make([]*FileEntry, count)}
	for i := range source.Entries {
		source.Entries[i] = &FileEntry{VFSItem: vfs.VFSItem{Name: fmt.Sprintf("clip-%d.mp4", i)}}
	}
	source.updateSemanticRevisions()
	q := NewQuickViewPanel(source)
	t.Cleanup(q.Close)
	q.setNativeVideos(true)
	last := count - 1
	kind, _ := source.semanticSourceInfo()
	id, _ := source.semanticEntryMetadata(source.Entries[last], kind)
	fs.lookups = 0
	return q, fs, map[string]any{"sourcePanelId": vtui.SemanticID(source),
		"catalogRevision": source.catalogRevision, "generation": int64(1), "entryId": id, "index": last}
}

func TestQuickViewHoverReusesValidatedPagedRow(t *testing.T) {
	q, fs, action := pagedVideoPreview(t, 74)
	if !q.applyPreviewRequest(action) {
		t.Fatal("hover rejected")
	}
	if model := q.semanticModel(1, 0, false); model.EntryID != action["entryId"] || model.PreviewKind != "video" {
		t.Fatalf("wrong preview: %+v", model)
	}
	if fs.lookups >= len(q.src.Entries) {
		t.Fatalf("hover scanned the catalog: %d row lookups", fs.lookups)
	}
	// A cached row must still match its stable identity after a silent reorder.
	entries := q.src.Entries
	last := len(entries) - 1
	entries[1], entries[last] = entries[last], entries[1]
	if got := q.previewIndex(); got != 1 {
		t.Fatalf("preview followed the old position after reorder: got %d", got)
	}
}

func BenchmarkQuickViewHoverPagedRow(b *testing.B) {
	for _, count := range []int{74, 10000} {
		b.Run(fmt.Sprint(count), func(b *testing.B) {
			q, _, action := pagedVideoPreview(b, count)
			for i := int64(1); b.Loop(); i++ {
				action["generation"] = i
				if !q.applyPreviewRequest(action) {
					b.Fatal("hover rejected")
				}
				q.semanticModel(1, 0, false)
			}
		})
	}
}

func TestQuickViewHoverPreservesCursorAndRejectsStaleRequests(t *testing.T) {
	q, source, _ := newQuickViewProviderFixture(t, map[string][]byte{
		"a.txt": []byte("first"), "b.txt": []byte("second"),
	})
	source.updateSemanticRevisions()
	source.catalogRevision = 7
	before := source.GetCursorIndex()
	other := 1 - before
	kind, _ := source.semanticSourceInfo()
	id, _ := source.semanticEntryMetadata(source.Entries[other], kind)
	action := map[string]any{"sourcePanelId": vtui.SemanticID(source),
		"catalogRevision": int64(7), "generation": int64(1), "entryId": id}
	if !q.applyPreviewRequest(action) {
		t.Fatal("preview rejected")
	}
	waitForQuickView(t, func() bool { return !q.cacheLoading })
	model := q.semanticModel(1, 0, false)
	if model.EntryID != id || source.GetCursorIndex() != before {
		t.Fatalf("preview changed cursor or target: %+v", model)
	}
	for _, entry := range source.Entries {
		if entry.Selected {
			t.Fatal("hover selected a file")
		}
	}
	if q.applyPreviewRequest(action) {
		t.Fatal("accepted repeated generation")
	}
	action["generation"] = int64(2)
	action["catalogRevision"] = int64(6)
	if q.applyPreviewRequest(action) {
		t.Fatal("accepted stale catalog")
	}
	action["catalogRevision"] = int64(7)
	action["entryId"] = ""
	if !q.applyPreviewRequest(action) {
		t.Fatal("clear rejected")
	}
	if q.semanticModel(1, 0, false).Name != source.Entries[before].Name {
		t.Fatal("clear did not restore cursor preview")
	}
}

func TestQuickViewNativeImageDoesNotDecodeOrSerialize(t *testing.T) {
	q, _, _ := newQuickViewProviderFixture(t, map[string][]byte{"broken.png": []byte("not a PNG")})
	q.setNativeImages(true)
	model := q.semanticModel(1, 0, false)
	if model.PreviewKind != "image" || model.ImageRenderer != "gallery" ||
		model.Loading || model.ImageSource != "" || q.imageSurf != nil || q.cacheReadErr != nil {
		t.Fatalf("native preview entered Go decoding: %+v", model)
	}
	q.setNativeImages(false)
	q.semanticModel(1, 0, false)
	waitForQuickView(t, func() bool { return q.cacheReadErr != nil })
	if q.semanticModel(1, 0, false).PreviewKind != "error" {
		t.Fatal("built-in mode did not decode the original file")
	}
}

func TestQuickViewNativeVideoDoesNotReadOrSerialize(t *testing.T) {
	q, _, _ := newQuickViewProviderFixture(t, map[string][]byte{
		"clip.mp4": []byte("video bytes must stay in the source broker"),
	})
	q.setNativeMedia(false, true)
	model := q.semanticModel(1, 0, false)
	if model.PreviewKind != "video" || model.ImageRenderer != "gallery" ||
		model.Loading || model.ImageSource != "" || len(q.cacheRaw) != 0 ||
		q.cacheReadErr != nil {
		t.Fatalf("native video entered the Go read/serialization path: %+v", model)
	}
	if !q.cacheVideo {
		t.Fatal("native video preview was not kept as an opaque source identity")
	}
	q.setNativeVideos(false)
	if fallback := q.semanticModel(1, 0, false); fallback.PreviewKind == "video" {
		t.Fatal("video stayed in the native player after playback was disabled")
	}
	q.setNativeVideos(true)
	if restored := q.semanticModel(1, 0, false); restored.PreviewKind != "video" || restored.Loading {
		t.Fatal("enabling playback did not replace the fallback preview")
	}
}

func TestQuickViewDistinguishesTypeScriptFromTransportStreams(t *testing.T) {
	stream := make([]byte, 3*188)
	for offset := 0; offset < len(stream); offset += 188 {
		stream[offset] = 0x47
	}
	for _, tc := range []struct {
		name string
		data []byte
		kind string
	}{
		{"source.ts", []byte("const value: string = 'Привет';"), "text"},
		{"large.TS", []byte(strings.Repeat("export const a = 1;\n", 2000)), "text"},
		{"empty.ts", nil, "text"},
		{"clip.ts", stream, "video"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			q, _, _ := newQuickViewProviderFixture(t, map[string][]byte{tc.name: tc.data})
			q.nativeText = true
			q.setNativeMedia(true, true)
			q.semanticModel(1, 0, false)
			waitForQuickView(t, func() bool { return !q.cacheLoading })
			model := q.semanticModel(1, 0, false)
			if model.PreviewKind != tc.kind {
				t.Fatalf("got %q, want %q", model.PreviewKind, tc.kind)
			}
			if tc.kind == "video" && (len(q.cacheRaw) != 0 || q.textDocument != nil || model.ImageRenderer != "gallery") {
				t.Fatal("transport stream retained a text preview")
			}
			if tc.kind == "text" && len(tc.data) > quickViewProbeBytes && q.textDocument == nil {
				t.Fatal("large TypeScript preview lost its paged reader")
			}
		})
	}
}

func TestQuickViewVideoSupportCanChangeDuringStreamDetection(t *testing.T) {
	q, _, _ := newQuickViewProviderFixture(t, map[string][]byte{"clip.ts": make([]byte, 188*3)})
	q.setNativeMedia(true, true)
	q.semanticModel(1, 0, false)
	q.setNativeVideos(false)
	q.semanticModel(1, 0, false)
	waitForQuickView(t, func() bool { return !q.cacheLoading })
	if q.cacheVideo {
		t.Fatal("late stream probe activated a disabled player")
	}
}

func TestPDFQuickViewUsesNegotiatedGalleryDecoder(t *testing.T) {
	restore := semantic.BeginNativeImageExtensions([]string{"pdf", "webp"})
	t.Cleanup(restore)
	q, source, _ := newQuickViewProviderFixture(t, map[string][]byte{
		"manual.PDF": []byte("PDF bytes must stay in the source broker"),
	})
	q.setNativeImages(true)
	model := q.semanticModel(1, 0, false)
	if model.PreviewKind != "image" || model.ImageRenderer != "gallery" ||
		model.Loading || model.ImageSource != "" || len(q.cacheRaw) != 0 {
		t.Fatalf("native PDF entered the Go preview path: %+v", model)
	}
	if !semanticEntryIsImage(source.Entries[0], semanticImageExtensions()) {
		t.Fatal("catalog did not mark a PDF with a negotiated Qt decoder as viewable")
	}
	restore()
	if semanticEntryIsImage(source.Entries[0], semanticImageExtensions()) {
		t.Fatal("PDF was advertised without a native decoder")
	}
}

func TestQuickViewHoverSupersedesAsyncPreview(t *testing.T) {
	started, cancelled := make(chan struct{}), make(chan struct{})
	provider := &quickViewTestProvider{name: "hover-cancel", priority: 1000,
		match: func(r vfs.QuickViewRequest) bool { return strings.HasSuffix(r.Path, ".hovercancel") },
		preview: func(ctx context.Context, r vfs.QuickViewRequest) (vfs.QuickViewResult, error) {
			close(started)
			<-ctx.Done()
			close(cancelled)
			return vfs.QuickViewResult{Lines: []string{"obsolete"}}, nil
		}}
	registerQuickViewTestProvider(t, provider)
	q, source, _ := newQuickViewProviderFixture(t, map[string][]byte{"cursor.txt": []byte("cursor"), "hover.hovercancel": []byte("slow")})
	hover := 0
	for i, entry := range source.Entries {
		if entry.Name == "cursor.txt" {
			source.CursorIdx = i
		} else {
			hover = i
		}
	}
	source.updateSemanticRevisions()
	kind, _ := source.semanticSourceInfo()
	id, _ := source.semanticEntryMetadata(source.Entries[hover], kind)
	action := map[string]any{"sourcePanelId": vtui.SemanticID(source), "catalogRevision": source.catalogRevision, "entryId": id, "generation": int64(1)}
	if !q.applyPreviewRequest(action) {
		t.Fatal("hover rejected")
	}
	select {
	case <-started:
	case <-time.After(time.Second):
		t.Fatal("hover work did not start")
	}
	action["entryId"], action["generation"] = "", int64(2)
	if !q.applyPreviewRequest(action) {
		t.Fatal("clear rejected")
	}
	select {
	case <-cancelled:
	case <-time.After(time.Second):
		t.Fatal("obsolete work was not cancelled")
	}
	waitForQuickView(t, func() bool { return !q.cacheLoading })
	if q.semanticModel(1, 0, false).Name != "cursor.txt" || strings.Contains(strings.Join(q.cacheLines, ""), "obsolete") {
		t.Fatal("stale hover replaced cursor preview")
	}
}

func TestQuickViewCursorAndCatalogChangesClearHover(t *testing.T) {
	for _, changeCatalog := range []bool{false, true} {
		q, source, _ := newQuickViewProviderFixture(t, map[string][]byte{"a.txt": []byte("a"), "b.txt": []byte("b")})
		source.updateSemanticRevisions()
		other := 1 - source.GetCursorIndex()
		kind, _ := source.semanticSourceInfo()
		id, _ := source.semanticEntryMetadata(source.Entries[other], kind)
		if !q.applyPreviewRequest(map[string]any{"sourcePanelId": vtui.SemanticID(source), "catalogRevision": source.catalogRevision, "entryId": id, "generation": int64(1)}) {
			t.Fatal("hover rejected")
		}
		if changeCatalog {
			source.catalogRevision++
		} else {
			source.CursorIdx = other
		}
		q.prepareSelection()
		if q.previewEntryID != "" {
			t.Fatal("hover survived source navigation")
		}
	}
}
