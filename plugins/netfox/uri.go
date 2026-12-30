package netfox

import (
	"context"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"

	"github.com/unxed/f4/internal/netproxy"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

type protocolURIProvider string

func (p protocolURIProvider) Scheme() string { return string(p) }

func netFoxConnectionsPath() string {
	return filepath.Join(netfoxConfigDir(), "NetFox.json")
}

func connectionManager(current vfs.VFS) *netFoxVFSWrapper {
	if current != nil {
		for _, fs := range []vfs.VFS{current, current.ParentVFS()} {
			if manager, ok := fs.(*netFoxVFSWrapper); ok && manager != nil && manager.NetFoxVFS != nil {
				// Destination ownership is independent of the panel being replaced.
				return &netFoxVFSWrapper{NewNetFoxVFS(manager.path)}
			}
		}
	}
	return &netFoxVFSWrapper{NewNetFoxVFS(netFoxConnectionsPath())}
}

type protocolDialer interface {
	dial(context.Context, vfs.VFS, NetFoxConfig, int) (vfs.VFS, error)
}

func connectLocation(ctx context.Context, parent vfs.VFS, profile string, cfg NetFoxConfig, profiles map[string]NetFoxConfig) (vfs.VFS, error) {
	scheme := connectionScheme(cfg.Type)
	handler := handlers[scheme]
	dialer, ok := handler.(protocolDialer)
	if !ok {
		return nil, fmt.Errorf("netfox: %s is unavailable in this build", scheme)
	}
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if scheme != "wsl" && cfg.unreadablePass != "" {
		return nil, fmt.Errorf("%w. Re-enter the password for %q in NetFox", errPasswordLocked, profile)
	}
	if cfg.unreadableProxyPass != "" && cfg.ProxyMode != netproxy.ModeGlobal && cfg.ProxyUser != "" &&
		scheme != "smb" && scheme != "wsl" && cfg.Proxy().Explicit() {
		return nil, fmt.Errorf("%w. Re-enter the proxy password for %q in NetFox", errPasswordLocked, profile)
	}
	if cfg.Port == "" {
		cfg.Port = handler.DefaultPort()
	}
	cfg.Host = endpointFor(cfg, scheme).host
	timeout, _ := strconv.Atoi(cfg.Timeout)
	if timeout <= 0 {
		timeout = 15
	}
	mounted, err := dialer.dial(ctx, parent, cfg, timeout)
	if err != nil {
		return nil, err // Never return a typed nil VFS on a failed dial.
	}
	if err := ctx.Err(); err != nil {
		_ = mounted.Close()
		return nil, err
	}
	infoProtocol := scheme
	if _, fallback := mounted.(*FishVFS); fallback && scheme == "sftp" {
		infoProtocol = "sftp/fish+"
	}
	if scheme == "wsl" && cfg.Host == "" {
		// WSL sets this in the connected distribution, including for its default.
		fish := mounted.(*FishVFS)
		lines, status, err := fish.client().RunOutput(ctx, "/", "printenv WSL_DISTRO_NAME")
		if err != nil || status != 0 || len(lines) != 1 || strings.TrimSpace(lines[0]) == "" {
			_ = mounted.Close()
			return nil, errors.New("netfox: cannot identify the default WSL distribution")
		}
		cfg.Host = strings.TrimSpace(lines[0])
	}
	configureConnectionPaths(mounted, profile, infoProtocol, cfg, profiles)
	if manager, ok := parent.(*netFoxVFSWrapper); ok && profile != "" && cfg.needsPasswordMigration {
		if err := migrateConnectionPasswords(manager.path, profile, cfg); err != nil {
			vtui.DebugLog("[FIX:netfox-credentials] could not upgrade saved credentials: %v", err)
		}
	}
	return mounted, nil
}

func openSavedLocation(ctx context.Context, parent vfs.VFS, pth string) (vfs.VFS, error) {
	manager, ok := parent.(*netFoxVFSWrapper)
	if !ok {
		return nil, os.ErrInvalid
	}
	name := netFoxConnectionName(pth)
	profiles, err := manager.loadConfigs()
	if err != nil {
		return nil, err
	}
	cfg, ok := profiles[name]
	if !ok {
		return nil, os.ErrNotExist
	}
	mounted, err := connectLocation(ctx, parent, name, cfg, profiles)
	if err != nil {
		return nil, err
	}
	if cfg.Type == "smb" {
		if share := strings.Trim(cfg.Options["Share"], "/"); share != "" {
			if err := mounted.SetPath("/" + share); err != nil {
				_ = mounted.Close()
				return nil, err
			}
		}
	}
	enterStartPath(mounted, cfg)
	return mounted, nil
}

func matchingProfile(address endpoint, loginSpecified bool, profiles map[string]NetFoxConfig) (string, error) {
	var names, choices []string
	for name, cfg := range profiles {
		e := endpointFor(cfg, cfg.Type)
		if !address.sameDevice(e) || loginSpecified && e.login != address.login {
			continue
		}
		names = append(names, name)
		choices = append(choices, e.address("/", true)+" ("+name+")")
	}
	switch len(names) {
	case 0:
		return "", nil
	case 1:
		return names[0], nil
	default:
		sort.Strings(choices)
		return "", fmt.Errorf("multiple NetFox connections match: %s", strings.Join(choices, ", "))
	}
}

func (p protocolURIProvider) OpenURI(ctx context.Context, current vfs.VFS, raw string) (vfs.VFS, error) {
	if strings.EqualFold(raw, p.Scheme()+"://") {
		return connectionManager(current), nil
	}
	cfg, remote, user, err := parseAddress(raw)
	if err != nil {
		return nil, fmt.Errorf("%s: %w", p, err)
	}
	if cfg.Type != p.Scheme() {
		return nil, fmt.Errorf("%s: different protocol", p)
	}
	manager := connectionManager(current)
	profiles, configErr := manager.loadConfigs()
	profile := ""
	var parent vfs.VFS
	// Explicit authentication in an input URI belongs solely to this dial.
	if _, password := user.Password(); !password {
		if configErr != nil {
			return nil, configErr
		}
		profile, err = matchingProfile(endpointFor(cfg, cfg.Type), user != nil, profiles)
		if err != nil {
			return nil, err
		}
	}
	if profile != "" {
		cfg, parent = profiles[profile], manager
	} else if cfg.User == "" {
		switch cfg.Type {
		case "sftp", "scp", "fish+":
			cfg.User = localSSHUser()
		case "ftp":
			cfg.User = "anonymous"
		}
	}
	mounted, err := connectLocation(ctx, parent, profile, cfg, profiles)
	if err != nil {
		return nil, err
	}
	if err := mounted.SetPath(remote); err != nil {
		_ = mounted.Close()
		return nil, err
	}
	return mounted, nil
}

// DisplayURI also renders a direct, account-qualified restore target in bookmarks.
func (p protocolURIProvider) DisplayURI(raw string) string {
	cfg, remote, user, err := parseAddress(raw)
	if err != nil || cfg.Type != p.Scheme() {
		return raw
	}
	var profiles map[string]NetFoxConfig
	if user != nil {
		profiles = (&NetFoxVFS{path: netFoxConnectionsPath()}).getConfigs()
	}
	return pathsFor("", cfg, cfg.Type, profiles).Public(remote)
}
