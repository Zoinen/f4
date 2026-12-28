package chroma

import (
	"strings"
	"testing"
	"unicode/utf8"

	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/vtui"
)

func TestHTMLHighlight(t *testing.T) {
	applyStyle(t, "Modern")
	base := vtui.Palette[theme.ColEditorText]
	h := (&ChromaProvider{}).Create("index.html", "")
	for _, tt := range []struct {
		name   string
		lines  []string
		colors map[string]int
	}{
		{
			name:  "tags attributes and entities",
			lines: []string{`<article id=demo aria-label="Текст">Text &amp; more</article>`},
			colors: map[string]int{
				"article": theme.ColEditorSyntaxKeyword, "id": theme.ColEditorSyntaxFunction,
				"demo": theme.ColEditorSyntaxString, "aria-label": theme.ColEditorSyntaxFunction,
				"Текст": theme.ColEditorSyntaxString, "Text": theme.ColEditorText, "&amp;": theme.ColEditorSyntaxNumber,
			},
		},
		{
			name:  "stylesheet across lines",
			lines: []string{"<STYLE>", ".duo {", " color: #a4ecc8; margin: 12px; }"},
			colors: map[string]int{
				"color": theme.ColEditorSyntaxKeyword, "#a4ecc8": theme.ColEditorSyntaxNumber,
				"12": theme.ColEditorSyntaxNumber,
			},
		},
		{
			name:  "CSS selector and declaration in a media query",
			lines: []string{"<style>", "@media print {", ".review {", "/* hide", "when printing */ display: none; } }"},
			colors: map[string]int{
				"printing": theme.ColEditorSyntaxComment, "display": theme.ColEditorSyntaxKeyword,
				"none": theme.ColEditorSyntaxString,
			},
		},
		{
			name:  "comment and call in script",
			lines: []string{"<script>", "/* test", "call */ stamp(42); // end"},
			colors: map[string]int{
				"call": theme.ColEditorSyntaxComment, "stamp": theme.ColEditorSyntaxFunction,
				"42": theme.ColEditorSyntaxNumber, "end": theme.ColEditorSyntaxComment,
			},
		},
		{
			name:  "quoted attribute split across lines",
			lines: []string{`<div title="start`, `end > more" hidden>body</div>`},
			colors: map[string]int{
				"end > more": theme.ColEditorSyntaxString, "hidden": theme.ColEditorSyntaxFunction,
				"body": theme.ColEditorText,
			},
		},
		{
			name:  "script with attributes and markup in a string",
			lines: []string{"<script", " type='module'>", `const title = '<p>Привет</p>'; let n = 33;`},
			colors: map[string]int{
				"const": theme.ColEditorSyntaxKeyword, "<p>Привет</p>": theme.ColEditorSyntaxString,
				"let": theme.ColEditorSyntaxKeyword, "33": theme.ColEditorSyntaxNumber,
			},
		},
		{
			name:  "embedded languages ending mid-line",
			lines: []string{"<style>body {", "padding: 24px}</style><script>let n = 7</script><b>let</b>"},
			colors: map[string]int{
				"24": theme.ColEditorSyntaxNumber, "7": theme.ColEditorSyntaxNumber,
				"script": theme.ColEditorSyntaxKeyword, "let": theme.ColEditorSyntaxKeyword,
				"b": theme.ColEditorSyntaxKeyword,
			},
		},
		{
			name:  "markup in a comment cannot open a script",
			lines: []string{"<!--", "<script>", "let q = 12; --> <div>text</div>"},
			colors: map[string]int{
				"let": theme.ColEditorSyntaxComment, "div": theme.ColEditorSyntaxKeyword, "text": theme.ColEditorText,
			},
		},
		{
			name:   "closing tag restores plain text",
			lines:  []string{"<script>", "let n = 1", "</SCRIPT>const n = 42;"},
			colors: map[string]int{"const": theme.ColEditorText, "42": theme.ColEditorText},
		},
	} {
		t.Run(tt.name, func(t *testing.T) {
			var state any
			var attrs []uint64
			for _, line := range tt.lines {
				attrs, state = h.Highlight(line, state, base)
				if len(attrs) != utf8.RuneCountInString(line) {
					t.Fatalf("%q: got %d attributes", line, len(attrs))
				}
			}
			line := tt.lines[len(tt.lines)-1]
			for word, slot := range tt.colors {
				before, _, found := strings.Cut(line, word)
				if !found {
					t.Fatalf("missing test word %q", word)
				}
				start := utf8.RuneCountInString(before)
				want := vtui.GetRGBFore(vtui.Palette[slot])
				for _, attr := range attrs[start : start+utf8.RuneCountInString(word)] {
					if got := vtui.GetRGBFore(attr); got != want {
						t.Errorf("%q: foreground #%06x, want #%06x", word, got, want)
						break
					}
				}
			}
		})
	}
}

func TestHTMLCacheDependsOnContext(t *testing.T) {
	applyStyle(t, "Modern")
	h := (&ChromaProvider{}).Create("page.htm", "")
	base := vtui.Palette[theme.ColEditorText]
	const line = "const num = 42;\r\n"
	for range 2 {
		plain, _ := h.Highlight(line, nil, base)
		_, script := h.Highlight("<script>\r\n", nil, base)
		code, _ := h.Highlight(line, script, base)
		if plain[0] != base || vtui.GetRGBFore(code[0]) != vtui.GetRGBFore(vtui.Palette[theme.ColEditorSyntaxKeyword]) {
			t.Fatalf("same line in HTML and script has incorrect colors: %x, %x", plain[0], code[0])
		}
	}
}
