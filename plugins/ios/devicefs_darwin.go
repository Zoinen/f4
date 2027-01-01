package iosfs

import (
	"context"
	"errors"
	"fmt"
	"io"
	"os"
	"strings"
	"syscall"
	"time"
)

// DeviceFS is mounted by CoreDevice and shared with Xcode. Own only our
// directory handle. Never unmount the device or tear down its network tunnel.
type deviceFS struct {
	root     *os.Root
	deviceID string
}

type deviceFSExport struct {
	name, directory, domain string
}

var deviceFSExports = [...]deviceFSExport{
	{ApplicationsSelector, "AppDataContainers", "appDataContainer"},
	{AppGroupsSelector, "AppGroupContainers", "appGroupDataContainer"},
	{CrashReportsSelector, "DiagnosticReports", "systemCrashLogs"},
}

func openDeviceFS(ctx context.Context, directory, deviceID string) (*deviceFS, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	root, err := os.OpenRoot(directory)
	if err != nil {
		return nil, deviceFSError(err)
	}
	return &deviceFS{root: root, deviceID: deviceID}, nil
}

func (s *deviceFS) Close() error { return s.root.Close() }

func deviceFSError(err error) error {
	switch {
	case errors.Is(err, syscall.ENOTCONN), errors.Is(err, syscall.ENXIO),
		errors.Is(err, syscall.ESTALE), errors.Is(err, syscall.ENODEV), errors.Is(err, syscall.EIO):
		return fmt.Errorf("%w: %w", ErrCoreDeviceConnection, err)
	default:
		return err
	}
}

type deviceFSPath struct {
	deviceFSExport
	identifier, relative string
}

func parseDeviceFSPath(p string) (deviceFSPath, error) {
	clean, err := cleanIOSPath(p)
	if err != nil {
		return deviceFSPath{}, err
	}
	name, rest, _ := strings.Cut(strings.TrimPrefix(clean, "/"), "/")
	for _, export := range deviceFSExports {
		if name == export.name {
			target := deviceFSPath{deviceFSExport: export, relative: rest}
			if name != CrashReportsSelector {
				target.identifier, target.relative, _ = strings.Cut(rest, "/")
			}
			return target, nil
		}
	}
	return deviceFSPath{}, os.ErrNotExist
}

// Restrict lookups to the selected container, even for links in device files.
func (s *deviceFS) open(target deviceFSPath) (*os.File, error) {
	dir := target.directory
	if target.identifier != "" {
		dir += "/" + target.identifier
	}
	container, err := s.root.OpenRoot(dir)
	if err != nil {
		return nil, deviceFSError(err)
	}
	defer container.Close()
	name := target.relative
	if name == "" {
		name = "."
	}
	f, err := container.Open(name)
	return f, deviceFSError(err)
}

func (s *deviceFS) exports(ctx context.Context) ([]coreEntry, error) {
	var entries []coreEntry
	var lastErr error
	for _, export := range deviceFSExports {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		dir, err := s.root.OpenRoot(export.directory)
		if err != nil {
			lastErr = deviceFSError(err)
			continue
		}
		_ = dir.Close()
		entries = append(entries, coreEntry{Name: export.name, IsDir: true, Mode: 0555})
	}
	if len(entries) == 0 {
		return nil, fmt.Errorf("ios: no readable CoreDevice file domains: %w", lastErr)
	}
	return entries, nil
}

func (s *deviceFS) List(ctx context.Context, p string) ([]coreEntry, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if p == "/" {
		return s.exports(ctx)
	}
	target, err := parseDeviceFSPath(p)
	if err != nil {
		return nil, err
	}
	dir, err := s.open(target)
	if err != nil {
		return nil, err
	}
	defer dir.Close()
	children, err := dir.ReadDir(-1)
	// Each Info call may require a round trip over Wi-Fi. FileService can
	// return all metadata in one request. Some versions of DeviceFS also
	// reject readdir on DiagnosticReports but support opening files.
	if s.deviceID != "" && (target.identifier != "" || target.name == CrashReportsSelector) &&
		(len(children) > 8 || errors.Is(err, syscall.EINVAL) || errors.Is(err, syscall.ENOTDIR)) {
		entries, listErr := s.listFiles(ctx, target)
		if listErr == nil || err != nil {
			return entries, listErr
		}
	}
	if err != nil {
		return nil, deviceFSError(err)
	}
	var names map[string]string
	if target.name == ApplicationsSelector && target.identifier == "" && s.deviceID != "" {
		names = s.appNames(ctx)
	}
	entries := make([]coreEntry, 0, len(children))
	for _, child := range children {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		info, err := child.Info()
		if errors.Is(err, os.ErrNotExist) {
			continue
		}
		if err != nil {
			return nil, deviceFSError(err)
		}
		entries = append(entries, coreEntry{
			Name: info.Name(), DisplayName: names[info.Name()], IsDir: info.IsDir(), Size: info.Size(),
			IsLink: info.Mode()&os.ModeSymlink != 0, Mode: uint32(info.Mode().Perm()),
			ModUnix: info.ModTime().Unix(),
		})
	}
	return entries, nil
}

func (s *deviceFS) appNames(ctx context.Context) map[string]string {
	var result struct {
		Apps []struct{ BundleIdentifier, Name string }
	}
	if err := deviceControl(ctx, 5, &result, "device", "info", "apps", "--device", s.deviceID); err != nil {
		return nil // The mounted bundle identifiers remain usable on their own.
	}
	names := make(map[string]string, len(result.Apps))
	for _, app := range result.Apps {
		names[app.BundleIdentifier] = AppDisplayName(AppInfo{BundleID: app.BundleIdentifier, DisplayName: app.Name})
	}
	return names
}

type wirelessFile struct {
	Name     string
	Metadata struct {
		Size        int64
		Permissions uint32
		LastModDate time.Time
	}
	Resources struct{ IsDirectory, IsHidden, IsSymbolicLink bool }
}

func (s *deviceFS) listFiles(ctx context.Context, target deviceFSPath) ([]coreEntry, error) {
	args := []string{"device", "info", "files", "--device", s.deviceID, "--no-recurse", "--domain-type", target.domain}
	if target.identifier != "" {
		args = append(args, "--domain-identifier", target.identifier)
	}
	if target.relative != "" {
		args = append(args, "--subdirectory", target.relative)
	}
	var result struct{ Files []wirelessFile }
	if err := deviceControl(ctx, 12, &result, args...); err != nil {
		return nil, err
	}
	entries := make([]coreEntry, 0, len(result.Files))
	for _, file := range result.Files {
		entry := coreEntry{
			Name: file.Name, Size: file.Metadata.Size, Mode: file.Metadata.Permissions,
			IsDir: file.Resources.IsDirectory, IsLink: file.Resources.IsSymbolicLink, Hidden: file.Resources.IsHidden,
		}
		if !file.Metadata.LastModDate.IsZero() {
			entry.ModUnix = file.Metadata.LastModDate.Unix()
		}
		entries = append(entries, entry)
	}
	return entries, nil
}

func (s *deviceFS) Pull(ctx context.Context, p string, dst io.Writer) error {
	if err := ctx.Err(); err != nil {
		return err
	}
	target, err := parseDeviceFSPath(p)
	if err != nil {
		return err
	}
	file, err := s.open(target)
	if err != nil {
		return err
	}
	defer file.Close()
	info, err := file.Stat()
	if err != nil {
		return deviceFSError(err)
	}
	if !info.Mode().IsRegular() {
		return fmt.Errorf("ios: %q is not a regular file", p)
	}
	_, err = io.Copy(dst, file)
	return deviceFSError(err)
}
