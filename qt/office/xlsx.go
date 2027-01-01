package office

import (
	"archive/zip"
	"bytes"
	"context"
	"encoding/xml"
	"io"
	"path"
	"strings"

	"github.com/xuri/excelize/v2"
)

const (
	sheetPreviewSize = 256 << 10
	sheetDetailLimit = 8 << 20
)

// A worksheet's position, sheet ID and part number need not agree. Use
// the same workbook relationship as Excelize, including for hidden sheets.
// Pkg holds the already decompressed bytes, so inspecting them doesn't
// reopen a worksheet. Parts on disk are already streaming-only.
func worksheetPart(book *excelize.File, name string) []byte {
	const rels = "xl/_rels/workbook.xml.rels"
	entry, _ := book.Pkg.Load(rels)
	data, _ := entry.([]byte)
	var links struct {
		Items []struct {
			ID     string `xml:"Id,attr"`
			Target string `xml:"Target,attr"`
		} `xml:"Relationship"`
	}
	if book.WorkBook == nil || len(data) == 0 || len(data) > 2<<20 || xml.Unmarshal(data, &links) != nil {
		return nil
	}
	for _, sheet := range book.WorkBook.Sheets.Sheet {
		if sheet.Name != name {
			continue
		}
		for _, rel := range links.Items {
			if rel.ID != sheet.ID {
				continue
			}
			target := rel.Target
			if !strings.HasPrefix(target, "/") {
				target = path.Join("xl", target)
			}
			part, _ := book.Pkg.Load(strings.TrimPrefix(target, "/"))
			content, _ := part.([]byte)
			return content
		}
	}
	return nil
}

// Excelize's metadata accessors decode the whole worksheet a second time.
// Only skip them when the XML cannot contain any metadata the grid uses.
// False positives (e.g. "mergeCell" in a string) keep the detailed path.
func plainWorksheet(data []byte) bool {
	for i, b := range data {
		switch b {
		case 0:
			return false
		case 's':
			// Row and cell styles use an s attribute. XML allows
			// prefixes and whitespace around the equals sign.
			if i > 0 && i+1 < len(data) && (data[i-1] <= ' ' || data[i-1] == ':') &&
				(data[i+1] == '=' || data[i+1] <= ' ') {
				return false
			}
		case 'C':
			if bytes.HasPrefix(data[i:], []byte("ColWidth")) {
				return false
			}
		case 'f', 'm', 'p', 'c':
			if i > 0 && (data[i-1] == '<' || data[i-1] == ':') {
				tag := data[i:]
				if b == 'f' || bytes.HasPrefix(tag, []byte("mergeCell")) ||
					bytes.HasPrefix(tag, []byte("pane")) || bytes.HasPrefix(tag, []byte("col")) {
					return false
				}
			}
		}
	}
	return true
}

func (s *session) readXLSX(ctx context.Context, index int) (*grid, error) {
	data := s.data
	z, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
	if err != nil {
		return nil, err
	}
	if len(z.File) > 32768 {
		return nil, errLimit
	}
	var total, largest uint64
	for _, f := range z.File {
		if f.UncompressedSize64 > (256<<20)-total {
			return nil, errLimit
		}
		total += f.UncompressedSize64
		if strings.HasPrefix(f.Name, "xl/worksheets/") {
			largest = max(largest, f.UncompressedSize64)
		}
	}
	book, err := excelize.OpenReader(bytes.NewReader(data), excelize.Options{UnzipSizeLimit: 256 << 20, UnzipXMLSizeLimit: 16 << 20})
	if err != nil {
		return nil, err
	}
	var rows *excelize.Rows
	s.stream = &sheetStream{close: func() {
		if rows != nil {
			_ = rows.Close()
		}
		_ = book.Close()
	}}
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	g := &grid{Widths: make(map[int]float64), Styles: make(map[int]style)}
	for _, name := range book.GetSheetList() {
		if visible, err := book.GetSheetVisible(name); err == nil && visible {
			g.Sheets = append(g.Sheets, name)
		}
	}
	if index >= len(g.Sheets) {
		return nil, errFormat
	}
	name := g.Sheets[index]
	// If we can't resolve the part, keep the workbook-wide limits.
	large, plain := largest > sheetDetailLimit, false
	if largest > sheetPreviewSize {
		if part := worksheetPart(book, name); len(part) > 0 {
			large = len(part) > sheetDetailLimit
			plain = !large && len(part) > sheetPreviewSize && plainWorksheet(part)
		}
	}
	rows, err = book.Rows(name)
	if err != nil {
		return nil, err
	}
	if large || plain {
		s.stream.names = g.Sheets
		s.stream.next = func() ([]string, error) {
			if rows.Next() {
				return rows.Columns()
			}
			if err := rows.Error(); err != nil {
				return nil, err
			}
			return nil, io.EOF
		}
		block, err := s.readBlock(ctx)
		if err == nil && plain {
			// Preserve Excelize's default without calling GetColWidth,
			// which materializes the entire worksheet.
			block.Widths = make(map[int]float64, block.Cols)
			for i := range block.Cols {
				block.Widths[i] = 9.140625
			}
		}
		return block, err
	}
	defer s.closeStream()
	r := 0
	var slots int64
	for rows.Next() {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		values, err := rows.Columns()
		if err != nil {
			return nil, err
		}
		slots += int64(len(values))
		if slots > 16000000 || r >= 1048576 {
			return nil, errLimit
		}
		for col, value := range values {
			if value == "" && slots > 150000 {
				continue
			}
			if err := g.add(cell{R: r, C: col, V: value}); err != nil {
				return nil, err
			}
		}
		r++
	}
	if err := rows.Error(); err != nil {
		return nil, err
	}
	if slots > 150000 || r > 100000 || g.Cols > 4096 {
		return g, nil
	}
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if panes, err := book.GetPanes(name); err == nil && panes.Freeze {
		g.FreezeCols, g.FreezeRows = panes.XSplit, panes.YSplit
	}
	merges, err := book.GetMergeCells(name, true)
	if err != nil {
		return nil, err
	}
	for _, m := range merges {
		c1, r1, e1 := excelize.CellNameToCoordinates(m.GetStartAxis())
		c2, r2, e2 := excelize.CellNameToCoordinates(m.GetEndAxis())
		if e1 != nil || e2 != nil {
			return nil, errFormat
		}
		if err := g.merge(r1-1, c1-1, r2-1, c2-1); err != nil {
			return nil, err
		}
	}
	for i := 0; i < g.Cols; i++ {
		col, _ := excelize.ColumnNumberToName(i + 1)
		if w, err := book.GetColWidth(name, col); err == nil && w > 0 {
			g.Widths[i] = w
		}
	}
	for i := range g.Cells {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		c := &g.Cells[i]
		ref, _ := excelize.CoordinatesToCellName(c.C+1, c.R+1)
		c.F, _ = book.GetCellFormula(name, ref)
		g.textBytes += len(c.F)
		if g.textBytes > maxText {
			return nil, errLimit
		}
		c.S, _ = book.GetCellStyle(name, ref)
		if _, ok := g.Styles[c.S]; !ok && c.S != 0 && len(g.Styles) < 4096 {
			st, err := book.GetStyle(c.S)
			if err != nil {
				continue
			}
			var fmt style
			if st.Font != nil {
				fmt.Bold = st.Font.Bold
				fmt.Italic = st.Font.Italic
				fmt.Color = st.Font.Color
			}
			if len(st.Fill.Color) > 0 && st.Fill.Pattern > 0 {
				fmt.Fill = st.Fill.Color[0]
			}
			if st.Alignment != nil {
				fmt.Align = st.Alignment.Horizontal
			}
			g.Styles[c.S] = fmt
		}
	}
	return g, nil
}
