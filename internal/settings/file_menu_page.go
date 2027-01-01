package settings

import (
	"bytes"
	"context"
	"fmt"
	"image"
	"image/gif"
	"image/png"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"time"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func menuText(key, fallback string) string {
	value := i18n.Msg("FileContext.Rules." + key)
	if strings.HasPrefix(value, "{") {
		return fallback
	}
	return value
}

type fileMenuRow struct {
	label, source string
	entry         filemenu.Entry
	parent        string
}

func (r fileMenuRow) GetCellText(col int) string {
	if col == 1 {
		return r.source
	}
	return r.label
}
func (r fileMenuRow) GetCellAttr(_ int, attr uint64) uint64 {
	if r.entry.Disabled || r.entry.Hidden || r.entry.Pending {
		return vtui.DimColor(attr)
	}
	return attr
}

type fileMenuPage struct {
	*vtui.Group
	center      *settingsCenter
	session     *settingsSession
	model       filemenu.Policy
	rules, tree *vtui.Table
	mode        vtui.UIElement
	buttons     []*vtui.Button
	samples     map[string]string
	root        string
	selected    string
	rows        []fileMenuRow
	entries     []filemenu.Entry
	objects     []filemenu.Object
	cancel      context.CancelFunc
	generation  uint64
	baseLoaded  bool
	status      string
	local       bool
	workers     sync.WaitGroup
}

func newFileMenuPage(c *settingsCenter, s *settingsSession) *fileMenuPage {
	p := &fileMenuPage{Group: vtui.NewGroup(0, 0, 60, 20), center: c, session: s, selected: "common", samples: map[string]string{}}
	p.model, _ = parseFileMenuPolicy(s.draft.Values[fileMenuPolicyField])
	p.rules = vtui.NewTable(0, 0, 18, 12, []vtui.TableColumn{{Title: menuText("Rules", "Rules"), Width: 0}})
	p.tree = vtui.NewTable(19, 0, 40, 12, []vtui.TableColumn{{Title: menuText("Item", "Menu item"), Width: 0}, {Title: menuText("Source", "Rule"), Width: 12}})
	settingsDialogTable(p.rules)
	settingsDialogTable(p.tree)
	p.rules.SetId("filemenu.rules")
	p.tree.SetId("filemenu.preview")
	p.rules.OnSelect = func(i int) {
		if i >= 0 && i < len(p.model.Rules) {
			p.selected = p.model.Rules[i].ID
			p.local = false
			p.refresh()
		}
	}
	p.tree.OnSelect = func(int) { p.describe() }
	for _, session := range c.sessions {
		for _, f := range session.catalog.Fields {
			if f.ID == "FileContextMenuUI" {
				p.mode = c.makeControl(&settingsRow{field: f, session: session, match: true})
				p.AddItem(p.mode)
			}
		}
	}
	p.AddItem(p.rules)
	p.AddItem(p.tree)
	for _, b := range []struct {
		label string
		run   func()
	}{
		{menuText("RuleActions", "Rules…"), p.ruleActions},
		{menuText("ItemActions", "Item…"), p.itemActions},
		{menuText("Sample", "Sample…"), p.chooseSample},
		{menuText("Refresh", "Refresh"), p.refresh},
	} {
		button := vtui.NewButton(0, 0, b.label)
		button.OnClick = b.run
		p.buttons = append(p.buttons, button)
		p.AddItem(button)
	}
	p.SetFocusedItem(p.rules)
	p.reloadRules()
	return p
}

func (p *fileMenuPage) load() {
	if model, err := parseFileMenuPolicy(p.session.draft.Values[fileMenuPolicyField]); err == nil {
		p.model = model
	}
}
func (p *fileMenuPage) save() bool {
	if err := p.model.Validate(); err != nil {
		p.center.reportFailure(err.Error())
		p.load()
		return false
	}
	p.session.draft.Values[fileMenuPolicyField] = fileMenuPolicyValue(p.model)
	p.center.status = ""
	return true
}
func (p *fileMenuPage) rule() *filemenu.Rule {
	for i := range p.model.Rules {
		if p.model.Rules[i].ID == p.selected {
			return &p.model.Rules[i]
		}
	}
	return &p.model.Rules[0]
}
func (p *fileMenuPage) ruleName(id string) string {
	for _, r := range p.model.Rules {
		if r.ID == id {
			if r.Name != "Common" && r.Name != "Files" && r.Name != "Folders" {
				return r.Name
			}
			switch id {
			case "common":
				return menuText("Common", "Common")
			case "files":
				return menuText("Files", "Files")
			case "folders":
				return menuText("Folders", "Folders")
			}
			return r.Name
		}
	}
	return id
}
func (p *fileMenuPage) reloadRules() {
	var rows []vtui.TableRow
	at := 0
	for i, r := range p.model.Rules {
		label := p.ruleName(r.ID)
		if !r.Enabled {
			label = "- " + label
		}
		rows = append(rows, fileMenuRow{label: label})
		if r.ID == p.selected {
			at = i
		}
	}
	p.rules.SetRows(rows)
	p.rules.SelectPos = at
}

func (p *fileMenuPage) SetPosition(x1, y1, x2, y2 int) {
	p.Group.SetPosition(x1, y1, x2, y2)
	y := y1
	if p.mode != nil {
		p.mode.SetPosition(x1, y, x2, y+1)
		y += 4
	}
	x := x1
	for _, b := range p.buttons {
		w := vtui.StringWidth(b.GetCaption()) + 4
		b.SetPosition(x, y, min(x2, x+w-1), y)
		x += w + 1
		if x > x2-8 {
			x = x1
			y++
		}
	}
	y += 2
	side := min(23, max(12, (x2-x1+1)/4))
	p.rules.SetPosition(x1, y, x1+side-1, max(y, y2-3))
	p.tree.SetPosition(x1+side+1, y, x2, max(y, y2-3))
	p.tree.Columns[1].Width = min(16, max(8, (x2-x1-side)/3))
}

func (p *fileMenuPage) Show(scr *vtui.ScreenBuf) {
	scr.FillRect(p.X1, p.Y1, p.X2, p.Y2, ' ', vtui.Palette[vtui.ColDialogText])
	p.Group.Show(scr)
	if p.mode != nil {
		scr.Write(p.X1, p.Y1+2, vtui.StringToCharInfo(vtui.TruncateString(menuText("F4Only", "Customization applies to the F4 menu only."), max(1, p.X2-p.X1+1), "…"), vtui.Palette[vtui.ColDialogText]))
	}
	text := p.status
	if text == "" {
		text = menuText("Hint", "Space: show/hide; F2: rename; Ctrl+Up/Down: move; Ins: add")
	}
	for i, line := range vtui.WrapText(text, max(1, p.X2-p.X1+1)) {
		if i >= 3 {
			break
		}
		scr.Write(p.X1, p.Y2-2+i, vtui.StringToCharInfo(line, vtui.Palette[vtui.ColDialogText]))
	}
}

func (p *fileMenuPage) close() {
	p.generation++
	if p.cancel != nil {
		p.cancel()
	}
	if p.root != "" {
		root := p.root
		p.root = ""
		go func() { p.workers.Wait(); _ = os.RemoveAll(root) }()
	}
}
func (p *fileMenuPage) defaultSample() (string, error) {
	if p.root == "" {
		dir, err := os.MkdirTemp("", "f4-filemenu-preview-")
		if err != nil {
			return "", err
		}
		p.root = dir
	}
	if path := p.samples[p.selected]; path != "" {
		return path, nil
	}
	r := p.rule()
	name := "sample.txt"
	if r.Kind == "folders" {
		name = "sample-folder"
	} else if strings.HasPrefix(r.Mask, "*.") && !strings.ContainsAny(r.Mask[2:], "*?[]{};,|/\\") {
		name = "sample." + r.Mask[2:]
	}
	path := filepath.Join(p.root, name)
	if r.Kind == "folders" {
		if err := os.MkdirAll(path, 0700); err != nil {
			return "", err
		}
	} else {
		data := []byte("F4 context menu preview\n")
		switch strings.ToLower(filepath.Ext(name)) {
		case ".png":
			var buffer bytes.Buffer
			if err := png.Encode(&buffer, image.NewRGBA(image.Rect(0, 0, 1, 1))); err != nil {
				return "", err
			}
			data = buffer.Bytes()
		case ".gif":
			var buffer bytes.Buffer
			if err := gif.Encode(&buffer, image.NewRGBA(image.Rect(0, 0, 1, 1)), nil); err != nil {
				return "", err
			}
			data = buffer.Bytes()
		}
		if err := os.WriteFile(path, data, 0600); err != nil {
			return "", err
		}
	}
	return path, nil
}

func (p *fileMenuPage) chooseSample() {
	path, _ := p.defaultSample()
	vtui.InputBoxOn(p.center.Window, menuText("Sample", "Sample…"), menuText("SamplePath", "Existing file or folder (read only):"), path, func(value string) { p.samples[p.selected] = value; p.refresh() })
}

func (p *fileMenuPage) refresh() {
	if p.center.closed {
		return
	}
	p.load()
	path, err := p.defaultSample()
	if err != nil {
		p.center.reportFailure(err.Error())
		return
	}
	info, err := os.Stat(path)
	if err != nil {
		p.center.reportFailure(err.Error())
		return
	}
	objects := []filemenu.Object{{Name: info.Name(), Directory: info.IsDir()}}
	sampleRule := *p.rule()
	sampleRule.Enabled = true
	if p.selected != "common" && !sampleRule.Matches(objects) {
		p.center.reportFailure(menuText("SampleMismatch", "The sample must match the selected rule."))
		return
	}
	if p.cancel != nil {
		p.cancel()
	}
	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	p.cancel = cancel
	p.generation++
	generation := p.generation
	owner := p.selected
	if owner == "common" {
		if info.IsDir() {
			owner = "folders"
		} else {
			owner = "files"
		}
	}
	p.status = menuText("Loading", "Reading the operating-system menu…")
	fm := vtui.FrameManager
	needBase := !p.baseLoaded
	root := p.root
	p.workers.Add(1)
	go func() {
		defer p.workers.Done()
		defer cancel()
		var files, folders []filemenu.Entry
		var readErr error
		if needBase {
			file := filepath.Join(root, "base.txt")
			folder := filepath.Join(root, "base-folder")
			if readErr = os.WriteFile(file, []byte("F4 preview\n"), 0600); readErr == nil {
				readErr = os.MkdirAll(folder, 0700)
			}
			if readErr == nil {
				files, readErr = panel.PreviewContextMenu(ctx, file)
			}
			if readErr == nil {
				folders, readErr = panel.PreviewContextMenu(ctx, folder)
			}
			if readErr == nil {
				fallback, err := panel.FallbackContextMenuEntries(file)
				if err != nil {
					readErr = err
				} else {
					files = append(files, fallback...)
				}
			}
			if readErr == nil {
				fallback, err := panel.FallbackContextMenuEntries(folder)
				if err != nil {
					readErr = err
				} else {
					folders = append(folders, fallback...)
				}
			}
		}
		var entries []filemenu.Entry
		if readErr == nil {
			entries, readErr = panel.PreviewContextMenu(ctx, path)
		}
		fm.PostTask(func() {
			if p.center.closed || p.generation != generation {
				return
			}
			if readErr != nil {
				p.status = readErr.Error()
				fm.Redraw()
				return
			}
			p.load()
			if needBase {
				p.model.DiscoverBase(files, folders)
				p.baseLoaded = true
			}
			p.model.Observe(entries, owner)
			p.entries = entries
			p.objects = objects
			p.save()
			p.rebuild()
			fm.Redraw()
		})
	}()
}

func (p *fileMenuPage) rebuild() {
	selectedKey := ""
	if i := p.tree.SelectPos; i >= 0 && i < len(p.rows) {
		selectedKey = p.rows[i].entry.Key
	}
	entries := p.previewMenu()
	p.rows = nil
	var walk func([]filemenu.Entry, string, int)
	walk = func(es []filemenu.Entry, parent string, depth int) {
		for _, e := range es {
			label := e.Label
			state := "[x] "
			if e.Hidden {
				state = "[ ] "
			}
			if e.Pending {
				state = "[?] "
			}
			if e.Ambiguous {
				state = "[!] "
			}
			if e.Separator {
				label = "----------"
			}
			if e.Custom != nil {
				if name, _, ok := panel.ResolveContextMenuCommand(*e.Custom, objectNames(p.objects)); !ok {
					e.Disabled = true
				} else if e.Origins["label"] == "" && name != "" {
					label = name
				}
			}
			source := p.ruleName(e.Owner)
			if len(e.Origins) > 0 {
				source += " *"
			}
			p.rows = append(p.rows, fileMenuRow{label: strings.Repeat(" ", depth*2) + state + label, source: source, entry: e, parent: parent})
			walk(e.Children, e.Key, depth+1)
		}
	}
	walk(entries, "", 0)
	var rows []vtui.TableRow
	at := p.tree.SelectPos
	for i, r := range p.rows {
		rows = append(rows, r)
		if r.entry.Key == selectedKey {
			at = i
		}
	}
	p.tree.SetRows(rows)
	p.tree.SelectPos = min(max(0, at), max(0, len(rows)-1))
	p.reloadRules()
	p.describe()
}

func objectNames(objects []filemenu.Object) []string {
	var names []string
	for _, o := range objects {
		names = append(names, o.Name)
	}
	return names
}
func (p *fileMenuPage) describe() {
	if i := p.tree.SelectPos; i >= 0 && i < len(p.rows) {
		r := p.rows[i]
		labelOwner := r.entry.Origins["label"]
		if labelOwner == "" {
			labelOwner = r.entry.Owner
		}
		if p.local {
			labelOwner = p.selected
		}
		p.status = fmt.Sprintf("%s: %s. %s: %s", menuText("EditSource", "Editing rule"), p.ruleName(labelOwner), menuText("Source", "Rule"), p.ruleName(r.entry.Owner))
		for _, property := range []string{"label", "visible", "position"} {
			owner := r.entry.Origins[property]
			if owner == "" {
				owner = r.entry.Owner
			}
			if property == "label" {
				p.status += "\n"
			} else {
				p.status += "; "
			}
			p.status += menuText("Property."+property, property) + ": " + p.ruleName(owner)
		}
		if r.entry.Weak {
			p.status += ". " + menuText("Weak", "Matched by caption; changes of system language may require rebinding.")
		}
		if r.entry.Pending {
			p.status += ". " + menuText("Pending", "New action: hidden until approved.")
		}
		if r.entry.Custom != nil {
			p.status += "\n" + r.entry.Custom.Source + " " + r.entry.Custom.Record
		}
	}
}

func (p *fileMenuPage) selectedRow() (fileMenuRow, bool) {
	i := p.tree.SelectPos
	if i < 0 || i >= len(p.rows) {
		return fileMenuRow{}, false
	}
	return p.rows[i], true
}
func (p *fileMenuPage) editPatch(property string) *filemenu.Patch {
	r, ok := p.selectedRow()
	if !ok || r.entry.Ambiguous {
		return nil
	}
	owner := r.entry.Origins[property]
	if owner == "" {
		owner = r.entry.Owner
	}
	if p.local {
		owner = p.selected
	}
	return p.model.Patch(owner, r.entry.Key)
}
func (p *fileMenuPage) toggleItem() {
	p.load()
	r, ok := p.selectedRow()
	if !ok {
		return
	}
	patch := p.editPatch("visible")
	if patch == nil {
		return
	}
	visible := r.entry.Hidden || r.entry.Pending
	if r.entry.Pending {
		for i := range p.model.Known {
			if p.model.Known[i].Key == r.entry.Key {
				p.model.Known[i].Approved = true
			}
		}
		visible = true
	}
	patch.Visible = &visible
	if p.save() {
		p.rebuild()
	}
}
func (p *fileMenuPage) renameItem() {
	r, ok := p.selectedRow()
	if !ok {
		return
	}
	vtui.InputBoxOn(p.center.Window, menuText("Rename", "Rename"), menuText("Label", "Menu label:"), r.entry.Label, func(value string) {
		p.load()
		if patch := p.editPatch("label"); patch != nil {
			patch.Label = &value
			if p.save() {
				p.rebuild()
			}
		}
	})
}
func (p *fileMenuPage) moveItem(direction int) {
	r, ok := p.selectedRow()
	if !ok {
		return
	}
	i := p.tree.SelectPos
	target := i + direction
	for target >= 0 && target < len(p.rows) && p.rows[target].parent != r.parent {
		target += direction
	}
	if target < 0 || target >= len(p.rows) {
		return
	}
	p.load()
	patch := p.editPatch("position")
	if patch == nil {
		return
	}
	owner := r.entry.Origins["position"]
	if owner == "" {
		owner = r.entry.Owner
	}
	if p.local {
		owner = p.selected
	}
	if p.ruleIndex(p.rows[target].entry.Owner) > p.ruleIndex(owner) {
		p.center.reportFailure(menuText("LocalRequired", "Choose Override in selected rule for this move."))
		p.load()
		return
	}
	before := p.rows[target].entry.Key
	if direction > 0 {
		before = ""
		for j := target + 1; j < len(p.rows); j++ {
			if p.rows[j].parent == r.parent {
				before = p.rows[j].entry.Key
				break
			}
		}
	}
	patch.Before = &before
	if p.save() {
		p.rebuild()
	}
}

func (p *fileMenuPage) ProcessKey(e *vtinput.InputEvent) bool {
	if p.deleteItem(e) {
		return true
	}
	if !e.KeyDown {
		return p.Group.ProcessKey(e)
	}
	ctrl := e.ControlKeyState&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed) != 0
	if p.GetFocusedItem() == p.tree {
		switch e.VirtualKeyCode {
		case vtinput.VK_SPACE:
			p.toggleItem()
			return true
		case vtinput.VK_F2:
			p.renameItem()
			return true
		case vtinput.VK_INSERT:
			p.addItem()
			return true
		case vtinput.VK_RETURN:
			p.itemActions()
			return true
		case vtinput.VK_UP:
			if ctrl {
				p.moveItem(-1)
				return true
			}
		case vtinput.VK_DOWN:
			if ctrl {
				p.moveItem(1)
				return true
			}
		}
	}
	if p.GetFocusedItem() == p.rules {
		switch e.VirtualKeyCode {
		case vtinput.VK_INSERT:
			p.editRule(true)
			return true
		case vtinput.VK_RETURN, vtinput.VK_F2:
			p.editRule(false)
			return true
		case vtinput.VK_UP:
			if ctrl {
				p.moveRule(-1)
				return true
			}
		case vtinput.VK_DOWN:
			if ctrl {
				p.moveRule(1)
				return true
			}
		}
	}
	return p.Group.ProcessKey(e)
}

func (p *fileMenuPage) popup(title string, items []vtui.MenuItem) {
	m := vtui.NewVMenu(title)
	for _, it := range items {
		m.AddItem(it)
	}
	w := min(55, vtui.FrameManager.GetScreenSize())
	h := min(len(items)+2, vtui.FrameManager.GetScreenHeight())
	m.SetPosition(max(0, (vtui.FrameManager.GetScreenSize()-w)/2), max(0, (vtui.FrameManager.GetScreenHeight()-h)/2), max(0, (vtui.FrameManager.GetScreenSize()-w)/2)+w-1, max(0, (vtui.FrameManager.GetScreenHeight()-h)/2)+h-1)
	m.SetOwner(p.center.Window)
	m.FilterOnType = len(items) > 12
	vtui.FrameManager.Push(m)
}

func (p *fileMenuPage) ruleActions() {
	p.popup(menuText("Rules", "Rules"), []vtui.MenuItem{
		{Text: menuText("AddRule", "Add rule…"), OnClick: func() { p.editRule(true) }},
		{Text: menuText("EditRule", "Edit rule…"), OnClick: func() { p.editRule(false) }},
		{Text: menuText("EnableRule", "Enable / disable"), OnClick: func() {
			p.load()
			if p.selected != "common" {
				p.rule().Enabled = !p.rule().Enabled
				p.save()
				p.rebuild()
			}
		}},
		{Text: menuText("Up", "Move up"), OnClick: func() { p.moveRule(-1) }}, {Text: menuText("Down", "Move down"), OnClick: func() { p.moveRule(1) }},
		{Text: menuText("DeleteRule", "Delete rule"), OnClick: func() {
			if slices.Contains([]string{"common", "files", "folders"}, p.selected) {
				return
			}
			p.load()
			id := p.selected
			p.model.Rules = slices.DeleteFunc(p.model.Rules, func(r filemenu.Rule) bool { return r.ID == id })
			for i := range p.model.Known {
				if p.model.Known[i].Owner == id {
					p.model.Known[i].Owner = "common"
				}
			}
			p.selected = "common"
			p.save()
			p.refresh()
		}},
	})
}

func (p *fileMenuPage) moveRule(direction int) {
	p.load()
	i := slices.IndexFunc(p.model.Rules, func(r filemenu.Rule) bool { return r.ID == p.selected })
	to := i + direction
	if i <= 0 || to <= 0 || to >= len(p.model.Rules) {
		return
	}
	p.model.Rules[i], p.model.Rules[to] = p.model.Rules[to], p.model.Rules[i]
	p.save()
	p.rebuild()
}

func (p *fileMenuPage) itemActions() {
	p.popup(menuText("ItemActions", "Item…"), []vtui.MenuItem{
		{Text: menuText("Details", "Details…"), OnClick: func() {
			p.describe()
			vtui.ShowMessageOn(p.center.Window, menuText("Details", "Details…"), p.status, []string{menuText("OK", "OK")})
		}},
		{Text: menuText("Visibility", "Show / hide / approve"), OnClick: p.toggleItem},
		{Text: menuText("Rename", "Rename"), OnClick: p.renameItem},
		{Text: menuText("EditCommand", "Edit / change linked command…"), OnClick: p.editCommand},
		{Text: menuText("Rebind", "Match missing system action…"), OnClick: p.rebindAction},
		{Text: menuText("Override", "Override in selected rule"), OnClick: func() { p.local = true; p.describe() }},
		{Text: menuText("Inherited", "Edit inherited source"), OnClick: func() { p.local = false; p.describe() }},
		{Text: menuText("Reset", "Reset local overrides"), OnClick: func() {
			r, ok := p.selectedRow()
			if !ok {
				return
			}
			p.load()
			rule := p.rule()
			for i := range rule.Patches {
				v := &rule.Patches[i]
				if v.Key == r.entry.Key && v.Added != nil {
					v.Label = nil
					v.Visible = nil
					v.Parent = nil
					v.Before = nil
				}
			}
			rule.Patches = slices.DeleteFunc(rule.Patches, func(v filemenu.Patch) bool { return v.Key == r.entry.Key && v.Added == nil })
			p.save()
			p.rebuild()
		}},
		{Text: menuText("Up", "Move up"), OnClick: func() { p.moveItem(-1) }}, {Text: menuText("Down", "Move down"), OnClick: func() { p.moveItem(1) }},
		{Text: menuText("MoveTo", "Move to submenu…"), OnClick: p.moveTo},
		{Text: menuText("Add", "Add…"), OnClick: p.addItem},
	})
}
