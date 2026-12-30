package androidfs

import (
	"context"
	"os"
	"testing"

	"github.com/unxed/f4/internal/config/devicenames"
	"github.com/unxed/f4/vfs"
)

func TestIdentityUsesHardwareAcrossTransports(t *testing.T) {
	hardware := hardwareIdentity("real-serial\r\n\r\n0\r\n0123456789abcdef\r\n")
	if hardware == "" || hardware != hardwareIdentity("\nreal-serial\n0\nother-id\n") {
		t.Fatal("hardware serial not recognized consistently")
	}
	if hardware == hardwareIdentity("other-serial\n\n0\n0123456789abcdef\n") {
		t.Fatal("two phones share an identity")
	}
	if got := hardwareIdentity("unknown\n000000\n0\nnull\n"); got != "" {
		t.Fatal("used placeholder identity")
	}
	if hardwareIdentity("emu\n\n1\n") != "" || androidIDIdentity("1234567890abcdef") == "" || androidIDIdentity("1234567890abcdef") == androidIDIdentity("1111222233334444") || androidIDIdentity("null") != "" {
		t.Fatal("fallback identity must use a valid Android ID")
	}

}

func TestNicknameSurvivesTransportAndPluginChanges(t *testing.T) {
	ctx := context.Background()
	store := devicenames.New(t.TempDir(), "names.json")
	const model = "Phone"
	const nick = "Work phone #1"
	connect := func(port, transport, identity string) *RPCPlugin {
		t.Helper()
		t.Setenv("ADB_SERVER_SOCKET", "tcp:"+port)
		primary, err := configuredServer()
		if err != nil {
			t.Fatal(err)
		}
		rpc := NewRPCPlugin()
		t.Cleanup(func() { _ = rpc.plugin.Close() })
		d := rpc.plugin.Source.(*serverDiscovery)
		d.names = store
		d.discover = func(context.Context) []adbEndpoint { return nil }
		d.identify = func(_ context.Context, dev DeviceInfo) string {
			if dev.Serial == "second" {
				return "other-phone"
			}
			return identity
		}
		p := d.plugin(primary, true)
		p.Source = DeviceSourceFunc(func(context.Context) ([]DeviceInfo, error) {
			return []DeviceInfo{{Serial: transport, Model: model, State: "device"}, {Serial: "second", Model: model, State: "device"}}, nil
		})
		p.Opener = DeviceOpenerFunc(func(_ context.Context, parent vfs.VFS, dev DeviceInfo) (vfs.VFS, error) {
			return newSyncVFS(parent, dev.Serial, deviceSessionTitle(dev), &fakeSyncFS{entries: map[string]SyncEntry{"/": {Mode: remoteModeDir | 0755}}}, nil), nil
		})
		return rpc
	}
	rpc := connect("17301", "192.0.2.1:5555", "physical-phone")
	m := rpc.manager
	if err := m.ReadDir(ctx, androidRoot, nil); err != nil {
		t.Fatal(err)
	}
	oldName := "Phone (192.0.2.1:5555)"
	if err := m.Rename(ctx, m.Join(androidRoot, oldName), m.Join(androidRoot, nick)); err != nil {
		t.Fatal(err)
	}
	for i, transport := range []string{"192.0.2.99:49999", "paired._adb-tls-connect._tcp", "USB-SERIAL"} {
		rpc = connect("17302", transport, "physical-phone")
		rows, err := rpc.ReadDir("Android", "/")
		if err != nil || len(rows) != 3 {
			t.Fatalf("reconnect %d: %v, %v", i, rows, err)
		}
		if _, ok := rpc.manager.deviceForPath(nick); !ok {
			t.Fatalf("missing nickname for %s", transport)
		}
		uri := (vfs.DevicePath{Scheme: "android", Device: nick}).Root()
		mount, err := rpc.OpenVFSURI(ctx, uri)
		if err != nil {
			t.Fatal(err)
		}
		if mount.GetPath() != uri || mount.ParentVFS().Base(uri) != nick {
			t.Fatalf("wrong mount or parent row for %s", transport)
		}
		_ = mount.Close()
		if err := rpc.Rename("Android", "/Phone (second)", "/"+nick); err == nil {
			t.Fatal("allowed duplicate nickname")
		}
	}
	rpc = connect("17301", "192.0.2.1:5555", "different-phone")
	if _, err := rpc.ReadDir("Android", "/"); err != nil {
		t.Fatal(err)
	}
	if _, ok := rpc.manager.deviceForPath(nick); ok {
		t.Fatal("nickname transferred to a phone reusing the endpoint")
	}
	rpc = connect("17301", "192.0.2.1:5555", "")
	if err := rpc.Rename("Android", "/"+oldName, "/Other"); err == nil {
		t.Fatal("renamed without an identity")
	}
}

func TestLiveDeviceNickname(t *testing.T) {
	serial := os.Getenv("F4_ADB_NICKNAME_TEST_SERIAL")
	if serial == "" {
		t.Skip("set F4_ADB_NICKNAME_TEST_SERIAL for a live test with an isolated nickname file")
	}
	store := devicenames.New(t.TempDir(), "names.json")
	open := func() *RPCPlugin {
		rpc := NewRPCPlugin()
		rpc.plugin.Source.(*serverDiscovery).names = store
		return rpc
	}
	rpc := open()
	ctx := context.Background()
	list, err := rpc.plugin.Source.ListDevices(ctx)
	if err != nil {
		t.Fatal(err)
	}
	var old string
	for _, d := range list {
		if d.Serial == serial {
			old = DeviceDisplayName(d)
		}
	}
	if old == "" {
		t.Fatalf("device missing")
	}
	const name = "Nickname integration test"
	if err := rpc.Rename("Android", "/"+old, "/"+name); err != nil {
		t.Fatal(err)
	}
	if err := rpc.plugin.Close(); err != nil {
		t.Fatal(err)
	}
	rpc = open()
	defer rpc.plugin.Close()
	uri := (vfs.DevicePath{Scheme: "android", Device: name}).Root()
	mounted, err := rpc.OpenVFSURI(ctx, uri)
	if err != nil {
		t.Fatal(err)
	}
	defer mounted.Close()
	if mounted.GetPath() != uri {
		t.Fatalf("mount path %s", mounted.GetPath())
	}
}
