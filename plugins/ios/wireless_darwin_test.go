package iosfs

import (
	"context"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"slices"
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
)

func TestWirelessDeviceIntegration(t *testing.T) {
	name := os.Getenv("F4_IOS_TEST_WIRELESS")
	if name == "" {
		t.Skip("set F4_IOS_TEST_WIRELESS to the name of a paired wireless device")
	}
	ctx, cancel := context.WithTimeout(t.Context(), time.Minute)
	defer cancel()
	plugin := NewPlugin()
	defer plugin.Close()
	manager := NewManagerVFS(nativeDeviceSource{}, plugin.backend)
	if err := manager.ReadDir(ctx, iosRoot, nil); err != nil {
		t.Fatal(err)
	}
	device, err := manager.deviceForURI(name)
	if err != nil || device.coreDeviceID == "" {
		t.Fatalf("wireless device not selected: %v", err)
	}
	fs, err := plugin.backend.OpenDevice(ctx, manager, device)
	if err != nil {
		t.Fatal(err)
	}
	defer fs.Close()
	rows := collectSelectorItems(t, fs)
	t.Logf("discovered %d devices, wireless domains %v", len(manager.devices), itemNames(rows))
	for _, row := range rows {
		count := 0
		err := fs.ReadDir(ctx, fs.Join(fs.GetPath(), row.Name), func(items []vfs.VFSItem) {
			count += len(items)
		})
		if err != nil {
			t.Fatal(err)
		}
		t.Logf("%s contains %d entries", row.Name, count)
	}
	if remote := os.Getenv("F4_IOS_TEST_WIRELESS_FILE"); remote != "" {
		path := fs.Join(fs.GetPath(), remote)
		provider := &uriProvider{source: nativeDeviceSource{}, opener: plugin.backend}
		folder, err := provider.OpenURI(ctx, nil, fs.Dir(path))
		if err != nil {
			t.Fatal(err)
		}
		defer folder.Close()
		if folder.GetPath() != fs.Dir(path) {
			t.Fatal("device URI was not restored")
		}
		file, err := folder.Open(ctx, path)
		if err != nil {
			t.Fatal(err)
		}
		defer file.Close()
		n, err := file.ReadAt(ctx, make([]byte, 32), 0)
		if n == 0 || (err != nil && !errors.Is(err, io.EOF)) {
			t.Fatalf("file read returned %d bytes, %v", n, err)
		}
		t.Logf("read %d bytes from device", n)
	}
}

func TestWirelessDeviceRecords(t *testing.T) {
	for _, fixture := range []string{
		`{"identifier":"uuid","hardwareProperties":{"udid":"AB","productType":"iPad13,18","reality":"physical","platform":"iOS","deviceType":"iPad"},"connectionProperties":{"tunnelState":"disconnected","transportType":"localNetwork","pairingState":"paired"},"deviceProperties":{"name":"Tablet","osVersionNumber":"27.2.1","developerModeStatus":"enabled"}}`,
		`{"identifier":"uuid","properties":{"hardware":{"udid":"AB","productType":"iPad13,18","reality":"physical","platform":"iOS","deviceType":"iPad"},"connection":{"state":"connected","transportType":"localNetwork","pairingState":"paired"},"state":{"name":"Tablet","developerModeStatus":{"enabled":{"mode":1}}},"software":{"osVersionNumber":{"stringValue":"27.2.1"}}}}`,
	} {
		var record wirelessRecord
		if err := json.Unmarshal([]byte(fixture), &record); err != nil {
			t.Fatal(err)
		}
		device, ok := record.device()
		if !ok || !deviceReady(device) || device.UDID != "AB" || device.coreDeviceID != "uuid" ||
			device.Name != "Tablet" || deviceIcon(device) != "tablet" || device.OSVersion != "27.2.1" || !device.DeveloperMode {
			t.Fatalf("wireless device: %+v", device)
		}
		for _, change := range []func(*wirelessRecord){
			func(r *wirelessRecord) { r.Identifier = "" },
			func(r *wirelessRecord) {
				r.Properties.Connection.TransportType, r.ConnectionProperties.TransportType = "wired", "wired"
			},
			func(r *wirelessRecord) {
				r.Properties.Connection.PairingState, r.ConnectionProperties.PairingState = "unpaired", "unpaired"
			},
			func(r *wirelessRecord) {
				r.Properties.Connection.State, r.ConnectionProperties.TunnelState = "unavailable", "unavailable"
			},
			func(r *wirelessRecord) {
				r.Properties.Hardware.Reality, r.HardwareProperties.Reality = "simulator", "simulator"
			},
			func(r *wirelessRecord) {
				r.Properties.Hardware.DeviceType, r.HardwareProperties.DeviceType = "AppleTV", "AppleTV"
			},
		} {
			other := record
			change(&other)
			if _, ok := other.device(); ok {
				t.Errorf("unexpected device: %+v", other)
			}
		}
		for _, transport := range []string{"USB", "Network"} {
			mux := DeviceInfo{UDID: "ab", Name: "Tablet", Paired: true, State: DeviceStateReady, ConnectionType: transport}
			m := NewManagerVFS(&fakeDeviceSource{devices: []DeviceInfo{device, mux}}, nil)
			rows, err := readManagerItems(t, m)
			got, _ := m.deviceForPath("Tablet")
			if err != nil || len(rows) != 1 || got.ConnectionType != transport {
				t.Fatalf("duplicate transport: %+v %v %v", got, rows, err)
			}
		}
	}
}

func TestDeviceFSReadOnlyURI(t *testing.T) {
	root := t.TempDir()
	for _, name := range []string{"AppDataContainers/org.example/Documents", "AppGroupContainers/group.example", ".localized"} {
		if err := os.MkdirAll(filepath.Join(root, name), 0700); err != nil {
			t.Fatal(err)
		}
	}
	dir := filepath.Join(root, "AppDataContainers/org.example/Documents")
	if err := os.WriteFile(filepath.Join(dir, "file.txt"), []byte("hello"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("../../../.localized", filepath.Join(dir, "escape")); err != nil {
		t.Fatal(err)
	}
	device := DeviceInfo{coreDeviceID: "uuid", UDID: "stable", Name: "Tablet", State: DeviceStateReady, Paired: true}
	p := &uriProvider{
		source: &fakeDeviceSource{devices: []DeviceInfo{device}},
		opener: DeviceOpenerFunc(func(ctx context.Context, parent vfs.VFS, got DeviceInfo) (vfs.VFS, error) {
			service, err := openDeviceFS(ctx, root, "")
			if err != nil {
				return nil, err
			}
			return newCoreVFS(parent, got, coreDomainDeviceFS, "", iosDeviceTitle(got), service), nil
		}),
	}
	fs, err := p.OpenURI(t.Context(), nil, "ios://Tablet")
	if err != nil {
		t.Fatal(err)
	}
	defer fs.Close()
	if got := itemNames(collectSelectorItems(t, fs)); !slices.Equal(got, []string{ApplicationsSelector, AppGroupsSelector}) {
		t.Fatalf("domains: %v", got)
	}
	target := fs.Join(fs.GetPath(), ApplicationsSelector, "org.example", "Documents")
	folder, err := p.OpenURI(t.Context(), nil, target)
	if err != nil {
		t.Fatal(err)
	}
	defer folder.Close()
	if folder.GetPath() != target {
		t.Fatalf("reopened %s as %s", target, folder.GetPath())
	}
	items := collectSelectorItems(t, folder)
	if len(items) != 2 {
		t.Fatalf("folder: %+v", items)
	}
	if err := folder.ReadDir(t.Context(), "escape", nil); err == nil {
		t.Error("symlink escaped container")
	}
	file, err := folder.Open(t.Context(), "file.txt")
	if err != nil {
		t.Fatal(err)
	}
	defer file.Close()
	b := make([]byte, 5)
	if _, err := file.ReadAt(t.Context(), b, 0); err != nil || string(b) != "hello" {
		t.Fatalf("read %q: %v", b, err)
	}
	if err := folder.Remove(t.Context(), "file.txt"); !errors.Is(err, ErrReadOnlyDomain) {
		t.Fatalf("remove: %v", err)
	}
	ctx, cancel := context.WithCancel(t.Context())
	cancel()
	if err := fs.ReadDir(ctx, fs.GetPath(), nil); !errors.Is(err, context.Canceled) {
		t.Fatalf("canceled list: %v", err)
	}
}
