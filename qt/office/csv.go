package office

import (
	"bytes"
	"context"
	"encoding/csv"
	"io"
	"unicode/utf8"
)

func (s *session) delimited() bool {
	return s.ext == ".csv" || s.ext == ".tsv" || s.ext == ".tab"
}

func (s *session) readDelimited(ctx context.Context, choice string) (*grid, error) {
	data := bytes.TrimPrefix(s.data, []byte("\ufeff"))
	sep, data := csvDirective(data)
	switch choice {
	case "":
		if sep == 0 {
			sep = '\t'
			if s.ext == ".csv" {
				sep = detectCSVSeparator(data)
			}
		}
	case "comma":
		sep = ','
	case "semicolon":
		sep = ';'
	case "tab":
		sep = '\t'
	case "pipe":
		sep = '|'
	default:
		return nil, errFormat
	}

	// Send literal values through the same progressive grid as XLSX. The
	// editable spreadsheet would interpret a leading '=' as a formula.
	reader := newCSVReader(data, sep)
	s.stream = &sheetStream{names: []string{s.name}, next: reader.Read}
	g, err := s.readBlock(ctx)
	if err != nil {
		return nil, err
	}
	g.Separator = string(sep)
	// Size columns from the preview only. Later rows must not move either
	// the visible cells or a boundary that the user has dragged.
	g.Widths = make(map[int]float64)
	for _, c := range g.Cells {
		width := min(48, max(10, utf8.RuneCountInString(c.V)+2))
		g.Widths[c.C] = max(g.Widths[c.C], float64(width))
	}
	return g, nil
}

// Some Excel exports start with an explicit separator on a line of its own.
func csvDirective(data []byte) (byte, []byte) {
	line, _, ok := bytes.Cut(data[:min(len(data), 9)], []byte{'\n'})
	if ok {
		n := len(line) + 1
		line = bytes.TrimSuffix(line, []byte{'\r'})
		if len(line) == 7 && line[0] == '"' && line[6] == '"' {
			line = line[1:6]
		}
		if len(line) == 5 && bytes.EqualFold(line[:4], []byte("sep=")) && bytes.IndexByte([]byte(",;\t|"), line[4]) >= 0 {
			return line[4], data[n:]
		}
	}
	return 0, data
}

// Compare complete records, so embedded delimiters and quoted line breaks
// cannot vote for the wrong separator. Prefer consistent widths, allowing
// occasional short rows. A one-column file defaults to comma.
func detectCSVSeparator(data []byte) byte {
	sample := data[:min(len(data), 64<<10)]
	best, bestScore, bestWidth := byte(','), 0, 1
	for _, sep := range []byte{',', ';', '\t', '|'} {
		reader := newCSVReader(sample, sep)
		counts := make(map[int]int)
		split, matches, width := 0, 0, 0
		for range 20 {
			row, err := reader.Read()
			if err != nil {
				break
			}
			if split > 0 && len(sample) < len(data) && reader.InputOffset() == int64(len(sample)) && sample[len(sample)-1] != '\n' {
				break
			}
			if len(row) < 2 {
				continue
			}
			split++
			counts[len(row)]++
			if n := counts[len(row)]; n > matches || n == matches && len(row) > width {
				matches, width = n, len(row)
			}
		}
		// A header with an extra field still counts towards the separator.
		// Decimal commas may split the prices consistently but miss the header.
		if score := split + matches; score > bestScore || score == bestScore && width > bestWidth {
			best, bestScore, bestWidth = sep, score, width
		}
	}
	return best
}

func newCSVReader(data []byte, sep byte) *csv.Reader {
	r := csv.NewReader(&csvInput{data: data, sep: sep})
	r.Comma = rune(sep)
	r.FieldsPerRecord = -1
	r.ReuseRecord = true
	return r
}

// encoding/csv allocates a field index and a position for every separator
// before returning a record. Bound even rows of millions of empty fields
// before those allocations. Doubled quotes toggle the state twice.
type csvInput struct {
	data       []byte
	sep        byte
	quoted     bool
	separators int
}

func (in *csvInput) Read(p []byte) (int, error) {
	if len(in.data) == 0 {
		return 0, io.EOF
	}
	n := copy(p, in.data)
	in.data = in.data[n:]
	for i, b := range p[:n] {
		switch {
		case b == '"':
			in.quoted = !in.quoted
		case in.quoted:
			continue
		case b == '\n':
			in.separators = 0
		case b == in.sep:
			in.separators++
			if in.separators >= 16384 {
				return i, errLimit
			}
		}
	}
	return n, nil
}
