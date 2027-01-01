package settings

import (
	"slices"
	"strings"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type fileMenuField struct {
	key, label, value string
	choices           []string
	multiline         bool
}

func (p *fileMenuPage) form(title string, fields []fileMenuField, save func(map[string]string)) {
	w := min(72, max(30, vtui.FrameManager.GetScreenSize()-4))
	height := 5
	for _, f := range fields {
		height += 3
		if f.multiline {
			height += 4
		}
	}
	h := min(height, max(8, vtui.FrameManager.GetScreenHeight()-2))
	x := (vtui.FrameManager.GetScreenSize() - w) / 2
	y := (vtui.FrameManager.GetScreenHeight() - h) / 2
	d := vtui.NewDialog(x, y, x+w-1, y+h-1, title)
	d.SetHelp("FileContextMenu")
	read := map[string]func() string{}
	row := y + 1
	for _, field := range fields {
		f := field
		d.AddItem(vtui.NewLabel(x+2, row, f.label, nil))
		row++
		if f.multiline {
			e := vtui.NewMultiLineEdit(x+2, row, w-4, max(2, min(5, y+h-row-4)), f.value)
			d.AddItem(e)
			read[f.key] = e.GetText
			row += 6
		} else if len(f.choices) > 0 {
			labels := make([]string, len(f.choices))
			for i, value := range f.choices {
				labels[i] = menuText("Kind."+value, value)
			}
			c := vtui.NewComboBox(x+2, row, w-4, labels)
			c.DropdownOnly = true
			for i, value := range f.choices {
				if value == f.value {
					c.SetText(labels[i])
				}
			}
			d.AddItem(c)
			read[f.key] = func() string {
				for i, label := range labels {
					if c.GetText() == label {
						return f.choices[i]
					}
				}
				return f.value
			}
			row += 2
		} else {
			e := vtui.NewEdit(x+2, row, w-4, f.value)
			d.AddItem(e)
			read[f.key] = e.GetText
			row += 2
		}
	}
	ok := vtui.NewButton(x+w/2-12, y+h-2, menuText("OK", "OK"))
	cancel := vtui.NewButton(x+w/2+1, y+h-2, menuText("Cancel", "Cancel"))
	ok.OnClick = func() {
		values := map[string]string{}
		for key, get := range read {
			values[key] = get()
		}
		d.Close()
		save(values)
	}
	cancel.OnClick = d.Close
	d.AddItem(ok)
	d.AddItem(cancel)
	vtui.FrameManager.Push(d)
}

func (p *fileMenuPage) editRule(create bool) {
	p.load()
	r := *p.rule()
	if create {
		r = filemenu.Rule{ID: filemenu.NewKey(), Name: menuText("NewRule", "New rule"), Kind: "files", Mask: "*", Enabled: true}
	}
	fields := []fileMenuField{{key: "name", label: menuText("Name", "Name:"), value: r.Name}}
	custom := r.ID != "common" && r.ID != "files" && r.ID != "folders"
	if custom {
		fields = append(fields, fileMenuField{key: "kind", label: menuText("Type", "Object type:"), value: r.Kind, choices: []string{"files", "folders", "both"}}, fileMenuField{key: "mask", label: menuText("Mask", "Filename mask:"), value: r.Mask})
	}
	p.form(menuText("EditRule", "Edit rule…"), fields, func(values map[string]string) {
		p.load()
		r.Name = strings.TrimSpace(values["name"])
		if custom {
			r.Kind = values["kind"]
			r.Mask = values["mask"]
		}
		if create {
			p.model.Rules = append(p.model.Rules, r)
		} else {
			for i := range p.model.Rules {
				if p.model.Rules[i].ID == r.ID {
					p.model.Rules[i].Name = r.Name
					p.model.Rules[i].Mask = r.Mask
					p.model.Rules[i].Kind = r.Kind
				}
			}
		}
		p.selected = r.ID
		if p.save() {
			p.refresh()
		}
	})
}

func (p *fileMenuPage) addItem() {
	p.popup(menuText("Add", "Add…"), []vtui.MenuItem{
		{Text: menuText("Link", "Link F4 / F2 / association command…"), OnClick: p.linkCommand},
		{Text: menuText("Inline", "Own command or script…"), OnClick: func() {
			p.form(menuText("Inline", "Own command or script…"), []fileMenuField{{key: "name", label: menuText("Name", "Name:"), value: menuText("NewCommand", "New command")}, {key: "command", label: menuText("Command", "Command / script (F2 substitutions):"), multiline: true}}, func(v map[string]string) {
				p.addCustom(v["name"], filemenu.Command{Kind: "inline", Lines: strings.Split(v["command"], "\n")}, false)
			})
		}},
		{Text: menuText("Submenu", "Submenu…"), OnClick: func() {
			vtui.InputBoxOn(p.center.Window, menuText("Submenu", "Submenu…"), menuText("Name", "Name:"), "", func(name string) { p.addCustom(name, filemenu.Command{Kind: "submenu"}, false) })
		}},
		{Text: menuText("Separator", "Separator"), OnClick: func() { p.addCustom("", filemenu.Command{}, true) }},
	})
}

func (p *fileMenuPage) linkCommand() {
	p.pickCommand(func(source panel.MenuCommandSource) {
		name := source.Label
		if i := strings.Index(name, " / "); i >= 0 {
			name = name[i+3:]
		}
		p.addCustom(name, source.Command, false)
	})
}

func (p *fileMenuPage) pickCommand(accept func(panel.MenuCommandSource)) {
	sources := panel.ContextMenuCommandSources(panel.FindPanelsFrameAnyScreen())
	var items []vtui.MenuItem
	for _, source := range sources {
		source := source
		items = append(items, vtui.MenuItem{Text: source.Label, OnClick: func() { accept(source) }})
	}
	p.popup(menuText("Link", "Link F4 / F2 / association command…"), items)
}

func (p *fileMenuPage) editCommand() {
	r, ok := p.selectedRow()
	if !ok || r.entry.Custom == nil {
		return
	}
	update := func(command filemenu.Command) {
		p.load()
		for i := range p.model.Rules {
			for j := range p.model.Rules[i].Patches {
				v := &p.model.Rules[i].Patches[j]
				if v.Key == r.entry.Key && v.Added != nil {
					v.Added.Custom = &command
				}
			}
		}
		if p.save() {
			p.rebuild()
		}
	}
	if r.entry.Custom.Kind == "inline" {
		p.form(menuText("Inline", "Own command or script…"), []fileMenuField{{key: "command", label: menuText("Command", "Command / script (F2 substitutions):"), value: strings.Join(r.entry.Custom.Lines, "\n"), multiline: true}}, func(v map[string]string) {
			update(filemenu.Command{Kind: "inline", Lines: strings.Split(v["command"], "\n")})
		})
		return
	}
	if r.entry.Custom.Kind != "submenu" {
		p.pickCommand(func(source panel.MenuCommandSource) { update(source.Command) })
	}
}

func (p *fileMenuPage) rebindAction() {
	row, ok := p.selectedRow()
	if !ok || row.entry.Custom != nil {
		return
	}
	var items []vtui.MenuItem
	var walk func([]filemenu.Entry)
	walk = func(entries []filemenu.Entry) {
		for _, e := range entries {
			e := e
			if e.Key != row.entry.Key && !e.Separator && !e.Ambiguous {
				items = append(items, vtui.MenuItem{Text: e.Label, OnClick: func() {
					p.load()
					for i := range p.model.Rules {
						for j := range p.model.Rules[i].Patches {
							v := &p.model.Rules[i].Patches[j]
							if v.Key == row.entry.Key {
								v.Key = e.Key
							}
							if v.Parent != nil && *v.Parent == row.entry.Key {
								key := e.Key
								v.Parent = &key
							}
							if v.Before != nil && *v.Before == row.entry.Key {
								key := e.Key
								v.Before = &key
							}
						}
					}
					for i := range p.model.Known {
						if p.model.Known[i].Key == e.Key {
							p.model.Known[i].Owner = row.entry.Owner
							p.model.Known[i].Approved = true
						}
					}
					p.model.Known = slices.DeleteFunc(p.model.Known, func(k filemenu.KnownAction) bool { return k.Key == row.entry.Key })
					if p.save() {
						p.rebuild()
					}
				}})
			}
			walk(e.Children)
		}
	}
	walk(p.entries)
	p.popup(menuText("Rebind", "Match missing system action…"), items)
}

func (p *fileMenuPage) addCustom(label string, command filemenu.Command, separator bool) {
	p.load()
	key := "custom:" + filemenu.NewKey()
	entry := filemenu.Entry{Key: key, Label: label, Separator: separator, Custom: &command}
	patch := p.model.Patch(p.selected, key)
	patch.Added = &entry
	if r, ok := p.selectedRow(); ok {
		parent := r.parent
		before := r.entry.Key
		patch.Parent = &parent
		patch.Before = &before
	}
	if p.save() {
		p.rebuild()
	}
}

func (p *fileMenuPage) moveTo() {
	r, ok := p.selectedRow()
	if !ok {
		return
	}
	var items []vtui.MenuItem
	add := func(key, label, owner string) {
		items = append(items, vtui.MenuItem{Text: label, OnClick: func() {
			p.load()
			patch := p.editPatch("position")
			if patch == nil {
				return
			}
			source := r.entry.Origins["position"]
			if source == "" {
				source = r.entry.Owner
			}
			if !p.local && owner != "" && owner != source {
				p.center.reportFailure(menuText("LocalRequired", "Choose Override in selected rule for this move."))
				return
			}
			patch.Parent = &key
			empty := ""
			patch.Before = &empty
			if p.save() {
				p.rebuild()
			}
		}})
	}
	add("", menuText("Root", "Menu root"), "")
	for _, row := range p.rows {
		if row.entry.Key == r.entry.Key {
			continue
		}
		if len(row.entry.Children) > 0 || row.entry.Custom != nil && row.entry.Custom.Kind == "submenu" {
			add(row.entry.Key, row.entry.Label, row.entry.Owner)
		}
	}
	p.popup(menuText("MoveTo", "Move to submenu…"), items)
}

func (p *fileMenuPage) removeCustom() {
	r, ok := p.selectedRow()
	if !ok || r.entry.Custom == nil {
		return
	}
	p.load()
	for i := range p.model.Rules {
		for j := range p.model.Rules[i].Patches {
			v := &p.model.Rules[i].Patches[j]
			if v.Parent != nil && *v.Parent == r.entry.Key {
				parent := r.parent
				v.Parent = &parent
			}
			if v.Before != nil && *v.Before == r.entry.Key {
				v.Before = nil
			}
		}
		p.model.Rules[i].Patches = deleteMenuPatches(p.model.Rules[i].Patches, r.entry.Key)
	}
	if p.save() {
		p.rebuild()
	}
}
func deleteMenuPatches(patches []filemenu.Patch, key string) []filemenu.Patch {
	var out []filemenu.Patch
	for _, v := range patches {
		if v.Key != key {
			out = append(out, v)
		}
	}
	return out
}

// Keep Delete local to the tree: OS entries are hidden, custom entries removed.
func (p *fileMenuPage) deleteItem(e *vtinput.InputEvent) bool {
	if e.KeyDown && e.VirtualKeyCode == vtinput.VK_DELETE && p.GetFocusedItem() == p.tree {
		if r, ok := p.selectedRow(); ok {
			if r.entry.Custom != nil {
				p.removeCustom()
			} else if !r.entry.Hidden {
				p.toggleItem()
			}
		}
		return true
	}
	return false
}
