// Package packageicon reads application icons from APK and IPK archives.
// It never opens paths from the archive or invokes Android platform tools.
package packageicon

import (
	"archive/zip"
	"bytes"
	"context"
	"errors"
	"io"
	"path"
	"strings"
)

const (
	maxArtwork   = 768 << 10
	maxXML       = 1 << 20
	maxRead      = 12 << 20
	maxDirectory = 4 << 20
)

// Layer is an encoded raster or a restricted vector generated from a drawable.
// A pair of layers is an adaptive icon, background first.
type Layer struct {
	Format string `msgpack:"format"`
	Data   []byte `msgpack:"data"`
}

// source batches archive lookups. The budget counts actual reads,
// including read-ahead, independently of package size.
type source struct {
	ctx      context.Context
	r        io.ReaderAt
	size     int64
	left     int
	indexing bool
	readErr  error
	next     int
	windows  [4]struct {
		start int64
		data  []byte
	}
}

func (s *source) ReadAt(p []byte, off int64) (int, error) {
	if err := s.ctx.Err(); err != nil {
		return 0, err
	}
	if off < 0 || off >= s.size {
		return 0, io.EOF
	}
	for i := range s.windows {
		w := &s.windows[i]
		if at := off - w.start; at >= 0 && at <= int64(len(w.data))-int64(len(p)) {
			return copy(p, w.data[at:]), nil
		}
	}
	// Large sequential directory scans benefit from wider read-ahead. Keep
	// random resource header lookups small, especially on range-only VFSes.
	ahead := 8 << 10
	if s.indexing && len(p) >= 4096 {
		ahead = 64 << 10
	}
	n := min(int64(max(len(p), ahead)), s.size-off)
	if n > int64(s.left) {
		return 0, errors.New("package icon read limit exceeded")
	}
	s.left -= int(n)
	w := &s.windows[s.next]
	s.next = (s.next + 1) % len(s.windows)
	if int64(cap(w.data)) < n {
		w.data = make([]byte, n)
	}
	w.start = off
	got, err := s.r.ReadAt(w.data[:n], off)
	if err != nil && !errors.Is(err, io.EOF) {
		s.readErr = err
	}
	w.data = w.data[:got]
	if copied := copy(p, w.data); copied == len(p) {
		return copied, nil
	} else if err != nil {
		return copied, err
	} else {
		return copied, io.ErrUnexpectedEOF
	}
}

func readFile(f *zip.File, limit uint64) []byte {
	if f == nil || f.UncompressedSize64 == 0 || f.UncompressedSize64 > limit ||
		f.CompressedSize64 > limit+4096 || f.Flags&1 != 0 {
		return nil
	}
	r, err := f.Open()
	if err != nil {
		return nil
	}
	defer r.Close()
	data := make([]byte, f.UncompressedSize64+1)
	// Require EOF so the ZIP reader checks the declared length and CRC.
	n, err := io.ReadFull(r, data)
	if err != io.ErrUnexpectedEOF || n != len(data)-1 {
		return nil
	}
	return data[:n]
}

// ReadAPK returns no layers for missing or unsupported artwork. The caller
// supplies a versioned, seekable source on a background worker.
func ReadAPK(ctx context.Context, r io.ReaderAt, size int64) ([]Layer, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if size < 22 {
		return nil, nil
	}
	src := &source{ctx: ctx, r: r, size: size, left: maxDirectory, indexing: true}
	z, err := zip.NewReader(src, size)
	if err != nil || len(z.File) > 65535 {
		return nil, errors.Join(ctx.Err(), src.readErr)
	}
	src.indexing = false
	src.left += maxRead - maxDirectory
	var manifest, table, fallback *zip.File
	best := 0
	for _, f := range z.File {
		switch f.Name {
		case "AndroidManifest.xml":
			manifest = f
		case "resources.arsc":
			table = f
		default:
			if score := launcherScore(f.Name); score > best {
				best, fallback = score, f
			}
		}
	}
	if table != nil && manifest != nil {
		id := applicationIcon(readFile(manifest, maxXML))
		if id != 0 {
			res := resources{files: z.File}
			if res.index(src, table, id>>24) {
				if layers := res.drawable(id, 0); len(layers) != 0 {
					return layers, ctx.Err()
				}
			}
		}
	}
	if layer := rasterBytes(readFile(fallback, maxArtwork)); layer.Format != "" {
		return []Layer{layer}, ctx.Err()
	}
	return nil, errors.Join(ctx.Err(), src.readErr)
}

func rasterBytes(data []byte) Layer {
	switch {
	case bytes.HasPrefix(data, []byte("\x89PNG\r\n\x1a\n")):
		return Layer{"png", data}
	case len(data) >= 12 && string(data[:4]) == "RIFF" && string(data[8:12]) == "WEBP":
		return Layer{"webp", data}
	case bytes.HasPrefix(data, []byte("\xff\xd8\xff")):
		return Layer{"jpeg", data}
	}
	return Layer{}
}

// Only conventional launcher names qualify for the fallback. An arbitrary
// drawable could be an unrelated photo, notification glyph or toolbar button.
func launcherScore(name string) int {
	if !strings.HasPrefix(name, "res/mipmap") && !strings.HasPrefix(name, "res/drawable") {
		return 0
	}
	base := path.Base(name)
	ext := path.Ext(base)
	switch ext {
	case ".png", ".webp", ".jpg", ".jpeg":
	default:
		return 0
	}
	var score int
	switch strings.TrimSuffix(base, ext) {
	case "ic_launcher", "ic_launcher_round":
		score = 30
	case "app_icon", "appicon", "launcher_icon":
		score = 20
	case "icon", "ic_icon":
		score = 10
	default:
		return 0
	}
	for i, density := range []string{"-ldpi", "-mdpi", "-hdpi", "-xhdpi", "-xxhdpi", "-xxxhdpi"} {
		if strings.Contains(name, density) {
			return score + i + 1
		}
	}
	return score
}
