package netbrowse

import (
	"context"
	"errors"
	"strings"

	"github.com/unxed/f4/vfs"
)

// uriProvider opens network://[provider/domain/server/share/path] as the
// network file system of netvfs.go (f4#1702 part 2b), so the network can be
// reached from a command line, a bookmark or the go-to dialog as well as from
// the drive menu.
type uriProvider struct {
	enum  enumerator
	open  func(string) vfs.VFS
	guess func(parent *resource, name string) *resource
}

func (p *uriProvider) Scheme() string { return "network" }

func (p *uriProvider) OpenURI(_ context.Context, _ vfs.VFS, raw string) (vfs.VFS, error) {
	v := newNetworkVFS(p.enum, p.open)
	v.guess = p.guess
	if strings.EqualFold(raw, "network:") {
		raw = networkRoot
	}
	if !v.IsAbs(raw) {
		return nil, errors.New("expected a network address")
	}
	if err := v.SetPath(raw); err != nil {
		return nil, err
	}
	return v, nil
}
