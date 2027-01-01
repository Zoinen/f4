package packageicon

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"context"
	"errors"
	"fmt"
	"testing"

	"github.com/klauspost/compress/zstd"
	"github.com/unxed/xz"
)

func tarData(t testing.TB, entries ...string) []byte {
	t.Helper()
	var buf bytes.Buffer
	w := tar.NewWriter(&buf)
	for i := 0; i < len(entries); i += 2 {
		if err := w.WriteHeader(&tar.Header{Name: entries[i], Size: int64(len(entries[i+1])), Mode: 0644}); err != nil {
			t.Fatal(err)
		}
		if _, err := w.Write([]byte(entries[i+1])); err != nil {
			t.Fatal(err)
		}
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	return buf.Bytes()
}

func gzipData(t testing.TB, data []byte) []byte {
	t.Helper()
	var buf bytes.Buffer
	w := gzip.NewWriter(&buf)
	if _, err := w.Write(data); err != nil {
		t.Fatal(err)
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	return buf.Bytes()
}

func makeIPK(name string, payload []byte) []byte {
	var buf bytes.Buffer
	buf.WriteString("!<arch>\n")
	member := func(name string, data []byte) {
		fmt.Fprintf(&buf, "%-16s%-12d%-6d%-6d%-8s%-10d\x60\n", name+"/", 0, 0, 0, "100644", len(data))
		buf.Write(data)
		if len(data)%2 != 0 {
			buf.WriteByte('\n')
		}
	}
	member("debian-binary", []byte("2.0\n"))
	member("control.tar.gz", []byte("odd"))
	member(name, payload)
	return buf.Bytes()
}

func TestReadIPK(t *testing.T) {
	t.Parallel()
	const root = "./usr/palm/applications/com.example.tv/"
	const info = root + "appinfo.json"
	const metadata = `{"icon":"icon.png","largeIcon":"./images/banner.png"}`
	const small = "\x89PNG\r\n\x1a\nsmall"
	const large = "\x89PNG\r\n\x1a\nlarge"
	for _, tc := range []struct {
		name  string
		files []string
		want  string
	}{
		{"webOS", []string{info, metadata, root + "icon.png", small, root + "images/banner.png", large}, large},
		{"metadata last", []string{root + "images/banner.png", large, root + "icon.png", small, info, metadata}, large},
		{"missing large", []string{info, metadata, root + "icon.png", small}, small},
		{"bad large", []string{info, metadata, root + "icon.png", small, root + "images/banner.png", "fake"}, small},
		{"Linux desktop", []string{"usr/share/icons/hicolor/16x16/apps/tv.png", small,
			"usr/share/icons/hicolor/128x128/apps/tv.png", large, "usr/share/icons/hicolor/256x256/actions/play.png", small}, large},
		{"Enigma2", []string{"usr/lib/enigma2/python/Plugins/Extensions/TV/plugin.png", small}, small},
		{"path traversal", []string{info, `{"icon":"../private.png"}`, "usr/palm/applications/private.png", large, "../icon.png", small}, ""},
		{"random artwork", []string{root + "screenshot.png", large}, ""},
		{"oversize", []string{root + "icon.png", small + string(make([]byte, maxArtwork))}, ""},
	} {
		t.Run(tc.name, func(t *testing.T) {
			data := gzipData(t, tarData(t, tc.files...))
			check := func(b []byte) {
				t.Helper()
				layers, err := ReadIPK(t.Context(), bytes.NewReader(b), int64(len(b)))
				if err != nil {
					t.Fatal(err)
				}
				if tc.want == "" {
					if len(layers) != 0 {
						t.Fatal("unexpected launcher artwork")
					}
				} else if len(layers) != 1 || layers[0].Format != "png" || string(layers[0].Data) != tc.want {
					t.Fatalf("wrong launcher for %s", tc.name)
				}
			}
			check(makeIPK("data.tar.gz", data))
			check(gzipData(t, tarData(t, "./data.tar.gz", string(data))))
		})
	}
}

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

func TestIPKStopsAtLauncher(t *testing.T) {
	t.Parallel()
	b := makeIPK("data.tar", tarData(t, "appinfo.json", `{"icon":"brand.png"}`, "brand.png", "\x89PNG\r\n\x1a\n",
		"unused.bin", string(make([]byte, 1<<20))))
	r := &measuredReader{ReaderAt: bytes.NewReader(b)}
	ctx, cancel := context.WithCancel(t.Context())
	cancel()
	if _, err := ReadIPK(ctx, r, int64(len(b))); !errors.Is(err, context.Canceled) || r.calls != 0 {
		t.Fatal("canceled request touched the archive")
	}
	layers, err := ReadIPK(t.Context(), r, int64(len(b)))
	if err != nil || len(layers) != 1 || r.bytes > 80<<10 {
		t.Fatalf("launcher reads: %d bytes in %d calls, error %v", r.bytes, r.calls, err)
	}
	for _, n := range []int{0, 7, 8, 63, 85, 180, len(b) - 1} {
		if layers, _ := ReadIPK(t.Context(), bytes.NewReader(b[:n]), int64(n)); len(layers) != 0 {
			t.Fatalf("accepted truncated ar member at %d", n)
		}
	}
}

func BenchmarkIPKLauncher(b *testing.B) {
	data := makeIPK("data.tar.gz", gzipData(b, tarData(b, "appinfo.json", `{"icon":"launcher.png"}`,
		"launcher.png", "\x89PNG\r\n\x1a\n"+string(make([]byte, 8192)))))
	r := bytes.NewReader(data)
	b.ReportAllocs()
	for b.Loop() {
		if layers, err := ReadIPK(b.Context(), r, int64(len(data))); err != nil || len(layers) != 1 {
			b.Fatal(err)
		}
	}
}
