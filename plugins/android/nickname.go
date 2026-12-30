package androidfs

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"strings"
	"time"
	"unicode"

	"github.com/unxed/f4/vfs"
)

// Prefer the device's serial. The shell user's Android ID also works on
// devices that hide their serial and on emulators with generic serials.
const serialProperties = "getprop ro.serialno; getprop ro.boot.serialno; getprop ro.kernel.qemu"

func deviceIdentity(ctx context.Context, d DeviceInfo) string {
	if d.State != DeviceStateOnline || d.owner == nil {
		return ""
	}
	src, ok := d.owner.Source.(serverDeviceSource)
	if !ok {
		return ""
	}
	ctx, cancel := context.WithTimeout(ctx, 2*time.Second)
	defer cancel()
	output, _, _, err := src.server.RunShellLimited(ctx, d.Serial, serialProperties, 1024)
	if err != nil {
		return ""
	}
	if id := hardwareIdentity(string(output)); id != "" {
		return id
	}
	output, _, status, err := src.server.RunShellLimited(ctx, d.Serial, "settings get secure android_id", 128)
	if err != nil || status > 0 {
		return ""
	}
	return androidIDIdentity(string(output))
}

func hardwareIdentity(raw string) string {
	fields := strings.Split(strings.ReplaceAll(raw, "\r\n", "\n"), "\n")
	if len(fields) < 3 || strings.TrimSpace(fields[2]) == "1" {
		return ""
	}
	for _, serial := range fields[:2] {
		serial = strings.TrimSpace(serial)
		switch strings.ToLower(serial) {
		case "", "unknown", "null", "none", "0123456789abcdef":
			continue
		}
		if strings.Trim(serial, "0") != "" && !strings.ContainsFunc(serial, unicode.IsSpace) {
			return fmt.Sprintf("%x", sha256.Sum256([]byte("serial:"+serial)))
		}
	}
	return ""
}

func androidIDIdentity(raw string) string {
	id := strings.ToLower(strings.TrimSpace(raw))
	if len(id) != 16 || id == "9774d56d682e549c" || strings.Trim(id, "0") == "" {
		return ""
	}
	if _, err := hex.DecodeString(id); err != nil {
		return ""
	}
	return fmt.Sprintf("%x", sha256.Sum256([]byte("android-id:"+id)))
}

func managerEntryName(p string) (string, error) {
	if strings.HasPrefix(p, androidRoot) {
		_, name, remote, err := vfs.ParseDevicePath(p)
		if err != nil || remote != "/" {
			return "", fmt.Errorf("android: expected a device row: %q", p)
		}
		return name, nil
	}
	return p, nil
}

func (m *ManagerVFS) Rename(ctx context.Context, oldPath, newPath string) error {
	discovery, ok := m.source.(*serverDiscovery)
	if !ok {
		return ErrManagerReadOnly
	}
	oldName, err := managerEntryName(oldPath)
	if err != nil {
		return err
	}
	name, err := managerEntryName(newPath)
	if err != nil {
		return err
	}
	if name == "" || strings.TrimSpace(name) != name || name == "." || name == ".." || strings.EqualFold(name, refreshDevicesName) || strings.ContainsAny(name, "/\\") || strings.ContainsFunc(name, unicode.IsControl) {
		return errors.New("android: enter a valid device nickname")
	}
	previous, listed := m.deviceForPath(oldName)
	devices, err := discovery.ListDevices(ctx)
	if err != nil {
		return err
	}
	var identity string
	for _, d := range qualifyDevices(devices) {
		if DeviceDisplayName(d) == oldName {
			if listed && previous.identity != "" && d.identity != previous.identity {
				return errors.New("android: device changed; refresh the list and retry")
			}
			identity = d.identity
			continue
		}
		if strings.EqualFold(name, DeviceDisplayName(d)) || strings.EqualFold(name, d.Serial) || strings.EqualFold(name, deviceSessionTitle(d)) || strings.EqualFold(name, d.Model) {
			return fmt.Errorf("android: device name %q is already used", name)
		}
	}
	return discovery.names.Save(identity, name)
}
