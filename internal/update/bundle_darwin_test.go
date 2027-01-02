//go:build darwin

package update

import (
	"archive/zip"
	"bytes"
	"os"
	"path/filepath"
	"testing"
)

func testAppArchive(t *testing.T, name, target string) []byte {
	t.Helper()
	var buf bytes.Buffer
	writer := zip.NewWriter(&buf)
	entry := func(name, text string, mode os.FileMode) {
		h := &zip.FileHeader{Name: name}
		h.SetMode(mode)
		dst, err := writer.CreateHeader(h)
		if err != nil {
			t.Fatal(err)
		}
		if _, err := dst.Write([]byte(text)); err != nil {
			t.Fatal(err)
		}
	}
	entry("__MACOSX/F4.app/._Contents", "metadata", 0o644)
	entry("F4.app/Contents/MacOS/f4", "new", 0o755)
	entry("F4.app/Contents/MacOS/f4-qt-host", "new host", 0o755)
	entry("F4.app/Contents/Resources/lib/libQt.6.dylib", "qt", 0o644)
	entry(name, target, os.ModeSymlink|0o777)
	if err := writer.Close(); err != nil {
		t.Fatal(err)
	}
	return buf.Bytes()
}

func testInstalledApp(t *testing.T) string {
	t.Helper()
	parent, err := filepath.EvalSymlinks(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	app := filepath.Join(parent, "Renamed F4.app")
	core := filepath.Join(app, "Contents/MacOS/f4")
	if err := os.MkdirAll(filepath.Dir(core), 0o755); err != nil {
		t.Fatal(err)
	}
	for path, content := range map[string]string{core: "original", core + "-qt-host": "original host"} {
		if err := os.WriteFile(path, []byte(content), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	previous := Executable
	Executable = func() (string, error) { return core, nil }
	t.Cleanup(func() { Executable = previous })
	if !InAppBundle() {
		t.Fatal("packaged CLI failed to recognize the app bundle")
	}
	return app
}

func TestQtAppBundleExchange(t *testing.T) {
	archive := testAppArchive(t, "F4.app/Contents/Resources/lib/libQt.dylib", "libQt.6.dylib")
	for _, action := range []string{"commit", "rollback"} {
		t.Run(action, func(t *testing.T) {
			app := testInstalledApp(t)
			t.Chdir(filepath.Join(app, "Contents/MacOS"))
			stage := filepath.Join(filepath.Dir(app), "stage")
			if err := os.Mkdir(stage, 0o700); err != nil {
				t.Fatal(err)
			}
			if err := extractAppBundle(archive, filepath.Join(stage, "F4.app")); err != nil {
				t.Fatal(err)
			}
			installed, err := exchangeAppBundle(app, stage)
			if err != nil {
				t.Fatal(err)
			}
			if link, err := os.Readlink(filepath.Join(app, "Contents/Resources/lib/libQt.dylib")); err != nil || link != "libQt.6.dylib" {
				t.Fatalf("library link %q, %v", link, err)
			}
			if info, err := os.Stat(filepath.Join(app, "Contents/MacOS/f4")); err != nil || info.Mode()&0o111 == 0 {
				t.Fatal("lost the executable bit")
			}
			want := "new"
			if action == "rollback" {
				want = "original"
				err = installed.Rollback()
			} else {
				err = installed.Commit()
			}
			if err != nil {
				t.Fatal(err)
			}
			for path, text := range map[string]string{"f4": want, "f4-qt-host": want + " host"} {
				if got, err := os.ReadFile(path); err != nil || string(got) != text {
					t.Errorf("working directory after %s: %s = %q, %v", action, path, got, err)
				}
			}
			if _, err := os.Stat(stage); !os.IsNotExist(err) {
				t.Fatal("staging directory still exists")
			}
		})
	}
}

func TestQtAppBundleRejectsInvalidUpdates(t *testing.T) {
	app := testInstalledApp(t)
	for _, tc := range []struct{ name, link, target string }{
		{"wrong root", "Other.app/link", "file"},
		{"traversal", "F4.app/../link", "file"},
		{"external link", "F4.app/link", "../outside"},
		{"absolute link", "F4.app/link", "/tmp/file"},
		{"invalid executable", "F4.app/link", "file"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			archive := testAppArchive(t, tc.link, tc.target)
			if tc.name != "invalid executable" {
				if err := extractAppBundle(archive, filepath.Join(t.TempDir(), "F4.app")); err == nil {
					t.Fatal("accepted unsafe archive entry")
				}
			}
			if _, err := (Candidate{ArchiveKind: "appzip"}).Install(archive, nil); err == nil {
				t.Fatal("accepted invalid bundle")
			}
			if data, err := os.ReadFile(filepath.Join(app, "Contents/MacOS/f4")); err != nil || string(data) != "original" {
				t.Fatalf("running app changed: %q, %v", data, err)
			}
			if entries, err := os.ReadDir(filepath.Dir(app)); err != nil || len(entries) != 1 {
				t.Fatalf("staging files left behind: %v, %v", entries, err)
			}
		})
	}
}
