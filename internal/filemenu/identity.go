package filemenu

import (
	"crypto/sha256"
	"fmt"
	"strings"
)

func captionKey(path, label string) string {
	label = strings.ReplaceAll(label, "&&", "\x00")
	label = strings.ReplaceAll(label, "&", "")
	label = strings.ReplaceAll(label, "\x00", "&")
	label = strings.ToLower(strings.Join(strings.Fields(label), " "))
	return fmt.Sprintf("caption:%x", sha256.Sum256([]byte(path+"/"+label)))
}

// IdentifyFallback gives F4/desktop application entries stable source IDs.
// Shell entries already carry canonical identities from the native helper.
func IdentifyFallback(entries []Entry) []Entry {
	for i := range entries {
		e := &entries[i]
		if e.Key == "" && !e.Separator {
			e.Key = "f4:" + e.ID
		}
		e.Children = IdentifyFallback(e.Children)
	}
	return entries
}

// Disambiguate never treats a changing shell command number as a stable ID.
func disambiguate(entries []Entry) {
	counts := map[string]int{}
	var walk func([]Entry, func(*Entry))
	walk = func(es []Entry, fn func(*Entry)) {
		for i := range es {
			fn(&es[i])
			walk(es[i].Children, fn)
		}
	}
	walk(entries, func(e *Entry) {
		if !e.Separator {
			counts[e.Key]++
		}
	})
	walk(entries, func(e *Entry) {
		if counts[e.Key] > 1 {
			e.Key += ":" + captionKey("", e.Label)
			e.Weak = true
		}
	})
	counts = map[string]int{}
	walk(entries, func(e *Entry) {
		if !e.Separator {
			counts[e.Key]++
		}
	})
	walk(entries, func(e *Entry) { e.Ambiguous = !e.Separator && counts[e.Key] > 1 })
}
