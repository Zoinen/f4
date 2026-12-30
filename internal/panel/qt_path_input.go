package panel

import (
	"context"
	"fmt"
	"os"
	"path/filepath"
	"strings"

	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/f4/vfs/hostfs"
	"github.com/unxed/f4/vfs/hostpath"
	"github.com/unxed/vtui"
)

type panelPathReveal struct {
	filesystem vfs.VFS
	path       string
	name       string
	hidden     bool
	revision   int64
}

func normalizePathInput(input, currentPath string, local bool) string {
	target := strings.TrimSpace(stripDirChangeQuotes(strings.TrimSpace(input)))
	if local && vfs.WindowsPersonality() {
		// A pasted drive path may have the slash that follows a URL authority.
		// Only drop it before a drive letter, so UNC roots stay intact.
		if len(target) > 2 && (target[0] == '/' || target[0] == '\\') {
			drivePath := target[1:]
			if len(hostpath.VolumeName(drivePath)) == 2 &&
				(len(drivePath) == 2 || drivePath[2] == '/' || drivePath[2] == '\\') {
				target = drivePath
			}
		}
		volume := hostpath.VolumeName(target)
		if volume != "" || !vfs.IsURIPath(target) {
			target = filepath.FromSlash(target)
			if len(target) == 2 && len(volume) == 2 {
				target += `\`
			}
			if volume == "" && strings.HasPrefix(target, `\`) && !strings.HasPrefix(target, `\\`) {
				target = hostpath.VolumeName(currentPath) + target
			}
		}
	}
	if local && !vfs.IsURIPath(target) {
		target = expandPathHome(target)
	}
	return target
}

// openContainingArchive returns nil when no ancestor is a provider-backed file.
func openContainingArchive(ctx context.Context, target string) (vfs.VFS, error) {
	for current := target; ; {
		parent := hostpath.Dir(current)
		if current == parent {
			break
		}
		current = parent
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		info, err := hostfs.Stat(current)
		if err != nil {
			if os.IsPermission(err) {
				return nil, err
			}
			continue
		}
		if info.IsDir() {
			break
		}
		source := vfs.NewOSVFS(hostpath.Dir(current))
		provider := vfs.FindProvider(ctx, source, current)
		if provider == nil {
			break
		}
		nested, err := provider.Open(ctx, source, current)
		if err != nil {
			return nil, err
		}
		if err := nested.SetPath(target); err != nil {
			_ = nested.Close()
			return nil, err
		}
		return nested, nil
	}
	return nil, nil
}

func (pf *PanelsFrame) navigateTypedLocalPath(fp *FileSystemPanel, filesystem *vfs.OSVFS, target string) bool {
	oldPath := filesystem.GetPath()
	// The background task resolves against a private path snapshot. The
	// panel keeps its filesystem and directory cache when the result arrives.
	source := vfs.NewOSVFS(oldPath)
	var selectedName string
	var selectedHidden bool
	return fp.openVFSAsync(
		"",
		func(ctx context.Context) (vfs.VFS, error) {
			resolve := source.Abs
			if hostpath.VolumeName(target) != "" {
				resolve = hostpath.Abs
			}
			path, err := resolve(target)
			if err != nil {
				return nil, err
			}
			item, err := source.Stat(ctx, path)
			if os.IsPermission(err) {
				// Preserve SetPath's handling of protected junctions and
				// accessible directories reached through elevated lookups.
				path, err = source.ResolveElevated(path)
			} else if err != nil {
				nested, nestedErr := openContainingArchive(ctx, path)
				if nested != nil || nestedErr != nil {
					return nested, nestedErr
				}
			}
			if err != nil {
				return nil, err
			}
			if item.Name != "" && !item.IsDir {
				selectedName = vfs.NativeEntryName(path, item.Name)
				selectedHidden = item.IsHidden
				path = hostpath.Dir(path)
			}
			source.CommitPath(path)
			return source, nil
		},
		func(destination vfs.VFS) {
			if destination != source {
				pf.SwitchToVFS(fp, destination)
				return
			}
			path := destination.GetPath()
			filesystem.CommitPath(path)
			if selectedName != "" {
				fp.requestCursorReveal(filesystem, path, selectedName)
				fp.pathInputReveal = fp.cursorReveal
				fp.pathInputReveal.hidden = selectedHidden
				fp.PendingSelection = selectedName
			} else {
				fp.PendingSelection = filesystem.Base(oldPath)
			}
			vtui.DebugLog("[FIX:path-input] directory=%q file=%q", path, selectedName)
			fp.ReadDirectory()
		},
		func(err error) {
			vtui.DebugLog("[FIX:path-input] path=%q error=%v", target, err)
			fp.showDirectoryError(" Error ", fmt.Sprintf("Cannot access path:\n%v", err))
		},
	)
}

// Only typed paths can bypass a filter or reveal a hidden file. A layout
// change shares the viewport request without changing that exception.
func (fp *FileSystemPanel) requestCursorReveal(filesystem vfs.VFS, path, name string) {
	fp.cursorReveal = panelPathReveal{filesystem: filesystem, path: path, name: name, revision: fp.cursorReveal.revision + 1}
}

func (fp *FileSystemPanel) cursorRevealRevision() int64 {
	reveal := fp.cursorReveal
	if !reveal.matches(fp.Vfs, fp.Vfs.GetPath()) || fp.catalogProvisional ||
		fp.GetRawSelectedName() != reveal.name {
		return 0
	}
	return reveal.revision
}

func (reveal panelPathReveal) matches(filesystem vfs.VFS, path string) bool {
	return reveal.name != "" && reveal.path == path && fileops.SameVFSInstance(reveal.filesystem, filesystem)
}
