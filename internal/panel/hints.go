package panel

import (
	"context"
	"sort"
	"strings"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// Path hint VFS sources (config.App.PathHintSource).
const (
	PathHintSourceActive  = 0 // active panel only
	PathHintSourcePassive = 1 // passive panel only
	PathHintSourceBoth    = 2 // active first, then passive
)

// ApplyPathHintSettings pushes the path hint row limits into vtui.
func ApplyPathHintSettings() {
	vtui.SetAutoCompleteMaxVisible(config.App.PathHintMaxVisible)
	vtui.SetAutoCompletePerCategory(config.App.PathHintPerCategory)
	// Subtractive only, like Opt.Dialogs.AutoComplete in Far: this cannot
	// bring the drop-down to a field that has neither history nor path
	// hints, it only takes it away from the fields that qualify.
	vtui.AutoCompleteEnabled = config.App.DialogAutoComplete
}

// PathHintProvider is installed as vtui.PathHintProvider. It resolves the
// token under the cursor against the panel VFS selected by
// config.App.PathHintSource and returns directory listing items for the
// autocomplete menu.
func PathHintProvider(edit *vtui.Edit, word string, from, to int) []vtui.AutoCompleteItem {
	// Path hints only make sense when command line autocompletion is enabled.
	if !config.App.CommandLineAutoComplete {
		return nil
	}
	if vtui.FrameManager == nil {
		return nil
	}
	var pf *PanelsFrame
	frames := vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx)
	for i := len(frames) - 1; i >= 0; i-- {
		if candidate, ok := frames[i].(*PanelsFrame); ok {
			pf = candidate
			break
		}
	}
	if pf == nil {
		return nil
	}

	var panels []*FileSystemPanel
	switch config.App.PathHintSource {
	case PathHintSourcePassive:
		panels = append(panels, pf.GetInactivePanel())
	case PathHintSourceBoth:
		panels = append(panels, pf.GetActivePanel(), pf.GetInactivePanel())
	default:
		panels = append(panels, pf.GetActivePanel())
	}

	var items []vtui.AutoCompleteItem
	for _, panel := range panels {
		if panel == nil || panel.Vfs == nil {
			continue
		}
		var group []vtui.AutoCompleteItem
		if pf.CmdLine != nil && edit == pf.CmdLine.Edit {
			group = PathHintItemsForCommand(panel.Vfs, edit, word, from, to)
		} else {
			group = PathHintItems(panel.Vfs, word, from, to)
		}
		if len(group) == 0 {
			continue
		}
		if len(items) > 0 {
			items = append(items, vtui.AutoCompleteItem{Separator: true, MatchStart: -1, MatchEnd: -1})
		}
		items = append(items, group...)
	}
	return items
}

// PathHintItemsForCommand requires a literal match and adds the lookup needed by shell
// directory commands such as `cd "prefix`. A bare token is deliberately not
// treated as a path for every command: doing so would make typing an ordinary
// argument such as `echo foo` unexpectedly list panel files.
func PathHintItemsForCommand(v vfs.VFS, edit *vtui.Edit, word string, from, to int) []vtui.AutoCompleteItem {
	bare := !strings.ContainsAny(word, `/\`)
	if bare && !allowsBarePathCompletion(edit, from) {
		return nil
	}
	return pathHintItemsWithOptions(v, word, from, to, bare, true)
}

func allowsBarePathCompletion(edit *vtui.Edit, wordFrom int) bool {
	if edit == nil {
		return false
	}
	runes := []rune(edit.GetText())
	if wordFrom <= 0 || wordFrom > len(runes) {
		return false
	}
	fields := strings.Fields(string(runes[:wordFrom]))
	if len(fields) == 0 {
		return false
	}
	command := strings.Trim(fields[0], `"`)
	switch strings.ToLower(command) {
	case "cd", "chdir", "pushd":
	default:
		return false
	}
	// Windows `cd /d <path>` is also a directory argument. Do not treat a
	// previous non-option argument as another bare path request.
	for _, field := range fields[1:] {
		if !strings.HasPrefix(field, "/") && !strings.HasPrefix(field, "-") {
			return false
		}
	}
	return true
}

// pathHintItems does the actual work, decoupled from the panel for tests:
// split the token at the last path separator, list the directory through
// the VFS and rank the entries (fuzzy when a needle follows the separator).
func PathHintItems(v vfs.VFS, word string, from, to int) []vtui.AutoCompleteItem {
	return pathHintItemsWithOptions(v, word, from, to, false, false)
}

func pathHintItemsWithOptions(v vfs.VFS, word string, from, to int, allowBare, strict bool) []vtui.AutoCompleteItem {
	quotePrefix := ""
	quoteSuffix := ""
	if strings.HasPrefix(word, `"`) {
		quotePrefix = `"`
		word = strings.TrimPrefix(word, `"`)
	}
	if strings.HasSuffix(word, `"`) {
		quoteSuffix = `"`
		word = strings.TrimSuffix(word, `"`)
	}
	if word == "" {
		return nil
	}
	sepIdx := strings.LastIndexAny(word, `/\`)
	if sepIdx < 0 && !allowBare {
		return nil
	}
	dirPart := ""
	needle := word
	if sepIdx >= 0 {
		dirPart = word[:sepIdx+1] // includes the trailing separator
		needle = word[sepIdx+1:]
	}

	dir := dirPart
	if dirPart == "" {
		dir = v.GetPath()
	}
	if !v.IsAbs(dirPart) {
		base := v.GetPath()
		if base == "" {
			return nil
		}
		if dirPart != "" {
			dir = v.Join(base, dirPart)
		}
	}

	// A slow remote VFS degrades to "no hint" instead of freezing the UI.
	timeout := time.Duration(config.App.PathHintTimeout) * time.Second
	if timeout < time.Second {
		timeout = time.Second
	}
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	var entries []vfs.VFSItem
	err := v.ReadDir(ctx, dir, func(chunk []vfs.VFSItem) {
		entries = append(entries, chunk...)
	})
	if err != nil || len(entries) == 0 {
		return nil
	}

	order := panelSorter{numeric: config.App.SortNumeric}
	sort.Slice(entries, func(a, b int) bool {
		if entries[a].IsDir != entries[b].IsDir {
			return entries[a].IsDir // directories first
		}
		return order.compareName(entries[a].Name, entries[b].Name) < 0
	})

	matcher := vtui.NewFuzzyMatcher(needle, false) // nil for an empty needle
	if strict && matcher != nil {
		matcher.Strict()
	}
	sep := ""
	if dirPart != "" {
		sep = dirPart[len(dirPart)-1:]
	} else if strings.Contains(v.GetPath(), `\`) {
		sep = `\`
	} else {
		sep = `/`
	}

	type cand struct {
		item       vfs.VFSItem
		start, end int
		score      int
	}
	var cands []cand
	for _, e := range entries {
		if e.Name == ".." {
			continue
		}
		if matcher == nil {
			cands = append(cands, cand{item: e, start: -1, end: -1})
			continue
		}
		score, start, end, ok := matcher.Match(e.Name)
		if !ok {
			continue
		}
		cands = append(cands, cand{item: e, start: start, end: end, score: score})
	}
	if matcher != nil {
		sort.SliceStable(cands, func(a, b int) bool {
			if cands[a].score != cands[b].score {
				return cands[a].score < cands[b].score
			}
			return cands[a].start < cands[b].start
		})
	}

	base := vtui.Palette[vtui.ColDialogText]
	items := make([]vtui.AutoCompleteItem, 0, len(cands))
	for _, c := range cands {
		text := quotePrefix + dirPart + c.item.Name
		if c.item.IsDir {
			text += sep
		}
		text += quoteSuffix

		// Display form: full path or just the final element; the highlight
		// marker prefixes the name exactly like in the panels.
		name := c.item.Name
		if c.item.IsDir {
			name += sep
		}
		marker := ""
		if config.App.ShowHighlightMarks && theme.GlobalFileHighlighter != nil {
			if m := theme.GlobalFileHighlighter.GetMarker(&c.item); m != "" {
				marker = m + " "
			}
		}
		display := marker + name
		matchOffset := len([]rune(marker))
		if config.App.PathHintFullPath {
			display = dirPart + display
			matchOffset += len([]rune(dirPart))
		}

		acItem := vtui.AutoCompleteItem{
			Text:        text,
			Display:     display,
			MatchStart:  -1,
			MatchEnd:    -1,
			ReplaceFrom: from,
			ReplaceTo:   to,
		}
		if c.start >= 0 {
			acItem.MatchStart = matchOffset + c.start
			acItem.MatchEnd = matchOffset + c.end
		}
		if theme.GlobalFileHighlighter != nil {
			item := c.item
			acItem.Attr = theme.GlobalFileHighlighter.GetColor(&item, base, false, false)
		}
		items = append(items, acItem)
	}
	return items
}
