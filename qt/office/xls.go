package office

import (
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"math"
	"strconv"
	"unicode/utf16"

	"github.com/xo/magic/cfb"
	"github.com/xuri/excelize/v2"
)

// BIFF8 is record based. The grid needs the stored cell values, not the
// drawings or formula bytecode. Ivy handles the print layout independently.
var le = binary.LittleEndian

type records []byte

func (rs *records) next() (uint16, []byte, error) {
	b := *rs
	if len(b) < 4 {
		return 0, nil, errFormat
	}
	end := 4 + int(le.Uint16(b[2:]))
	if end > len(b) {
		return 0, nil, errFormat
	}
	*rs = b[end:]
	return le.Uint16(b), b[4:end], nil
}

// A shared string can span CONTINUE records, even changing its character
// width at the boundary. Rich text runs and phonetic annotations follow it.
type stringsBIFF struct {
	data []byte
	rest *records
}

func (s *stringsBIFF) more() error {
	if s.rest == nil {
		return errFormat
	}
	id, data, err := s.rest.next()
	if err != nil || id != 0x3c || len(data) == 0 {
		return errFormat
	}
	s.data = data
	return nil
}
func (s *stringsBIFF) take(n int) ([]byte, error) {
	if len(s.data) == 0 && n > 0 {
		if err := s.more(); err != nil {
			return nil, err
		}
	}
	if len(s.data) < n {
		return nil, errFormat
	}
	p := s.data[:n]
	s.data = s.data[n:]
	return p, nil
}
func (s *stringsBIFF) read(n int) (string, error) {
	flags, err := s.take(1)
	if err != nil {
		return "", err
	}
	wide := flags[0]&1 != 0
	skip := 0
	if flags[0]&8 != 0 {
		b, err := s.take(2)
		if err != nil {
			return "", err
		}
		skip = 4 * int(le.Uint16(b))
	}
	if flags[0]&4 != 0 {
		b, err := s.take(4)
		if err != nil || le.Uint32(b) > maxInput {
			return "", errFormat
		}
		skip += int(le.Uint32(b))
	}
	if n > 32767 {
		return "", errLimit
	}
	units := make([]uint16, n)
	for i := range units {
		if len(s.data) == 0 {
			if err := s.more(); err != nil {
				return "", err
			}
			wide = s.data[0]&1 != 0
			s.data = s.data[1:]
		}
		if wide {
			if len(s.data) < 2 {
				return "", errFormat
			}
			units[i] = le.Uint16(s.data)
			s.data = s.data[2:]
		} else {
			if len(s.data) < 1 {
				return "", errFormat
			}
			units[i] = uint16(s.data[0])
			s.data = s.data[1:]
		}
	}
	for skip > len(s.data) {
		skip -= len(s.data)
		if err := s.more(); err != nil {
			return "", err
		}
	}
	s.data = s.data[skip:]
	return string(utf16.Decode(units)), nil
}

func readXLS(ctx context.Context, data []byte, index int) (*grid, error) {
	file, err := cfb.Open(bytes.NewReader(data), int64(len(data)), cfb.Limits{StreamSize: maxInput, Sectors: 1 << 18, Entries: 8192})
	if err != nil {
		return nil, err
	}
	b, err := file.ReadFile("Workbook")
	if err != nil {
		return nil, errors.New("use Pages for older Excel files")
	}
	return readBIFF(ctx, b, index)
}

func readBIFF(ctx context.Context, b []byte, index int) (*grid, error) {
	g := &grid{Widths: make(map[int]float64)}
	var offsets []uint32
	var shared []string
	var formats []uint16
	custom := make(map[uint16]string)
	var date1904 bool
	rs := records(b)
	id, data, err := rs.next()
	if err != nil || id != 0x809 || len(data) < 4 || le.Uint16(data) != 0x600 {
		return nil, errFormat
	}
	for {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		id, p, err := rs.next()
		if err != nil {
			return nil, err
		}
		if id == 0xa {
			break
		}
		switch id {
		case 0x2f:
			return nil, errors.New("encrypted workbook")
		case 0x22:
			date1904 = len(p) >= 2 && le.Uint16(p) != 0
		case 0x41e: // FORMAT
			if len(p) < 5 || len(custom) >= 4096 {
				return nil, errFormat
			}
			s := stringsBIFF{data: p[4:]}
			code, err := s.read(int(le.Uint16(p[2:])))
			if err != nil {
				return nil, err
			}
			if len(code) <= 512 {
				custom[le.Uint16(p)] = code
			}
		case 0xe0:
			if len(p) >= 4 && len(formats) < 65536 {
				formats = append(formats, le.Uint16(p[2:]))
			}
		case 0x85: // BOUNDSHEET
			if len(p) < 8 {
				return nil, errFormat
			}
			if p[4] != 0 || p[5] != 0 {
				continue
			}
			s := stringsBIFF{data: p[7:]}
			name, err := s.read(int(p[6]))
			if err != nil {
				return nil, err
			}
			if len(offsets) >= 4096 {
				return nil, errLimit
			}
			g.Sheets = append(g.Sheets, name)
			offsets = append(offsets, le.Uint32(p))
		case 0xfc: // SST
			if len(p) < 8 || le.Uint32(p[4:]) > maxCells || shared != nil {
				return nil, errLimit
			}
			s := stringsBIFF{data: p[8:], rest: &rs}
			n := int(le.Uint32(p[4:]))
			shared = make([]string, n)
			for i := range shared {
				if err := ctx.Err(); err != nil {
					return nil, err
				}
				size, err := s.take(2)
				if err != nil {
					return nil, err
				}
				shared[i], err = s.read(int(le.Uint16(size)))
				if err != nil {
					return nil, err
				}
			}
		}
	}
	if index >= len(offsets) || int(offsets[index]) >= len(b) {
		return nil, errFormat
	}
	rs = b[offsets[index]:]
	// Reuse Excelize's number formatter through one scratch cell. BIFF8
	// and XLSX share custom format syntax and the workbook date epoch.
	formatter := excelize.NewFile()
	defer formatter.Close()
	_ = formatter.SetWorkbookProps(&excelize.WorkbookPropsOptions{Date1904: &date1904})
	styles := make(map[uint16]int)
	number := func(x float64, xf int) string {
		if xf < len(formats) {
			switch formats[xf] {
			case 9, 10:
				return strconv.FormatFloat(x*100, 'f', int(formats[xf]-9)*2, 64) + "%"
			case 14, 15, 16, 17, 18, 19, 20, 21, 22:
				if dt, err := excelize.ExcelDateToTime(x, date1904); err == nil {
					if formats[xf] < 18 {
						return dt.Format("2006-01-02")
					}
					if formats[xf] < 22 {
						return dt.Format("15:04:05")
					}
					return dt.Format("2006-01-02 15:04:05")
				}
			}
			id := formats[xf]
			if id != 0 {
				styleID, ok := styles[id]
				if !ok && len(styles) < 4096 {
					st := excelize.Style{NumFmt: int(id)}
					if code, ok := custom[id]; ok {
						st = excelize.Style{CustomNumFmt: &code}
					}
					styleID, _ = formatter.NewStyle(&st)
					styles[id] = styleID
				}
				if styleID > 0 && formatter.SetCellFloat("Sheet1", "A1", x, -1, 64) == nil &&
					formatter.SetCellStyle("Sheet1", "A1", "A1", styleID) == nil {
					if value, err := formatter.GetCellValue("Sheet1", "A1"); err == nil {
						return value
					}
				}
			}
		}
		return strconv.FormatFloat(x, 'f', -1, 64)
	}
	var pending *cell
	depth := 0
	for {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		id, p, err := rs.next()
		if err != nil {
			return nil, err
		}
		if id == 0x809 {
			depth++
			continue
		}
		if id == 0xa {
			depth--
			if depth == 0 {
				for c := range g.Widths {
					if c >= g.Cols {
						delete(g.Widths, c)
					}
				}
				return g, nil
			}
			continue
		}
		if depth != 1 {
			continue
		}
		if id == 0xe5 { // MERGEDCELLS
			if len(p) < 2 || 2+8*int(le.Uint16(p)) != len(p) {
				return nil, errFormat
			}
			for p = p[2:]; len(p) >= 8; p = p[8:] {
				if err := g.merge(int(le.Uint16(p)), int(le.Uint16(p[4:])), int(le.Uint16(p[2:])), int(le.Uint16(p[6:]))); err != nil {
					return nil, err
				}
			}
			continue
		}
		if id == 0x207 && pending != nil && len(p) >= 3 {
			s := stringsBIFF{data: p[2:], rest: &rs}
			pending.V, err = s.read(int(le.Uint16(p)))
			if err != nil {
				return nil, err
			}
			if err := g.add(*pending); err != nil {
				return nil, err
			}
			pending = nil
			continue
		}
		if len(p) < 6 {
			continue
		}
		c := cell{R: int(le.Uint16(p)), C: int(le.Uint16(p[2:]))}
		xf := int(le.Uint16(p[4:]))
		switch id {
		case 0x7d:
			for i := c.R; i <= min(c.C, 255); i++ {
				g.Widths[i] = float64(xf) / 256
			}
			continue
		case 0xfd:
			if len(p) < 10 || int(le.Uint32(p[6:])) >= len(shared) {
				return nil, errFormat
			}
			c.V = shared[le.Uint32(p[6:])]
		case 0x204, 0xd6:
			if len(p) < 9 {
				return nil, errFormat
			}
			s := stringsBIFF{data: p[8:], rest: &rs}
			c.V, err = s.read(int(le.Uint16(p[6:])))
			if err != nil {
				return nil, err
			}
		case 0x205:
			if len(p) < 8 {
				return nil, errFormat
			}
			c.V = biffResult(p[7] != 0, p[6])
		case 0x203, 0x06: // NUMBER or cached FORMULA value
			if len(p) < 14 {
				return nil, errFormat
			}
			if id == 6 && le.Uint16(p[12:]) == 0xffff {
				switch p[6] {
				case 0:
					pending = &c
					continue
				case 1, 2:
					c.V = biffResult(p[6] == 2, p[8])
				default:
					continue
				}
			} else {
				c.V = number(math.Float64frombits(le.Uint64(p[6:])), xf)
			}
		case 0x27e, 0xbd: // RK and MULRK
			for p = p[4:]; len(p) >= 6; p = p[6:] {
				raw := le.Uint32(p[2:])
				x := math.Float64frombits(uint64(raw&^3) << 32)
				if raw&2 != 0 {
					x = float64(int32(raw) >> 2)
				}
				if raw&1 != 0 {
					x /= 100
				}
				c.V = number(x, int(le.Uint16(p)))
				if err := g.add(c); err != nil {
					return nil, err
				}
				c.C++
			}
			continue
		default:
			continue
		}
		if err := g.add(c); err != nil {
			return nil, err
		}
	}
}
func biffResult(isError bool, v byte) string {
	if isError {
		switch v {
		case 0:
			return "#NULL!"
		case 7:
			return "#DIV/0!"
		case 15:
			return "#VALUE!"
		case 23:
			return "#REF!"
		case 29:
			return "#NAME?"
		case 36:
			return "#NUM!"
		case 42:
			return "#N/A"
		}
		return "#ERROR!"
	}
	if v == 0 {
		return "FALSE"
	}
	return "TRUE"
}
