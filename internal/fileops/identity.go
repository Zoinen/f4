package fileops

import (
	"path/filepath"
	"runtime"
	"strings"

	"github.com/unxed/f4/vfs"
)

// NormalizedURIIdentity normalizes only the case-insensitive URI components.
// It deliberately does not filepath.Clean or decode the path: provider IDs and
// escaped literal dot segments are opaque persistent identity.
func NormalizedURIIdentity(raw string) (string, bool) {
	if !vfs.IsURIPath(raw) {
		return "", false
	}
	if runtime.GOOS == "windows" && filepath.VolumeName(raw) != "" {
		return "", false
	}
	separator := strings.Index(raw, "://")
	scheme := strings.ToLower(raw[:separator])
	rest := raw[separator+3:]
	authority := rest
	suffix := ""
	if slash := strings.IndexByte(rest, '/'); slash >= 0 {
		authority = rest[:slash]
		suffix = rest[slash:]
	}
	// Device authorities are discovery names, not case-insensitive DNS hosts.
	if scheme != "ios" && scheme != "android" && scheme != "net" {
		// Logins are case-sensitive even on a case-insensitive DNS host.
		start := strings.LastIndexByte(authority, '@') + 1
		authority = authority[:start] + strings.ToLower(authority[start:])
	}
	identity := scheme + "://" + authority + suffix
	if len(suffix) > 1 {
		identity = strings.TrimSuffix(identity, "/")
	}
	return identity, true
}

// folderHistoryPathIdentity returns the exact identity used by folder history
// deduplication. Keeping it as a reusable key avoids repeatedly normalizing the
// same paths in O(N^2) history merges on every directory transition.
func FolderHistoryPathIdentity(raw string) (string, bool) {
	if raw == "" {
		return "", false
	}
	if identity, ok := NormalizedURIIdentity(raw); ok {
		return "uri:" + identity, true
	}
	colon := strings.IndexByte(raw, ':')
	if colon > 1 && len(raw) > colon+1 &&
		(raw[colon+1] == '/' || raw[colon+1] == '\\') {
		if runtime.GOOS == "windows" {
			raw = strings.ReplaceAll(raw, "/", "\\")
		} else {
			raw = strings.ReplaceAll(raw, "\\", "/")
		}
		return "visual:" + raw, true
	}
	raw = filepath.Clean(raw)
	if runtime.GOOS == "windows" {
		raw = strings.ToLower(raw)
	}
	return "local:" + raw, true
}

func SameFolderHistoryPath(a, b string) bool {
	identityA, validA := FolderHistoryPathIdentity(a)
	identityB, validB := FolderHistoryPathIdentity(b)
	return validA && validB && identityA == identityB
}

func IsPersistentURIPath(path string) bool {
	_, ok := NormalizedURIIdentity(path)
	return ok
}
