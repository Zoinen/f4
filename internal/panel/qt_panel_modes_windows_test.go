//go:build windows

package panel

import (
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/vfs"
	"github.com/unxed/f4/vfs/hostmode"
)

func TestNativePanelModeWindowsMetadata(t *testing.T) {
	if hostmode.Posix() {
		t.Skip("Windows security descriptors apply to native paths")
	}
	dir := t.TempDir()
	path := filepath.Join(dir, "data.dat")
	if err := os.WriteFile(path, make([]byte, 8192), 0600); err != nil {
		t.Fatal(err)
	}
	reader := panelModeReader{ctx: t.Context(), source: vfs.NewOSVFS(dir), path: dir, owners: true, allocation: true}
	item := vfs.VFSItem{Name: filepath.Base(path), Size: 8192, KnownMetadata: vfs.MetadataExplicit}
	values := reader.read([]vfs.VFSItem{item})
	entry := &FileEntry{VFSItem: item, modeMetadata: &values[0]}
	for _, typ := range []PanelColumnType{OwnerColumn, GroupColumn, PhysicalColumn, LinkCountColumn} {
		text := panelMetadataText(reader.source, entry, PanelColumn{Type: typ, Width: 12})
		if text == "" {
			t.Errorf("missing %s on Windows", panelColumnTitle(typ))
		}
	}
	if err := os.Rename(path, path+".moved"); err != nil {
		t.Fatalf("panel kept the file locked: %v", err)
	}
}
