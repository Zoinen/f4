package chroma

import (
	"container/list"
	"path/filepath"
	"strings"
	"sync"

	"github.com/alecthomas/chroma/v2"
	"github.com/alecthomas/chroma/v2/lexers"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// Plugin is the internal plugin wrapper for the Chroma syntax highlighter.
type Plugin struct{}

func (p *Plugin) Init(api vfs.HostAPI) error {
	api.RegisterHighlighter(&ChromaProvider{})
	return nil
}

func (p *Plugin) Close() error    { return nil }
func (p *Plugin) GetName() string { return "Internal Syntax Highlighter (Chroma)" }

// syntaxSlots links Chroma token types to f4 theme color slots (f4#1470).
// The actual RGB value for each slot lives in vtui.Palette and is resolved
// at call time (see GetSyntaxAttr/SyntaxMap), so it tracks whichever f4
// theme is active (internal/theme) instead of being a fixed palette baked
// into this plugin — exactly like the rest of f4's themed UI elements.
var syntaxSlots = map[chroma.TokenType]int{
	chroma.Comment:        theme.ColEditorSyntaxComment,
	chroma.Keyword:        theme.ColEditorSyntaxKeyword,
	chroma.String:         theme.ColEditorSyntaxString,
	chroma.Number:         theme.ColEditorSyntaxNumber,
	chroma.Operator:       theme.ColEditorSyntaxOperator,
	chroma.NameFunction:   theme.ColEditorSyntaxFunction,
	chroma.NameVariable:   theme.ColEditorSyntaxVariable,
	chroma.GenericHeading: theme.ColEditorSyntaxHeading,
}

// SyntaxMap returns the current token-type -> RGB color mapping, read live
// from the active f4 theme's palette (vtui.Palette). It replaces the old
// hardcoded package-level map of the same name: callers that want "the
// current syntax colors" get exactly that, including right after a theme
// switch, without needing to restart f4.
func SyntaxMap() map[chroma.TokenType]uint32 {
	m := make(map[chroma.TokenType]uint32, len(syntaxSlots))
	for t, idx := range syntaxSlots {
		m[t] = vtui.GetRGBFore(vtui.Palette[idx])
	}
	return m
}

// GetSyntaxAttr returns vtui attributes for a specific token type, using
// whichever color the active f4 theme currently assigns to that token's
// slot (see syntaxSlots).
func GetSyntaxAttr(t chroma.TokenType, baseAttr uint64) uint64 {
	for t != chroma.None {
		if idx, ok := syntaxSlots[t]; ok {
			return vtui.SetRGBFore(baseAttr, vtui.GetRGBFore(vtui.Palette[idx]))
		}
		p := t.Parent()
		if p == t {
			break
		}
		t = p
	}
	return baseAttr
}

// ChromaProvider implements vtui.HighlighterProvider using the chroma library.
type ChromaProvider struct{}

func (p *ChromaProvider) Name() string { return "Chroma" }

func (p *ChromaProvider) Match(filename string, content string) bool {
	return matchLexer(filename) != nil || lexers.Analyse(content) != nil
}

// extraFilenames are file names none of Chroma's lexers claims, and the lexer
// that reads them. AutoLISP's .lsp is Lisp (f4#2393).
var extraFilenames = []struct{ glob, lexer string }{
	{"*.lsp", "Common Lisp"},
}

// matchLexer is lexers.Match, then extraFilenames, matched case-insensitively.
func matchLexer(filename string) chroma.Lexer {
	if lexer := matchFilename(filename); lexer != nil {
		return lexer
	}
	name := strings.ToLower(filepath.Base(filename))
	for _, extra := range extraFilenames {
		if ok, _ := filepath.Match(extra.glob, name); ok {
			return lexers.Get(extra.lexer)
		}
	}
	return nil
}

func (p *ChromaProvider) Create(filename string, content string) vtui.Highlighter {
	lexer := matchLexer(filename)
	if lexer == nil {
		lexer = lexers.Analyse(content)
	}
	if lexer == nil {
		lexer = lexers.Fallback
	}
	h := &ChromaHighlighter{lexer: chroma.Coalesce(lexer)}
	if lexer.Config().Name == "HTML" {
		h.html = newHTMLLexer()
	}
	return h
}

func matchFilename(filename string) chroma.Lexer {
	switch strings.ToLower(filepath.Ext(filename)) {
	case ".html", ".htm", ".xhtml":
		return lexers.Get("html")
	case ".m3u", ".m3u8":
		return playlistLexer
	default:
		return lexers.Match(filename)
	}
}

// ChromaHighlighter implements vtui.Highlighter.
type ChromaHighlighter struct {
	lexer      chroma.Lexer
	html       *htmlLexer
	mu         sync.Mutex
	cache      map[lineKey]*list.Element
	order      list.List
	cacheBytes int
}

type lineKey struct {
	text  string
	state htmlState
}

type cachedLine struct {
	key    lineKey
	tokens []chroma.Token
	next   htmlState
	bytes  int
}

func (c *ChromaHighlighter) tokens(key lineKey) (cachedLine, error) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if entry := c.cache[key]; entry != nil {
		c.order.MoveToFront(entry)
		return entry.Value.(cachedLine), nil
	}
	line := cachedLine{key: key}
	var err error
	if c.html != nil {
		line.tokens, line.next, err = c.html.tokens(key.text, key.state)
	} else {
		line.tokens, err = chroma.Tokenise(c.lexer, nil, key.text)
	}
	if err != nil {
		return cachedLine{}, err
	}
	line.bytes = len(key.text) + key.state.size() + line.next.size() + 128 + len(line.tokens)*32
	for _, token := range line.tokens {
		line.bytes += len(token.Value)
	}
	const budget = 4 * 1024 * 1024
	if line.bytes > budget {
		return line, nil
	}
	if c.cache == nil {
		c.cache = make(map[lineKey]*list.Element)
	}
	for c.order.Len() >= 2048 || c.cacheBytes+line.bytes > budget {
		old := c.order.Back()
		value := old.Value.(cachedLine)
		delete(c.cache, value.key)
		c.cacheBytes -= value.bytes
		c.order.Remove(old)
	}
	c.cache[key] = c.order.PushFront(line)
	c.cacheBytes += line.bytes
	return line, nil
}

// Only HTML needs the editor's background walk to restore context after jumps.
func (c *ChromaHighlighter) StateIndependent() bool { return c.html == nil }

func (c *ChromaHighlighter) Highlight(line string, prevState any, baseAttr uint64) ([]uint64, any) {
	state, _ := prevState.(htmlState)
	result, err := c.tokens(lineKey{text: line, state: state})
	if err != nil {
		return nil, nil
	}

	var attrs []uint64
	for i, token := range result.tokens {
		kind := token.Type
		if c.html != nil {
			kind = htmlSyntaxType(result.tokens, i)
		}
		attr := GetSyntaxAttr(kind, baseAttr)
		for range token.Value {
			attrs = append(attrs, attr)
		}
	}
	if result.next != (htmlState{}) {
		return attrs, result.next
	}
	return attrs, nil
}
