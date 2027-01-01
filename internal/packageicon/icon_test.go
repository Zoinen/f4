package packageicon

import (
	"archive/zip"
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"math"
	"testing"
)

var le = binary.LittleEndian

func chunkBytes(kind, header int, payload ...[]byte) []byte {
	b := make([]byte, header)
	le.PutUint16(b, uint16(kind))
	le.PutUint16(b[2:], uint16(header))
	for _, p := range payload {
		b = append(b, p...)
	}
	le.PutUint32(b[4:], uint32(len(b)))
	return b
}

func poolBytes(names ...string) []byte {
	offsets := make([]byte, 4*len(names))
	var data []byte
	for i, name := range names {
		le.PutUint32(offsets[4*i:], uint32(len(data)))
		data = append(data, byte(len(name)), byte(len(name)))
		data = append(data, name...)
		data = append(data, 0)
	}
	b := chunkBytes(1, 28, offsets, data)
	le.PutUint32(b[8:], uint32(len(names)))
	le.PutUint32(b[16:], 0x100)
	le.PutUint32(b[20:], uint32(28+len(offsets)))
	return b
}

func tag(name uint32, attrs ...value) []byte {
	b := chunkBytes(0x102, 16, make([]byte, 20+20*len(attrs)))
	le.PutUint32(b[20:], name)
	le.PutUint16(b[24:], 20)
	le.PutUint16(b[26:], 20)
	le.PutUint16(b[28:], uint16(len(attrs)))
	for i, v := range attrs {
		p := b[36+20*i:]
		le.PutUint32(p[4:], name+1+uint32(i))
		p[15] = v.kind
		le.PutUint32(p[16:], v.data)
	}
	return b
}

func resource(kind byte, density int, v value) []byte {
	b := chunkBytes(0x201, 36, make([]byte, 20))
	b[8] = kind
	le.PutUint32(b[12:], 1)
	le.PutUint32(b[16:], 40)
	le.PutUint16(b[34:], uint16(density))
	le.PutUint16(b[40:], 8)
	b[51] = v.kind
	le.PutUint32(b[52:], v.data)
	return b
}

func makeAPK(t testing.TB, files map[string][]byte, extra int) []byte {
	t.Helper()
	var b bytes.Buffer
	w := zip.NewWriter(&b)
	write := func(name string, data []byte, method uint16) {
		f, err := w.CreateHeader(&zip.FileHeader{Name: name, Method: method})
		if err != nil {
			t.Fatal(err)
		}
		if _, err := f.Write(data); err != nil {
			t.Fatal(err)
		}
	}
	for i := 0; i < extra; i++ {
		write(fmt.Sprintf("res/layout/screen%d.xml", i), nil, zip.Store)
	}
	for name, data := range files {
		method := uint16(zip.Deflate)
		if name == "resources.arsc" || name == "classes.dex" {
			method = zip.Store
		}
		write(name, data, method)
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	return b.Bytes()
}

func packageFiles() map[string][]byte {
	pkg := chunkBytes(0x200, 288, resource(1, 160, value{3, 0}), resource(1, 640, value{3, 1}))
	le.PutUint32(pkg[8:], 0x7f)
	return map[string][]byte{
		"AndroidManifest.xml":                chunkBytes(3, 8, poolBytes("application", "icon"), tag(0, value{1, 0x7f010000})),
		"resources.arsc":                     chunkBytes(2, 12, poolBytes("res/a.png", "res/b.png"), pkg),
		"res/a.png":                          []byte("\x89PNG\r\n\x1a\nsmall"),
		"res/b.png":                          []byte("\x89PNG\r\n\x1a\nlarge"),
		"res/mipmap-xxxhdpi/ic_launcher.png": []byte("\x89PNG\r\n\x1a\ndecoy"),
	}
}

type measuredReader struct {
	io.ReaderAt
	calls, bytes int
}

func (r *measuredReader) ReadAt(p []byte, off int64) (int, error) {
	r.calls++
	r.bytes += len(p)
	return r.ReaderAt.ReadAt(p, off)
}

func TestManifestSelectsHighestDensityWithoutReadingPayload(t *testing.T) {
	files := packageFiles()
	files["classes.dex"] = make([]byte, 8<<20)
	b := makeAPK(t, files, 0)
	r := &measuredReader{ReaderAt: bytes.NewReader(b)}
	layers, err := ReadAPK(t.Context(), r, int64(len(b)))
	if err != nil || len(layers) != 1 || !bytes.Equal(layers[0].Data, files["res/b.png"]) {
		t.Fatalf("got %v, %v", layers, err)
	}
	t.Logf("read %d bytes in %d calls for %d-byte APK", r.bytes, r.calls, len(b))
	if r.bytes > 512<<10 || r.calls > 12 {
		t.Fatal("icon lookup read unrelated payload")
	}
}

func TestResourceIndexEncodings(t *testing.T) {
	for _, flags := range []byte{0, 1, 2} {
		t.Run(fmt.Sprint(flags), func(t *testing.T) {
			b := resource(1, 480, value{3, 17})
			b[9] = flags
			// Compact entry, with a nonzero key and data in the header.
			le.PutUint16(b[40:], 73)
			le.PutUint16(b[42:], 0x0308)
			le.PutUint32(b[44:], 17)
			index := 0
			if flags == 1 {
				index = 54
				le.PutUint16(b[36:], uint16(index))
			}
			got, density := memory(b).chunk(0).entry(index)
			if got != (value{3, 17}) || density != 480 {
				t.Fatalf("got %+v at %d dpi", got, density)
			}
			for end := 0; end < len(b); end++ {
				if got, _ := memory(b[:end]).chunk(0).entry(index); got.kind != 0 {
					t.Fatal("truncated resource accepted")
				}
			}
		})
	}
}

func TestAdaptiveVectorAndColor(t *testing.T) {
	files := packageFiles()
	pkg := chunkBytes(0x200, 288, resource(1, 65534, value{3, 0}), resource(2, 0, value{3, 1}), resource(3, 0, value{0x1c, 0xffaabbcc}))
	le.PutUint32(pkg[8:], 0x7f)
	files["resources.arsc"] = chunkBytes(2, 12, poolBytes("res/a.xml", "res/b.xml"), pkg)
	files["res/a.xml"] = chunkBytes(3, 8, poolBytes("foreground", "drawable", "background", "drawable"), tag(0, value{1, 0x7f020000}), tag(2, value{1, 0x7f030000}))
	side := value{4, math.Float32bits(108)}
	files["res/b.xml"] = chunkBytes(3, 8, poolBytes("vector", "viewportWidth", "viewportHeight", "path", "pathData", "fillColor", "M1,1L42,42Z"), tag(0, side, side), tag(3, value{3, 6}, value{0x1c, 0xff123456}))
	b := makeAPK(t, files, 0)
	layers, err := ReadAPK(t.Context(), bytes.NewReader(b), int64(len(b)))
	if err != nil || len(layers) != 2 || string(layers[0].Data) != "#ffaabbcc" || layers[1].Format != "svg" || !bytes.Contains(layers[1].Data, []byte("#123456")) {
		t.Fatalf("got %v, %v", layers, err)
	}
}

func TestFallbackLimitsAndCancellation(t *testing.T) {
	files := map[string][]byte{
		"res/mipmap-mdpi/ic_launcher.png":    []byte("\x89PNG\r\n\x1a\nsmall"),
		"res/mipmap-xxhdpi/ic_launcher.webp": []byte("RIFF1234WEBP"),
	}
	b := makeAPK(t, files, 0)
	layers, err := ReadAPK(t.Context(), bytes.NewReader(b), int64(len(b)))
	if err != nil || len(layers) != 1 || layers[0].Format != "webp" {
		t.Fatalf("got %v, %v", layers, err)
	}
	ctx, cancel := context.WithCancel(t.Context())
	cancel()
	r := &measuredReader{ReaderAt: bytes.NewReader(b)}
	if _, err := ReadAPK(ctx, r, int64(len(b))); !errors.Is(err, context.Canceled) || r.calls != 0 {
		t.Fatal("canceled archive accessed")
	}
	b = makeAPK(t, map[string][]byte{"res/mipmap/ic_launcher.png": append([]byte("\x89PNG\r\n\x1a\n"), make([]byte, maxArtwork)...)}, 0)
	if layers, _ := ReadAPK(t.Context(), bytes.NewReader(b), int64(len(b))); len(layers) != 0 {
		t.Fatal("oversized member accepted")
	}
}

func BenchmarkLauncher(b *testing.B) {
	for _, n := range []int{0, 5000} {
		b.Run(fmt.Sprintf("%d-extra-entries", n), func(b *testing.B) {
			data := makeAPK(b, packageFiles(), n)
			r := &measuredReader{ReaderAt: bytes.NewReader(data)}
			b.ReportAllocs()
			for b.Loop() {
				layers, err := ReadAPK(b.Context(), r, int64(len(data)))
				if err != nil || len(layers) != 1 {
					b.Fatal("launcher missing", err)
				}
			}
			b.ReportMetric(float64(r.bytes)/float64(b.N), "read-B/op")
			b.ReportMetric(float64(r.calls)/float64(b.N), "reads/op")
		})
	}
}
