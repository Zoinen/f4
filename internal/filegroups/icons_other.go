//go:build !windows

package filegroups

func markPlatformIcons(map[string]string) {}

func withPlatformIcons(groups []Group, _ map[string]string) []Group { return groups }
