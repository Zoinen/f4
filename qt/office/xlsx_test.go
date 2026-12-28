package office

import (
	"encoding/json"
	"strconv"
	"strings"
	"testing"

	"github.com/xuri/excelize/v2"
)

func plainWorkbook(t testing.TB, rows int) []byte {
	t.Helper()
	book := excelize.NewFile()
	defer book.Close()
	writer, err := book.NewStreamWriter("Sheet1")
	if err != nil {
		t.Fatal(err)
	}
	for i := 1; i <= rows; i++ {
		if err := writer.SetRow("A"+strconv.Itoa(i), []any{i, "Wall Street", i * 5, "Москва"}); err != nil {
			t.Fatal(err)
		}
	}
	if err := writer.Flush(); err != nil {
		t.Fatal(err)
	}
	buf, err := book.WriteToBuffer()
	if err != nil {
		t.Fatal(err)
	}
	return buf.Bytes()
}

func TestWorksheetPreviewKeepsMetadata(t *testing.T) {
	for _, name := range []string{"formula", "styles", "width", "freeze", "merge"} {
		t.Run(name, func(t *testing.T) {
			check := func(err error) {
				t.Helper()
				if err != nil {
					t.Fatal(err)
				}
			}
			book := excelize.NewFile()
			defer book.Close()
			writer, err := book.NewStreamWriter("Sheet1")
			check(err)
			if name == "width" {
				check(writer.SetColWidth(1, 1, 29))
			}
			if name == "freeze" {
				check(writer.SetPanes(&excelize.Panes{Freeze: true, YSplit: 1, TopLeftCell: "A2", ActivePane: "bottomLeft"}))
			}
			value := strings.Repeat("x", 512)
			for i := 1; i <= 600; i++ {
				check(writer.SetRow("A"+strconv.Itoa(i), []any{value}))
			}
			last := excelize.Cell{Value: 3}
			if name == "formula" {
				last.Formula = "1+2"
			}
			if name == "styles" {
				last.StyleID, err = book.NewStyle(&excelize.Style{Font: &excelize.Font{Bold: true}})
				check(err)
			}
			check(writer.SetRow("A601", []any{last}))
			if name == "merge" {
				check(writer.MergeCell("A601", "B601"))
			}
			check(writer.Flush())
			buf, err := book.WriteToBuffer()
			check(err)
			request, closeDoc := Open("table.xlsx", buf.Bytes())
			defer closeDoc()
			data, err := request(t.Context(), "sheet:0")
			check(err)
			var g grid
			check(json.Unmarshal(data, &g))
			if g.More || len(g.Cells) != 601 {
				t.Fatalf("expected the detailed worksheet, got %d cells", len(g.Cells))
			}
			c := g.Cells[600]
			if name == "formula" && c.F != "1+2" ||
				name == "styles" && !g.Styles[c.S].Bold ||
				name == "width" && g.Widths[0] != 29 ||
				name == "freeze" && g.FreezeRows != 1 ||
				name == "merge" && len(g.Merges) != 1 {
				t.Fatalf("worksheet lost %s", name)
			}
		})
	}
}

func TestPlainWorksheetStartsProgressively(t *testing.T) {
	const rows = 2000
	defaults := excelize.NewFile()
	defer defaults.Close()
	width, err := defaults.GetColWidth("Sheet1", "A")
	if err != nil {
		t.Fatal(err)
	}
	request, closeDoc := Open("table.xlsx", plainWorkbook(t, rows))
	defer closeDoc()
	query := "sheet:0"
	seen := 0
	for {
		data, err := request(t.Context(), query)
		if err != nil {
			t.Fatal(err)
		}
		var g grid
		if err := json.Unmarshal(data, &g); err != nil {
			t.Fatal(err)
		}
		if seen == 0 && (!g.More || len(g.Cells) > 512) {
			t.Fatalf("first response should be a preview, got %d cells", len(g.Cells))
		}
		if seen == 0 && g.Widths[0] != width {
			t.Fatalf("default width changed from %g to %g", width, g.Widths[0])
		}
		for _, c := range g.Cells {
			r := seen/4 + 1
			row := [...]string{strconv.Itoa(r), "Wall Street", strconv.Itoa(r * 5), "Москва"}
			if c.R != r-1 || c.C != seen%4 || c.V != row[seen%4] {
				t.Fatalf("unexpected cell %d: %+v", seen, c)
			}
			seen++
		}
		if !g.More {
			break
		}
		query = "more:" + strconv.Itoa(g.Rows)
	}
	if seen != rows*4 {
		t.Fatalf("got %d cells, want %d", seen, rows*4)
	}
}

func TestPlainWorksheetXML(t *testing.T) {
	for _, tt := range []struct {
		name, xml string
	}{
		{"formula", "<x:c><x:f  t='shared'>A1</x:f></x:c>"},
		{"style", "<x:c\n\ts \t= '2'/>"},
		{"prefixed style", "<x:row x:s\n = '1' />"},
		{"columns", "<x:cols><x:col width='20'/></x:cols>"},
		{"default width", "<x:sheetFormatPr defaultColWidth = '15'/>"},
		{"base width", "<x:sheetFormatPr baseColWidth = '8'/>"},
		{"freeze", "<x:pane   state='frozen' />"},
		{"merge", "<x:mergeCells><x:mergeCell ref='A1:B1' /></x:mergeCells>"},
	} {
		t.Run(tt.name, func(t *testing.T) {
			data := `<x:worksheet xmlns:x="http://schemas.openxmlformats.org/spreadsheetml/2006/main">` + tt.xml + "</x:worksheet>"
			if plainWorksheet([]byte(data)) {
				t.Fatal("metadata requires the detailed path")
			}
		})
	}
}

func BenchmarkPlainWorksheetPreview(b *testing.B) {
	for _, rows := range []int{12000, 60000} {
		b.Run(strconv.Itoa(rows), func(b *testing.B) {
			data := plainWorkbook(b, rows)
			b.ReportAllocs()
			for b.Loop() {
				request, closeDoc := Open("table.xlsx", data)
				_, err := request(b.Context(), "sheet:0")
				closeDoc()
				if err != nil {
					b.Fatal(err)
				}
			}
		})
	}
}
