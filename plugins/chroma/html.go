package chroma

import (
	"strings"

	"github.com/alecthomas/chroma/v2"
	"github.com/alecthomas/chroma/v2/lexers"
)

// Only rule names cross a line boundary. Keeping a LexerState would retain
// the whole input, and its mutable stack could not be reused after an edit.
type htmlState struct {
	markup, embedded string
}

func (s htmlState) size() int { return len(s.markup) + len(s.embedded) }

// Chroma accepts one initial state, but a CSS declaration, for example,
// can be several pushes deep. A zero-width entry rule restores the stack
// and gives us the state to snapshot after the iterator is exhausted.
// Each highlighter owns its lexers and serializes calls under its cache lock.
type lineLexer struct {
	lexer  chroma.Lexer
	resume string
	active *chroma.LexerState
}

func newLineLexer(name string, extend func(chroma.Rules)) *lineLexer {
	source := lexers.Get(name).(*chroma.RegexLexer)
	l := &lineLexer{}
	l.lexer = chroma.Coalesce(chroma.MustNewLexer(source.Config(), func() chroma.Rules {
		rules := source.MustRules().Clone()
		extend(rules)
		rules["f4-line"] = []chroma.Rule{chroma.Default(chroma.MutatorFunc(func(s *chroma.LexerState) error {
			s.Stack[0] = "root"
			// A second entry is Chroma recovering from an invalid newline.
			if l.active == nil {
				s.Stack = append(s.Stack, strings.Fields(l.resume)...)
				l.active = s
			}
			return nil
		}))}
		return rules
	}).SetRegistry(lexers.GlobalLexerRegistry))
	return l
}

func (l *lineLexer) tokens(text, prev string) ([]chroma.Token, string, error) {
	if text == "" {
		return nil, prev, nil
	}
	l.resume = prev
	tokens, err := chroma.Tokenise(l.lexer, &chroma.TokeniseOptions{State: "f4-line", Nested: true}, text)
	var next string
	// Bound saved state even for unfinished, arbitrarily nested input.
	if l.active != nil && len(l.active.Stack) > 1 && len(l.active.Stack) <= 64 {
		next = strings.Join(l.active.Stack[1:], " ")
	}
	l.resume, l.active = "", nil
	return tokens, next, err
}

type htmlLexer struct {
	markup   *lineLexer
	embedded string
}

func newHTMLLexer() *htmlLexer {
	h := &htmlLexer{}
	h.markup = newLineLexer("html", func(rules chroma.Rules) {
		// Do not let an unfinished quote fall through to Chroma's
		// unquoted attribute rule, even if the value contains a '>'.
		for _, quote := range []string{`"`, "'"} {
			name := "f4-attr-" + quote
			rules["attr"] = append([]chroma.Rule{
				{Pattern: quote, Type: chroma.String, Mutator: chroma.Push(name)},
			}, rules["attr"]...)
			rules[name] = []chroma.Rule{
				{Pattern: quote, Type: chroma.String, Mutator: chroma.Pop(2)},
				{Pattern: "[^" + quote + "]+", Type: chroma.String},
			}
		}
		h.embed(rules, "script", newLineLexer("javascript", scriptRules))
		h.embed(rules, "style", newLineLexer("css", styleRules))
	})
	return h
}

func (h *htmlLexer) tokens(text string, prev htmlState) ([]chroma.Token, htmlState, error) {
	h.embedded = prev.embedded
	tokens, markup, err := h.markup.tokens(text, prev.markup)
	return tokens, htmlState{markup: markup, embedded: h.embedded}, err
}

// The stock HTML rules delegate only when the closing tag is in the same
// input string. Keep Chroma's tag recognition, and also delegate at EOL.
func (h *htmlLexer) embed(rules chroma.Rules, tag string, body *lineLexer) {
	state := tag + "-content"
	closeTag := rules[state][0]
	closeTag.Mutator = chroma.Mutators(closeTag.Mutator, chroma.MutatorFunc(func(*chroma.LexerState) error {
		h.embedded = ""
		return nil
	}))
	content := chroma.Rule{
		Pattern: `.+?(?=<\s*/\s*` + tag + `\s*>|\z)`,
		Type: chroma.EmitterFunc(func(groups []string, _ *chroma.LexerState) chroma.Iterator {
			tokens, next, err := body.tokens(groups[0], h.embedded)
			if err != nil {
				return chroma.Literator(chroma.Token{Type: chroma.Text, Value: groups[0]})
			}
			h.embedded = next
			return chroma.Literator(tokens...)
		}),
	}
	rules[state] = []chroma.Rule{closeTag, content}
}

// Map web-specific tokens onto the current theme's existing syntax colors.
// Keep the cached tokens intact and the other language palettes unchanged.
func htmlSyntaxType(tokens []chroma.Token, i int) chroma.TokenType {
	kind := tokens[i].Type
	switch kind {
	case chroma.NameTag:
		return chroma.Keyword
	case chroma.NameAttribute, chroma.NameClass, chroma.NameNamespace, chroma.NameBuiltin, chroma.NameVariable:
		return chroma.NameFunction
	case chroma.NameEntity, chroma.NameDecorator, chroma.KeywordType:
		return chroma.Number
	case chroma.KeywordConstant:
		return chroma.String
	case chroma.NameOther:
		// JavaScript uses NameOther for both calls and ordinary identifiers.
		if i+1 < len(tokens) && strings.HasPrefix(tokens[i+1].Value, "(") {
			return chroma.NameFunction
		}
	}
	return kind
}

func scriptRules(rules chroma.Rules) {
	rules["commentsandwhitespace"] = append([]chroma.Rule{
		{Pattern: `//[^\n]*`, Type: chroma.CommentSingle},
	}, rules["commentsandwhitespace"]...)
	blockComments(rules, "commentsandwhitespace")
}

func styleRules(rules chroma.Rules) {
	blockComments(rules, "basics", "content", "value-start", "function-start", "atparenthesis")
}

// The built-in block comment regexes require both delimiters at once.
func blockComments(rules chroma.Rules, states ...string) {
	for _, name := range states {
		rules[name] = append([]chroma.Rule{
			{Pattern: `/\*`, Type: chroma.CommentMultiline, Mutator: chroma.Push("f4-comment")},
		}, rules[name]...)
	}
	rules["f4-comment"] = []chroma.Rule{
		{Pattern: `\*/`, Type: chroma.CommentMultiline, Mutator: chroma.Pop(1)},
		{Pattern: `[^*]+|\*`, Type: chroma.CommentMultiline},
	}
}
