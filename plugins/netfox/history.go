package netfox

import (
	"encoding/json"
	"strings"

	"github.com/unxed/f4/vfs"
)

// netfoxHistoryRef is the opaque, plugin-defined reference format shared by
// every NetFox session VFS kind (Fish, SFTP, FTP) for vfs.HistoryPathProvider
// (f4#262). Title is the same credential-free, comparable session identity
// GetTitle() already exposes and internal/app/history_bridge.go already uses
// to recognize an already-open viewer/editor session; it never contains a
// password. It is stored verbatim in folder history, including across
// restarts, so a stale reference for a session that is no longer open simply
// fails to match anything the next time it is tried.
type netfoxHistoryRef struct {
	Title string `json:"title"`
	Path  string `json:"path"`
}

// netfoxHistoryEntry implements the read half of vfs.HistoryPathProvider for
// any live NetFox session VFS. It declines (ok=false) for a VFS that has no
// title or no current remote path, which in practice means the root
// connection-list screen: that type does not embed this helper at all (see
// NetFoxVFS.HistoryEntry), so this path only matters if a future session
// kind somehow ends up without a title.
func netfoxHistoryEntry(v vfs.VFS) (display, ref string, ok bool) {
	titled, hasTitle := v.(vfs.TitleProvider)
	if !hasTitle {
		return "", "", false
	}
	title := titled.GetTitle()
	remotePath := v.GetPath()
	if title == "" || remotePath == "" {
		return "", "", false
	}
	data, err := json.Marshal(netfoxHistoryRef{Title: title, Path: remotePath})
	if err != nil {
		return "", "", false
	}
	if _, qualified := vfs.LocationRestorePath(v, remotePath); qualified {
		return remotePath, string(data), true
	}
	return title + ":" + remotePath, string(data), true
}

// netfoxNavigateHistoryEntry implements the write half of
// vfs.HistoryPathProvider: it moves v to the remote path named by ref only
// when v is itself the exact session ref was recorded from, matched by
// title rather than by opening anything new (f4#262). Changing the path uses
// the connection v already holds — an OptimisticPathSetter when the VFS kind
// offers one (no round trip needed), otherwise a plain SetPath, which talks
// to the already-open connection and is not a reconnect.
func netfoxNavigateHistoryEntry(v vfs.VFS, ref string) bool {
	titled, hasTitle := v.(vfs.TitleProvider)
	if !hasTitle {
		return false
	}
	var parsed netfoxHistoryRef
	if err := json.Unmarshal([]byte(ref), &parsed); err != nil {
		return false
	}
	if parsed.Title == "" || parsed.Path == "" || titled.GetTitle() != parsed.Title {
		return false
	}
	if setter, ok := v.(vfs.OptimisticPathSetter); ok {
		return setter.SetPathOptimistic(parsed.Path) == nil
	}
	return v.SetPath(parsed.Path) == nil
}

// FolderLocationResolver takes one local snapshot for an entire migration.
// Unknown profiles and references from other plugins keep their original meaning.
func (*netURIProvider) FolderLocationResolver() func(string, string, string) (string, string) {
	var profiles map[string]NetFoxConfig
	return func(target, kind, ref string) (string, string) {
		var legacy netfoxHistoryRef
		if kind != "" {
			switch kind {
			case "*netfox.FishVFS", "*netfox.SFTPVFS", "*netfox.FTPVFS":
			default:
				return "", ""
			}
			if json.Unmarshal([]byte(ref), &legacy) != nil || legacy.Path == "" {
				return "", ""
			}
			target = legacy.Path
		}
		scheme, _ := vfs.URIScheme(target)
		if scheme != "net" && (kind == "" || !strings.HasPrefix(target, "/")) {
			return "", ""
		}
		if profiles == nil {
			store := &NetFoxVFS{path: netFoxConnectionsPath()}
			profiles = store.getConfigs()
		}
		var profile, remote string
		if scheme == "net" {
			_, name, dir, err := vfs.ParseDevicePath(target)
			if err != nil {
				return "", ""
			}
			profile, remote = name, dir
		} else {
			for name, cfg := range profiles {
				scheme := connectionScheme(cfg.Type)
				matchKind := kind == "*netfox.FTPVFS" && scheme == "ftp" ||
					kind == "*netfox.SFTPVFS" && (scheme == "sftp" || scheme == "scp") ||
					kind == "*netfox.FishVFS" && (scheme == "fish+" || scheme == "sftp" || scheme == "wsl")
				title := cfg.Host
				if scheme == "wsl" {
					title = "WSL"
					if cfg.Host != "" {
						title += ":" + cfg.Host
					}
				} else if cfg.User != "" && (scheme != "ftp" || cfg.User != "anonymous") {
					title = cfg.User + "@" + cfg.Host
				}
				if matchKind && title == legacy.Title {
					if profile != "" {
						return "", "" // Two possible sessions.
					}
					profile, remote = name, target
				}
			}
		}
		cfg, ok := profiles[profile]
		if !ok {
			return "", ""
		}
		d := pathsFor(profile, cfg, cfg.Type, profiles)
		if d.endpoint.host == "" {
			return "", ""
		}
		return d.Public(remote), (vfs.DevicePath{Scheme: "net", Device: profile}).Public(remote)
	}
}

func (p *netURIProvider) DisplayURI(target string) string {
	if display, _ := p.FolderLocationResolver()(target, "", ""); display != "" {
		return display
	}
	return target
}
