package office

import (
	"archive/zip"
	"bytes"
	"context"
	"io"
	"strings"

	"github.com/xuri/excelize/v2"
)

// Excelize's style, formula and merge accessors materialize an entire
// worksheet. Keep large worksheets on the streaming path.
func (s *session) readXLSX(ctx context.Context, index int) (*grid, error) {
	data := s.data
	z, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
	if err != nil {
		return nil, err
	}
	details := true
	if len(z.File) > 32768 {
		return nil, errLimit
	}
	var total uint64
	for _, f := range z.File {
		if f.UncompressedSize64 > (256<<20)-total {
			return nil, errLimit
		}
		total += f.UncompressedSize64
		if strings.HasPrefix(f.Name, "xl/worksheets/") && f.UncompressedSize64 > 8<<20 {
			details = false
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
	rows, err = book.Rows(name)
	if err != nil {
		return nil, err
	}
	if !details {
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
		return s.readBlock(ctx)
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
