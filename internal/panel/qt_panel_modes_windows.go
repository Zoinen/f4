//go:build windows

package panel

import (
	"context"
	"path/filepath"

	"golang.org/x/sys/windows"

	"github.com/unxed/f4/vfs"
	"github.com/unxed/f4/vfs/hostmode"
	"github.com/unxed/vtui"
)

// FindFirstFile doesn't include ACL identities or allocated bytes. Read only
// materialized rows requested by the renderer, in one bounded batch at a time.
// The queue and FileEntry objects are owned exclusively by the UI thread.
type panelModeReader struct {
	ctx                       context.Context
	cancel                    context.CancelFunc
	source                    *vfs.OSVFS
	path                      string
	generation                uint64
	owners, allocation, links bool
	seen                      map[*FileEntry]bool
	pending                   []*FileEntry
	busy                      bool
}

func (fp *FileSystemPanel) stopPanelModeReader() {
	if r := fp.modeReader; r != nil {
		r.cancel()
		fp.modeReader = nil
	}
}

func (fp *FileSystemPanel) requestPanelModeMetadata(source semanticPagedEntrySource, start, end int) {
	p := fp.galleryPreset
	if p == nil || fp.IsLoading || start >= end || vtui.ActiveBackend() != "qt" || hostmode.Posix() {
		return
	}
	fs, local := fp.Vfs.(*vfs.OSVFS)
	if !local {
		return
	}
	r := fp.modeReader
	if r == nil || r.source != fs || r.generation != fp.loadGeneration || r.path != fs.GetPath() {
		fp.stopPanelModeReader()
		owners := p.shows(OwnerColumn) || p.shows(GroupColumn)
		allocation, links := p.shows(PhysicalColumn), p.shows(LinkCountColumn)
		if !owners && !allocation && !links {
			return
		}
		ctx, cancel := context.WithCancel(context.Background())
		r = &panelModeReader{ctx: ctx, cancel: cancel, source: fs, path: fs.GetPath(),
			generation: fp.loadGeneration, owners: owners, allocation: allocation, links: links, seen: make(map[*FileEntry]bool)}
		fp.modeReader = r
	}
	for i := start; i < end; i++ {
		e := source.entryAt(i)
		if e == nil || e.Name == ".." || r.seen[e] {
			continue
		}
		missingOwner := r.owners && (!e.HasMetadata(vfs.MetadataUID) || !e.HasMetadata(vfs.MetadataGID))
		if !missingOwner && !r.needsFileInfo(e.VFSItem) {
			continue
		}
		r.seen[e] = true
		r.pending = append(r.pending, e)
	}
	r.start(fp)
}

func (r *panelModeReader) needsFileInfo(item vfs.VFSItem) bool {
	return !item.IsDir && (r.allocation && !item.HasMetadata(vfs.MetadataPhysicalSize) ||
		r.links && !item.HasMetadata(vfs.MetadataNlink))
}

func (r *panelModeReader) start(fp *FileSystemPanel) {
	if r.busy || len(r.pending) == 0 {
		return
	}
	n := min(len(r.pending), maxPanelCatalogMetadataChunkLimit)
	rows := r.pending[:n]
	r.pending = r.pending[n:]
	items := make([]vfs.VFSItem, n)
	for i, row := range rows {
		items[i] = row.VFSItem
	}
	r.busy = true
	frames := vtui.FrameManager
	go func() {
		values := r.read(items)
		if r.ctx.Err() != nil {
			return
		}
		frames.PostTaskWithRedrawDecision(func() bool {
			if fp.modeReader != r || fp.loadGeneration != r.generation || fp.Vfs != r.source || fp.Vfs.GetPath() != r.path {
				return false
			}
			changed := false
			for i, e := range rows {
				if e.Name != items[i].Name || e.modeMetadata != nil && *e.modeMetadata == values[i] {
					continue
				}
				e.modeMetadata = &values[i]
				changed = true
			}
			r.busy = false
			r.start(fp)
			if changed {
				fp.CommitSemanticMetadataMutation()
			}
			return changed
		})
	}()
}

func (r *panelModeReader) read(items []vfs.VFSItem) []panelModeMetadata {
	for _, item := range items {
		if r.needsFileInfo(item) {
			r.source.FillLinkCounts(r.ctx, r.path, items)
			break
		}
	}
	result := make([]panelModeMetadata, len(items))
	names := make(map[string]string)
	for i, item := range items {
		if r.ctx.Err() != nil {
			break
		}
		result[i] = panelModeMetadata{physical: item.PhysicalSize, links: item.Nlink,
			known: item.KnownMetadata & (vfs.MetadataPhysicalSize | vfs.MetadataNlink)}
		if r.owners {
			result[i].owner, result[i].group = panelWindowsOwners(filepath.Join(r.path, item.Name), names)
		}
	}
	return result
}

func panelWindowsOwners(path string, names map[string]string) (string, string) {
	ptr, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return "", ""
	}
	handle, err := windows.CreateFile(ptr, windows.READ_CONTROL,
		windows.FILE_SHARE_READ|windows.FILE_SHARE_WRITE|windows.FILE_SHARE_DELETE,
		nil, windows.OPEN_EXISTING, windows.FILE_FLAG_BACKUP_SEMANTICS|windows.FILE_FLAG_OPEN_REPARSE_POINT, 0)
	if err != nil {
		return "", ""
	}
	sd, err := windows.GetSecurityInfo(handle, windows.SE_FILE_OBJECT,
		windows.OWNER_SECURITY_INFORMATION|windows.GROUP_SECURITY_INFORMATION)
	_ = windows.CloseHandle(handle)
	if err != nil {
		return "", ""
	}
	lookup := func(sid *windows.SID) string {
		if sid == nil {
			return ""
		}
		key := sid.String()
		if name, ok := names[key]; ok {
			return name
		}
		name, _, _, err := sid.LookupAccount("")
		if err != nil || name == "" {
			name = key
		}
		names[key] = name
		return name
	}
	owner, _, _ := sd.Owner()
	group, _, _ := sd.Group()
	return lookup(owner), lookup(group)
}
