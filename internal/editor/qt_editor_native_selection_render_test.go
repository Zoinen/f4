package editor

import (
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/plugins/chroma"
	"github.com/unxed/vtui"
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"testing"
)

func TestNativeEditorSelectionUsesStableRowsAndScalarOverlayState(t *testing.T) {
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	oldSelected := vtui.Palette[vtui.ColDialogEditSelected]
	vtui.Palette[vtui.ColDialogEditSelected] = vtui.SetRGBBack(vtui.SetRGBFore(0, 0xffffff), 0x3b6290)
	defer func() { vtui.Palette[vtui.ColDialogEditSelected] = oldSelected }()
	check := func(t *testing.T, data []byte) {
		editor := NewEditorView(piecetable.New(data), nil, "selection.bin")
		defer editor.Close()
		editor.Highlighter = nil
		editor.SetPosition(0, 0, 79, 24)
		editor.NativeViewportColumns = 302
		editor.NativeViewportRows = 46
		editor.NativeViewportRevision = 1
		editor.SetVisible(true)
		editor.SetFocus(true)
		editor.EnsureEngineWidth()
		window := editor.semanticWindowMetadata()
		if !window.Ready {
			t.Fatal("initial window is not ready")
		}
		plain := semanticStyledEditorWindowRows(editor, window, editor.viewportWidth())
		var plainNode map[string]any
		if os.Getenv("F4_TEST_NATIVE_SURFACE_DUMP") != "" {
			plainNode = editor.SemanticNode(nil)
		}
		editor.SelActive = true
		editor.SelAnchorOffset = editor.Li.GetLineOffset(5) + 8
		editor.CursorLine, editor.CursorPos = 2, 2
		if len(data) > 3054 && string(data[:2]) == "MZ" {
			editor.SelAnchorOffset = 3054
			editor.CursorPos = 15
		}
		window = editor.semanticWindowMetadata()
		selected := semanticStyledEditorWindowRows(editor, window, editor.viewportWidth())
		if !reflect.DeepEqual(selected, plain) {
			t.Fatal("stream selection mutated immutable native base rows")
		}
		for _, row := range selected {
			for _, run := range row.Runs {
				if run.Background == "#3b6290" {
					t.Fatalf("stream selection leaked into base row %d: %+v", row.VisualRow, row.Runs)
				}
			}
		}
		selectedNode := editor.SemanticNode(nil)
		anchorRow, anchorColumn := editor.Engine.LogicalToVisual(editor.SelAnchorOffset)
		focusOffset := editor.Li.GetLineOffset(editor.CursorLine) + editor.CursorPos
		focusRow, focusColumn := editor.Engine.LogicalToVisual(focusOffset)
		if !semantic.Bool(selectedNode["selection"]) ||
			semantic.Int64(selectedNode["selectionAnchorRow"]) != int64(anchorRow) ||
			semantic.Int(selectedNode["selectionAnchorColumn"]) != anchorColumn ||
			semantic.Int64(selectedNode["cursorAbsoluteRow"]) != int64(focusRow) ||
			semantic.Int(selectedNode["cursorAbsoluteColumn"]) != focusColumn ||
			semantic.String(selectedNode["selectionForeground"]) != "#ffffff" ||
			semantic.String(selectedNode["selectionBackground"]) != "#3b6290" {
			t.Fatalf("selection overlay state lost projection geometry/style: %#v", selectedNode)
		}
		beforeKey := semantic.String(selectedNode["windowContentKey"])
		lineLength := editor.GetLineLength(editor.CursorLine)
		if editor.CursorPos < lineLength {
			editor.CursorPos++
		} else if editor.CursorPos > 0 {
			editor.CursorPos--
		}
		shiftedNode := editor.SemanticNode(nil)
		if semantic.String(shiftedNode["windowContentKey"]) != beforeKey ||
			!reflect.DeepEqual(semantic.AppMapSlice(shiftedNode["windowRows"]),
				semantic.AppMapSlice(selectedNode["windowRows"])) {
			t.Fatal("moving a stream-selection endpoint rebuilt base rows")
		}
		if directory := os.Getenv("F4_TEST_NATIVE_SURFACE_DUMP"); directory != "" {
			encoded, err := json.Marshal(map[string]any{"plain": plainNode, "selected": selectedNode})
			if err != nil {
				t.Fatal(err)
			}
			path := filepath.Join(directory, strings.ReplaceAll(t.Name(), "/", "-")+".json")
			if err := os.WriteFile(path, encoded, 0600); err != nil {
				t.Fatal(err)
			}
		}
	}
	t.Run("ordinary", func(t *testing.T) {
		check(t, []byte(strings.Repeat("alpha beta gamma delta\n", 120)))
	})
	t.Run("binary", func(t *testing.T) {
		data, err := os.ReadFile(`C:\Windows\pyw.exe`)
		if err != nil {
			data = make([]byte, 8192)
			copy(data, []byte("MZ"))
		}
		check(t, data)
	})
}

func TestNativeEditorRectangularSelectionStaysInBaseRows(t *testing.T) {
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	editor := NewEditorView(piecetable.New([]byte("alpha\nbeta\n")), nil, "rect.txt")
	defer editor.Close()
	editor.Highlighter = nil
	editor.SetPosition(0, 0, 39, 8)
	editor.NativeViewportColumns, editor.NativeViewportRows = 40, 8
	editor.SetVisible(true)
	editor.RectSelActive = true
	editor.rectSelStartLine, editor.rectSelStartCol = 0, 1
	editor.CursorLine, editor.CursorPos = 1, 3
	editor.EnsureEngineWidth()
	rows := semanticStyledEditorWindowRows(editor, editor.semanticWindowMetadata(), 40)
	selectedBackground := semantic.SemanticAttrColor(vtui.Palette[vtui.ColDialogEditSelected], false)
	found := false
	for _, row := range rows {
		for _, run := range row.Runs {
			found = found || run.Background == selectedBackground
		}
	}
	if !found {
		t.Fatal("rectangular selection lost its row-painted styling")
	}
	if semantic.Bool(editor.SemanticNode(nil)["selection"]) {
		t.Fatal("rectangular selection also enabled the stream overlay")
	}
}

func TestNativeEditorProjectionPreservesStyledRows(t *testing.T) {
	// Native base rows keep all source identities, projected cells and
	// non-stream-selection attributes deterministic across projection modes.
	snapshots := map[string]string{
		"text": "a39623d75e2ff406faf9d3b7a1c96463570f9f3ae2ba86e8d96b9c97de13c964",
		// TextRowModel includes the empty terminal command separator in its JSON shape.
		"wrap":         "249c02043db228a8e5588ebc9db6b94c9719cd31a0bf6029aa507e7d133643a6",
		"syntax":       "8c52c5489f53483dcb562e9b89905ddd6572f5c068902bbfb0706f03855b1e76",
		"crosshair":    "5b98efc001be552334dd01eb7262a565a961cf687e0123155baa886f3395aa78",
		"whitespace":   "9da14e4b3d8ad047363d93c34c4b2297c72aeb32c969ad4acbeef44f9f8bc886",
		"autocomplete": "8a9cfc332d3d7c64562615a7adc878e8452122e16b7ac7e7557258302bebaef4",
		"hex":          "353f6f1a95699fbf3ff7a487ff63d877cdfa5467b0bcca41bdea3e2b16b3864e",
		"decode":       "04e18d7392902685e53992f30e5eabdba192f6f950cc92095bffc9a104579192",
	}
	oldConfig := config.App
	defer func() { config.App = oldConfig }()
	config.App.EditorMarkOccurrences = false // This snapshot covers base text styling.
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	for _, mode := range []string{"text", "wrap", "syntax", "crosshair", "whitespace", "autocomplete", "hex", "decode"} {
		t.Run(mode, func(t *testing.T) {
			config.App.EditorCrosshair = mode == "crosshair"
			config.App.EditorCrossMode = config.ColorerCrossBoth
			data := []byte(strings.Repeat("func main() {\tprintln(\"wide界 é\") }\n\xff\xfe middle\tend\n\n", 12))
			editor := NewEditorView(piecetable.New(data), nil, "projection.go")
			defer editor.Close()
			editor.Highlighter = nil
			if mode == "syntax" || mode == "crosshair" {
				editor.Highlighter = (&chroma.ChromaProvider{}).Create("projection.go", "")
			}
			editor.SetPosition(0, 0, 79, 12)
			editor.NativeViewportColumns = 34
			editor.NativeViewportRows = 10
			editor.NativeViewportRevision = 1
			editor.SetVisible(true)
			editor.SetFocus(true)
			editor.WordWrap = mode == "wrap"
			editor.ShowWhitespaces = mode == "whitespace"
			editor.HexMode = mode == "hex"
			editor.DecodeMode = mode == "decode"
			editor.CursorLine, editor.CursorPos = 3, 5
			editor.SelActive, editor.SelAnchorOffset = true, 8
			if mode == "autocomplete" {
				editor.acEnabled = true
				editor.acMatches = []string{"println"}
				editor.acPrefix = "pr"
			}
			editor.EnsureEngineWidth()
			window := editor.semanticWindowMetadata()
			rows := semanticRenderStyledEditorWindowRows(editor, window, editor.viewportWidth())
			encoded, err := json.Marshal(rows)
			if err != nil {
				t.Fatal(err)
			}
			got := fmt.Sprintf("%x", sha256.Sum256(encoded))
			if got != snapshots[mode] {
				t.Fatalf("styled row snapshot changed: got %s, want %s", got, snapshots[mode])
			}
			if len(rows) == 0 {
				t.Fatal("no styled rows")
			}
		})
	}
}

func BenchmarkNativeEditorRowProjection(b *testing.B) {
	vtui.SetDefaultPalette()
	theme.SetDefaultF4Palette()
	editor := NewEditorView(piecetable.New([]byte(strings.Repeat(
		"alpha beta gamma delta epsilon\twide界\n", 1000))), nil, "projection.txt")
	defer editor.Close()
	editor.Highlighter = nil
	editor.SetPosition(0, 0, 79, 24)
	editor.NativeViewportColumns = 302
	editor.NativeViewportRows = 46
	editor.NativeViewportRevision = 1
	editor.ScrollTopRow = 500
	editor.SetVisible(true)
	editor.EnsureEngineWidth()
	window := editor.semanticWindowMetadata()
	width := editor.viewportWidth()
	b.Run("direct", func(b *testing.B) {
		for index := 0; index < b.N; index++ {
			_ = semanticRenderStyledEditorWindowRows(editor, window, width)
		}
	})
	b.Run("temporary-screen", func(b *testing.B) {
		for index := 0; index < b.N; index++ {
			rendered := semantic.SemanticRenderSurface(editor.X1, editor.Y1+1,
				editor.X1+width-1, editor.Y1+len(window.Rows), func(scr *vtui.ScreenBuf) {
					editor.projectTextRows(int(window.Start), width, len(window.Rows),
						editor.textProjectionStyle(), func(row editorProjectedTextRow) {
							scr.Write(editor.X1, editor.Y1+1+row.visualRow-int(window.Start), row.cells)
						})
				})
			if len(rendered.Rows) != len(window.Rows) {
				b.Fatal("temporary screen lost rows")
			}
		}
	})
}
