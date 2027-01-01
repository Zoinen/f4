//go:build !darwin

package iosfs

import (
	"context"

	"github.com/unxed/f4/vfs"
)

func listWirelessDevices(context.Context) []DeviceInfo { return nil }

func openWirelessDevice(context.Context, vfs.VFS, DeviceInfo) (vfs.VFS, error) {
	return nil, ErrCoreDeviceUnavailable
}
