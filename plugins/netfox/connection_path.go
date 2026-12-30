package netfox

import (
	"fmt"
	"net"
	"net/url"
	"path"
	"strings"

	"github.com/unxed/f4/vfs"
)

// endpoint contains only the connection information that may be stored in a path.
type endpoint struct {
	scheme, host, port, login string
}

func connectionScheme(protocol string) string {
	switch protocol = strings.ToLower(protocol); protocol {
	case "", "sftp/fish+":
		return "sftp"
	case "fish":
		return "fish+"
	default:
		return protocol
	}
}

func endpointFor(cfg NetFoxConfig, protocol string) endpoint {
	scheme := connectionScheme(protocol)
	host := strings.TrimSpace(cfg.Host)
	if scheme == "wsl" {
		if resolver, ok := handlers[scheme].(interface{ defaultHost() string }); host == "" && ok {
			host = resolver.defaultHost()
		}
		return endpoint{scheme: scheme, host: host}
	}
	if strings.HasPrefix(host, "[") && strings.HasSuffix(host, "]") {
		host = host[1 : len(host)-1]
	}
	port := cfg.Port
	if h := handlers[scheme]; h != nil && port == h.DefaultPort() {
		port = ""
	}
	return endpoint{scheme, host, port, cfg.User}
}

func (e endpoint) sameDevice(other endpoint) bool {
	return e.scheme == other.scheme && strings.EqualFold(e.host, other.host) && e.port == other.port
}

func (e endpoint) authority() string {
	if e.port != "" {
		return net.JoinHostPort(e.host, e.port)
	}
	if strings.Contains(e.host, ":") {
		return "[" + e.host + "]"
	}
	return e.host
}

func (e endpoint) address(remote string, includeLogin bool) string {
	tail := strings.ReplaceAll(vfs.ReadableRemotePath(remote), "\\", "%5C")
	if e.scheme == "wsl" {
		return (vfs.DevicePath{Scheme: e.scheme, Device: e.host}).Root() + tail
	}
	u := url.URL{Scheme: e.scheme, Host: e.authority()}
	if includeLogin {
		u.User = url.User(e.login)
	}
	// A backslash is a valid POSIX filename byte, including in a Windows panel.
	return u.String() + "/" + tail
}

// Parse the authority independently. ? and # in the remote path are filenames.
// Never include raw here: a typed address can contain a password.
func parseAddress(raw string) (cfg NetFoxConfig, remote string, user *url.Userinfo, err error) {
	scheme, ok := vfs.URIScheme(raw)
	if !ok {
		return cfg, "", nil, fmt.Errorf("invalid address")
	}
	authority, _, _ := strings.Cut(raw[strings.Index(raw, "://")+3:], "/")
	if authority == "" {
		return cfg, "", nil, fmt.Errorf("no host")
	}
	_, device, remote, err := vfs.ParseDevicePath(raw)
	if err != nil {
		return cfg, "", nil, err
	}
	if scheme == "wsl" {
		if strings.ContainsAny(device, "/\\") {
			return cfg, "", nil, fmt.Errorf("invalid distribution name")
		}
		return NetFoxConfig{Type: scheme, Host: device}, remote, nil, nil
	}
	u, err := url.Parse(scheme + "://" + authority)
	if err != nil || u.Hostname() == "" || u.RawQuery != "" || u.Fragment != "" || strings.ContainsAny(authority, "#?") {
		return cfg, "", nil, fmt.Errorf("invalid host or login")
	}
	cfg = NetFoxConfig{Type: scheme, Host: u.Hostname(), Port: u.Port()}
	if u.User != nil {
		cfg.User = u.User.Username()
		cfg.Pass, _ = u.User.Password()
	}
	return cfg, remote, u.User, nil
}

// devicePath is copied with the VFS clone. Other users of FishVFS (Android)
// retain their discovery-based DevicePath and their own navigation rules.
type devicePath struct {
	vfs.DevicePath
	endpoint  endpoint
	profile   string
	showLogin bool
}

// SetDevicePath configures a device-backed view before it is published.
func (d *devicePath) SetDevicePath(p vfs.DevicePath) { *d = devicePath{DevicePath: p} }
func (d *devicePath) setNetworkPath(p devicePath)    { *d = p }

func pathsFor(profile string, cfg NetFoxConfig, protocol string, profiles map[string]NetFoxConfig) devicePath {
	e := endpointFor(cfg, protocol)
	d := devicePath{DevicePath: vfs.DevicePath{Scheme: e.scheme, Device: e.host}, endpoint: e, profile: profile}
	for _, candidate := range profiles {
		other := endpointFor(candidate, candidate.Type)
		if e.sameDevice(other) && e.login != other.login {
			d.showLogin = true
			break
		}
	}
	return d
}

func (d devicePath) Public(remote string) string {
	if d.endpoint.scheme == "" {
		return d.DevicePath.Public(remote)
	}
	return d.endpoint.address(remote, d.showLogin)
}

func (d devicePath) Remote(cwd, name string) (string, error) {
	if d.endpoint.scheme == "" || !vfs.IsURIPath(name) {
		return d.DevicePath.Remote(cwd, name)
	}
	if scheme, _ := vfs.URIScheme(name); scheme == "net" && d.profile != "" {
		// A connection without a folder uses the current profile's start
		// path. Let the provider read it, even on the same mount.
		if !strings.Contains(name[len(netURIPrefix):], "/") {
			return "", fmt.Errorf("saved connection needs its start folder")
		}
		return (vfs.DevicePath{Scheme: "net", Device: d.profile}).Remote(cwd, name)
	}
	cfg, remote, user, err := parseAddress(name)
	if err != nil {
		return "", err
	}
	e := endpointFor(cfg, cfg.Type)
	_, password := user.Password()
	if password || !d.endpoint.sameDevice(e) || (user == nil && d.showLogin) || (user != nil && e.login != d.endpoint.login) {
		return "", fmt.Errorf("address belongs to another connection")
	}
	return path.Clean(remote), nil
}

func (d devicePath) Join(parts ...string) string {
	if d.endpoint.scheme == "" || len(parts) == 0 || !vfs.IsURIPath(parts[0]) {
		return d.DevicePath.Join(parts...)
	}
	remote, err := d.Remote("/", parts[0])
	if err != nil {
		return parts[0]
	}
	return d.Public(path.Join(append([]string{remote}, parts[1:]...)...))
}

func (d devicePath) Dir(name string) string {
	if d.endpoint.scheme == "" || !vfs.IsURIPath(name) {
		return d.DevicePath.Dir(name)
	}
	remote, err := d.Remote("/", name)
	if err != nil {
		return name
	}
	return d.Public(path.Dir(remote))
}

// RestorePath returns the exact saved profile or the account used by a direct
// connection. An empty result defers to the owning VFS's normal history policy.
func (d devicePath) RestorePath(name string) string {
	if d.endpoint.scheme == "" || !vfs.IsURIPath(name) {
		return ""
	}
	remote, err := d.Remote("/", name)
	if err != nil {
		return ""
	}
	if d.profile == "" {
		return d.endpoint.address(remote, true)
	}
	return (vfs.DevicePath{Scheme: "net", Device: d.profile}).Public(remote)
}
