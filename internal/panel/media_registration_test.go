package panel

import (
	"fmt"
	"testing"

	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
)

func TestSemanticStaticEntryRegistersBrokerSourceDescriptor(t *testing.T) {
	filesystem := newRegistrationMediaVFS(t)
	broker := installRegistrationRecorder(t)
	panel := &FileSystemPanel{Vfs: filesystem, Entries: []*FileEntry{{VFSItem: mediaRegistrationItem}}}
	panel.updateSemanticRevisions()
	static := panel.semanticStaticPanelData("vfs")
	if len(static.entries) != 1 || static.entries[0].Source == nil {
		t.Fatalf("semantic entries = %#v", static.entries)
	}
	if len(broker.registrations) != 1 || broker.registrations[0].Item.Revision != mediaRegistrationItem.Revision || broker.registrations[0].FS != filesystem {
		t.Fatal("wrong media registration")
	}
	source := static.entries[0].Source
	if source.ResourceID == "" || source.SourceKey == "" || source.Version != "sentinel-version" ||
		source.VersionStrength != "strong" || source.AccessProfile != "nativeRange" || source.StorageClass != "network" {
		t.Fatalf("semantic source = %#v", source)
	}
}

func TestDeferredSemanticStaticCatalogRegistersOnlyImageSources(t *testing.T) {
	previousText := semantic.TextThumbnailsEnabled.Swap(false)
	t.Cleanup(func() { semantic.TextThumbnailsEnabled.Store(previousText) })
	previousCapability := semantic.SetPanelCatalogMetadataEnabled(true)
	t.Cleanup(func() { semantic.SetPanelCatalogMetadataEnabled(previousCapability) })

	filesystem := newRegistrationMediaVFS(t)
	broker := installRegistrationRecorder(t)

	panel := &FileSystemPanel{
		Vfs: filesystem,
		Entries: []*FileEntry{
			{VFSItem: vfs.VFSItem{Name: "image.jpg", Size: 10, SizeKnown: true}},
			{VFSItem: vfs.VFSItem{Name: "notes.txt", Size: 20, SizeKnown: true}},
			{VFSItem: vfs.VFSItem{Name: "folder", IsDir: true}},
		},
	}
	panel.updateSemanticRevisions()
	static := panel.semanticStaticPanelData("vfs")
	if len(static.entries) != 3 {
		t.Fatalf("semantic entries = %#v", static.entries)
	}
	if static.entries[0].Source == nil || !static.entries[0].IsImage {
		t.Fatalf("image source was omitted: %#v", static.entries[0])
	}
	if static.entries[1].Source != nil || static.entries[1].IsImage {
		t.Fatalf("non-image source was registered: %#v", static.entries[1])
	}
	if static.entries[2].Source != nil {
		t.Fatalf("directory source was registered: %#v", static.entries[2])
	}
	if ids := broker.registrations; len(ids) != 1 {
		t.Fatalf("broker resources = %d, want one image resource", len(ids))
	}
}

func TestPackageIconsUseVersionedSourcesWithoutBecomingThumbnails(t *testing.T) {
	previous := semantic.SetPanelCatalogMetadataEnabled(true)
	t.Cleanup(func() { semantic.SetPanelCatalogMetadataEnabled(previous) })
	broker := installRegistrationRecorder(t)
	panel := &FileSystemPanel{Vfs: newRegistrationMediaVFS(t), Entries: []*FileEntry{
		{VFSItem: vfs.VFSItem{Name: "App.ApK"}},
		{VFSItem: vfs.VFSItem{Name: "App.IpK"}},
		{VFSItem: vfs.VFSItem{Name: "folder.apk", IsDir: true}},
		{VFSItem: vfs.VFSItem{Name: "folder.ipk", IsDir: true}},
		{VFSItem: vfs.VFSItem{Name: "app.apk.bak"}},
		{VFSItem: vfs.VFSItem{Name: "app.ipk.bak"}},
	}}
	panel.updateSemanticRevisions()
	static := panel.semanticStaticPanelData("vfs")
	paged, _, ok := panel.semanticPagedRows(0, len(panel.Entries))
	if !ok || len(paged) != len(panel.Entries) || len(static.entries) != len(paged) {
		t.Fatal("incomplete package catalog")
	}
	for i := range paged {
		for _, row := range []extui.FileEntryModel{static.entries[i], paged[i]} {
			if row.IsImage || row.ThumbnailKind != "" || (row.Source != nil) != (i < 2) {
				t.Fatalf("unexpected package classification: %#v", row)
			}
			if i < 2 && (row.Source.ResourceID == "" || row.MinimalToMap()["source"] == nil) {
				t.Fatal("package source missing on the wire")
			}
		}
	}
	if len(broker.registrations) != 4 || semanticPackageIconSource(panel.Entries[0], vfs.ReadAccessMaterializeOnce) ||
		semanticPackageIconSource(panel.Entries[1], vfs.ReadAccessHybridRange) {
		t.Fatal("package icon requested for an expensive source")
	}
}

func TestIconAndCursorThumbnailsRegisterImageSources(t *testing.T) {
	t.Cleanup(semantic.BeginNativeImageExtensions([]string{"ico", "cur", "icns"}))
	previous := semantic.SetPanelCatalogMetadataEnabled(true)
	t.Cleanup(func() { semantic.SetPanelCatalogMetadataEnabled(previous) })
	installRegistrationRecorder(t)
	panel := &FileSystemPanel{Vfs: newRegistrationMediaVFS(t), Entries: []*FileEntry{
		{VFSItem: vfs.VFSItem{Name: "App.ICO"}},
		{VFSItem: vfs.VFSItem{Name: "arrow.Cur"}},
		{VFSItem: vfs.VFSItem{Name: "MacApp.ICNS"}},
		{VFSItem: vfs.VFSItem{Name: "folder.icns", IsDir: true}},
		{VFSItem: vfs.VFSItem{Name: "dir.ico", IsDir: true}},
		{VFSItem: vfs.VFSItem{Name: "App.lnk"}},
	}}
	panel.updateSemanticRevisions()
	static := panel.semanticStaticPanelData("local")
	paged, _, ok := panel.semanticPagedRows(0, len(panel.Entries))
	if !ok || len(paged) != len(panel.Entries) || len(static.entries) != len(paged) {
		t.Fatal("incomplete image catalog")
	}
	for i := range paged {
		for _, row := range []extui.FileEntryModel{static.entries[i], paged[i]} {
			if row.IsImage != (i < 3) || (row.Source != nil) != (i < 3) {
				t.Errorf("wrong thumbnail source for %q: %#v", row.Name, row)
			}
		}
	}
}

func TestTextThumbnailsRequireBoundedReads(t *testing.T) {
	previous := semantic.TextThumbnailsEnabled.Swap(true)
	t.Cleanup(func() { semantic.TextThumbnailsEnabled.Store(previous) })
	for profile, want := range map[vfs.ReadAccessProfile]bool{
		vfs.ReadAccessDirectLocal:     true,
		vfs.ReadAccessNativeRange:     true,
		vfs.ReadAccessHybridRange:     false,
		vfs.ReadAccessMaterializeOnce: false,
	} {
		if got := semanticTextThumbnails(profile); got != want {
			t.Errorf("text thumbnails on %v = %v, want %v", profile, got, want)
		}
	}
}

func TestOfficeThumbnailsUseVersionedPanelSources(t *testing.T) {
	previous := semantic.OfficeThumbnailsEnabled.Swap(true)
	t.Cleanup(func() { semantic.OfficeThumbnailsEnabled.Store(previous) })
	text := semantic.TextThumbnailsEnabled.Swap(true)
	t.Cleanup(func() { semantic.TextThumbnailsEnabled.Store(text) })
	metadata := semantic.SetPanelCatalogMetadataEnabled(true)
	t.Cleanup(func() { semantic.SetPanelCatalogMetadataEnabled(metadata) })
	installRegistrationRecorder(t)
	panel := &FileSystemPanel{Vfs: newRegistrationMediaVFS(t)}
	for _, name := range []string{"Report.doc", "New.DOCX", "Plan.xLs", "Data.xlsx"} {
		panel.Entries = append(panel.Entries, &FileEntry{VFSItem: vfs.VFSItem{Name: name}})
	}
	panel.updateSemanticRevisions()
	static := panel.semanticStaticPanelData("local")
	paged, _, ok := panel.semanticPagedRows(0, len(panel.Entries))
	if !ok || len(paged) != len(panel.Entries) {
		t.Fatal("missing Office catalog")
	}
	for i := range paged {
		for _, row := range []extui.FileEntryModel{static.entries[i], paged[i]} {
			if row.IsImage || row.MinimalToMap()["thumbnailKind"] != "office" || row.Source == nil || row.Source.Version != "sentinel-version" {
				t.Fatalf("wrong Office preview: %#v", row)
			}
		}
	}
	semantic.OfficeThumbnailsEnabled.Store(false)
	if semanticEntryThumbnailKind(panel.Entries[0], true) != "" {
		t.Fatal("Office previews must be negotiated with the host")
	}
}

func TestTextThumbnailsUseVersionedSourcesWithoutBecomingImages(t *testing.T) {
	previousText := semantic.TextThumbnailsEnabled.Swap(true)
	t.Cleanup(func() { semantic.TextThumbnailsEnabled.Store(previousText) })
	previousMetadata := semantic.SetPanelCatalogMetadataEnabled(true)
	t.Cleanup(func() { semantic.SetPanelCatalogMetadataEnabled(previousMetadata) })
	broker := installRegistrationRecorder(t)
	panel := &FileSystemPanel{Vfs: newRegistrationMediaVFS(t), Entries: []*FileEntry{
		{VFSItem: vfs.VFSItem{Name: "Notes.MD"}},
		{VFSItem: vfs.VFSItem{Name: "readme.TxT"}},
		{VFSItem: vfs.VFSItem{Name: "Data.CSV"}},
		{VFSItem: vfs.VFSItem{Name: "Results.tsv"}},
		{VFSItem: vfs.VFSItem{Name: "Export.tab"}},
		{VFSItem: vfs.VFSItem{Name: "folder.md", IsDir: true}},
		{VFSItem: vfs.VFSItem{Name: "backup.txt.bak"}},
	}}
	panel.updateSemanticRevisions()
	static := panel.semanticStaticPanelData("local")
	paged, _, ok := panel.semanticPagedRows(0, len(panel.Entries))
	if !ok || len(paged) != len(static.entries) {
		t.Fatal("missing text catalog page")
	}
	for i := range paged {
		for _, row := range []extui.FileEntryModel{static.entries[i], paged[i]} {
			if i < 5 {
				if row.IsImage || row.ThumbnailKind != "text" || row.Source == nil {
					t.Fatalf("missing text preview for %q: %#v", row.Name, row)
				}
				if row.Source.Version != "sentinel-version" || row.MinimalToMap()["thumbnailKind"] != "text" {
					t.Fatalf("lost text thumbnail identity for %q", row.Name)
				}
			} else if row.ThumbnailKind != "" || row.Source != nil {
				t.Fatalf("unexpected preview for %q", row.Name)
			}
		}
	}
	if len(broker.registrations) != 10 {
		t.Fatalf("got %d registrations, want five per catalog", len(broker.registrations))
	}
}

var mediaRegistrationItem = vfs.VFSItem{Name: "image.jpg", Size: 10, SizeKnown: true, Revision: "opaque-revision"}

func newRegistrationMediaVFS(t *testing.T) vfs.VFS { return vfs.NewOSVFS(t.TempDir()) }

type registrationRecorder struct {
	registrations         []plughost.MediaSourceRegistration
	committed             []string
	directories           []plughost.MediaSourceRegistration
	directoryIDs          []string
	directoryPageComplete []bool
}

func (r *registrationRecorder) RegisterDirectory(reg plughost.MediaSourceRegistration) plughost.DirectorySourceDescriptor {
	r.directories = append(r.directories, reg)
	return plughost.DirectorySourceDescriptor{ResourceID: "directory-resource", SourceKey: "directory-key", Version: "observation"}
}
func (r *registrationRecorder) CommitDirectoryPanel(_ string, _ int64, ids []string) {
	r.directoryIDs = append([]string(nil), ids...)
}
func (r *registrationRecorder) CommitDirectoryPanelPage(_ string, _ int64, ids []string, complete bool) {
	r.directoryIDs = append([]string(nil), ids...)
	r.directoryPageComplete = append(r.directoryPageComplete, complete)
}

func TestPagedDirectoryPreviewAuthorityIsNegotiated(t *testing.T) {
	old := semantic.DirectoryPreviewsEnabled.Load()
	t.Cleanup(func() { semantic.DirectoryPreviewsEnabled.Store(old) })
	filesystem := newRegistrationMediaVFS(t)
	broker := installRegistrationRecorder(t)
	p := &FileSystemPanel{Vfs: filesystem, Entries: []*FileEntry{
		{VFSItem: vfs.VFSItem{Name: "..", IsDir: true}},
		{VFSItem: vfs.VFSItem{Name: "album", IsDir: true}},
	}}
	p.updateSemanticRevisions()
	semantic.DirectoryPreviewsEnabled.Store(false)
	rows, _, ok := p.semanticPagedRows(0, 2)
	if !ok || rows[1].DirectorySource != nil {
		t.Fatal("older peer received directory authority")
	}
	semantic.DirectoryPreviewsEnabled.Store(true)
	rows, _, ok = p.semanticPagedRows(0, 2)
	if !ok || rows[0].DirectorySource != nil || rows[1].DirectorySource == nil {
		t.Fatalf("directory rows: %#v", rows)
	}
	if len(broker.directories) != 1 || broker.directories[0].FS != filesystem || len(broker.directoryIDs) != 1 {
		t.Fatal("directory authority was not committed")
	}
	if rows[1].Source != nil || rows[1].MinimalToMap()["directorySource"] == nil {
		t.Fatal("directory authority confused with image source")
	}
}

func TestRefreshRetainsMediaAcrossPages(t *testing.T) {
	old := semantic.DirectoryPreviewsEnabled.Swap(true)
	delta := semantic.PanelCatalogDeltaEnabled.Swap(true)
	t.Cleanup(func() {
		semantic.DirectoryPreviewsEnabled.Store(old)
		semantic.PanelCatalogDeltaEnabled.Store(delta)
	})
	broker := installRegistrationRecorder(t)
	panel := &FileSystemPanel{Vfs: newRegistrationMediaVFS(t), SortMode: SortUnsorted, mediaSourceEpoch: 5, Entries: []*FileEntry{
		{VFSItem: vfs.VFSItem{Name: "album", IsDir: true, Revision: "v1"}},
		{VFSItem: vfs.VFSItem{Name: "photo.jpg", Revision: "v1"}},
		{VFSItem: vfs.VFSItem{Name: "changed.txt", Revision: "v1"}},
	}}
	panel.ensureSemanticPagedRevisions("vfs")
	panel.semanticPagedRows(0, 2)
	next := []*FileEntry{{VFSItem: panel.Entries[0].VFSItem}, {VFSItem: panel.Entries[1].VFSItem},
		{VFSItem: vfs.VFSItem{Name: "changed.txt", Revision: "v2"}}}
	if !panel.reconcileDirectoryEntries(next) {
		t.Fatal("missed overwrite")
	}
	panel.mediaSourceEpoch++
	panel.markSemanticCatalogMutation()
	panel.ensureSemanticPagedRevisions("vfs")
	panel.semanticPagedRows(0, 1)
	if len(broker.committed) != 1 || broker.committed[0] != "sentinel-resource" {
		t.Error("retained image outside the new page lost its read authority")
	}
	if got := broker.directories[len(broker.directories)-1].SourceEpoch; got != 5 {
		t.Errorf("unchanged directory preview epoch advanced to %d", got)
	}
	rows, _, _ := panel.semanticPagedRows(1, 1)
	if got := rows[0].Source.Generation; got != 5 {
		t.Errorf("unchanged image generation advanced to %d", got)
	}
}

func TestPagedDirectoryPreviewAuthorityUsesPartialCommit(t *testing.T) {
	old := semantic.DirectoryPreviewsEnabled.Load()
	t.Cleanup(func() { semantic.DirectoryPreviewsEnabled.Store(old) })
	filesystem := newRegistrationMediaVFS(t)
	broker := installRegistrationRecorder(t)
	entries := make([]*FileEntry, 64)
	for i := range entries {
		entries[i] = &FileEntry{VFSItem: vfs.VFSItem{
			Name: fmt.Sprintf("album-%02d", i), IsDir: true,
		}}
	}
	p := &FileSystemPanel{Vfs: filesystem, Entries: entries}
	p.updateSemanticRevisions()
	semantic.DirectoryPreviewsEnabled.Store(true)
	if rows, _, ok := p.semanticPagedRows(0, 48); !ok || len(rows) != 48 {
		t.Fatalf("first directory page: ok=%v rows=%d", ok, len(rows))
	}
	if len(broker.directoryPageComplete) != 1 || broker.directoryPageComplete[0] {
		t.Fatalf("first page was committed as a complete catalog: %#v", broker.directoryPageComplete)
	}
	if rows, _, ok := p.semanticPagedRows(48, 48); !ok || len(rows) != 16 {
		t.Fatalf("second directory page: ok=%v rows=%d", ok, len(rows))
	}
	if len(broker.directoryPageComplete) != 2 || broker.directoryPageComplete[1] {
		t.Fatalf("second page was committed as a complete catalog: %#v", broker.directoryPageComplete)
	}
}

func (r *registrationRecorder) Register(reg plughost.MediaSourceRegistration) plughost.ImageSourceDescriptor {
	r.registrations = append(r.registrations, reg)
	return plughost.ImageSourceDescriptor{ResourceID: "sentinel-resource", SourceKey: "sentinel-key", Version: "sentinel-version", VersionStrength: "strong", AccessProfile: "nativeRange", StorageClass: "network"}
}
func (r *registrationRecorder) CommitPanel(_ string, _ int64, ids []string) {
	r.committed = append([]string(nil), ids...)
}
func installRegistrationRecorder(t *testing.T) *registrationRecorder {
	old := currentPanelMediaRegistry
	r := &registrationRecorder{}
	currentPanelMediaRegistry = func() panelMediaRegistry { return r }
	t.Cleanup(func() { currentPanelMediaRegistry = old })
	return r
}
