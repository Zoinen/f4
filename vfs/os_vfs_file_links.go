package vfs

import (
	"context"
	"time"

	"github.com/unxed/f4/vfs/hostfs"
	"github.com/unxed/f4/vfs/hostpath"
	"github.com/unxed/vtui"
)

type fileLinkMetadata struct {
	size  int64
	mtime time.Time
	state FileLinkState
}

// FileLinkResolver belongs to one directory read on one worker. The initial
// window, full catalog and deferred metadata must all describe the same
// bytes, even if a target changes while the listing is being delivered.
type FileLinkResolver struct {
	Directory string
	Enabled   bool
	links     map[string]fileLinkMetadata
}

// Apply fills only content metadata for local panel listings. Never replace
// the link's path, attributes, inode or physical allocation with the target's.
func (r *FileLinkResolver) Apply(ctx context.Context, item *VFSItem) {
	if !item.IsSymlink || item.IsDir || (item.ReparseTag != 0 && item.ReparseTag != ReparseTagSymlink) {
		return
	}
	item.FileLink = FileLinkUnresolved
	if !r.Enabled || ctx.Err() != nil {
		return
	}
	result, found := r.links[item.Name]
	if !found {
		path := prepareOSPath(hostpath.Join(r.Directory, item.Name))
		// OSVFS.Stat intentionally falls back to the link for dangling
		// targets. Here only an actual regular file can supply the bytes.
		target, err := hostfs.Stat(path)
		result.state = FileLinkUnresolved
		if err == nil && target.Mode().IsRegular() {
			result = fileLinkMetadata{size: target.Size(), mtime: target.ModTime(), state: FileLinkResolved}
		}
		vtui.DebugLog("[FIX:file-symlink] path=%q resolved=%t size=%d err=%v",
			path, result.state == FileLinkResolved, result.size, err)
		if r.links == nil {
			r.links = make(map[string]fileLinkMetadata)
		}
		r.links[item.Name] = result
	}
	if result.state == FileLinkResolved {
		item.Size, item.SizeKnown, item.MTime = result.size, true, result.mtime
		item.FileLink = FileLinkResolved
		item.KnownMetadata |= MetadataMTime
	}
}
