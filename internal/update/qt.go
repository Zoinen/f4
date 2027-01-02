package update

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"strings"
	"time"
)

// QtRepository publishes the six desktop packages assembled by ci/package-qt-release.py.
const QtRepository = "Zoinen/f4"

const QtReleasesURL = "https://github.com/" + QtRepository + "/releases"

var qtAPIURL = "https://api.github.com/repos/" + QtRepository + "/releases"

// Qt releases are dated and have no nightly channel. Never use the upstream
// suffix fallback here: notably, the macOS tarball only replaces the Go core.
func qtCandidate(release Release, b Build, lastVersion string) (Candidate, error) {
	const layout = "v2006.01.02"
	date, err := time.Parse(layout, release.TagName)
	if err != nil || release.Draft || release.Prerelease {
		return Candidate{}, fmt.Errorf("invalid F4-Qt release %q", release.TagName)
	}
	extension, kind := "", ""
	switch CurrentOS {
	case "darwin":
		extension, kind = ".app.zip", "appzip"
	case "windows":
		extension, kind = ".zip", "zip"
	case "linux":
		extension, kind = ".tar.gz", "targz"
	}
	supportedArch := CurrentArch == "amd64" || CurrentArch == "arm64"
	if extension == "" || !supportedArch {
		return Candidate{}, fmt.Errorf("no F4-Qt package for %s/%s", CurrentOS, CurrentArch)
	}
	name := "f4-" + CurrentOS + "-" + CurrentArch + extension
	url := QtReleasesURL + "/download/" + release.TagName + "/" + name
	for _, asset := range release.Assets {
		if asset.Name != name || asset.BrowserDownloadURL != url {
			continue
		}
		needsUpdate := stableReleaseNeedsUpdate(release, b, lastVersion)
		if running, err := time.Parse(layout, b.Version); err == nil {
			needsUpdate = needsUpdate && date.After(running)
		}
		return Candidate{
			DownloadURL: url, ArchiveKind: kind, DisplayVersion: release.TagName,
			UpdateKey: release.TagName, NeedsUpdate: needsUpdate,
			ReleaseURL: QtReleasesURL + "/tag/" + release.TagName,
			digest:     asset.Digest,
		}, nil
	}
	return Candidate{}, fmt.Errorf("F4-Qt %s does not include %s", release.TagName, name)
}

// Download verifies GitHub's asset digest before the installer touches the
// running application. Older release feeds may omit the digest.
func (c Candidate) Download(ctx context.Context, progress func(int)) ([]byte, error) {
	data, err := Download(ctx, c.DownloadURL, progress)
	if err != nil || c.digest == "" {
		return data, err
	}
	sum := sha256.Sum256(data)
	if !strings.EqualFold(c.digest, "sha256:"+hex.EncodeToString(sum[:])) {
		return nil, fmt.Errorf("downloaded file does not match the SHA-256 checksum on GitHub")
	}
	return data, nil
}
