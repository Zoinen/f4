package androidfs

import (
	"context"
	"errors"
	"net"
	"os"
	"reflect"
	"testing"

	"github.com/unxed/f4/vfs"
)

func TestADBServerSelection(t *testing.T) {
	t.Setenv("ANDROID_ADB_SERVER_ADDRESS", "localhost")
	t.Setenv("ANDROID_ADB_SERVER_PORT", "17001")
	t.Setenv("ADB_SERVER_SOCKET", "tcp:17002")
	for _, tt := range []struct{ socket, want string }{{"tcp:17002", "127.0.0.1:17002"}, {"", "127.0.0.1:17001"}, {"localfilesystem:/tmp/adb.sock", "/tmp/adb.sock"}} {
		t.Setenv("ADB_SERVER_SOCKET", tt.socket)
		got, err := configuredServer()
		if err != nil || got.address != tt.want {
			t.Fatalf("%q: %v, %v", tt.socket, got, err)
		}
	}
	t.Setenv("ADB_SERVER_SOCKET", "tcp:invalid")
	if _, err := configuredServer(); err == nil {
		t.Fatal("accepted invalid socket")
	}
}

func TestRunningADBCommandLines(t *testing.T) {
	lines := `adb -L tcp:54001 fork-server server --reply-fd 4
"/Program Files/platform tools/adb.exe" -L tcp:localhost:54002 fork-server server
adb -L tcp:192.0.2.1:54003 fork-server server
another-process -L tcp:54004 fork-server server
adb -L tcp:54005 devices`
	want := []adbEndpoint{{"tcp", "127.0.0.1:54001"}, {"tcp", "127.0.0.1:54002"}}
	if got := processEndpoints(lines); !reflect.DeepEqual(got, want) {
		t.Fatalf("found %v, want %v", got, want)
	}
}

func TestMultiServerDiscoveryAndOpen(t *testing.T) {
	primary := adbEndpoint{"tcp", "127.0.0.1:17001"}
	secondary := adbEndpoint{"tcp", "127.0.0.1:17002"}
	stale := adbEndpoint{"tcp", "127.0.0.1:17003"}
	t.Setenv("ADB_SERVER_SOCKET", "tcp:17001")
	plugin := NewPlugin()
	defer plugin.Close()
	d := plugin.Source.(*serverDiscovery)
	d.discover = func(context.Context) []adbEndpoint { return []adbEndpoint{secondary, primary, stale} }
	for _, ep := range []adbEndpoint{primary, secondary, stale} {
		p := d.plugin(ep, ep == primary)
		p.Source = DeviceSourceFunc(func(context.Context) ([]DeviceInfo, error) {
			switch ep {
			case primary:
				return []DeviceInfo{{Serial: "same", State: "offline"}, {Serial: "preferred", State: "device"}}, nil
			case secondary:
				return []DeviceInfo{{Serial: "same", State: "device"}, {Serial: "preferred", State: "device"}, {Serial: "other", State: "device"}}, nil
			default:
				return nil, errors.New("daemon exited")
			}
		})
	}
	list, err := plugin.Source.ListDevices(context.Background())
	if err != nil || len(list) != 3 {
		t.Fatalf("devices: %v, %v", list, err)
	}
	for _, dev := range list {
		want := d.plugins[secondary]
		if dev.Serial == "preferred" {
			want = d.plugins[primary]
		}
		if dev.owner != want {
			t.Fatalf("wrong server for %s", dev.Serial)
		}
	}
	opened := vfs.NewNullVFS(1)
	d.plugins[secondary].Opener = DeviceOpenerFunc(func(context.Context, vfs.VFS, DeviceInfo) (vfs.VFS, error) { return opened, nil })
	got, err := plugin.Opener.OpenDevice(context.Background(), nil, list[2])
	if err != nil || got != opened {
		t.Fatalf("open secondary device: %v, %v", got, err)
	}
}

// Exercise the normal plugin entry points against a real secondary server with
// a healthy empty primary. Only list the root directory on the selected phone.
func TestDiscoverLiveSecondaryDevice(t *testing.T) {
	serial := os.Getenv("F4_ADB_DISCOVERY_TEST_SERIAL")
	if serial == "" {
		t.Skip("set F4_ADB_DISCOVERY_TEST_SERIAL to check local ADB discovery")
	}
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer ln.Close()
	go func() {
		for {
			conn, err := ln.Accept()
			if err != nil {
				return
			}
			expectTestRequest(t, conn, "host:devices-l")
			writeTestHostReply(t, conn, "")
			conn.Close()
		}
	}()
	t.Setenv("ADB_SERVER_SOCKET", "tcp:"+ln.Addr().String())
	rpc := NewRPCPlugin()
	defer rpc.plugin.Close()
	rows, err := rpc.ReadDir("Android", "/")
	if err != nil {
		t.Fatal(err)
	}
	devices, err := rpc.plugin.Source.ListDevices(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	for _, device := range devices {
		if device.Serial != serial {
			continue
		}
		name := DeviceDisplayName(device)
		count := 0
		for _, row := range rows {
			if row.Name == name {
				count++
			}
		}
		if count != 1 {
			t.Fatalf("%s has %d rows", name, count)
		}
		files, err := rpc.ReadDir("Android", name)
		if err != nil || len(files) == 0 {
			t.Fatalf("read %s: %d entries, %v", name, len(files), err)
		}
		t.Logf("%s: one panel row, %d root entries", name, len(files))
		return
	}
	t.Fatalf("missing %s in %v", serial, rows)
}

func TestRPCRefreshRoutesCachedRowToNewServer(t *testing.T) {
	rpc := NewRPCPlugin()
	defer rpc.plugin.Close()
	name := "phone"
	for i := range int64(2) {
		mount := vfs.NewNullVFS(i)
		owner := &Plugin{Opener: DeviceOpenerFunc(func(context.Context, vfs.VFS, DeviceInfo) (vfs.VFS, error) { return mount, nil })}
		rpc.plugin.Source = DeviceSourceFunc(func(context.Context) ([]DeviceInfo, error) {
			return []DeviceInfo{{Serial: name, State: DeviceStateOnline, owner: owner}}, nil
		})
		if _, err := rpc.ReadDir("Android", "/"); err != nil {
			t.Fatal(err)
		}
		got, _, err := rpc.resolve(context.Background(), name)
		if err != nil || got != mount {
			t.Fatalf("after refresh %d got %v, %v", i, got, err)
		}
	}
}
