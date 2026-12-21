package packageicon

import (
	"bytes"
	"fmt"
	"math"
	"regexp"
)

type element struct {
	name  string
	attrs map[string]value
	pool  chunk
}

// Only visit start tags and typed values in Android's compiled XML. Stop at
// <application> for manifests, which may contain thousands of other nodes.
func elements(data []byte) func(func(element) bool) {
	return func(yield func(element) bool) {
		root := memory(data).chunk(0)
		if root.kind != 3 {
			return
		}
		var pool chunk
		for c := range root.children {
			if c.kind == 1 {
				pool = c
				continue
			}
			if c.kind != 0x102 {
				continue
			}
			h := c.read(c.header, 20)
			if h == nil {
				return
			}
			name := pool.text(u32(h[4:]), 64)
			switch name {
			case "application", "foreground", "background", "vector", "path", "bitmap":
			default:
				continue
			}
			start, step, count := c.header+u16(h[8:]), u16(h[10:]), u16(h[12:])
			if step < 20 || count > 128 || start > c.size || count > (c.size-start)/step {
				return
			}
			e := element{name, make(map[string]value), pool}
			for i := range count {
				a := c.read(start+i*step, 20)
				e.attrs[pool.text(u32(a[4:]), 64)] = value{a[15], u32(a[16:])}
			}
			if !yield(e) {
				return
			}
		}
	}
}

func applicationIcon(data []byte) uint32 {
	for e := range elements(data) {
		if e.name == "application" {
			for _, key := range []string{"icon", "roundIcon"} {
				if v := e.attrs[key]; v.kind == 1 {
					return v.data
				}
			}
			break
		}
	}
	return 0
}

func (r *resources) drawable(id uint32, depth int) []Layer {
	if depth > 3 || id == 0 {
		return nil
	}
	v, name := r.resolve(id)
	if v.kind >= 0x1c && v.kind <= 0x1f {
		return []Layer{{"color", []byte(fmt.Sprintf("#%08x", v.data))}}
	}
	if name == "" {
		return nil
	}
	for _, f := range r.files {
		if f.Name != name {
			continue
		}
		data := readFile(f, maxArtwork)
		if layer := rasterBytes(data); layer.Format != "" {
			return []Layer{layer}
		}
		return r.xmlDrawable(data, depth)
	}
	return nil
}

// Accept only path commands and numeric arguments. No archive-supplied SVG,
// styles, URLs or arbitrary XML are passed through to the renderer.
var pathData = regexp.MustCompile("^[MmZzLlHhVvCcSsQqTtAaEe0-9+., \t\n\r-]+$")

func (r *resources) xmlDrawable(data []byte, depth int) []Layer {
	var svg bytes.Buffer
	var bg, fg value
	paths := 0
	for e := range elements(data) {
		switch e.name {
		case "bitmap":
			if src := e.attrs["src"]; src.kind == 1 {
				return r.drawable(src.data, depth+1)
			}
		case "background":
			bg = e.attrs["drawable"]
		case "foreground":
			fg = e.attrs["drawable"]
		case "vector":
			w, h := math.Float32frombits(e.attrs["viewportWidth"].data), math.Float32frombits(e.attrs["viewportHeight"].data)
			if !(w >= 0.01 && w <= 65536 && h >= 0.01 && h <= 65536) || svg.Len() != 0 {
				return nil
			}
			fmt.Fprintf(&svg, "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %g %g\">", w, h)
		case "path":
			if svg.Len() == 0 || paths >= 128 || svg.Len() > 128<<10 {
				return nil
			}
			fill := e.attrs["fillColor"]
			if fill.kind == 1 {
				fill, _ = r.resolve(fill.data)
			}
			d := e.attrs["pathData"]
			if d.kind != 3 || fill.kind < 0x1c || fill.kind > 0x1f {
				continue
			}
			commands := e.pool.text(d.data, 32767)
			if !pathData.MatchString(commands) {
				return nil
			}
			fmt.Fprintf(&svg, "<path fill=\"#%06x\" fill-opacity=\"%.4f\" d=\"%s\"/>", fill.data&0xffffff, float64(fill.data>>24)/255, commands)
			paths++
		}
	}
	if paths != 0 {
		svg.WriteString("</svg>")
		return []Layer{{"svg", svg.Bytes()}}
	}
	if fg.kind != 1 {
		return nil
	}
	front := r.drawable(fg.data, depth+1)
	if len(front) != 1 {
		return nil
	}
	if bg.kind == 1 {
		if back := r.drawable(bg.data, depth+1); len(back) == 1 {
			return append(back, front...)
		}
	} else if bg.kind >= 0x1c && bg.kind <= 0x1f {
		return []Layer{{"color", []byte(fmt.Sprintf("#%08x", bg.data))}, front[0]}
	}
	return front
}
