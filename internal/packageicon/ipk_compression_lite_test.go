//go:build lite

package packageicon

import (
	"archive/tar"
	"bytes"
	"testing"
)

func TestIPKCompression(t *testing.T) {
	t.Parallel()
	for _, tc := range []struct {
		name, prefix string
		wantLayers   int
	}{
		{"data.tar", "info", 1},
		{"data.tar.xz", "\xfd7zX", 0},
		{"data.tar.zst", "\x28\xb5\x2f\xfd", 0},
	} {
		t.Run(tc.name, func(t *testing.T) {
			// Even if the bytes also form a valid tar, an unsupported compression
			// signature must stop the scan before it reaches the artwork.
			// GNU tar keeps the non-UTF-8 prefix in the first header.
			payload := tarDataFormat(t, tar.FormatGNU, tc.prefix, "", "usr/share/pixmaps/tool.webp", "RIFF....WEBPicon")
			if !bytes.HasPrefix(payload, []byte(tc.prefix)) {
				t.Fatal("fixture is missing its compression signature")
			}
			b := makeIPK(tc.name, payload)
			layers, err := ReadIPK(t.Context(), bytes.NewReader(b), int64(len(b)))
			t.Logf("[FIX] lite %s: %d icon layers, error=%v", tc.name, len(layers), err)
			if err != nil || len(layers) != tc.wantLayers {
				t.Fatalf("got %d layers and error %v, want %d layers", len(layers), err, tc.wantLayers)
			}
		})
	}
}
