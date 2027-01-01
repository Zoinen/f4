//go:build !windows

package netbrowse

import (
	"errors"
	"net/netip"
	"os"
	"path"
	"strings"

	"github.com/unxed/f4/vfs"
)

// Old Network panels recorded /<IP>/share as if it were local. Only
// repair an IP backed by a saved SMB connection, and leave real local
// roots, symlinks, ambiguous names and other plugins' records alone.
func (*uriProvider) FolderLocationResolver() func(string, string, string) (string, string) {
	source, ok := vfs.FindURIProvider("smb://").(interface{ SavedSMBHosts() []string })
	if !ok {
		return nil
	}
	servers := make(map[string]bool)
	for _, host := range source.SavedSMBHosts() {
		if _, err := netip.ParseAddr(host); err == nil {
			servers[host] = true
		}
	}
	if len(servers) == 0 {
		return nil
	}
	return func(target, kind, ref string) (string, string) {
		if kind != "" || ref != "" || !strings.HasPrefix(target, "/") || path.Clean(target) != target || strings.ContainsAny(target, "\\\x00") {
			return "", ""
		}
		host, _, _ := strings.Cut(target[1:], "/")
		if !servers[host] {
			return "", ""
		}
		if _, err := os.Lstat("/" + host); !errors.Is(err, os.ErrNotExist) {
			return "", ""
		}
		address := networkAddress(target)
		return address, address
	}
}
