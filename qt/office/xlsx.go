package office

import (
	"archive/zip"
	"bytes"
	"context"
	"strings"

	"github.com/xuri/excelize/v2"
)

// A large worksheet travels in small, ordered blocks. The first one is
// intentionally short so the viewer can display it while the user waits
// for the rest. No decoded rows are kept by Go between requests.
type sheetStream struct {
	book                        *excelize.File
	rows                        *excelize.Rows
	names                       []string
	row, cols, cells, textBytes int
	slots                       int64
}

func (s *session) closeStream() {
	if stream := s.stream; stream != nil {
		s.stream = nil
		if stream.rows != nil {
			_ = stream.rows.Close()
		}
		_ = stream.book.Close()
	}
}

func (s *session) readBlock(ctx context.Context) (*grid, error) {
	stream := s.stream
	g := &grid{Sheets: stream.names, Cols: stream.cols, textBytes: stream.textBytes}
	limit := 16384
	if stream.row == 0 {
		limit = 512
	}
	for stream.rows.Next() {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		values, err := stream.rows.Columns()
		if err != nil {
			return nil, err
		}
		stream.slots += int64(len(values))
		if stream.slots > 16000000 || stream.row >= 1048576 {
			return nil, errLimit
		}
		for col, value := range values {
			if value == "" {
				continue
			}
			if stream.cells >= maxCells {
				return nil, errLimit
			}
			if err := g.add(cell{R: stream.row, C: col, V: value}); err != nil {
				return nil, err
			}
			stream.cells++
		}
		stream.row++
		g.Rows = stream.row
		if len(g.Cells) >= limit || g.textBytes-stream.textBytes >= 512<<10 {
			stream.textBytes, stream.cols = g.textBytes, g.Cols
			g.More = true
			return g, nil
		}
	}
	if err := stream.rows.Error(); err != nil {
		return nil, err
	}
	g.Rows = stream.row
	s.closeStream()
	return g, nil
}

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
	s.stream = &sheetStream{book: book}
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
	rows, err := book.Rows(name)
	if err != nil {
		return nil, err
	}
	s.stream.rows = rows
	s.stream.names = g.Sheets
	if !details {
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
