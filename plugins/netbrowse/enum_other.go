//go:build !windows

package netbrowse

import (
	"strings"

	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/vfs"
)

// Off Windows the network is what SMB shows: the servers known to this session
// and their shares (smbnet.go). Without an SMB client (the lite build) there is
// nothing to ask.
func enumerateNetwork(parent *resource) ([]resource, error) {
	if !smbBuilt {
		return nil, errUnsupported
	}
	return enumerateSMB(parent)
}

func openShare(unc string) vfs.VFS { return openSMBShare(unc) }

// Only match canonical endpoints. A display alias may have become ambiguous.
func cachedServer(host string) *serverListing {
	smbConns.Lock()
	defer smbConns.Unlock()
	if s := smbConns.byHost[strings.ToLower(host)]; s != nil {
		return s.listing
	}
	return nil
}

// For Enter and Up the panel already knows the directory. Let its async
// ReadDir validate it instead of waiting for a remote Stat on the UI thread.
func (v *networkVFS) SetPathOptimistic(p string) error {
	target, err := v.abs(p)
	if err != nil {
		return err
	}
	v.setCWD(target)
	return nil
}

// The panel revalidates snapshots with ReadDir. Never reuse a listing
// after a new login, and never wait for a pending dial here.
func (v *networkVFS) DirectoryCacheKey() any {
	v.mu.Lock()
	host, _, _ := strings.Cut(strings.TrimPrefix(v.cwd, "/"), "/")
	v.mu.Unlock()
	if host == "" {
		return networkRoot // The computer list belongs to no individual login.
	}
	smbConns.Lock()
	defer smbConns.Unlock()
	if s := smbConns.byHost[strings.ToLower(host)]; s != nil && s.fs != nil {
		return s.id
	}
	return nil
}

// guessResource is a server named by hand: a name typed in the Network drive
// at its top that the session does not know yet is taken as a host to try.
func guessResource(parent *resource, name string) *resource {
	if !smbBuilt || parent != nil || !validSMBEndpoint(name) {
		return nil
	}
	return &resource{Remote: `\\` + name, Provider: "SMB", Display: displayServer, Container: true}
}

type smbEditor interface {
	EditSMBConnection(vfs.App, string, func())
}

func (v *networkVFS) PanelEditLabel() string {
	if _, ok := vfs.FindURIProvider("smb://").(smbEditor); ok && v.IsAtRoot() {
		return i18n.Msg("NetBrowse.KeyBar.Login")
	}
	return ""
}

// HandlePanelAction edits a server's NetFox login from the Network drive.
// Inside a share the ordinary file editor retains F4.
func (v *networkVFS) HandlePanelAction(app vfs.App, action vfs.PanelAction, paths []string) bool {
	if action != vfs.PanelActionEdit || !v.IsAtRoot() || len(paths) != 1 {
		return false
	}
	remote, err := v.abs(paths[0])
	if err != nil {
		return false
	}
	parts := splitPath(remote)
	if len(parts) != 1 || !validSMBEndpoint(parts[0]) {
		return false
	}
	editor, ok := vfs.FindURIProvider("smb://").(smbEditor)
	if !ok {
		return false
	}
	host := parts[0]
	editor.EditSMBConnection(app, host, func() {
		forgetSMBSession(host)
	})
	return true
}
