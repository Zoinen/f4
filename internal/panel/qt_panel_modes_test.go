package panel

import (
	"fmt"
	"slices"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/ini"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestNativePanelModeCatalog(t *testing.T) {
	resetPanelViewModes(true)
	defer resetPanelViewModes(true)
	metadata := semantic.SetPanelCatalogMetadataEnabled(true)
	defer semantic.SetPanelCatalogMetadataEnabled(metadata)
	for _, paged := range []bool{false, true} {
		t.Run(fmt.Sprintf("paged=%t", paged), func(t *testing.T) {
			previous := semantic.SetPanelCatalogRowsEnabled(paged)
			defer semantic.SetPanelCatalogRowsEnabled(previous)
			date := time.Date(2026, 8, 24, 13, 30, 0, 0, time.Local)
			entry := &FileEntry{VFSItem: vfs.VFSItem{
				Name: "notes.txt", Size: 1234567, PhysicalSize: 1245184,
				MTime: date, CTime: date.Add(-time.Hour), ATime: date.Add(time.Hour),
				UnixMode: 0644, Uid: 42, Gid: 123,
				KnownMetadata: vfs.MetadataExplicit | vfs.MetadataPermissions |
					vfs.MetadataPhysicalSize | vfs.MetadataUID | vfs.MetadataGID,
			}}
			fp := newStableInfoTestPanel(0, 0, 150, 40, vfs.NewNullVFS(0), []*FileEntry{entry})
			defer fp.unpublishSemanticMetadataSnapshot()
			defer semanticLivePanels.Delete(vtui.SemanticID(fp))
			fp.catalogProvisional = true
			fp.setGalleryPanelMode(ViewMode7)
			if fp.cursorRevealRevision() != 0 {
				t.Fatal("a provisional listing must not scroll the previous catalog")
			}
			fp.catalogProvisional = false
			fp.setGalleryPanelMode(ViewMode6)
			before := fp.SemanticPanelModel(nil, 0, true)
			if before.CursorRevealRevision == 0 {
				t.Fatal("leaving a multi-column layout must reveal the retained cursor")
			}
			fp.setGalleryPanelMode(ViewMode5)
			model := fp.SemanticPanelModel(nil, 0, true)
			if model.CursorRevealRevision <= before.CursorRevealRevision || model.CursorEntryID != before.CursorEntryID {
				t.Fatalf("retained cursor %q -> %q, reveal %d -> %d", before.CursorEntryID, model.CursorEntryID, before.CursorRevealRevision, model.CursorRevealRevision)
			}
			if before.CatalogRevision != model.CatalogRevision || before.MetadataRevision == model.MetadataRevision ||
				before.GalleryLayoutRevision == model.GalleryLayoutRevision {
				t.Fatal("a new preset needs new metadata and layout, but unchanged file identities")
			}
			check := func(row map[string]any) {
				t.Helper()
				fields := semantic.AppMap(row["displayFields"])
				for i, col := range model.GalleryColumns[1:] {
					definition := PanelViewModeSettings(ViewMode5).Columns[i+1]
					want := fp.cellText(entry, definition)
					if want == "" || fields[col.PresetField] != want {
						t.Errorf("column %s = %v, want %q", col.ID, fields[col.PresetField], want)
					}
				}
			}
			check(semantic.AppMapSlice(model.ToMap()["entries"])[0])
			read := BuildPanelCatalogMetadataChunk
			if paged {
				read = BuildLivePanelCatalogMetadataChunk
			}
			chunk, ok := read(vtui.SemanticID(fp), fp.Vfs.GetPath(), model.CatalogRevision, model.MetadataRevision, 0, 1)
			if !ok {
				t.Fatal("missing deferred metadata")
			}
			check(semantic.AppMapSlice(chunk["entries"])[0])
			if _, ok := read(vtui.SemanticID(fp), fp.Vfs.GetPath(), before.CatalogRevision, before.MetadataRevision, 0, 1); ok {
				t.Fatal("accepted stale mode metadata")
			}
		})
	}
}

func TestNativePanelModeSessionAndCustomStripes(t *testing.T) {
	resetPanelViewModes(true)
	defer resetPanelViewModes(true)
	columns, err := TextToViewSettings("N,SC,N,SF", "65%,11,65%,10")
	if err != nil {
		t.Fatal(err)
	}
	panelViewModes.overrides[ViewMode6] = &PanelViewSettings{Columns: columns}
	fp := &FileSystemPanel{DetailsColumns: []string{"modified", "name"}}
	fp.setGalleryPanelMode(ViewMode6)
	var buf strings.Builder
	WritePanelGallerySessionState(&buf, CapturePanelGallerySessionState(fp))
	saved := LoadUnifiedPanelGallerySessionState(ini.Parse(strings.NewReader("[Left]\n"+buf.String())), "Left", ViewMode6)
	restored := &FileSystemPanel{}
	RestorePanelGallerySessionState(restored, saved)
	schema := restored.semanticGalleryColumns()
	if restored.galleryPreset == nil || restored.galleryPreset.mode != ViewMode6 || restored.effectiveGalleryColumnCount() != 2 ||
		len(schema) != 2 || !schema[0].Percent || schema[0].Width != 65 ||
		!slices.Equal(schema[1].StripeFields, []string{"panel.SC.11", "panel.SF.10"}) {
		t.Fatalf("lost custom mode after restore: %+v", schema)
	}
	entry := &FileEntry{VFSItem: vfs.VFSItem{Name: "a.bin", Size: 1234567}}
	fields := restored.galleryPreset.displayFields(nil, entry)
	for _, i := range []int{1, 3} {
		if value := restored.cellText(entry, columns[i]); fields[schema[1].StripeFields[i/2]] != value {
			t.Errorf("missing independent column %d: %v", i, fields)
		}
	}
	if !restored.SetDetailsColumns([]FileFieldColumn{{FieldID: "modified"}, {FieldID: "name"}}) ||
		restored.galleryPreset != nil || !slices.Equal(restored.DetailsColumns, fp.DetailsColumns) {
		t.Fatal("explicit Details selection must restore the configured columns")
	}
}

func TestNativePanelModeWidthsAndStatus(t *testing.T) {
	resetPanelViewModes(true)
	defer resetPanelViewModes(true)
	settings := DefaultPanelViewSettings(ViewMode8)
	show := true
	settings.ShowInfoLine = &show
	settings.StatusColumns = []PanelColumn{{Type: OwnerColumn}, {Type: SizeColumn, Width: 9}}
	panelViewModes.overrides[ViewMode8] = &settings
	entry := &FileEntry{VFSItem: vfs.VFSItem{Name: "notes", Size: 2345, Uid: 42}}
	fp := newStableInfoTestPanel(0, 0, 90, 40, vfs.NewNullVFS(0), []*FileEntry{entry})
	fp.GalleryColumnWidths = map[string]int{"name": 96}
	fp.setGalleryPanelMode(ViewMode8)
	if !fp.SetGalleryColumnWidths([]GalleryColumnWidth{{ID: "owner", Width: 170}, {ID: "name", Width: 600}}) {
		t.Fatal("preset resize rejected")
	}
	model := fp.SemanticPanelModel(nil, 0, true)
	if !model.ShowFileInfo || strings.Join(strings.Fields(model.StatusText), " ") != "42 2345" {
		t.Fatalf("missing custom file info: %q", model.StatusText)
	}
	if col := model.GalleryColumns[2]; col.Width != 170 || col.AutoWidth {
		t.Fatalf("owner resize lost: %+v", col)
	}
	fp.setGalleryPanelMode(ViewModeDetailed)
	if col := fp.semanticGalleryColumns()[0]; col.Width != 96 {
		t.Fatalf("preset resize overwrote regular Details: %+v", col)
	}
}
