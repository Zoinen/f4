package iosfs

import (
	"context"
	"crypto/sha256"
	"errors"
	"fmt"
	"os"
	"strings"
	"unicode"
)

// Both CoreDevice and usbmuxd report the hardware UDID, sometimes in different case.
func nicknameIdentity(udid string) string {
	return fmt.Sprintf("%x", sha256.Sum256([]byte("udid:"+strings.ToLower(udid))))
}

// Rename only changes the local display name. Never send a device row to AFC.
func (m *ManagerVFS) Rename(ctx context.Context, oldPath, newPath string) error {
	name, ok := directManagerRowName(newPath)
	if !ok || name == "." || name == ".." || name != strings.TrimSpace(name) ||
		strings.ContainsRune(name, '\\') || strings.ContainsFunc(name, unicode.IsControl) {
		return errors.New("ios: enter a valid device nickname")
	}
	if err := ctx.Err(); err != nil {
		return err
	}
	previous, listed := m.deviceForPath(oldPath)
	// Resolve again before writing in case a different device took over the row.
	fresh := m.Clone().(*ManagerVFS)
	if err := fresh.ReadDir(ctx, iosRoot, nil); err != nil {
		return err
	}
	device, ok := fresh.deviceForPath(oldPath)
	if !ok {
		return os.ErrNotExist
	}
	if listed && !strings.EqualFold(previous.UDID, device.UDID) {
		return errors.New("ios: device changed, refresh the list and retry")
	}
	for row, other := range fresh.devices {
		if other.UDID == device.UDID {
			continue
		}
		if strings.EqualFold(name, row) || strings.EqualFold(name, other.UDID) ||
			strings.EqualFold(name, other.pathName) || strings.EqualFold(name, originalDeviceLabel(other)) {
			return fmt.Errorf("ios: device name %q is already used", name)
		}
	}
	if err := ctx.Err(); err != nil {
		return err
	}
	return m.names.Save(nicknameIdentity(device.UDID), name)
}
