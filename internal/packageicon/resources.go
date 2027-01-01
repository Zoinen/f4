package packageicon

import (
	"archive/zip"
	"bytes"
	"encoding/binary"
	"io"
	"strings"
	"unicode/utf16"
)

// Android ResChunk_header, ResStringPool_header and ResTable_type layouts:
// https://android.googlesource.com/platform/frameworks/base/+/refs/heads/main/libs/androidfw/include/androidfw/ResourceTypes.h
// Read only the matching resource IDs. Stored tables can be tens of MiB and
// contain thousands of translations that have no bearing on the launcher.
type region struct {
	r    io.ReaderAt
	base int64
	size int
}

func memory(b []byte) region { return region{bytes.NewReader(b), 0, len(b)} }

func (r region) read(off, n int) []byte {
	if off < 0 || n < 0 || off > r.size-n {
		return nil
	}
	p := make([]byte, n)
	if _, err := r.r.ReadAt(p, r.base+int64(off)); err != nil {
		return nil
	}
	return p
}

func u16(b []byte) int    { return int(binary.LittleEndian.Uint16(b)) }
func u32(b []byte) uint32 { return binary.LittleEndian.Uint32(b) }

type chunk struct {
	region
	kind, header int
}

func (r region) chunk(off int) chunk {
	p := r.read(off, 8)
	if p == nil {
		return chunk{}
	}
	h, size := u16(p[2:]), int(u32(p[4:]))
	if h < 8 || size < h || size > r.size-off {
		return chunk{}
	}
	return chunk{region{r.r, r.base + int64(off), size}, u16(p), h}
}

func (c chunk) children(yield func(chunk) bool) {
	for off, count := c.header, 0; off < c.size && count < 16384; count++ {
		child := c.chunk(off)
		if child.size == 0 || !yield(child) {
			return
		}
		off += child.size
	}
}

func (c chunk) text(index uint32, limit int) string {
	h := c.read(0, 28)
	if h == nil || index >= u32(h[8:]) || index >= uint32(c.size/4) {
		return ""
	}
	offset := c.read(c.header+int(index)*4, 4)
	if offset == nil {
		return ""
	}
	pos := int64(u32(h[20:])) + int64(u32(offset))
	if pos >= int64(c.size) {
		return ""
	}
	at := int(pos)
	b := c.read(at, min(4, c.size-at))
	if len(b) < 2 {
		return ""
	}
	if u32(h[16:])&0x100 != 0 {
		// UTF-8 strings have two variable-length counts: UTF-16 units, bytes.
		i := 1 + int(b[0]>>7)
		if i >= len(b) {
			return ""
		}
		n := int(b[i])
		i++
		if n >= 128 {
			if i >= len(b) {
				return ""
			}
			n = (n&127)<<8 | int(b[i])
			i++
		}
		if n > limit {
			return ""
		}
		return string(c.read(at+i, n))
	}
	n := u16(b)
	if n > limit || n >= 0x8000 {
		return ""
	}
	data := c.read(at+2, n*2)
	if data == nil {
		return ""
	}
	units := make([]uint16, n)
	for i := range units {
		units[i] = binary.LittleEndian.Uint16(data[2*i:])
	}
	return string(utf16.Decode(units))
}

type value struct {
	kind byte
	data uint32
}

type resources struct {
	files   []*zip.File
	pool    chunk
	types   map[byte][]chunk
	lookups int
}

func (r *resources) index(src *source, f *zip.File, pkg uint32) bool {
	if f.UncompressedSize64 > 128<<20 || f.Flags&1 != 0 {
		return false
	}
	var table region
	if f.Method == zip.Store {
		off, err := f.DataOffset()
		if err != nil || f.CompressedSize64 != f.UncompressedSize64 || off > src.size-int64(f.UncompressedSize64) {
			return false
		}
		table = region{src, off, int(f.UncompressedSize64)}
	} else {
		table = memory(readFile(f, 8<<20))
	}
	root := table.chunk(0)
	if root.kind != 2 {
		return false
	}
	r.types = make(map[byte][]chunk)
	for c := range root.children {
		if c.kind == 1 {
			r.pool = c
		}
		if c.kind != 0x200 || c.header < 12 {
			continue
		}
		id := c.read(8, 4)
		if id == nil || u32(id) != pkg {
			continue
		}
		for t := range c.children {
			if t.kind == 0x201 && t.header >= 20 {
				if k := t.read(8, 1); k != nil && len(r.types[k[0]]) < 512 {
					r.types[k[0]] = append(r.types[k[0]], t)
				}
			}
		}
		break
	}
	return len(r.types) > 0
}

func (t chunk) entry(index int) (value, int) {
	if t.header < 20 {
		return value{}, 0
	}
	h := t.read(0, min(t.header, 36))
	if h == nil {
		return value{}, 0
	}
	count, start := int(u32(h[12:])), int(u32(h[16:]))
	if count < 1 || count > 65536 || start < t.header || start > t.size {
		return value{}, 0
	}
	var offset int
	switch {
	case h[9]&1 != 0: // sparse sorted (index, offset / 4) pairs
		lo, hi := 0, count
		for lo < hi {
			mid := (lo + hi) / 2
			p := t.read(t.header+mid*4, 4)
			if p == nil {
				return value{}, 0
			}
			if u16(p) < index {
				lo = mid + 1
			} else {
				hi = mid
			}
		}
		p := t.read(t.header+lo*4, 4)
		if lo == count || p == nil || u16(p) != index {
			return value{}, 0
		}
		offset = u16(p[2:]) * 4
	case index >= count:
		return value{}, 0
	case h[9]&2 != 0: // dense 16-bit offsets
		p := t.read(t.header+index*2, 2)
		if p == nil || u16(p) == 0xffff {
			return value{}, 0
		}
		offset = u16(p) * 4
	default:
		p := t.read(t.header+index*4, 4)
		if p == nil || u32(p) > uint32(t.size-start) {
			return value{}, 0
		}
		offset = int(u32(p))
	}
	p := t.read(start+offset, 8)
	if p == nil || p[2]&1 != 0 { // complex bag
		return value{}, 0
	}
	density := 0
	if len(h) >= 36 {
		density = u16(h[34:])
	}
	if p[2]&8 != 0 { // compact entry
		return value{p[3], u32(p[4:])}, density
	}
	v := t.read(start+offset+u16(p), 8)
	if v == nil {
		return value{}, 0
	}
	return value{v[3], u32(v[4:])}, density
}

// Prefer the highest-density precomposed icon over an adaptive XML variant.
// Follow bounded references, including aliases, without walking unrelated IDs.
func (r *resources) resolve(id uint32) (value, string) {
	for range 8 {
		r.lookups++
		if r.lookups > 64 {
			break
		}
		var pick value
		var name string
		best := -1
		for _, t := range r.types[byte(id>>16)] {
			v, score := t.entry(int(id & 0xffff))
			if v.kind == 0 {
				continue
			}
			var file string
			if v.kind == 3 {
				file = r.pool.text(v.data, 512)
				if file == "" {
					continue
				}
				if !strings.HasSuffix(file, ".xml") {
					score += 1 << 16
				}
			}
			if score > best {
				pick, name, best = v, file, score
			}
		}
		if pick.kind != 1 {
			return pick, name
		}
		id = pick.data
	}
	return value{}, ""
}
