package plughost

import (
	"fmt"
	"github.com/unxed/f4/internal/config"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/unxed/f4/plugins/envman"
	"github.com/unxed/f4/sdk/f4settings"
	"github.com/unxed/f4/vfs"
)

type hostIdentityPlugin struct {
	want vfs.HostAPI
}

func (p *hostIdentityPlugin) Init(api vfs.HostAPI) error {
	if api != p.want {
		return fmt.Errorf("plugin received %T instead of original %T; optional host interfaces are hidden", api, p.want)
	}
	return nil
}
func (*hostIdentityPlugin) Close() error    { return nil }
func (*hostIdentityPlugin) GetName() string { return "host capability probe" }

func TestPluginManagerPreservesInProcessHostCapabilities(t *testing.T) {
	api := newLuaTestHostAPI()
	manager := NewPluginManager(api)
	if err := manager.initPlugin(&hostIdentityPlugin{want: api}); err != nil {
		t.Fatal(err)
	}
}

type environmentPluginTestHost struct {
	*luaTestHostAPI
	commands []vfs.PluginCommand
	settings int
}

type testPrefixRegistration struct{ *UnregisterFunc }

func (*testPrefixRegistration) SetPrefix(string) error { return nil }

func (h *environmentPluginTestHost) RegisterQuickViewProvider(vfs.QuickViewProvider) (vfs.Registration, error) {
	return NewUnregisterFunc(func() {}), nil
}
func (h *environmentPluginTestHost) RegisterPluginCommand(command vfs.PluginCommand) (vfs.Registration, error) {
	h.commands = append(h.commands, command)
	return NewUnregisterFunc(func() {}), nil
}
func (h *environmentPluginTestHost) RegisterCommandPrefix(
	id, prefix string, handler func(vfs.App, string),
) (vfs.CommandPrefixRegistration, error) {
	return &testPrefixRegistration{UnregisterFunc: NewUnregisterFunc(func() {})}, nil
}
func (h *environmentPluginTestHost) RegisterMacroCallProvider(vfs.MacroCallProvider) (vfs.Registration, error) {
	return NewUnregisterFunc(func() {}), nil
}
func (h *environmentPluginTestHost) SnapshotProcessEnvironment() vfs.ProcessEnvironmentSnapshot {
	return vfs.ProcessEnvironmentSnapshot{Variables: []vfs.ProcessEnvironmentVariable{}}
}
func (h *environmentPluginTestHost) ApplyProcessEnvironment(
	changes []vfs.ProcessEnvironmentChange,
) (vfs.ProcessEnvironmentSnapshot, error) {
	return h.SnapshotProcessEnvironment(), nil
}
func (h *environmentPluginTestHost) RegisterSettingsProvider(f4settings.Provider) (vfs.Registration, error) {
	h.settings++
	return NewUnregisterFunc(func() {}), nil
}

func TestPluginManagerInitializesEnvironmentManager(t *testing.T) {
	host := &environmentPluginTestHost{luaTestHostAPI: newLuaTestHostAPI(), commands: []vfs.PluginCommand{}}
	manager := NewPluginManager(host)
	plugin := envman.NewPlugin(t.TempDir())
	if err := manager.initPlugin(plugin); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		if err := plugin.Close(); err != nil {
			t.Error(err)
		}
	})
	if len(host.commands) != 2 || host.commands[0].ID != "f4.envman.open" || host.settings != 1 {
		t.Fatalf("Environment Manager contributions missing: commands=%v settings=%d", host.commands, host.settings)
	}
}

func TestNewPluginManagerInitializesOpenManager(t *testing.T) {
	api := newLuaTestHostAPI()
	manager := NewPluginManager(api)

	if manager.api == nil {
		t.Fatal("NewPluginManager did not retain the host API")
	}
	if manager.closed || len(manager.plugins) != 0 || manager.externalLoader != nil {
		t.Fatalf("new manager state = %#v", manager)
	}
}

func TestPluginManagerLoadExternalPluginDropsFailedPlugin(t *testing.T) {
	manager := NewPluginManager(newLuaTestHostAPI())
	manager.LoadExternalPlugin(" \t")

	if len(manager.plugins) != 0 {
		t.Fatalf("failed external plugin was retained: %v", manager.plugins)
	}
}

func TestPluginManagerLoadSinglePlugRingItemRejectsEmptyEntrypoint(t *testing.T) {
	manager := NewPluginManager(newLuaTestHostAPI())
	if err := manager.LoadSinglePlugRingItem(PlugRingItem{}); err == nil {
		t.Fatal("empty entrypoint was accepted")
	}

	if len(manager.plugins) != 0 {
		t.Fatalf("empty PlugRing item was retained: %v", manager.plugins)
	}
}

func TestPluginManagerLoadSinglePlugRingItemReturnsLoadError(t *testing.T) {
	manager := NewPluginManager(newLuaTestHostAPI())
	err := manager.LoadSinglePlugRingItem(PlugRingItem{ID: "broken", Entrypoint: "missing-plugin.lua"})
	if err == nil || !strings.Contains(err.Error(), "broken") {
		t.Fatalf("load error = %v, want the failing plugin's ID", err)
	}
	if len(manager.plugins) != 0 {
		t.Fatal("failed plugin was retained")
	}
}

func TestPluginManagerKeepsBuiltinInsteadOfInstalledCopy(t *testing.T) {
	if !BuiltinPlugRingItem("android") {
		t.Skip("lite loads external plugins instead")
	}
	previous := config.UserConfigDir
	profile := t.TempDir()
	config.UserConfigDir = func() (string, error) { return profile, nil }
	config.ResetConfigDirForTest()
	t.Cleanup(func() {
		config.UserConfigDir = previous
		config.ResetConfigDirForTest()
	})
	dir := filepath.Join(config.GetF4ConfigDir(), "plugring", "android")
	if err := os.MkdirAll(dir, 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "manifest.json"), []byte(`{"id":"android","entrypoint":"plugin.lua"}`), 0600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "plugin.lua"), []byte(`local rpc = require('f4rpc'); rpc.register('Plugin.Init', function() return {'Android'} end)`), 0600); err != nil {
		t.Fatal(err)
	}
	manager := NewPluginManager(newLuaTestHostAPI())
	t.Cleanup(manager.CloseAll)
	manager.loadPlugRing()
	if len(manager.Names()) != 0 {
		t.Fatalf("full build loaded an external replacement: %v", manager.Names())
	}
	if err := manager.LoadSinglePlugRingItem(PlugRingItem{ID: "android", Entrypoint: "plugin.lua"}); err == nil {
		t.Fatal("hot-load accepted an external replacement of a built-in plugin")
	}
}
