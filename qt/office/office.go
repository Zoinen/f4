// Package office provides read-only document sessions for F4's Qt viewer.
// A session is owned and serialized by the media broker.
package office

import (
	"archive/zip"
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"math"
	"path/filepath"
	"strconv"
	"strings"

	"github.com/xo/ivy"
	"github.com/xo/ivy/docx"
	"github.com/xo/ivy/fonts"
	"github.com/xo/ivy/msdoc"
	"github.com/xo/ivy/msxls"
	"github.com/xo/ivy/pdf/pdfenc"
	"github.com/xo/ivy/xlsx"
)

const (
	maxInput  = 64 << 20
	maxOutput = 64 << 20
	maxCells  = 500000
	maxText   = 24 << 20
)

var (
	errLimit  = errors.New("document exceeds viewer limits")
	errFormat = errors.New("invalid or unsupported Office document")
)

type session struct {
	name, ext string
	data      []byte
	doc       ivy.Document
	stream    *sheetStream
}

// Open retains an immutable snapshot. The first request determines whether we
// need a page layout at all. In particular, opening a grid never paginates it.
func Open(name string, data []byte) (func(context.Context, string) ([]byte, error), func()) {
	s := &session{name: name, ext: strings.ToLower(filepath.Ext(name)), data: data}
	return s.request, func() {
		s.closeStream()
		if s.doc != nil {
			_ = s.doc.Close()
		}
	}
}

// Thumbnail renders just the first printable page on a cache miss. Restrict
// decompressed input for speculative work, particularly multi-sheet workbooks.
func Thumbnail(ctx context.Context, name string, data []byte) ([]byte, error) {
	switch strings.ToLower(filepath.Ext(name)) {
	case ".xlsx", ".docx":
		z, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
		if err != nil {
			return nil, errFormat
		}
		remaining := uint64(32 << 20)
		for _, file := range z.File {
			if file.UncompressedSize64 > remaining {
				return nil, errLimit
			}
			remaining -= file.UncompressedSize64
		}
	}
	request, closeDoc := Open(name, data)
	defer closeDoc()
	return request(ctx, "thumbnail")
}

func (s *session) request(ctx context.Context, query string) (out []byte, err error) {
	defer func() {
		if recover() != nil {
			out, err = nil, errFormat
		}
		if err != nil {
			s.closeStream()
		}
	}()
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if len(s.data) > maxInput {
		return nil, errLimit
	}
	op, arg, hasIndex := strings.Cut(query, ":")
	var separator string
	if op == "sheet" && s.delimited() {
		arg, separator, _ = strings.Cut(arg, ":")
	}
	idx, parseErr := strconv.Atoi(arg)
	if (op == "count" || op == "thumbnail") && !hasIndex {
		idx = 0
	} else if parseErr != nil || idx < 0 || idx > 1048576 || (op != "sheet" && op != "more" && op != "page" && op != "image") {
		return nil, errors.New("invalid Office request")
	}
	if op != "more" {
		s.closeStream()
	}
	if op == "sheet" || op == "more" {
		var table *grid
		switch {
		case op == "more":
			if s.stream == nil || idx != s.stream.row {
				return nil, errors.New("stale worksheet cursor")
			}
			table, err = s.readBlock(ctx)
		case s.ext == ".xlsx":
			table, err = s.readXLSX(ctx, idx)
		case s.ext == ".xls":
			table, err = readXLS(ctx, s.data, idx)
		case s.delimited() && idx == 0:
			table, err = s.readDelimited(ctx, separator)
		default:
			return nil, errFormat
		}
		if err != nil {
			return nil, err
		}
		if err = ctx.Err(); err != nil {
			return nil, err
		}
		out, err = json.Marshal(table)
		if len(out) > maxOutput {
			return nil, errLimit
		}
		return out, err
	}

	if s.doc == nil {
		var format ivy.Format
		switch s.ext {
		case ".doc":
			format = msdoc.Format
		case ".docx":
			format = docx.Format
		case ".xls":
			format = msxls.Format
		case ".xlsx":
			format = xlsx.Format
		default:
			return nil, errFormat
		}
		s.doc, err = format.Open(ctx, bytes.NewReader(s.data), ivy.Config{
			Fonts: fonts.FS(), Name: s.name, Limits: ivy.Limits{MaxMemory: 256 << 20, MaxPixels: 32 << 20},
		})
		if err != nil {
			s.doc = nil
			return nil, err
		}
	}
	pager := s.doc.(ivy.Pager)
	if op == "count" {
		n, err := pager.PageCount(ctx)
		if err != nil {
			return nil, err
		}
		return []byte(strconv.Itoa(n)), nil
	}
	page, err := pager.Page(ctx, idx)
	if err != nil {
		return nil, err
	}
	w, h := page.Size()
	if !(w > 0 && h > 0 && w <= 16384 && h <= 16384) {
		return nil, errLimit
	}
	var buf output
	if op == "image" || op == "thumbnail" {
		dpi := min(144, 72*math.Sqrt((8<<20)/float64(w*h)))
		if op == "thumbnail" {
			dpi = min(512*72/float64(w), 640*72/float64(h))
		}
		im, err := ivy.RenderImage(ctx, page, float32(dpi), color.White)
		if err != nil && im == nil {
			return nil, err
		}
		var outputImage image.Image = im
		if op == "thumbnail" {
			if err != nil {
				return nil, err
			}
			// Match the gallery's single document cache tier at every panel zoom.
			paper := image.NewRGBA(image.Rect(0, 0, 512, 640))
			draw.Draw(paper, paper.Bounds(), image.White, image.Point{}, draw.Src)
			origin := image.Pt((512-im.Bounds().Dx())/2, (640-im.Bounds().Dy())/2)
			draw.Draw(paper, paper.Bounds(), im, im.Bounds().Min.Sub(origin), draw.Over)
			outputImage = paper
		}
		err = (&png.Encoder{CompressionLevel: png.BestSpeed}).Encode(&buf, outputImage)
		if err != nil {
			return nil, err
		}
	} else {
		// Encode only the requested page, without building outlines or a
		// complete PDF. Qt PDF supplies resolution-independent text and search.
		err = pdfenc.EncodePages(ctx, &buf, func(yield func(ivy.Page, error) bool) { yield(page, nil) })
		if err != nil {
			return nil, fmt.Errorf("rendering page: %w", err)
		}
	}
	return buf.Bytes(), ctx.Err()
}

type output struct{ buf bytes.Buffer }

func (w *output) Write(p []byte) (int, error) {
	if len(p) > maxOutput-w.buf.Len() {
		return 0, errLimit
	}
	return w.buf.Write(p)
}
func (w *output) Bytes() []byte { return w.buf.Bytes() }

// The wire format uses zero-based coordinates and a sparse list of cells.
// Widths are in character units. Merges are inclusive (row,col,lastRow,lastCol).
type grid struct {
	Sheets                 []string
	Separator              string `json:",omitempty"`
	More                   bool
	Rows, Cols             int
	Cells                  []cell
	Widths                 map[int]float64
	Merges                 [][4]int
	Styles                 map[int]style
	FreezeRows, FreezeCols int
	textBytes              int
}

type cell struct {
	R, C int
	V    string
	F    string `json:",omitempty"`
	S    int    `json:",omitempty"`
}

type style struct {
	Bold, Italic       bool
	Color, Fill, Align string
}

func (g *grid) add(c cell) error {
	if c.R < 0 || c.R >= 1048576 || c.C < 0 || c.C >= 16384 {
		return errFormat
	}
	g.textBytes += len(c.V) + len(c.F)
	if len(g.Cells) >= maxCells || g.textBytes > maxText {
		return errLimit
	}
	g.Rows = max(g.Rows, c.R+1)
	g.Cols = max(g.Cols, c.C+1)
	g.Cells = append(g.Cells, c)
	return nil
}

func (g *grid) merge(r, c, lastR, lastC int) error {
	if r < 0 || c < 0 || lastR < r || lastC < c || lastR >= 1048576 || lastC >= 16384 {
		return errFormat
	}
	if len(g.Merges) >= 10000 {
		return errLimit
	}
	g.Merges = append(g.Merges, [4]int{r, c, lastR, lastC})
	g.Rows = max(g.Rows, lastR+1)
	g.Cols = max(g.Cols, lastC+1)
	return nil
}
