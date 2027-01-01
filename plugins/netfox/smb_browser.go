//go:build !lite

package netfox

import (
	"encoding/json"
	"fmt"
	"os"
	"strings"

	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// SavedSMBHosts lets the Network drive list known servers even if they
// don't advertise. Listing the network never decrypts any login fields.
func (p protocolURIProvider) SavedSMBHosts() []string {
	if p != "smb" {
		return nil
	}
	data, err := os.ReadFile(netFoxConnectionsPath())
	if err != nil {
		return nil
	}
	var profiles map[string]struct{ Type, Host, Port string }
	if json.Unmarshal(data, &profiles) != nil {
		return nil
	}
	var hosts []string
	for _, cfg := range profiles {
		if !strings.EqualFold(cfg.Type, "smb") || strings.TrimSpace(cfg.Host) == "" {
			continue
		}
		e := endpointFor(NetFoxConfig{Host: cfg.Host, Port: cfg.Port}, "smb")
		hosts = append(hosts, e.authority())
	}
	return hosts
}

// EditSMBConnection reuses the normal password-masked connection editor.
// Only a uniquely matching profile can prefill credentials.
func (p protocolURIProvider) EditSMBConnection(app vfs.App, host string, onSaved func()) {
	cfg, _, user, err := parseAddress("smb://" + host)
	if p != "smb" || err != nil || user != nil {
		return
	}
	nf := NewNetFoxVFS(netFoxConnectionsPath())
	profiles, err := nf.loadConfigs()
	if err != nil {
		vtui.ShowMessage(vtui.Msg("Error.Title"), err.Error(), []string{vtui.Msg("vtui.Ok")})
		return
	}
	oldName, err := matchingProfile(endpointFor(cfg, "smb"), false, profiles)
	if err != nil {
		vtui.ShowMessage(vtui.Msg("Error.Title"), err.Error(), []string{vtui.Msg("vtui.Ok")})
		return
	}
	name := oldName
	if oldName != "" {
		cfg = profiles[oldName]
	} else {
		name = host
		for i := 2; ; i++ {
			if _, used := profiles[name]; !used {
				break
			}
			name = fmt.Sprintf("%s (%d)", host, i)
		}
	}
	editConnectionDialog(app, nf, oldName, name, cfg, onSaved)
}
