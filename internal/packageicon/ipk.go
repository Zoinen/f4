package packageicon

import (
	"archive/tar"
	"bufio"
	"compress/bzip2"
	"compress/gzip"
	"context"
	"encoding/json"
	"errors"
	"io"
	"path"
	"strconv"
	"strings"

	"github.com/klauspost/compress/zstd"
	"github.com/mikelolasagasti/xz"
)

const (
	maxIPKExpanded = 32 << 20
	maxIPKEntries  = 8192
	maxIPKPending  = 2 << 20
)

// ReadIPK looks for launcher artwork in the data member of a webOS or opkg
// package. Metadata and images stay in memory. No package scripts are run.
func ReadIPK(ctx context.Context, r io.ReaderAt, size int64) ([]Layer, error) {
	if size < 8 || ctx.Err() != nil {
		return nil, ctx.Err()
	}
	src := &source{ctx: ctx, r: r, size: size, left: maxRead, indexing: true}
	icon := ipkPayload(src)
	if err := errors.Join(ctx.Err(), src.readErr); err != nil {
		return nil, err
	}
	if icon.Format == "" {
		return nil, nil
	}
	return []Layer{icon}, nil
}

// Most IPKs use ar. Some opkg builders use a compressed tar wrapper instead.
// Skip the control member entirely when the outer container permits seeking.
func ipkPayload(src *source) Layer {
	var magic [8]byte
	if _, err := src.ReadAt(magic[:], 0); err != nil {
		return Layer{}
	}
	if string(magic[:]) == "!<arch>\n" {
		var h [60]byte
		off := int64(8)
		for range 64 {
			if _, err := src.ReadAt(h[:], off); err != nil || string(h[58:]) != "`\n" {
				return Layer{}
			}
			off += int64(len(h))
			n, err := strconv.ParseInt(strings.TrimSpace(string(h[48:58])), 10, 64)
			if err != nil || n < 0 || n > src.size-off {
				return Layer{}
			}
			name := strings.TrimSuffix(strings.TrimSpace(string(h[:16])), "/")
			if isDataMember(name) {
				return ipkArtwork(src.ctx, io.NewSectionReader(src, off, n))
			}
			off += n + n%2
		}
		return Layer{}
	}
	r, closeStream := ipkStream(src.ctx, io.NewSectionReader(src, 0, src.size), maxRead)
	defer closeStream()
	for range 64 {
		h, err := r.Next()
		if err != nil {
			break
		}
		if h.Typeflag == tar.TypeReg && isDataMember(strings.TrimPrefix(h.Name, "./")) {
			return ipkArtwork(src.ctx, r)
		}
	}
	return Layer{}
}

func isDataMember(name string) bool {
	switch name {
	case "data.tar", "data.tar.gz", "data.tar.xz", "data.tar.zst", "data.tar.bz2":
		return true
	}
	return false
}

// Check cancellation even while discarding a long tar member from data
// already buffered by a decompressor. Limit expanded bytes at both levels.
type ipkReader struct {
	ctx context.Context
	r   io.Reader
}

func (r ipkReader) Read(p []byte) (int, error) {
	if err := r.ctx.Err(); err != nil {
		return 0, err
	}
	return r.r.Read(p)
}

func ipkStream(ctx context.Context, input io.Reader, limit int64) (*tar.Reader, func()) {
	b := bufio.NewReaderSize(input, 32<<10)
	sig, _ := b.Peek(4)
	var r io.Reader
	closeStream := func() {}
	const dictionary = 8 << 20
	switch {
	case len(sig) >= 2 && string(sig[:2]) == "\x1f\x8b":
		gz, err := gzip.NewReader(b)
		if err == nil {
			gz.Multistream(false)
			r = gz
			closeStream = func() { _ = gz.Close() }
		}
	case string(sig) == "\xfd7zX":
		if xr, err := xz.NewReader(b, dictionary); err == nil {
			r = xr
		}
	case string(sig) == "\x28\xb5\x2f\xfd":
		zr, err := zstd.NewReader(b, zstd.WithDecoderConcurrency(1), zstd.WithDecoderMaxMemory(dictionary))
		if err == nil {
			r, closeStream = zr, zr.Close
		}
	case len(sig) >= 3 && string(sig[:3]) == "BZh":
		r = bzip2.NewReader(b)
	default:
		r = b
	}
	if r == nil {
		// A damaged compressed member must not be reinterpreted as raw tar.
		r = strings.NewReader("")
	}
	return tar.NewReader(ipkReader{ctx, io.LimitReader(r, limit)}), closeStream
}

func packagePath(name string) string {
	name = strings.TrimPrefix(name, "./")
	if name == "" || name == "." || strings.HasPrefix(name, "/") ||
		strings.ContainsAny(name, "\\:\x00") || path.Clean(name) != name || name == ".." ||
		strings.HasPrefix(name, "../") {
		return ""
	}
	return name
}

func ipkArtwork(ctx context.Context, input io.Reader) Layer {
	r, closeStream := ipkStream(ctx, input, maxIPKExpanded)
	defer closeStream()
	var preferred, small string
	var best Layer
	var score int
	// A tar member can precede appinfo.json. Keep a bounded set of rasters
	// until the launcher's relative paths are known, avoiding a second pass.
	pending := make(map[string]Layer)
	left := int64(maxIPKPending)
	for range maxIPKEntries {
		h, err := r.Next()
		if err != nil {
			break
		}
		if h.Typeflag != tar.TypeReg || h.Size <= 0 || h.Size > maxArtwork {
			continue
		}
		name := packagePath(h.Name)
		if name == "" {
			continue
		}
		if path.Base(name) == "appinfo.json" && h.Size <= 64<<10 && preferred == "" {
			var meta struct {
				LargeIcon string `json:"largeIcon"`
				Icon      string `json:"icon"`
			}
			if json.NewDecoder(r).Decode(&meta) != nil {
				continue
			}
			resolve := func(ref string) string {
				if rel := packagePath(ref); rel != "" {
					return path.Join(path.Dir(name), rel)
				}
				return ""
			}
			preferred, small = resolve(meta.LargeIcon), resolve(meta.Icon)
			if preferred == "" {
				preferred = small
			}
			if icon, ok := pending[preferred]; ok {
				return icon
			}
			if icon, ok := pending[small]; ok {
				best, score = icon, 10000
			}
			if preferred != "" {
				pending = nil
			}
			continue
		}
		switch strings.ToLower(path.Ext(name)) {
		case ".png", ".jpg", ".jpeg", ".webp":
		default:
			continue
		}
		rank := ipkIconRank(name)
		if name == small {
			rank = 10000
		}
		keep := preferred == "" && h.Size <= left
		if !keep && name != preferred && rank <= score {
			continue
		}
		data := make([]byte, h.Size)
		if _, err := io.ReadFull(r, data); err != nil {
			break
		}
		icon := rasterBytes(data)
		if icon.Format == "" {
			continue
		}
		if name == preferred {
			return icon
		}
		if keep {
			pending[name] = icon
			left -= h.Size
		}
		if rank > score {
			best, score = icon, rank
		}
	}
	return best
}

// Avoid showing unrelated photos or toolbar graphics as the application.
func ipkIconRank(name string) int {
	if strings.HasPrefix(name, "usr/share/icons/") && path.Base(path.Dir(name)) == "apps" {
		size := path.Base(path.Dir(path.Dir(name)))
		side, _, _ := strings.Cut(size, "x")
		edge, _ := strconv.Atoi(side)
		return 100 + min(1024, max(0, edge))
	}
	if strings.HasPrefix(name, "usr/share/pixmaps/") {
		return 80
	}
	switch strings.ToLower(path.Base(name)) {
	case "largeicon.png", "large-icon.png":
		return 60
	case "icon.png", "appicon.png", "plugin.png":
		return 40
	}
	return 0
}
