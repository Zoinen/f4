//go:build extralite

package panel

import (
	"cmp"
	"strings"
	"unicode"
	"unicode/utf8"

	"github.com/unxed/f4/vfs"
)

// The extra-lite profile (unxed/f4#1671) does not link golang.org/x/text/
// collate, whose tables are about 1.2 MB. This comparer keeps what the panels
// depend on: the order of the root collation for the characters that occur in
// file names -- white space, then punctuation and symbols in the order of the
// Unicode collation table, then digits, then letters -- case-insensitively,
// and the exact string as the last tie-break. Letters are ordered by their
// lower-case code point, which is the collation order within one script and
// puts scripts in code-point order (Latin, Greek, Cyrillic...), as the root
// collation does for these; accented Latin letters are not folded onto their
// base letters, which the full collation does.

// punctuationOrder is the root collation order of the ASCII punctuation and
// symbols; a character not listed sorts after them, by code point.
const punctuationOrder = "_-,;:!?.'\"()[]{}@*/\\&#%`^+<=>|~$"

func nameRank(r rune) (class int, key rune) {
	switch {
	case unicode.IsSpace(r):
		return 0, r
	case unicode.IsDigit(r):
		return 3, r
	case unicode.IsLetter(r):
		return 4, unicode.ToLower(r)
	}
	if i := strings.IndexRune(punctuationOrder, r); i >= 0 {
		return 1, rune(i)
	}
	return 2, r
}

func compareUnicodeText(a, b string) int {
	for len(a) > 0 && len(b) > 0 {
		ra, na := utf8.DecodeRuneInString(a)
		rb, nb := utf8.DecodeRuneInString(b)
		ca, ka := nameRank(ra)
		cb, kb := nameRank(rb)
		if ca != cb {
			return cmp.Compare(ca, cb)
		}
		if ka != kb {
			return cmp.Compare(ka, kb)
		}
		a, b = a[na:], b[nb:]
	}
	return cmp.Compare(len(a), len(b))
}

// Encode the same class and code point as compareUnicodeText, without
// linking the full Unicode collation tables in extra-lite builds.
type nameKeyBuilder struct {
	numeric, ascii bool
	scratch        []byte
	keyBytes       []byte
}

func newNameKeyBuilder(numeric, ascii bool) *nameKeyBuilder {
	return &nameKeyBuilder{numeric: numeric, ascii: ascii}
}

func (b *nameKeyBuilder) key(name string) string {
	if b.numeric {
		b.scratch, _ = vfs.AppendNumericNameKey(b.scratch[:0], name)
		if b.ascii {
			return string(b.scratch)
		}
		name = string(b.scratch)
	}
	b.keyBytes = b.keyBytes[:0]
	for _, r := range name {
		class, key := nameRank(r)
		b.keyBytes = utf8.AppendRune(append(b.keyBytes, "01234"[class]), key)
	}
	return string(b.keyBytes)
}
