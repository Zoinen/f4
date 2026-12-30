package netfox

import (
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/vfs"
)

func TestMain(m *testing.M) {
	os.Exit(testutil.Main(m, func() {
		dir := testutil.ConfigDir()
		if dir == "" {
			panic("NetFox tests require an isolated configuration directory")
		}
		// On macOS os.UserConfigDir ignores XDG_CONFIG_HOME.
		vfs.CustomConfigDir = filepath.Join(dir, "f4")
	}, nil))
}
