package config

import (
	"strings"
	"testing"

	"github.com/unxed/f4/internal/ini"
)

func TestFileContextMenuUIPersistence(t *testing.T) {
	for _, value := range []string{"", "native", "f4", "unknown"} {
		var cfg F4Config
		parseConfigInto(&cfg, ini.Parse(strings.NewReader("[FileContextMenu]\nUI="+value+"\n")))
		want := "f4"
		if value == "native" {
			want = "native"
		}
		if cfg.FileContextMenuUI != want {
			t.Fatalf("%q became %q", value, cfg.FileContextMenuUI)
		}
		var loaded F4Config
		parseConfigInto(&loaded, ini.Parse(strings.NewReader(string(SerializeSettingsConfig(cfg)))))
		if loaded.FileContextMenuUI != want {
			t.Fatalf("roundtrip: got %q", loaded.FileContextMenuUI)
		}
	}
}
