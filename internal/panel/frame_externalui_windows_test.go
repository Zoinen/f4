//go:build windows

package panel

import "testing"

func TestRunAssociatedFilePassesUnicodePathDirectlyToWindowsShell(t *testing.T) {
	old := OpenAssociatedPath
	t.Cleanup(func() { OpenAssociatedPath = old })

	const path = `C:\Images\photo #100% — 夏.jpg`
	const dir = `C:\Images`
	called := false
	OpenAssociatedPath = func(file, workingDir string) error {
		called = true
		if file != path || workingDir != dir {
			t.Errorf("open(%q, %q), want the original path %q and folder %q", file, workingDir, path, dir)
		}
		return nil
	}

	command, args, _ := AssociatedFileCommand(path)
	if err := runExternalUICommandOS(command, args, dir); err != nil {
		t.Fatal(err)
	}
	if !called {
		t.Fatal("file was not sent to the Windows shell")
	}
}
