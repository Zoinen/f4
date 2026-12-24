//go:build !lite

package plughost

import (
	"github.com/unxed/f4/vfs"
	"testing"
)

func TestFullBuildBundledPluginRegistry(t *testing.T) {
	plugins := optionalVFSPlugins()
	t.Cleanup(func() {
		for _, plugin := range plugins {
			_ = plugin.Close()
		}
	})
	for id, name := range map[string]string{
		"android": "Android", "ios": "iOS", "cloudfox": "CloudFox",
	} {
		if !BuiltinPlugRingItem(id) {
			t.Errorf("full build does not identify %s as bundled", id)
		}
		found := false
		for _, plugin := range plugins {
			if plugin.GetName() == name {
				found = true
			}
		}
		if !found {
			t.Errorf("full build does not register %s", name)
		}
	}
}

type diskMenuTestHost struct{ *luaTestHostAPI }

func (diskMenuTestHost) RegisterURIProvider(provider vfs.URIProvider) error {
	return vfs.RegisterURIProvider(provider)
}

func TestInstalledCopiesLeaveBundledDiskMenuEntriesAvailable(t *testing.T) {
	host := diskMenuTestHost{newLuaTestHostAPI()}
	manager := NewPluginManager(host)
	external := manager.api.(*extractedURIHost)
	t.Cleanup(external.close)
	for _, id := range []string{"android", "ios", "cloudfox"} {
		external.prepareID(id)
	}
	for _, plugin := range optionalVFSPlugins() {
		t.Cleanup(func() { _ = plugin.Close() })
		name := plugin.GetName()
		switch name {
		case "Android", "iOS", "CloudFox":
			if err := manager.initPlugin(plugin); err != nil {
				t.Errorf("%s init: %v", name, err)
			} else if host.drives[name] == nil {
				t.Errorf("%s missing from the drive registry", name)
			}
		}
	}
}
