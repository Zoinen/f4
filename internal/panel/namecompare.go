//go:build !extralite

package panel

import (
	"sync"

	"github.com/unxed/f4/vfs"
	"golang.org/x/text/collate"
	"golang.org/x/text/language"
)

// A collator reuses iterator state. Independent workers must not share it.
var panelNameCollators = sync.Pool{New: func() any {
	return collate.New(language.Und, collate.IgnoreCase)
}}

func compareUnicodeText(a, b string) int {
	c := panelNameCollators.Get().(*collate.Collator)
	n := c.CompareString(a, b)
	panelNameCollators.Put(c)
	return n
}

// nameKeyBuilder belongs to one worker. A mixed-language listing collates
// every key, including ASCII names, so all keys use the same alphabet.
type nameKeyBuilder struct {
	numeric  bool
	collator *collate.Collator
	buffer   collate.Buffer
	scratch  []byte
}

func newNameKeyBuilder(numeric, ascii bool) *nameKeyBuilder {
	b := &nameKeyBuilder{numeric: numeric}
	if !numeric || !ascii {
		b.collator = collate.New(language.Und, collate.IgnoreCase)
	}
	return b
}

func (b *nameKeyBuilder) key(name string) string {
	if !b.numeric {
		key := string(b.collator.KeyFromString(&b.buffer, name))
		b.buffer.Reset()
		return key
	}
	b.scratch, _ = vfs.AppendNumericNameKey(b.scratch[:0], name)
	if b.collator == nil {
		return string(b.scratch)
	}
	key := string(b.collator.Key(&b.buffer, b.scratch))
	b.buffer.Reset()
	return key
}
