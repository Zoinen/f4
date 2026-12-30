package iosfs

import (
	"context"
	"encoding/json"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"time"

	"github.com/unxed/f4/vfs"
)

// Resolve the active Xcode without invoking an xcrun shim that could prompt
// to install Command Line Tools. Wireless discovery is optional.
func deviceControl(ctx context.Context, seconds int, result any, args ...string) error {
	ctx, cancel := context.WithTimeout(ctx, time.Duration(seconds)*time.Second)
	defer cancel()
	developer, err := exec.CommandContext(ctx, "/usr/bin/xcode-select", "-p").Output()
	if err != nil {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		return ErrCoreDeviceUnavailable
	}
	dir := strings.TrimSpace(string(developer))
	if !filepath.IsAbs(dir) {
		return ErrCoreDeviceUnavailable
	}
	tool := filepath.Join(dir, "usr/bin/devicectl")
	if _, err := os.Stat(tool); err != nil {
		return ErrCoreDeviceUnavailable
	}

	// Older versions of devicectl only support JSON output to a file.
	out, err := os.CreateTemp("", "f4-devicectl-*.json")
	if err != nil {
		return err
	}
	defer os.Remove(out.Name())
	if err := out.Close(); err != nil {
		return err
	}
	// devicectl rejects timeouts under five seconds. The parent context
	// still bounds discovery more tightly so a slow helper cannot stall USB.
	args = append(args, "--timeout", strconv.Itoa(max(5, seconds)), "--quiet", "--json-output", out.Name())
	cmd := exec.CommandContext(ctx, tool, args...)
	if err := cmd.Run(); err != nil {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		return fmt.Errorf("%w: %w", ErrCoreDeviceUnavailable, err)
	}
	data, err := os.ReadFile(out.Name())
	if err != nil {
		return err
	}
	return json.Unmarshal(data, &struct{ Result any }{Result: result})
}

// Xcode 27 moved the device attributes under properties. Keep the previous
// schema for older Xcode installations and avoid parsing the human table.
type wirelessHardware struct {
	UDID, ProductType, DeviceType, HardwareModel, Platform, Reality string
}

type wirelessConnection struct {
	PairingState, TransportType, State, TunnelState string
}

type wirelessRecord struct {
	Identifier string
	Properties struct {
		Hardware   wirelessHardware
		Connection wirelessConnection
		State      struct {
			Name                string
			DeveloperModeStatus struct{ Enabled *struct{} }
		}
		Software struct {
			OSVersionNumber struct{ StringValue string }
			OSBuildVersions struct{ BuildVersion struct{ Name string } }
		}
	}
	ConnectionProperties wirelessConnection
	HardwareProperties   wirelessHardware
	DeviceProperties     struct {
		Name, OSVersionNumber, OSBuildUpdate, DeveloperModeStatus string
	}
}

func (r wirelessRecord) device() (DeviceInfo, bool) {
	p := r.Properties
	hw, conn := p.Hardware, p.Connection
	if hw.UDID == "" {
		hw = r.HardwareProperties
	}
	if conn.TransportType == "" {
		conn = r.ConnectionProperties
	}
	if strings.TrimSpace(hw.UDID) == "" || strings.TrimSpace(r.Identifier) == "" ||
		hw.Reality != "physical" || hw.Platform != "iOS" ||
		(hw.DeviceType != "iPhone" && hw.DeviceType != "iPad") ||
		conn.PairingState != "paired" || conn.TransportType != "localNetwork" {
		return DeviceInfo{}, false
	}
	// A paired, reachable device may have an idle tunnel. Requesting its
	// mount point brings it up on demand, without touching other devices.
	switch firstNonEmpty(conn.State, conn.TunnelState) {
	case "connected", "available", "disconnected", "connecting":
	default:
		return DeviceInfo{}, false
	}
	props := r.DeviceProperties
	return DeviceInfo{
		coreDeviceID:   r.Identifier,
		UDID:           hw.UDID,
		Name:           firstNonEmpty(p.State.Name, props.Name, hw.DeviceType),
		Model:          firstNonEmpty(hw.HardwareModel, r.HardwareProperties.HardwareModel),
		ProductType:    hw.ProductType,
		OSVersion:      firstNonEmpty(p.Software.OSVersionNumber.StringValue, props.OSVersionNumber),
		BuildVersion:   firstNonEmpty(p.Software.OSBuildVersions.BuildVersion.Name, props.OSBuildUpdate),
		DeveloperMode:  p.State.DeveloperModeStatus.Enabled != nil || props.DeveloperModeStatus == "enabled",
		State:          DeviceStateReady,
		Paired:         true,
		ConnectionType: "Wi-Fi (CoreDevice)",
	}, true
}

func listWirelessDevices(ctx context.Context) []DeviceInfo {
	var list struct{ Devices []json.RawMessage }
	if err := deviceControl(ctx, 3, &list, "list", "devices"); err != nil {
		return nil
	}
	var devices []DeviceInfo
	for _, raw := range list.Devices {
		// An unfamiliar record (for example a different device family)
		// must not discard the rest of a successful scan.
		var row wirelessRecord
		if err := json.Unmarshal(raw, &row); err != nil {
			continue
		}
		if device, ok := row.device(); ok {
			devices = append(devices, device)
		}
	}
	return devices
}

type wirelessAccess struct{}

func (wirelessAccess) Close() error { return nil }

func (wirelessAccess) Open(ctx context.Context, device DeviceInfo, domain coreDomain, _ string) (coreFileService, error) {
	if domain != coreDomainDeviceFS || device.coreDeviceID == "" {
		return nil, ErrCoreDeviceUnavailable
	}
	var mount struct{ DataPath string }
	if err := deviceControl(ctx, 12, &mount, "device", "info", "mountpoint", "--device", device.coreDeviceID); err != nil {
		return nil, fmt.Errorf("ios: could not mount %s over Wi-Fi, check the device is unlocked and paired in Xcode: %w", deviceLabel(device), err)
	}
	if !filepath.IsAbs(mount.DataPath) {
		return nil, ErrCoreDeviceUnavailable
	}
	return openDeviceFS(ctx, mount.DataPath, device.coreDeviceID)
}

func openWirelessDevice(ctx context.Context, parent vfs.VFS, device DeviceInfo) (vfs.VFS, error) {
	access := wirelessAccess{}
	service, err := access.Open(ctx, device, coreDomainDeviceFS, "")
	if err != nil {
		return nil, err
	}
	return newCoreVFS(parent, device, coreDomainDeviceFS, "", iosDeviceTitle(device), service, access), nil
}
