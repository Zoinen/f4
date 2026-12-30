//go:build !linux && !windows && !darwin

package sysinfo

// MountEntry describes a mounted filesystem.
type MountEntry struct {
	Device     string
	MountPoint string
	FSType     string
}

func (m MountEntry) unmountDevice() string { return "" }

// UserMounts implements the Linux mount-manager hook on other systems.
func UserMounts() []MountEntry { return nil }
