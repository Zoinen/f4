package office

import (
	"context"
	"encoding/json"
	"errors"
	"reflect"
	"strconv"
	"strings"
	"testing"
)

func TestDelimitedGrid(t *testing.T) {
	for _, tt := range []struct {
		name, file, input, separator string
		rows, cols                   int
		cells                        []cell
	}{
		{
			"literal values and quoting", "prices.CSV",
			"\ufeff\"Item, code\",Amount,Note,\r\n0012,,\"line one\r\nline \"\"two\"\"\"\r\n=1+2, 4.50 ,✓", ",", 3, 4,
			[]cell{{R: 0, C: 0, V: "Item, code"}, {R: 0, C: 1, V: "Amount"}, {R: 0, C: 2, V: "Note"},
				{R: 1, C: 0, V: "0012"}, {R: 1, C: 2, V: "line one\nline \"two\""},
				{R: 2, C: 0, V: "=1+2"}, {R: 2, C: 1, V: " 4.50 "}, {R: 2, C: 2, V: "✓"}},
		},
		{
			"decimal commas and quoted newlines", "euro.csv",
			"name;price\n\"apples,\npears\";1,20\n\"cheese; milk\";2,40\n", ";", 3, 2,
			[]cell{{R: 0, V: "name"}, {R: 0, C: 1, V: "price"}, {R: 1, V: "apples,\npears"},
				{R: 1, C: 1, V: "1,20"}, {R: 2, V: "cheese; milk"}, {R: 2, C: 1, V: "2,40"}},
		},
		{
			"ragged rows and decimal commas", "euro.csv",
			"item;price;notes\napple;1,20\npear;2,40\n", ";", 3, 3,
			[]cell{{V: "item"}, {C: 1, V: "price"}, {C: 2, V: "notes"},
				{R: 1, V: "apple"}, {R: 1, C: 1, V: "1,20"}, {R: 2, V: "pear"}, {R: 2, C: 1, V: "2,40"}},
		},
		{
			"Excel separator directive", "export.csv",
			"\ufeffsep=;\r\n1,2;3,4\r\n5,6;7,8\r\n", ";", 2, 2,
			[]cell{{V: "1,2"}, {C: 1, V: "3,4"}, {R: 1, V: "5,6"}, {R: 1, C: 1, V: "7,8"}},
		},
		{
			"tabs in CSV", "tabs.csv", "A\tB\n1\t2\n", "\t", 2, 2,
			[]cell{{V: "A"}, {C: 1, V: "B"}, {R: 1, V: "1"}, {R: 1, C: 1, V: "2"}},
		},
		{
			"TSV extension", "data.TSV", "a,b,c\td\n\t\t\t", "\t", 2, 4,
			[]cell{{V: "a,b,c"}, {C: 1, V: "d"}},
		},
		{
			"tab extension", "data.tab", "a,b\tc\n", "\t", 1, 2,
			[]cell{{V: "a,b"}, {C: 1, V: "c"}},
		},
		{
			"pipes", "data.csv", "A|B|C\n1||3", "|", 2, 3,
			[]cell{{V: "A"}, {C: 1, V: "B"}, {C: 2, V: "C"}, {R: 1, V: "1"}, {R: 1, C: 2, V: "3"}},
		},
		{
			"one column", "list.csv", "\"a,b\"\nsecond\n", ",", 2, 1,
			[]cell{{V: "a,b"}, {R: 1, V: "second"}},
		},
	} {
		t.Run(tt.name, func(t *testing.T) {
			t.Parallel()
			request, closeDoc := Open(tt.file, []byte(tt.input))
			defer closeDoc()
			data, err := request(t.Context(), "sheet:0")
			if err != nil {
				t.Fatal(err)
			}
			var g grid
			if err := json.Unmarshal(data, &g); err != nil {
				t.Fatal(err)
			}
			if len(g.Sheets) != 1 || g.More || g.Rows != tt.rows || g.Cols != tt.cols ||
				g.Separator != tt.separator || !reflect.DeepEqual(g.Cells, tt.cells) {
				t.Fatalf("unexpected CSV grid: %s", data)
			}
		})
	}
}

func TestDelimitedGridStream(t *testing.T) {
	t.Parallel()
	data := strings.Repeat("001,second value with a long title,\n", 10000) + "last,,,,\n"
	read, closeDoc := Open("table.csv", []byte(data))
	defer closeDoc()
	query := "sheet:0"
	rows := 0
	for {
		block, err := read(t.Context(), query)
		if err != nil {
			t.Fatal(err)
		}
		var g grid
		if err := json.Unmarshal(block, &g); err != nil {
			t.Fatal(err)
		}
		if rows == 0 && (!g.More || g.Rows > 256 || g.Widths[1] < 25) {
			t.Fatalf("expected a short preview sized for its content, got %d rows, widths %v", g.Rows, g.Widths)
		}
		for i, c := range g.Cells {
			if c.R != rows+i/2 || c.C != i%2 {
				t.Fatalf("unexpected cell at %d,%d after %d rows", c.R, c.C, rows)
			}
		}
		if !g.More {
			if g.Rows != 10001 || g.Cols != 5 || g.Cells[len(g.Cells)-1].V != "last" {
				t.Fatalf("unexpected final block: %d x %d", g.Rows, g.Cols)
			}
			break
		}
		if g.Rows <= rows || g.Cols != 3 {
			t.Fatalf("invalid cursor: %d x %d", g.Rows, g.Cols)
		}
		rows = g.Rows
		query = "more:" + strconv.Itoa(rows)
	}
	if _, err := read(t.Context(), query); err == nil {
		t.Fatal("accepted a completed stream")
	}
}

func TestDelimitedGridSeparatorChange(t *testing.T) {
	t.Parallel()
	read, closeDoc := Open("table.csv", []byte(strings.Repeat("one;two,three\n", 600)))
	defer closeDoc()
	for _, tc := range []struct{ query, first string }{
		{"sheet:0:comma", "one;two"}, {"sheet:0:semicolon", "one"},
		{"sheet:0:tab", "one;two,three"}, {"sheet:0:pipe", "one;two,three"},
	} {
		buf, err := read(t.Context(), tc.query)
		var g grid
		if err != nil || json.Unmarshal(buf, &g) != nil || len(g.Cells) == 0 || !g.More || g.Cells[0].V != tc.first {
			t.Fatalf("reopening with %s: first cell should be %q, err %v", tc.query, tc.first, err)
		}
	}
	ctx, cancel := context.WithCancel(t.Context())
	cancel()
	if _, err := read(ctx, "more:512"); !errors.Is(err, context.Canceled) {
		t.Fatalf("canceled read: %v", err)
	}
	for _, query := range []string{"more:512", "sheet:1", "sheet:0:other", "count", "page:0", "thumbnail"} {
		if _, err := read(t.Context(), query); err == nil {
			t.Errorf("accepted %q", query)
		}
	}
}

func TestDelimitedGridLimits(t *testing.T) {
	t.Parallel()
	for _, test := range []struct{ name, input string }{
		{"too many empty columns", strings.Repeat(",", 16384)},
		{"incomplete quote", "a,b\n1,\"incomplete"},
	} {
		t.Run(test.name, func(t *testing.T) {
			read, closeDoc := Open("invalid.csv", []byte(test.input))
			defer closeDoc()
			if _, err := read(t.Context(), "sheet:0"); err == nil {
				t.Fatal("invalid input accepted")
			}
		})
	}
}
