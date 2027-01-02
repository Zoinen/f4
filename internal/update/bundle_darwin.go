//go:build darwin

package update

import (
	"archive/zip"
	"bytes"
	"debug/macho"
	"fmt"
	"io"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"

	"golang.org/x/sys/unix"
)

// InAppBundle also identifies the Qt distribution for a command-line launch
// of the bundled core, before a frontend is selected.
func InAppBundle() bool {
	_, err := appBundlePath()
	return err == nil
}

func appBundlePath() (string, error) {
	exe, err := targetExecutable()
	if err != nil {
		return "", err
	}
	app, ok := strings.CutSuffix(exe, "/Contents/MacOS/f4")
	if !ok || !strings.EqualFold(filepath.Ext(app), ".app") {
		return "", fmt.Errorf("the running executable is outside an F4.app bundle")
	}
	return app, nil
}

func installAppBundle(data []byte) (*Installation, error) {
	app, err := appBundlePath()
	if err != nil {
		return nil, err
	}
	if host, err := os.Lstat(filepath.Join(app, "Contents/MacOS/f4-qt-host")); err != nil || !host.Mode().IsRegular() {
		return nil, fmt.Errorf("cannot replace %s without its F4-Qt host", app)
	}
	// A sibling staging directory keeps the old and new bundles on one
	// filesystem. The running app stays intact until the atomic exchange.
	stage, err := os.MkdirTemp(filepath.Dir(app), ".f4-update-*")
	if err != nil {
		return nil, fmt.Errorf("cannot stage an update next to %s: %w", app, err)
	}
	staged := filepath.Join(stage, "F4.app")
	if err := extractAppBundle(data, staged); err != nil {
		_ = os.RemoveAll(stage)
		return nil, err
	}
	if err := verifyAppBundle(staged); err != nil {
		_ = os.RemoveAll(stage)
		return nil, err
	}
	return exchangeAppBundle(app, stage)
}

func exchangeAppBundle(app, stage string) (*Installation, error) {
	staged := filepath.Join(stage, "F4.app")
	swap := func() error { return unix.RenamexNp(app, staged, unix.RENAME_SWAP) }
	if err := swap(); err != nil {
		_ = os.RemoveAll(stage)
		return nil, err
	}
	return &Installation{
		Commit: func() error {
			// A Finder launch can leave the core in Contents/MacOS. If the
			// user defers restarting, keep that directory usable after cleanup.
			if cwd, err := os.Getwd(); err == nil {
				if rel, err := filepath.Rel(staged, cwd); err == nil && filepath.IsLocal(rel) {
					if err := os.Chdir(filepath.Join(app, rel)); err != nil {
						return fmt.Errorf("cannot leave the backup in %s: %w", stage, err)
					}
				}
			}
			return os.RemoveAll(stage)
		},
		Rollback: func() error {
			if err := swap(); err != nil {
				return fmt.Errorf("previous app saved at %s: %w", staged, err)
			}
			return os.RemoveAll(stage)
		},
	}, nil
}

// The release is a ditto ZIP. Ignore AppleDouble metadata but preserve the
// library symlinks, which ordinary launcher extraction turns into text files.
func extractAppBundle(data []byte, dest string) error {
	z, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
	if err != nil {
		return err
	}
	if err := os.Mkdir(dest, 0o755); err != nil {
		return err
	}
	root, err := os.OpenRoot(dest)
	if err != nil {
		return err
	}
	defer func() { _ = root.Close() }()
	for _, file := range z.File {
		if file.Name == "F4.app/" || strings.HasPrefix(file.Name, "__MACOSX/") {
			continue
		}
		name, ok := strings.CutPrefix(strings.TrimSuffix(file.Name, "/"), "F4.app/")
		if !ok || !fs.ValidPath(name) || name == "." {
			return fmt.Errorf("unexpected F4.app archive entry %q", file.Name)
		}
		if err := writeAppEntry(root, name, file); err != nil {
			return fmt.Errorf("extract %s: %w", name, err)
		}
	}
	return nil
}

func writeAppEntry(root *os.Root, name string, file *zip.File) error {
	mode := file.Mode()
	if mode.IsDir() {
		return root.MkdirAll(name, 0o755)
	}
	if err := root.MkdirAll(filepath.Dir(name), 0o755); err != nil {
		return err
	}
	src, err := file.Open()
	if err != nil {
		return err
	}
	defer func() { _ = src.Close() }()
	if mode&os.ModeSymlink != 0 {
		link, err := io.ReadAll(io.LimitReader(src, 4097))
		if err != nil {
			return err
		}
		if len(link) > 4096 || !filepath.IsLocal(string(link)) {
			return fmt.Errorf("invalid bundle symlink %q", link)
		}
		return root.Symlink(string(link), name)
	}
	if !mode.IsRegular() {
		return fmt.Errorf("unexpected bundle file type %v", mode)
	}
	dst, err := root.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_EXCL, mode.Perm())
	if err != nil {
		return err
	}
	_, err = io.Copy(dst, src)
	closeErr := dst.Close()
	if err != nil {
		return err
	}
	return closeErr
}

func verifyAppBundle(app string) error {
	want := macho.CpuArm64
	if runtime.GOARCH == "amd64" {
		want = macho.CpuAmd64
	}
	for _, name := range []string{"MacOS/f4", "MacOS/f4-qt-host", "Info.plist", "Resources/qt.conf", "Resources/AppIcon.icns"} {
		path := filepath.Join(app, "Contents", name)
		info, err := os.Lstat(path)
		if err != nil {
			return err
		}
		if !info.Mode().IsRegular() {
			return fmt.Errorf("expected a regular file at %s", name)
		}
		if strings.HasPrefix(name, "MacOS/") {
			bin, err := macho.Open(path)
			if err != nil {
				return err
			}
			_ = bin.Close()
			if bin.Cpu != want || info.Mode()&0o111 == 0 {
				return fmt.Errorf("%s is not an executable for %s", name, runtime.GOARCH)
			}
		}
	}
	// CI seals the complete bundle, including the Qt libraries and plugins.
	cmd := exec.Command("/usr/bin/codesign", "--verify", "--deep", "--strict", app)
	if out, err := cmd.CombinedOutput(); err != nil {
		return fmt.Errorf("F4.app failed verification: %w\n%s", err, out)
	}
	return nil
}
