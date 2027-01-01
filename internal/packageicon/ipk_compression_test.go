//go:build !lite

package packageicon

import (
	"bytes"
	"testing"

	"github.com/klauspost/compress/zstd"
	"github.com/unxed/xz"
)

func TestIPKCompression(t *testing.T) {
	t.Parallel()
	const pixels = "RIFF....WEBPicon"
	payload := tarData(t, "usr/share/pixmaps/tool.webp", pixels)
	var buf bytes.Buffer
	xw, err := xz.NewWriter(&buf)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := xw.Write(payload); err != nil {
		t.Fatal(err)
	}
	if err := xw.Close(); err != nil {
		t.Fatal(err)
	}
	zw, err := zstd.NewWriter(nil, zstd.WithEncoderConcurrency(1))
	if err != nil {
		t.Fatal(err)
	}
	defer zw.Close()
	for _, tc := range []struct {
		name string
		data []byte
	}{
		{"data.tar", payload},
		{"data.tar.xz", buf.Bytes()},
		{"data.tar.zst", zw.EncodeAll(payload, nil)},
	} {
		t.Run(tc.name, func(t *testing.T) {
			b := makeIPK(tc.name, tc.data)
			layers, err := ReadIPK(t.Context(), bytes.NewReader(b), int64(len(b)))
			if err != nil || len(layers) != 1 || layers[0].Format != "webp" || string(layers[0].Data) != pixels {
				t.Fatalf("missing artwork: %v", err)
			}
		})
	}
}
