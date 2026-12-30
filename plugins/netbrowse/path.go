package netbrowse

import (
	"errors"
	"net/url"
	"path"
	"strings"

	"github.com/unxed/f4/vfs"
)

const networkRoot = "network://"

// The tree has a level above the server. Keep the entire hierarchy in
// cwd as raw segments and qualify only at the public VFS boundary.
func networkAddress(remote string) string {
	return networkRoot + vfs.ReadableRemotePath(remote)
}

func networkRemote(p string) (string, error) {
	if scheme, ok := vfs.URIScheme(p); ok {
		if scheme != "network" {
			return "", errors.New("address belongs to another filesystem")
		}
		parts := strings.Split(strings.TrimLeft(p[len(networkRoot):], "/"), "/")
		for i, part := range parts {
			name, err := url.PathUnescape(part)
			if err != nil || strings.ContainsAny(name, "/\\\x00") || i == 0 && strings.Contains(name, "@") {
				return "", errors.New("invalid network path segment")
			}
			parts[i] = name
		}
		p = "/" + strings.Join(parts, "/")
	}
	if strings.ContainsAny(p, "\\\x00") {
		return "", errors.New("invalid network path")
	}
	return p, nil
}

func (v *networkVFS) abs(p string) (string, error) {
	remote, err := networkRemote(p)
	if err != nil {
		return "", err
	}
	if path.IsAbs(remote) {
		return path.Clean(remote), nil
	}
	v.mu.Lock()
	defer v.mu.Unlock()
	return path.Join(v.cwd, remote), nil
}

func (v *networkVFS) GetPath() string {
	v.mu.Lock()
	defer v.mu.Unlock()
	return networkAddress(v.cwd)
}

func (v *networkVFS) PanelTitle(p string) string { return p }
func (*networkVFS) PanelIcon() string            { return "network" }

// Let the panel try local absolute paths (including "/") on the host
// before falling back to a manually entered /server/share.
func (*networkVFS) IsAbs(p string) bool {
	scheme, _ := vfs.URIScheme(p)
	return scheme == "network"
}

func (v *networkVFS) Abs(p string) (string, error) {
	remote, err := v.abs(p)
	if err != nil {
		return "", err
	}
	return networkAddress(remote), nil
}

func (*networkVFS) Join(parts ...string) string {
	if len(parts) == 0 || !vfs.IsURIPath(parts[0]) {
		return path.Join(parts...)
	}
	remote, err := networkRemote(parts[0])
	if err != nil {
		return parts[0]
	}
	return networkAddress(path.Join(append([]string{remote}, parts[1:]...)...))
}

func (*networkVFS) Base(p string) string {
	remote, err := networkRemote(p)
	if err != nil {
		return path.Base(p)
	}
	return path.Base(remote)
}

func (*networkVFS) Dir(p string) string {
	if !vfs.IsURIPath(p) {
		return path.Dir(p)
	}
	remote, err := networkRemote(p)
	if err != nil {
		return p
	}
	return networkAddress(path.Dir(path.Clean(remote)))
}
