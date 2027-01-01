package netbrowse

import (
	"context"
	"errors"
	"io"
	"os"
	"path"
	"strings"
	"sync"

	"github.com/unxed/f4/vfs"
)

// networkVFS is the network as a file system (f4#1702 part 2): the top of the
// path is the network itself -- providers, then domains or workgroups, then
// servers, then shares, each level enumerated the way the panel of part 1 does
// -- and inside a share the path continues into the share's own files, which
// are read and written through the ordinary file system at the share's UNC
// name. So a share is opened "as a normal directory", and F3, F5 and the rest
// of the file panel work on it.
//
// A path is "/" + segments; a resource's segment is the last part of its name
// ("Microsoft Windows Network", "WORKGROUP", "alpha" for \\alpha, "docs" for
// \\alpha\docs), matched without regard to case.
type networkVFS struct {
	mu   sync.Mutex
	enum enumerator
	open func(unc string) vfs.VFS // the file system at a UNC path
	// guess names a resource the enumeration does not list but a typed path
	// asks for (off Windows, a server the session has not met yet); nil means
	// only listed names exist.
	guess func(parent *resource, name string) *resource
	cwd   string
}

// errNotInShare is what a change to the network tree itself (a provider, a
// domain, a server) reports: only files inside a share can be changed.
var errNotInShare = errors.New("the network itself cannot be changed; only files inside a share can")

func newNetworkVFS(enum enumerator, open func(string) vfs.VFS) *networkVFS {
	return &networkVFS{enum: enum, open: open, cwd: "/"}
}

func openUNC(unc string) vfs.VFS { return vfs.NewOSVFS(unc) }

// segmentOf is a resource's name in a VFS path.
func segmentOf(r resource) string {
	name := strings.TrimLeft(r.Remote, `\`)
	if i := strings.LastIndex(name, `\`); i >= 0 {
		name = name[i+1:]
	}
	if name == "" {
		return r.Remote
	}
	return name
}

// node is where a path leads: a container of the network (res nil at the top),
// or a place inside a share (unc set).
type node struct {
	res      *resource
	unc      string
	endpoint string
}

func splitPath(p string) []string {
	p = strings.Trim(path.Clean("/"+p), "/")
	if p == "" {
		return nil
	}
	return strings.Split(p, "/")
}

type serverListing struct {
	server resource
	shares []resource
}

func resourceNamed(children []resource, name string) *resource {
	for i := range children {
		if strings.EqualFold(segmentOf(children[i]), name) {
			return &children[i]
		}
	}
	return nil
}

func shareUNC(share resource, rest []string) string {
	if len(rest) == 0 {
		return share.Remote
	}
	return share.Remote + `\` + strings.Join(rest, `\`)
}

// resolve walks a path down the network.
func (v *networkVFS) resolve(p string) (node, error) {
	parts := splitPath(p)
	if len(parts) == 0 {
		return node{}, nil
	}
	var cur *resource
	var endpoint string
	// Stay on an already connected server even when LAN discovery expires.
	// An unknown share still gets a fresh enumeration below.
	if listing := cachedServer(parts[0]); listing != nil {
		if len(parts) == 1 {
			return node{res: &listing.server}, nil
		}
		if share := resourceNamed(listing.shares, parts[1]); share != nil {
			return node{unc: shareUNC(*share, parts[2:])}, nil
		}
		cur, parts = &listing.server, parts[1:]
	}
	for i, part := range parts {
		children, err := v.enum(cur)
		if err != nil {
			return node{}, err
		}
		next := resourceNamed(children, part)
		// An unambiguous computer name can also be entered by hand. The
		// endpoint stays authoritative when a machine changes its name.
		if next == nil && cur == nil {
			for j := range children {
				if strings.EqualFold(children[j].Label, part) {
					if next != nil {
						return node{}, errors.New("ambiguous computer name: " + part)
					}
					next = &children[j]
					endpoint = segmentOf(*next)
				}
			}
		}
		if next == nil && v.guess != nil {
			next = v.guess(cur, part)
		}
		if next == nil {
			return node{}, os.ErrNotExist
		}
		if !next.Container {
			// A share (or any leaf): the rest of the path is inside it.
			return node{unc: shareUNC(*next, parts[i+1:]), endpoint: endpoint}, nil
		}
		cur = next
	}
	return node{res: cur, endpoint: endpoint}, nil
}

func (v *networkVFS) GetTitle() string { return "Network" }

func (v *networkVFS) IsAtRoot() bool {
	v.mu.Lock()
	defer v.mu.Unlock()
	return v.cwd == "/"
}

func (v *networkVFS) SetPath(p string) error {
	target, err := v.abs(p)
	if err != nil {
		return err
	}
	n, err := v.resolve(target)
	if err != nil {
		return err
	}
	if n.unc != "" {
		item, err := v.open(n.unc).Stat(context.Background(), n.unc)
		if err != nil {
			return err
		}
		if !item.IsDir {
			return errors.New(target + " is not a directory")
		}
	}
	// A typed display alias must reopen the same endpoint even if
	// discovery is unavailable the next time the workspace starts.
	if n.endpoint != "" {
		_, tail, _ := strings.Cut(strings.TrimPrefix(target, "/"), "/")
		target = path.Join("/", n.endpoint, tail)
	}
	v.setCWD(target)
	return nil
}

func (v *networkVFS) setCWD(target string) {
	v.mu.Lock()
	v.cwd = target
	v.mu.Unlock()
}

func networkItem(r resource) vfs.VFSItem {
	item := vfs.VFSItem{
		KnownMetadata: vfs.MetadataExplicit | vfs.MetadataHidden,
		IsHidden:      r.Hidden,
		Name:          segmentOf(r),
		IsDir:         true,
		NoExtension:   true,
	}
	if r.Label != "" {
		item.DisplayName = r.Label + " (" + item.Name + ")"
	}
	return item
}

func (v *networkVFS) lookup(p string) (node, error) {
	remote, err := v.abs(p)
	if err != nil {
		return node{}, err
	}
	return v.resolve(remote)
}

func (v *networkVFS) ReadDir(ctx context.Context, p string, onChunk func([]vfs.VFSItem)) error {
	n, err := v.lookup(p)
	if err != nil {
		return err
	}
	if n.unc != "" {
		return v.open(n.unc).ReadDir(ctx, n.unc, onChunk)
	}
	children, err := v.enum(n.res)
	if err != nil {
		return err
	}
	items := make([]vfs.VFSItem, 0, len(children))
	for _, c := range children {
		items = append(items, networkItem(c))
	}
	onChunk(items)
	return nil
}

func (v *networkVFS) Stat(ctx context.Context, p string) (vfs.VFSItem, error) {
	n, err := v.lookup(p)
	if err != nil {
		return vfs.VFSItem{}, err
	}
	if n.unc != "" {
		return v.open(n.unc).Stat(ctx, n.unc)
	}
	if n.res == nil {
		return vfs.VFSItem{Name: "/", IsDir: true, NoExtension: true}, nil
	}
	return networkItem(*n.res), nil
}

// inShare resolves a path that must lie inside a share.
func (v *networkVFS) inShare(p string) (string, error) {
	abs, err := v.abs(p)
	if err != nil {
		return "", err
	}
	n, err := v.resolve(abs)
	if errors.Is(err, os.ErrNotExist) {
		// A new name directly in the network tree (say a folder next to the
		// servers) is a change of the tree, not a missing entry.
		if parent, perr := v.resolve(path.Dir(abs)); perr == nil && parent.unc == "" {
			return "", errNotInShare
		}
	}
	if err != nil {
		return "", err
	}
	if n.unc == "" {
		return "", errNotInShare
	}
	return n.unc, nil
}

func (v *networkVFS) MkDir(ctx context.Context, p string) error {
	unc, err := v.inShare(p)
	if err != nil {
		return err
	}
	return v.open(unc).MkDir(ctx, unc)
}

func (v *networkVFS) Remove(ctx context.Context, p string) error {
	unc, err := v.inShare(p)
	if err != nil {
		return err
	}
	return v.open(unc).Remove(ctx, unc)
}

func (v *networkVFS) Rename(ctx context.Context, oldPath, newPath string) error {
	from, err := v.inShare(oldPath)
	if err != nil {
		return err
	}
	to, err := v.inShare(newPath)
	if err != nil {
		return err
	}
	return v.open(from).Rename(ctx, from, to)
}

func (v *networkVFS) SetAttributes(ctx context.Context, p string, item vfs.VFSItem) error {
	unc, err := v.inShare(p)
	if err != nil {
		return err
	}
	return v.open(unc).SetAttributes(ctx, unc, item)
}

func (v *networkVFS) Open(ctx context.Context, p string) (vfs.ReadAtCloser, error) {
	unc, err := v.inShare(p)
	if err != nil {
		return nil, err
	}
	return v.open(unc).Open(ctx, unc)
}

func (v *networkVFS) Create(ctx context.Context, p string) (io.WriteCloser, error) {
	unc, err := v.inShare(p)
	if err != nil {
		return nil, err
	}
	return v.open(unc).Create(ctx, unc)
}

func (v *networkVFS) GetCapabilities() vfs.VFSCapabilities {
	return vfs.VFSCapabilities{HasRandomAccess: true, HasWrite: true}
}

func (v *networkVFS) Search(context.Context, string, string) (chan int64, error) { return nil, nil }
func (v *networkVFS) ParentVFS() vfs.VFS                                         { return nil }
func (v *networkVFS) Close() error                                               { return nil }

func (v *networkVFS) Clone() vfs.VFS {
	v.mu.Lock()
	defer v.mu.Unlock()
	return &networkVFS{enum: v.enum, open: v.open, guess: v.guess, cwd: v.cwd}
}
