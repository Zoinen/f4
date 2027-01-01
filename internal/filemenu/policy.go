package filemenu

import (
	"crypto/rand"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"strings"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/filemask"
)

type Object struct {
	Name      string
	Directory bool
}

type Rule struct {
	ID, Name, Kind, Mask string
	Enabled              bool
	Patches              []Patch
}

// Optional properties are sparse overrides. Their owner is retained separately
// so editing an inherited label does not accidentally move its visibility rule.
type Patch struct {
	Key     string
	Label   *string `json:",omitempty"`
	Visible *bool   `json:",omitempty"`
	Parent  *string `json:",omitempty"`
	Before  *string `json:",omitempty"`
	Added   *Entry  `json:",omitempty"`
}

type KnownAction struct {
	Key, Owner, Label, Parent string
	Approved                  bool
	Weak                      bool
}

type Policy struct {
	Version     int
	Initialized bool
	Rules       []Rule
	Known       []KnownAction
}

func DefaultPolicy() Policy {
	return Policy{Version: 1, Rules: []Rule{
		{ID: "common", Name: "Common", Kind: "both", Mask: "*", Enabled: true},
		{ID: "folders", Name: "Folders", Kind: "folders", Mask: "*", Enabled: true},
		{ID: "files", Name: "Files", Kind: "files", Mask: "*", Enabled: true},
	}}
}

func PolicyPath() string {
	return filepath.Join(config.GetF4ConfigDir(), "settings", "file_context_menu.json")
}

func ReadPolicy(path string) (Policy, error) {
	data, err := os.ReadFile(path)
	if os.IsNotExist(err) {
		return DefaultPolicy(), nil
	}
	if err != nil {
		return Policy{}, err
	}
	var p Policy
	if err := json.Unmarshal(data, &p); err != nil {
		return Policy{}, err
	}
	if err := p.Validate(); err != nil {
		return Policy{}, err
	}
	return p, nil
}

func (p Policy) Save(path string) error {
	if err := p.Validate(); err != nil {
		return err
	}
	data, err := json.MarshalIndent(p, "", "  ")
	if err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(path), 0700); err != nil {
		return err
	}
	return config.WriteUserFileAtomically(path, append(data, '\n'), 0600)
}

func (p Policy) Clone() Policy {
	data, _ := json.Marshal(p)
	var out Policy
	_ = json.Unmarshal(data, &out)
	return out
}

func (p Policy) Validate() error {
	if p.Version != 1 {
		return fmt.Errorf("unsupported context menu policy version %d", p.Version)
	}
	if len(p.Rules) == 0 || p.Rules[0].ID != "common" {
		return fmt.Errorf("Common must be the first rule")
	}
	seen := map[string]bool{}
	for _, r := range p.Rules {
		if strings.TrimSpace(r.Name) == "" {
			return fmt.Errorf("context menu rule name is empty")
		}
		if r.ID == "" || seen[r.ID] {
			return fmt.Errorf("duplicate or empty context menu rule ID")
		}
		seen[r.ID] = true
		if r.Kind != "both" && r.Kind != "files" && r.Kind != "folders" {
			return fmt.Errorf("invalid context menu object kind")
		}
		if strings.TrimSpace(r.Mask) == "" {
			return fmt.Errorf("context menu filename mask is empty")
		}
		patches := map[string]bool{}
		for _, v := range r.Patches {
			if v.Key == "" || patches[v.Key] {
				return fmt.Errorf("duplicate or empty context menu patch key")
			}
			patches[v.Key] = true
			if v.Parent != nil && *v.Parent == v.Key {
				return fmt.Errorf("context menu item cannot contain itself")
			}
		}
	}
	if !seen["files"] || !seen["folders"] {
		return fmt.Errorf("missing default context menu rules")
	}
	// Validate the complete edited graph, including disabled rules, before save.
	parents := map[string]string{}
	for _, k := range p.Known {
		parents[k.Key] = k.Parent
	}
	for _, r := range p.Rules {
		for _, v := range r.Patches {
			if v.Added != nil {
				if _, ok := parents[v.Key]; !ok {
					parents[v.Key] = ""
				}
			}
			if v.Parent != nil {
				parents[v.Key] = *v.Parent
			}
		}
	}
	for key := range parents {
		path := map[string]bool{}
		for at := key; at != ""; at = parents[at] {
			if path[at] {
				return fmt.Errorf("context menu submenu cycle")
			}
			path[at] = true
		}
	}
	return nil
}

func (r Rule) Matches(objects []Object) bool {
	if !r.Enabled || len(objects) == 0 {
		return false
	}
	if r.ID == "common" {
		return true
	}
	for _, o := range objects {
		if r.Kind == "files" && o.Directory || r.Kind == "folders" && !o.Directory || !filemask.Match(o.Name, r.Mask, true) {
			return false
		}
	}
	return true
}

func (p *Policy) Observe(entries []Entry, owner string) {
	var visit func([]Entry, string)
	visit = func(es []Entry, parent string) {
		for _, e := range es {
			if e.Key != "" && !e.Ambiguous && !e.Separator {
				idx := slices.IndexFunc(p.Known, func(k KnownAction) bool { return k.Key == e.Key })
				if idx < 0 {
					p.Known = append(p.Known, KnownAction{Key: e.Key, Owner: owner, Label: e.Label, Parent: parent, Approved: !p.Initialized, Weak: e.Weak})
				}
			}
			visit(e.Children, e.Key)
		}
	}
	visit(entries, "")
}

func (p *Policy) DiscoverBase(files, folders []Entry) {
	existing := map[string]bool{}
	for _, k := range p.Known {
		existing[k.Key] = true
	}
	p.Observe(files, "files")
	p.Observe(folders, "folders")
	keys := map[string]bool{}
	var collect func([]Entry)
	collect = func(es []Entry) {
		for _, e := range es {
			if !e.Weak && !e.Ambiguous {
				keys[e.Key] = true
			}
			collect(e.Children)
		}
	}
	collect(files)
	var common func([]Entry)
	common = func(es []Entry) {
		for _, e := range es {
			if keys[e.Key] && !e.Weak && !e.Ambiguous {
				for i := range p.Known {
					if p.Known[i].Key == e.Key && (!p.Initialized || !existing[e.Key]) {
						p.Known[i].Owner = "common"
					}
				}
			}
			common(e.Children)
		}
	}
	common(folders)
}

func (p *Policy) Patch(ruleID, key string) *Patch {
	for i := range p.Rules {
		r := &p.Rules[i]
		if r.ID != ruleID {
			continue
		}
		for j := range r.Patches {
			if r.Patches[j].Key == key {
				return &r.Patches[j]
			}
		}
		r.Patches = append(r.Patches, Patch{Key: key})
		return &r.Patches[len(r.Patches)-1]
	}
	return nil
}

func NewKey() string { return rand.Text() }

type policyNode struct {
	entry  Entry
	parent string
}

// Compose is shared by the live menu and the editor. Preview retains hidden
// and pending rows; invocation only contains approved, visible actions.
func (p Policy) Compose(entries []Entry, objects []Object, preview bool) []Entry {
	matching := map[string]bool{}
	for _, r := range p.Rules {
		matching[r.ID] = r.Matches(objects)
	}
	known := map[string]KnownAction{}
	for _, k := range p.Known {
		known[k.Key] = k
	}
	nodes := map[string]*policyNode{}
	var order []string
	var flatten func([]Entry, string)
	flatten = func(es []Entry, parent string) {
		for i, e := range es {
			key := e.Key
			if key == "" && !e.Separator {
				key = "unidentified:" + e.ID
				e.Key = key
				e.Weak = true
			}
			if e.Ambiguous {
				key = fmt.Sprintf("ambiguous:%s:%s:%d", parent, e.ID, i)
			}
			if e.Separator {
				key = fmt.Sprintf("separator:%s:%d", parent, i)
				e.Key = key
			}
			if key == "" {
				continue
			}
			e.Container = e.Container || len(e.Children) > 0
			e.Children = nil
			e.Origins = map[string]string{}
			k, ok := known[key]
			e.Owner = k.Owner
			if e.Owner == "" {
				e.Owner = "common"
				if len(objects) > 0 {
					if objects[0].Directory {
						e.Owner = "folders"
					} else {
						e.Owner = "files"
					}
				}
			}
			e.Pending = p.Initialized && !e.Separator && (!ok || !k.Approved || !matching[k.Owner] || e.Ambiguous)
			nodes[key] = &policyNode{entry: e, parent: parent}
			order = append(order, key)
			flatten(es[i].Children, key)
		}
	}
	flatten(entries, "")
	for _, r := range p.Rules {
		if !r.Matches(objects) {
			continue
		}
		for _, v := range r.Patches {
			n := nodes[v.Key]
			if n == nil && v.Added != nil {
				e := *v.Added
				e.Key = v.Key
				e.Owner = r.ID
				e.Origins = map[string]string{}
				e.Children = nil
				n = &policyNode{entry: e}
				nodes[v.Key] = n
				order = append(order, v.Key)
			}
			if n == nil {
				continue
			}
			if v.Label != nil {
				n.entry.Label = *v.Label
				n.entry.Origins["label"] = r.ID
			}
			if v.Visible != nil {
				n.entry.Hidden = !*v.Visible
				if *v.Visible && !n.entry.Ambiguous {
					n.entry.Pending = false
				}
				n.entry.Origins["visible"] = r.ID
			}
			if v.Parent != nil {
				n.parent = *v.Parent
				n.entry.Origins["position"] = r.ID
			}
			if v.Before != nil {
				order = slices.DeleteFunc(order, func(k string) bool { return k == v.Key })
				at := slices.Index(order, *v.Before)
				if at < 0 {
					at = len(order)
				}
				order = slices.Insert(order, at, v.Key)
				n.entry.Origins["position"] = r.ID
			}
		}
	}
	// A disappearing extension submenu must not swallow an otherwise valid
	// action that the user moved into it.
	for _, node := range nodes {
		if node.parent != "" && nodes[node.parent] == nil {
			node.parent = ""
		}
	}
	var build func(string, map[string]bool) []Entry
	build = func(parent string, ancestors map[string]bool) []Entry {
		var result []Entry
		for _, key := range order {
			n := nodes[key]
			if n == nil || n.parent != parent || ancestors[key] {
				continue
			}
			e := n.entry
			if !preview && (e.Hidden || e.Pending) {
				continue
			}
			path := map[string]bool{}
			for k, v := range ancestors {
				path[k] = v
			}
			path[key] = true
			e.Children = build(key, path)
			if !preview && (e.Container || e.Custom != nil && e.Custom.Kind == "submenu") && len(e.Children) == 0 {
				continue
			}
			if !preview && e.Separator && (len(result) == 0 || result[len(result)-1].Separator) {
				continue
			}
			result = append(result, e)
		}
		if !preview && len(result) > 0 && result[len(result)-1].Separator {
			result = result[:len(result)-1]
		}
		return result
	}
	return build("", map[string]bool{})
}
