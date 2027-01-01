package office

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"image/png"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"testing"

	"github.com/xuri/excelize/v2"
)

// Use the versioned fixtures already included with the pinned Ivy module.
// This exercises real Office binaries without redistributing test documents.
func fixture(t *testing.T, format, file string) []byte {
	t.Helper()
	root, err := exec.CommandContext(t.Context(), "go", "list", "-m", "-f", "{{.Dir}}", "github.com/xo/ivy").Output()
	if err != nil {
		t.Fatal(err)
	}
	data, err := os.ReadFile(filepath.Join(strings.TrimSpace(string(root)), format, "testdata", file))
	if err != nil {
		t.Fatal(err)
	}
	return data
}

func TestPageRendering(t *testing.T) {
	for _, test := range []struct{ format, file string }{
		{"msdoc", "text.doc"}, {"docx", "sample.docx"}, {"msxls", "sheet.xls"}, {"xlsx", "chart-treemap.xlsx"},
	} {
		t.Run(test.file, func(t *testing.T) {
			data := fixture(t, test.format, test.file)
			thumbnail, err := Thumbnail(t.Context(), test.file, data)
			if err != nil {
				t.Fatal(err)
			}
			preview, err := png.DecodeConfig(bytes.NewReader(thumbnail))
			if err != nil || preview.Width != 512 || preview.Height != 640 {
				t.Fatalf("invalid first page: %v, %v", preview, err)
			}
			request, closeDoc := Open(test.file, data)
			defer closeDoc()
			page, err := request(t.Context(), "page:0")
			if err != nil || !bytes.HasPrefix(page, []byte("%PDF-")) {
				t.Fatalf("invalid page, %d bytes, %v", len(page), err)
			}
			count, err := request(t.Context(), "count")
			n, parseErr := strconv.Atoi(string(count))
			if err != nil || parseErr != nil || n < 1 {
				t.Fatalf("count %q: %v", count, err)
			}
			if _, err := request(t.Context(), "page:"+strconv.Itoa(n)); err == nil {
				t.Fatal("read beyond last page")
			}
			img, err := request(t.Context(), "image:0")
			if err != nil {
				t.Fatal(err)
			}
			cfg, err := png.DecodeConfig(bytes.NewReader(img))
			if err != nil || cfg.Width < 1 || cfg.Height < 1 {
				t.Fatalf("invalid PNG fallback: %v", err)
			}
			t.Logf("%d pages, first PDF %d bytes, fallback %dx%d", n, len(page), cfg.Width, cfg.Height)
		})
	}
}

func TestLegacyGrid(t *testing.T) {
	request, closeDoc := Open("Numbers.XLS", fixture(t, "msxls", "sheet.xls"))
	defer closeDoc()
	first, err := request(t.Context(), "sheet:0")
	if err != nil {
		t.Fatal(err)
	}
	var g grid
	if err := json.Unmarshal(first, &g); err != nil {
		t.Fatal(err)
	}
	if strings.Join(g.Sheets, ",") != "Numbers,Second" || len(g.Merges) == 0 {
		t.Fatalf("sheets %v, merges %v", g.Sheets, g.Merges)
	}
	for _, value := range []string{"Name", "3.14159", "4.14159", "25.00%", "2023-03-15", "one!", "TRUE", "Merged across"} {
		if !bytes.Contains(first, []byte(value)) {
			t.Errorf("missing %q in %s", value, first)
		}
	}
	second, err := request(t.Context(), "sheet:1")
	if err != nil || bytes.Equal(first, second) {
		t.Fatalf("second sheet: %v", err)
	}
	if _, err := request(t.Context(), "sheet:2"); err == nil {
		t.Fatal("read beyond last sheet")
	}
}

func TestModernGrid(t *testing.T) {
	book := excelize.NewFile()
	defer book.Close()
	check := func(err error) {
		t.Helper()
		if err != nil {
			t.Fatal(err)
		}
	}
	_, err := book.NewSheet("Details")
	check(err)
	check(book.SetCellValue("Sheet1", "A1", "Formatted title"))
	styleID, err := book.NewStyle(&excelize.Style{Font: &excelize.Font{Bold: true, Color: "FF1100"}})
	check(err)
	check(book.SetCellStyle("Sheet1", "A1", "B1", styleID))
	check(book.MergeCell("Sheet1", "A1", "B1"))
	check(book.SetPanes("Sheet1", &excelize.Panes{Freeze: true, YSplit: 1, TopLeftCell: "A2", ActivePane: "bottomLeft"}))
	check(book.SetCellFormula("Sheet1", "A2", "SUM(B2:C2)"))
	check(book.SetCellValue("Sheet1", "C2", 12))
	check(book.SetCellValue("Details", "F5", "✓"))
	buf, err := book.WriteToBuffer()
	check(err)
	request, closeDoc := Open("book.XLSX", buf.Bytes())
	defer closeDoc()
	data, err := request(t.Context(), "sheet:0")
	check(err)
	var g grid
	check(json.Unmarshal(data, &g))
	if len(g.Sheets) != 2 || g.FreezeRows != 1 || !g.Styles[styleID].Bold || len(g.Merges) != 1 ||
		g.Merges[0] != [4]int{0, 0, 0, 1} || !bytes.Contains(data, []byte("SUM(B2:C2)")) {
		t.Fatalf("missing grid metadata: %s", data)
	}
	data, err = request(t.Context(), "sheet:1")
	check(err)
	if !bytes.Contains(data, []byte("✓")) {
		t.Fatalf("missing Unicode: %s", data)
	}
}

func TestOfficeProgressiveWorksheet(t *testing.T) {
	book := excelize.NewFile()
	defer book.Close()
	if _, err := book.NewSheet("Summary"); err != nil {
		t.Fatal(err)
	}
	if err := book.SetCellFormula("Summary", "A1", "SUM(Sheet1!A1:A8400)"); err != nil {
		t.Fatal(err)
	}
	if err := book.MergeCell("Summary", "A1", "B1"); err != nil {
		t.Fatal(err)
	}
	writer, err := book.NewStreamWriter("Sheet1")
	if err != nil {
		t.Fatal(err)
	}
	const rowCount = 8400
	value := strings.Repeat("x", 1024)
	for r := 1; r <= rowCount; r++ {
		if err := writer.SetRow("A"+strconv.Itoa(r), []any{r, value}); err != nil {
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
	read, closeDoc := Open("large.xlsx", buf.Bytes())
	defer closeDoc()
	consumed := 0
	query := "sheet:0"
	for {
		data, err := read(t.Context(), query)
		if err != nil {
			t.Fatal(err)
		}
		var block grid
		if err := json.Unmarshal(data, &block); err != nil {
			t.Fatal(err)
		}
		if consumed == 0 && (!block.More || block.Rows > 256) {
			t.Fatalf("expected a short preview, got %d rows", block.Rows)
		}
		for i, c := range block.Cells {
			if c.R != consumed+i/2 || c.C != i%2 {
				t.Fatalf("out-of-order cell at %d,%d", c.R, c.C)
			}
		}
		consumed += len(block.Cells) / 2
		if block.Rows != consumed {
			t.Fatalf("incorrect cursor %d, want %d", block.Rows, consumed)
		}
		if !block.More {
			break
		}
		query = "more:" + strconv.Itoa(block.Rows)
	}
	if consumed != rowCount {
		t.Fatalf("expected %d rows, got %d", rowCount, consumed)
	}
	if _, err := read(t.Context(), query); err == nil {
		t.Fatal("reused a completed stream")
	}
	if _, err := read(t.Context(), "sheet:0"); err != nil {
		t.Fatal(err)
	}
	if _, err := read(t.Context(), "more:900"); err == nil {
		t.Fatal("accepted out-of-order rows")
	}
	data, err := read(t.Context(), "sheet:1")
	if err != nil {
		t.Fatal(err)
	}
	var summary grid
	if err := json.Unmarshal(data, &summary); err != nil {
		t.Fatal(err)
	}
	if len(summary.Merges) != 1 || len(summary.Cells) == 0 || summary.Cells[0].F != "SUM(Sheet1!A1:A8400)" {
		t.Fatalf("lost summary metadata beside a large sheet: %s", data)
	}
}

func TestInvalidRequests(t *testing.T) {
	for _, name := range []string{"file.doc", "file.docx", "file.xls", "file.xlsx", "other"} {
		request, closeDoc := Open(name, []byte("malformed"))
		for _, q := range []string{"count", "sheet:0", "sheet:-1", "page:0", "page:1000001", "../../file", "image:1"} {
			if _, err := request(t.Context(), q); err == nil {
				t.Errorf("%s accepted %q", name, q)
			}
		}
		ctx, cancel := context.WithCancel(t.Context())
		cancel()
		if _, err := request(ctx, "page:0"); !errors.Is(err, context.Canceled) {
			t.Errorf("cancellation: %v", err)
		}
		closeDoc()
	}
}
