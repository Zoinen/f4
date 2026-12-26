package office

import (
	"context"
	"io"
)

// A large worksheet travels in small, ordered blocks. The first one is
// intentionally short so the viewer can display it while the user waits
// for the rest. No decoded rows are kept by Go between requests.
type sheetStream struct {
	next                        func() ([]string, error)
	close                       func()
	names                       []string
	row, cols, cells, textBytes int
	slots                       int64
}

func (s *session) closeStream() {
	if stream := s.stream; stream != nil {
		s.stream = nil
		if stream.close != nil {
			stream.close()
		}
	}
}

func (s *session) readBlock(ctx context.Context) (*grid, error) {
	stream := s.stream
	g := &grid{Sheets: stream.names, Cols: stream.cols, textBytes: stream.textBytes}
	limit := 16384
	if stream.row == 0 {
		limit = 512
	}
	for {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		values, err := stream.next()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}
		stream.slots += int64(len(values))
		if stream.slots > 16000000 || stream.row >= 1048576 || len(values) > 16384 {
			return nil, errLimit
		}
		// Empty trailing fields still contribute to the width of a delimited table.
		g.Cols = max(g.Cols, len(values))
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
	g.Rows = stream.row
	s.closeStream()
	return g, nil
}
