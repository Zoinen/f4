package iosfs

import (
	"context"
	"errors"
	"os"
	"testing"

	"github.com/unxed/f4/vfs"
)

func isolateDeviceNames(t *testing.T) {
	t.Helper()
	old := vfs.CustomConfigDir
	vfs.CustomConfigDir = t.TempDir()
	t.Cleanup(func() { vfs.CustomConfigDir = old })
}

func TestIOSNicknameAcrossTransports(t *testing.T) {
	isolateDeviceNames(t)
	ctx := t.Context()
	source := &fakeDeviceSource{devices: []DeviceInfo{
		{UDID: "ABCD", Name: "iPad", ConnectionType: "USB", State: DeviceStateReady, Paired: true},
	}}
	m := NewManagerVFS(source, nil)
	if err := m.ReadDir(ctx, iosRoot, nil); err != nil {
		t.Fatal(err)
	}
	if err := m.Rename(ctx, m.Join(iosRoot, "iPad"), m.Join(iosRoot, "Work tablet")); err != nil {
		t.Fatal(err)
	}
	source.devices[0].UDID = "abcd"
	source.devices[0].ConnectionType = "Network"
	source.devices[0].coreDeviceID = "wireless"
	p := &uriProvider{source: source, opener: DeviceOpenerFunc(func(_ context.Context, parent vfs.VFS, d DeviceInfo) (vfs.VFS, error) {
		if d.UDID != "abcd" || d.coreDeviceID != "wireless" || d.Name != "iPad" {
			t.Fatalf("original device metadata changed: %+v", d)
		}
		return NewDeviceRootVFS(parent, d, nil), nil
	})}
	for _, uri := range []string{"ios://Work tablet/", "ios://iPad/", "ios://abcd/"} {
		root, err := p.OpenURI(ctx, nil, uri)
		if err != nil {
			t.Fatal(err)
		}
		if root.GetPath() != "ios://Work tablet/" {
			t.Errorf("reopening %q gave %q", uri, root.GetPath())
		}
		_ = root.Close()
	}
	rpc := &RPCPlugin{manager: NewManagerVFS(source, nil)}
	if err := rpc.Rename("iOS", "/Work tablet", "/Office"); err != nil {
		t.Fatal(err)
	}
	if err := m.ReadDir(ctx, iosRoot, nil); err != nil {
		t.Fatal(err)
	}
	if _, err := m.Stat(ctx, "Office"); err != nil {
		t.Fatal(err)
	}
}

func TestIOSNicknameRejectsCollisionsAndStaleRows(t *testing.T) {
	isolateDeviceNames(t)
	ctx := t.Context()
	source := &fakeDeviceSource{devices: []DeviceInfo{
		{UDID: "one", Name: "Phone", State: DeviceStateReady, Paired: true},
		{UDID: "two", Name: "Tablet", State: DeviceStateReady, Paired: true},
	}}
	m := NewManagerVFS(source, nil)
	if err := m.ReadDir(ctx, iosRoot, nil); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"", ".", "..", "A/B", "A\\B", " bad", "a\nb", "tablet", "TWO"} {
		if err := m.Rename(ctx, "Phone", name); err == nil {
			t.Errorf("accepted nickname %q", name)
		}
	}
	if err := m.Rename(ctx, "Phone", "Personal"); err != nil {
		t.Fatal(err)
	}
	source.devices = source.devices[1:]
	if err := m.Rename(ctx, "Tablet", "personal"); err == nil {
		t.Fatal("reused disconnected device's nickname")
	}
	source.devices[0].UDID = "third"
	if err := m.Rename(ctx, "Tablet", "Wrong"); err == nil {
		t.Fatal("renamed replacement device")
	}
	if err := m.Rename(ctx, "Phone", "Gone"); !errors.Is(err, os.ErrNotExist) {
		t.Fatalf("missing device: %v", err)
	}
}

func TestIOSNicknameDuplicateOriginalNames(t *testing.T) {
	isolateDeviceNames(t)
	ctx := t.Context()
	m := NewManagerVFS(&fakeDeviceSource{devices: []DeviceInfo{
		{UDID: "one", Name: "Phone", State: DeviceStateReady, Paired: true},
		{UDID: "two", Name: "Phone", State: DeviceStateReady, Paired: true},
	}}, nil)
	if err := m.Rename(ctx, "Phone (2)", "Personal"); err != nil {
		t.Fatal(err)
	}
	if err := m.ReadDir(ctx, iosRoot, nil); err != nil {
		t.Fatal(err)
	}
	for name, id := range map[string]string{"Phone [one]": "one", "Phone [two]": "two", "Personal": "two"} {
		d, err := m.deviceForURI(name)
		if err != nil || d.UDID != id {
			t.Fatalf("lookup %q: %+v, %v", name, d, err)
		}
	}
	if d, ok := m.deviceForPath("Phone"); !ok || d.pathName != "Phone [one]" {
		t.Fatalf("lost qualified address: %+v", d)
	}
}

func TestLiveIOSNickname(t *testing.T) {
	row := os.Getenv("F4_IOS_NICKNAME_TEST_ROW")
	if row == "" {
		t.Skip("set F4_IOS_NICKNAME_TEST_ROW to test discovery with an isolated F4 profile")
	}
	isolateDeviceNames(t)
	ctx := t.Context()
	m := NewManagerVFS(nativeDeviceSource{}, nil)
	if err := m.ReadDir(ctx, iosRoot, nil); err != nil {
		t.Fatal(err)
	}
	before, ok := m.deviceForPath(row)
	if !ok {
		t.Fatalf("device %q unavailable", row)
	}
	const nickname = "Nickname test"
	if err := m.Rename(ctx, m.Join(iosRoot, row), m.Join(iosRoot, nickname)); err != nil {
		t.Fatal(err)
	}
	reopened := NewManagerVFS(nativeDeviceSource{}, nil)
	if err := reopened.ReadDir(ctx, iosRoot, nil); err != nil {
		t.Fatal(err)
	}
	after, err := reopened.deviceForURI(nickname)
	if err != nil || after.UDID != before.UDID || after.Name != before.Name || DeviceDisplayName(after) != nickname {
		t.Fatalf("device nickname did not survive rediscovery: %v", err)
	}
}
