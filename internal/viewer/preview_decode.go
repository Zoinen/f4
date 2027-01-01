package viewer

import (
	"context"
	"unicode/utf16"
	"unicode/utf8"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/textsearch"
	"github.com/unxed/f4/vfs"
)

// The viewer projects UTF-8. Decode only a neighbourhood of a non-UTF-8
// destination and keep the scrollbar and selection anchors in source bytes.
type previewDecodedPage struct {
	base                int64
	raw, text           []byte
	codepage, unit, bom int
}

func (doc *PreviewDocument) prepareDecodedPage() error {
	const radius = 64 * 1024
	const margin = radius / 2
	p := doc.decoded
	v := &doc.view
	if p == nil || p.base > 0 && doc.target < p.base+margin ||
		p.base+int64(len(p.raw)) < doc.Size() && doc.target >= p.base+int64(len(p.raw))-margin {
		base := max(0, doc.target-radius) &^ 3
		raw, err := doc.source.ReadAt(base, 2*radius)
		if err != nil {
			return err
		}
		p, err = decodePreviewPage(base, raw, v.Codepage)
		if err != nil {
			return err
		}
		doc.decoded = p
		v.Backend = &ViewerBackend{File: &vfs.MemoryReadAtCloser{Data: p.text}, cacheData: p.text, size: int64(len(p.text)), ctx: doc.source.ctx}
		v.SemanticWrapSeek = SemanticWrapSeekState{}
	}
	rel := min(int(doc.target-p.base), len(p.raw))
	prefix, err := vfs.DecodeBytes(p.raw[:rel-rel%p.unit], p.codepage)
	if err != nil {
		return err
	}
	v.TopOffset = int64(len(prefix))
	return nil
}

func decodePreviewPage(base int64, raw []byte, cp int) (*previewDecodedPage, error) {
	text, err := vfs.DecodeBytes(raw, cp)
	if err != nil {
		return nil, err
	}
	p := &previewDecodedPage{base: base, raw: raw, text: text, codepage: cp, unit: 1}
	switch cp {
	case 1200, 1201:
		p.unit = 2
	case 12000, 12001:
		p.unit = 4
	}
	if _, ok := vfs.DetectBOM(raw); ok && p.unit > 1 {
		p.bom = p.unit
	}
	return p, nil
}

func (p *previewDecodedPage) sourceLength(text []byte) int64 {
	switch p.unit {
	case 2:
		var units int64
		for _, r := range string(text) {
			units += int64(utf16.RuneLen(r))
		}
		return units * 2
	case 4:
		return int64(utf8.RuneCount(text)) * 4
	default:
		if encoded, err := vfs.EncodeBytes(text, p.codepage); err == nil {
			return int64(len(encoded))
		}
		return int64(utf8.RuneCount(text))
	}
}

func (p *previewDecodedPage) mapOffsets(window *semantic.SemanticSurfaceWindow) {
	offset := p.base + int64(p.bom) + p.sourceLength(p.text[:window.Start])
	window.Start = offset
	if window.Start == int64(p.bom) {
		window.Start = 0
	}
	for i := range window.Rows {
		row := &window.Rows[i]
		n := p.sourceLength(p.text[row.Offset:row.EndOffset])
		row.Offset = offset
		if i == 0 {
			row.Offset = window.Start
		}
		offset += n
		row.EndOffset = offset
	}
	window.End = offset
}

// Find runs on the search worker without evicting either viewport cache.
func (doc *PreviewDocument) Find(ctx context.Context, pattern string, start int64, reverse bool, cp int) int64 {
	if cp == 65001 {
		return SearchOffset(ctx, doc.source, pattern, start, reverse, nil)
	}
	// Match decoded text in overlapping blocks, converting only the accepted
	// offset back to source bytes. Include a full code unit across a seam.
	overlap := int64(len(pattern)+1) * 4
	chunk := max(128*1024, overlap*2)
	size := doc.Size()
	if !reverse && start > 0 {
		switch cp {
		case 1200, 1201:
			start = (start + 1) &^ 1
		case 12000, 12001:
			start = (start + 3) &^ 3
		}
	}
	for ctx.Err() == nil {
		begin, end := start, min(start+chunk, size)
		if reverse {
			begin, end = max(0, start-chunk), start
		}
		if begin >= end {
			break
		}
		raw, err := doc.source.readAtWithoutCache(ctx, begin, int(end-begin))
		if err != nil {
			break
		}
		p, err := decodePreviewPage(begin, raw, cp)
		if err != nil {
			break
		}
		at := 0
		if reverse {
			at = len(p.text)
		}
		idx, _, _ := textsearch.FindMatch(p.text, pattern, false, reverse, false, false, false, at)
		if idx >= 0 {
			return begin + int64(p.bom) + p.sourceLength(p.text[:idx])
		}
		if reverse {
			if begin == 0 {
				break
			}
			start = begin + overlap
		} else {
			if end == size {
				break
			}
			start = end - overlap
		}
	}
	return -1
}
