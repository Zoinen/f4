package settings

import "github.com/unxed/f4/internal/filemenu"

// A rule preview includes its matching predecessors, never its descendants.
// The sample still supplies real shell metadata, whose catalog may contain
// actions owned by rules outside this inheritance scope.
func (p *fileMenuPage) previewMenu() []filemenu.Entry {
	model := p.model
	if at := p.ruleIndex(p.selected); at >= 0 {
		model.Rules = model.Rules[:at+1]
	}
	owners := map[string]bool{}
	for _, rule := range model.Rules {
		owners[rule.ID] = rule.Matches(p.objects)
	}
	var filter func([]filemenu.Entry) []filemenu.Entry
	filter = func(entries []filemenu.Entry) []filemenu.Entry {
		var result []filemenu.Entry
		for _, entry := range entries {
			entry.Children = filter(entry.Children)
			if owners[entry.Owner] {
				result = append(result, entry)
			} else {
				// An inherited action can survive a more specific shell container.
				result = append(result, entry.Children...)
			}
		}
		return result
	}
	return filter(model.Compose(p.previewEntries(), p.objects, true))
}

func (p *fileMenuPage) ruleIndex(id string) int {
	for i, r := range p.model.Rules {
		if r.ID == id {
			return i
		}
	}
	return -1
}

func (p *fileMenuPage) previewEntries() []filemenu.Entry {
	entries := append([]filemenu.Entry(nil), p.entries...)
	seen := map[string]bool{}
	var walk func([]filemenu.Entry)
	walk = func(es []filemenu.Entry) {
		for _, e := range es {
			seen[e.Key] = true
			walk(e.Children)
		}
	}
	walk(entries)
	matching := map[string]bool{}
	for _, r := range p.model.Rules {
		if r.Matches(p.objects) {
			matching[r.ID] = true
		}
	}
	for _, known := range p.model.Known {
		if seen[known.Key] || !matching[known.Owner] {
			continue
		}
		entries = append(entries, filemenu.Entry{Key: known.Key, Label: known.Label + " " + menuText("Unavailable", "(unavailable for sample)"), Weak: known.Weak, Disabled: true})
	}
	return entries
}
