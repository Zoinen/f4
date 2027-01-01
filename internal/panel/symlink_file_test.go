package panel

import (
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestFileSymlinkPanelSizeAndThumbnail(t *testing.T) {
	root := t.TempDir()
	dir := filepath.Join(root, "links")
	if err := os.Mkdir(dir, 0700); err != nil {
		t.Fatal(err)
	}
	const video = "linked.mp4"
	const content = "video source bytes"
	target := filepath.Join(root, "original.mp4")
	if err := os.WriteFile(target, []byte(content), 0600); err != nil {
		t.Fatal(err)
	}
	stamp := time.Unix(1600000000, 0)
	if err := os.Chtimes(target, stamp, stamp); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(root, "empty"), nil, 0600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(filepath.Join("..", "original.mp4"), filepath.Join(dir, video)); err != nil {
		t.Skipf("cannot create symbolic links: %v", err)
	}
	for name, dest := range map[string]string{"empty.bin": "empty", "broken.mp4": "missing", "folder": "."} {
		if err := os.Symlink(filepath.Join(root, dest), filepath.Join(dir, name)); err != nil {
			t.Fatal(err)
		}
	}
	for _, mode := range []string{"windowed", "phased", "ordinary"} {
		t.Run(mode, func(t *testing.T) {
			t.Cleanup(testutil.SwapFrameManager(t))
			vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
			before := config.App
			oldRows := semantic.SetPanelCatalogRowsEnabled(mode == "windowed")
			t.Cleanup(func() {
				config.App = before
				semantic.SetPanelCatalogRowsEnabled(oldRows)
			})
			config.App = config.DefaultConfig()
			config.App.SyncPanelLoad = mode == "ordinary"
			config.App.WatchDirectories = false
			fs := vfs.NewOSVFS(dir)
			fp := NewFileSystemPanel(0, 0, 80, 20, fs)
			waitForLoad(t, fp)
			entry := func(name string) *FileEntry {
				t.Helper()
				for _, e := range fp.Entries {
					if e.Name == name {
						return e
					}
				}
				t.Fatalf("missing link %q", name)
				return nil
			}
			e := entry(video)
			if !e.IsSymlink || e.IsDir || !e.SizeKnown || e.Size != int64(len(content)) || !e.MTime.Equal(stamp) ||
				entrySizeText(e) != "18" || semanticFileSize(e) != "18" {
				t.Errorf("linked video size=%d time=%v column=%q Qt=%q", e.Size, e.MTime, entrySizeText(e), semanticFileSize(e))
			}
			if e := entry("empty.bin"); !e.SizeKnown || e.Size != 0 || entrySizeText(e) != "0" {
				t.Errorf("empty target size=%d column=%q", e.Size, entrySizeText(e))
			}
			if e := entry("folder"); !e.IsDir || !e.IsSymlink {
				t.Fatal("directory link lost its identity")
			}
			if e := entry("broken.mp4"); !e.IsSymlink || e.IsDir || semanticEntryThumbnailKind(e, true) != "" {
				t.Error("dangling link must stay visible without a video thumbnail")
			}
			checkLinkedVideoSources(t, fp, video, content)

			config.App = config.WithOption(config.App, "Panel", "ResolveFileSymlinks", "0")
			fp.ReadDirectory()
			waitForLoad(t, fp)
			e = entry(video)
			if !e.IsSymlink || entrySizeText(e) != entrySizeText(entry("broken.mp4")) ||
				semanticEntryThumbnailKind(e, true) != "" || semanticFileSizeValue(e) >= 0 {
				t.Errorf("disabled resolution still supplies a target size or thumbnail: %q, %q", semanticFileSize(e), semanticEntryThumbnailKind(e, true))
			}
		})
	}
}

func checkLinkedVideoSources(t *testing.T, fp *FileSystemPanel, name, content string) {
	t.Helper()
	broker, err := plughost.NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	old := currentPanelMediaRegistry
	currentPanelMediaRegistry = func() panelMediaRegistry { return broker }
	t.Cleanup(func() {
		currentPanelMediaRegistry = old
		_ = broker.Close()
	})
	fp.updateSemanticRevisions()
	check := func(rows []extui.FileEntryModel) {
		t.Helper()
		for _, row := range rows {
			if row.Name != name {
				continue
			}
			if row.ThumbnailKind != "video" || row.Source == nil || row.Source.ResourceID == "" || filepath.Base(row.Path) != name {
				t.Fatalf("missing video source for link %q: %+v", name, row)
			}
			id := row.Source.ResourceID
			path, lease, size, _, err := broker.Materialize(t.Context(), id)
			if err != nil {
				t.Errorf("materialize linked video: %v", err)
				return
			}
			defer broker.Release(id, lease)
			if path == "" || !row.Source.SizeKnown || row.Source.Size != int64(len(content)) || size != row.Source.Size {
				t.Errorf("video descriptor=%+v materialized size=%d", row.Source, size)
			}
			data, _, err := broker.ReadRange(t.Context(), id, 0, len(content))
			if err != nil || string(data) != content {
				t.Errorf("read linked video: got %q, err=%v", data, err)
			}
			return
		}
		t.Errorf("no row for %q", name)
	}
	check(fp.semanticStaticPanelData("local").entries)
	paged, _, ok := fp.semanticPagedRows(0, len(fp.Entries))
	if !ok {
		t.Fatal("missing catalog page")
	}
	check(paged)
}
