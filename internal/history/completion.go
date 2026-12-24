package history

import (
	"unicode"

	"github.com/unxed/vtui"
)

// CommandCompletions offers only longer commands with the exact typed prefix,
// ignoring case. Records are newest first. The current directory takes priority
// and both groups share one limit (zero means unlimited).
func CommandCompletions(records []HistoryRecord, text, cwd string, limit int) []vtui.AutoCompleteItem {
	if text == "" {
		return nil
	}
	prefix := []rune(text)
	for i, r := range prefix {
		prefix[i] = unicode.ToLower(r)
	}

	var here, elsewhere []vtui.AutoCompleteItem
	seen := make(map[string]bool)
	for _, record := range records {
		name := record.Name
		if record.IsPluginEntry() || !extendsCommand(name, prefix) || seen[name] {
			continue
		}
		seen[name] = true
		item := vtui.AutoCompleteItem{Text: name, MatchStart: 0, MatchEnd: len(prefix) - 1}
		if cwd != "" && record.Directory() == cwd {
			here = append(here, item)
			if limit > 0 && len(here) == limit {
				return here
			}
		} else if limit <= 0 || len(elsewhere) < limit {
			elsewhere = append(elsewhere, item)
		}
	}
	if limit > 0 && len(here)+len(elsewhere) > limit {
		elsewhere = elsewhere[:limit-len(here)]
	}
	if len(here) == 0 {
		return elsewhere
	}
	if len(elsewhere) > 0 {
		here = append(here, vtui.AutoCompleteItem{Separator: true, MatchStart: -1, MatchEnd: -1})
	}
	return append(here, elsewhere...)
}

// Stop on the first mismatch or the first additional rune. Folding the whole
// history entry would allocate for each command on every keystroke.
func extendsCommand(name string, prefix []rune) bool {
	i := 0
	for _, r := range name {
		if i == len(prefix) {
			return true
		}
		if unicode.ToLower(r) != prefix[i] {
			return false
		}
		i++
	}
	return false
}
