package netbrowse

import (
	"context"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"net/url"
	"sort"
	"strings"
	"sync"
	"time"

	"github.com/unxed/f4/vfs"
)

// smbHosts is the set of SMB servers known to this session.
var smbHosts = struct {
	sync.Mutex
	names map[string]string // lower-case name -> name as first written
}{names: map[string]string{}}

// RememberHost adds host to the servers the Network view lists at its top.
func RememberHost(host string) {
	host = strings.TrimSpace(host)
	if host == "" {
		return
	}
	smbHosts.Lock()
	defer smbHosts.Unlock()
	key := strings.ToLower(host)
	if _, ok := smbHosts.names[key]; !ok {
		smbHosts.names[key] = host
	}
}

func knownHosts() []string {
	smbHosts.Lock()
	defer smbHosts.Unlock()
	out := make([]string, 0, len(smbHosts.names))
	for _, h := range smbHosts.names {
		out = append(out, h)
	}
	return sortedHosts(out)
}

func sortedHosts(out []string) []string {
	sort.Slice(out, func(i, j int) bool { return strings.ToLower(out[i]) < strings.ToLower(out[j]) })
	return out
}

const smbDialTimeout = 20 * time.Second

var errNoSMB = errors.New("SMB is not available in this build")

// Let NetFox select a matching saved login. An explicit empty password in
// the URI would bypass profile matching and force an anonymous session.
func openSMBHost(host string) (vfs.VFS, error) {
	provider := vfs.FindURIProvider("smb://")
	if provider == nil {
		return nil, errNoSMB
	}
	ctx, cancel := context.WithTimeout(context.Background(), smbDialTimeout)
	defer cancel()
	if !validSMBEndpoint(host) {
		return nil, errors.New("invalid SMB server")
	}
	return provider.OpenURI(ctx, nil, "smb://"+host)
}

// A server row represents an endpoint, never a URI containing credentials.
func validSMBEndpoint(host string) bool {
	if strings.ContainsAny(host, "/\\@?#% ") || host == "." || host == ".." {
		return false
	}
	u, err := url.Parse("smb://" + host)
	return err == nil && u.Hostname() != "" && u.Host == host
}

// splitUNC splits \\host\share\rest.
func splitUNC(unc string) (host, rest string) {
	unc = strings.TrimLeft(unc, `\`)
	host, rest, _ = strings.Cut(unc, `\`)
	return host, rest
}

// mergeHosts is the union of two host lists, without repeats that differ only
// in case, in name order.
func mergeHosts(a, b []string) []string {
	seen := map[string]bool{}
	var out []string
	for _, h := range append(append([]string(nil), a...), b...) {
		if k := strings.ToLower(h); !seen[k] {
			seen[k] = true
			out = append(out, h)
		}
	}
	return sortedHosts(out)
}

type smbSessionID uint64

// Wait only for a dial to the same server. Saving a login on the UI
// thread must be able to invalidate a session even during a slow dial.
type smbSession struct {
	id      smbSessionID
	ready   chan struct{}
	fs      vfs.VFS
	err     error
	listing *serverListing // immutable after publication under smbConns
}

func (s *smbSession) close() {
	<-s.ready
	if s.err == nil {
		_ = s.fs.Close()
	}
}

var smbConns = struct {
	sync.Mutex
	nextID smbSessionID
	byHost map[string]*smbSession
}{byHost: map[string]*smbSession{}}

func smbConn(host string) (vfs.VFS, error) {
	key := strings.ToLower(host)
	smbConns.Lock()
	if s := smbConns.byHost[key]; s != nil {
		smbConns.Unlock()
		<-s.ready
		return s.fs, s.err
	}
	smbConns.nextID++
	s := &smbSession{id: smbConns.nextID, ready: make(chan struct{})}
	smbConns.byHost[key] = s
	smbConns.Unlock()

	fs, err := openSMBHost(host)
	if err == nil {
		RememberHost(host)
	}
	smbConns.Lock()
	s.fs, s.err = fs, err
	if err != nil && smbConns.byHost[key] == s {
		delete(smbConns.byHost, key)
	}
	close(s.ready)
	smbConns.Unlock()
	return fs, err
}

// An edited login takes effect on the next connection, even if the old
// guest session was still valid. Close off the UI thread.
func forgetSMBSession(host string) {
	key := strings.ToLower(host)
	smbConns.Lock()
	previous := smbConns.byHost[key]
	delete(smbConns.byHost, key)
	smbConns.Unlock()
	if previous != nil {
		go previous.close()
	}
}

// dropSMBConn forgets (and closes) a connection that has failed, so the next
// request dials again.
func dropSMBConn(host string, v vfs.VFS) {
	key := strings.ToLower(host)
	smbConns.Lock()
	s := smbConns.byHost[key]
	if s == nil || s.fs != v {
		smbConns.Unlock()
		return
	}
	delete(smbConns.byHost, key)
	smbConns.Unlock()
	s.close()
}

// closeSMBConns closes every open server connection (plugin shutdown).
func closeSMBConns() {
	smbConns.Lock()
	conns := smbConns.byHost
	smbConns.byHost = map[string]*smbSession{}
	smbConns.Unlock()
	for _, v := range conns {
		v.close()
	}
}

// enumerateSMB lists the network's top (the known servers) or one server's
// shares.
func enumerateSMB(parent *resource) ([]resource, error) {
	if parent == nil {
		discovered, labels := discoveredHosts()
		hosts := mergeHosts(knownHosts(), discovered)
		out := make([]resource, 0, len(hosts))
		for _, h := range hosts {
			out = append(out, resource{Remote: `\\` + h, Label: labels[h], Provider: "SMB", Display: displayServer, Container: true})
		}
		return out, nil
	}
	host, _ := splitUNC(parent.Remote)
	v, err := smbConn(host)
	if err != nil {
		return nil, fmt.Errorf("%s: %w", host, err)
	}
	var shares []resource
	err = v.ReadDir(context.Background(), "/", func(items []vfs.VFSItem) {
		for _, it := range items {
			// Leave filtering to the file panel. A hidden share must also
			// remain resolvable when explicitly named in a path.
			if it.Name == ".." || it.Name == "." || it.Name == "" || strings.ContainsAny(it.Name, `/\`) {
				continue
			}
			shares = append(shares, resource{Remote: `\\` + host + `\` + it.Name, Provider: "SMB", Display: displayShare, Hidden: it.IsHidden || strings.HasSuffix(it.Name, "$")})
		}
	})
	if err != nil {
		dropSMBConn(host, v)
		return nil, fmt.Errorf("%s: %w", host, err)
	}
	// Reading the server always refreshes the list. Descendant operations
	// only need the UNC prefix, not another ListShares RPC per lookup.
	smbConns.Lock()
	if s := smbConns.byHost[strings.ToLower(host)]; s != nil && s.fs == v {
		s.listing = &serverListing{server: *parent, shares: shares}
	}
	smbConns.Unlock()
	return shares, nil
}

// smbShareVFS is a server's SMB file system seen through UNC names: every
// method that takes a path takes \\host\share\dir and hands the server
// /share/dir.
type smbShareVFS struct {
	vfs.VFS
	host string
}

// openSMBShare is the file system at a share's UNC name.
func openSMBShare(unc string) vfs.VFS {
	host, _ := splitUNC(unc)
	v, err := smbConn(host)
	if err != nil {
		return failedVFS{err: err}
	}
	return smbShareVFS{VFS: v, host: host}
}

// smbPath turns \\host\share\a\b into /share/a/b.
func smbPath(unc string) string {
	_, rest := splitUNC(unc)
	return "/" + strings.ReplaceAll(rest, `\`, "/")
}

// note drops the pooled connection when err says it is broken rather than
// that the file is missing or not allowed, so the next request dials again.
func (s smbShareVFS) note(err error) error {
	if err != nil && !errors.Is(err, context.Canceled) && !errors.Is(err, context.DeadlineExceeded) &&
		!errors.Is(err, fs.ErrNotExist) && !errors.Is(err, fs.ErrPermission) && !errors.Is(err, fs.ErrExist) {
		dropSMBConn(s.host, s.VFS)
	}
	return err
}

func (s smbShareVFS) ReadDir(ctx context.Context, p string, onChunk func([]vfs.VFSItem)) error {
	return s.note(s.VFS.ReadDir(ctx, smbPath(p), onChunk))
}
func (s smbShareVFS) Stat(ctx context.Context, p string) (vfs.VFSItem, error) {
	item, err := s.VFS.Stat(ctx, smbPath(p))
	return item, s.note(err)
}
func (s smbShareVFS) MkDir(ctx context.Context, p string) error {
	return s.note(s.VFS.MkDir(ctx, smbPath(p)))
}
func (s smbShareVFS) Remove(ctx context.Context, p string) error {
	return s.note(s.VFS.Remove(ctx, smbPath(p)))
}
func (s smbShareVFS) Rename(ctx context.Context, a, b string) error {
	return s.note(s.VFS.Rename(ctx, smbPath(a), smbPath(b)))
}
func (s smbShareVFS) SetAttributes(ctx context.Context, p string, it vfs.VFSItem) error {
	return s.note(s.VFS.SetAttributes(ctx, smbPath(p), it))
}
func (s smbShareVFS) Open(ctx context.Context, p string) (vfs.ReadAtCloser, error) {
	f, err := s.VFS.Open(ctx, smbPath(p))
	return f, s.note(err)
}
func (s smbShareVFS) Create(ctx context.Context, p string) (io.WriteCloser, error) {
	w, err := s.VFS.Create(ctx, smbPath(p))
	return w, s.note(err)
}

// failedVFS is what a share that could not be reached opens as: every
// operation reports why.
type failedVFS struct {
	vfs.VFS
	err error
}

func (f failedVFS) ReadDir(context.Context, string, func([]vfs.VFSItem)) error { return f.err }
func (f failedVFS) Stat(context.Context, string) (vfs.VFSItem, error) {
	return vfs.VFSItem{}, f.err
}
func (f failedVFS) MkDir(context.Context, string) error                      { return f.err }
func (f failedVFS) Remove(context.Context, string) error                     { return f.err }
func (f failedVFS) Rename(context.Context, string, string) error             { return f.err }
func (f failedVFS) SetAttributes(context.Context, string, vfs.VFSItem) error { return f.err }
func (f failedVFS) Open(context.Context, string) (vfs.ReadAtCloser, error) {
	return nil, f.err
}
func (f failedVFS) Create(context.Context, string) (io.WriteCloser, error) { return nil, f.err }

// Close leaves the shared connection open: it belongs to the pool.
func (s smbShareVFS) Close() error { return nil }
