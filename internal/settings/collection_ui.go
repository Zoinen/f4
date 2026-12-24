package settings

import (
	"context"
	"fmt"
	"strings"
	"sync/atomic"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/filegroups"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/sdk/f4settings"
	"github.com/unxed/vtui"
)

var settingsRecordCounter atomic.Uint64

type settingsRecordRow struct {
	center     *settingsCenter
	collection f4settings.Collection
	record     f4settings.Record
}

func (r settingsRecordRow) GetCellText(int) string {
	if r.collection.ID == "filegroups" {
		return fileGroupRecordLabel(r.record)
	}
	if name := r.record.Values[r.collection.NameField]; name != "" {
		return name
	}
	if slot, ok := strings.CutPrefix(r.collection.ID, fileGroupActionPrefix); ok {
		if command := strings.TrimSpace(r.record.Values["command."+slot]); command != "" {
			firstLine, _, _ := strings.Cut(command, "\n")
			return strings.TrimSpace(firstLine)
		}
	}
	return Phrase("(unnamed)")
}

type settingsRecordMatchKey struct{ collection, record, name string }

func (r settingsRecordRow) GetCellAttr(_ int, attr uint64) uint64 {
	if strings.TrimSpace(r.center.query) == "" {
		return attr
	}
	r.center.ensureSearchCache()
	key := settingsRecordMatchKey{r.collection.ID, r.record.ID, r.GetCellText(0)}
	matched, known := r.center.recordMatchCache[key]
	if !known {
		f := settingsCollectionField(r.collection)
		f.Aliases = append(f.Aliases, key.name)
		matched = r.center.matches(f)
		r.center.recordMatchCache[key] = matched
	}
	if !matched {
		return vtui.DimColor(attr)
	}
	return attr
}

type settingsButtonRow struct {
	*vtui.Group
	buttons []*vtui.Button
}

func (b *settingsButtonRow) SetPosition(x1, y1, x2, y2 int) {
	b.Group.SetPosition(x1, y1, x2, y2)
	x := x1
	for _, button := range b.buttons {
		width := vtui.StringWidth(button.GetCaption()) + 4
		button.SetPosition(x, y1, min(x2, x+width-1), y1)
		x += width + 1
	}
}

func (c *settingsCenter) rebuildCategory() {
	for _, session := range c.sessions {
		if session.catalog.ID == "core.filegroups" && session.draft.PreviewFunc != nil {
			if err := session.draft.PreviewFunc(session.draft); err != nil {
				c.status = err.Error()
			}
		}
	}
	if c.recordOnly {
		c.SetTitle(c.recordTitle)
	} else {
		c.SetTitle(c.windowTitle())
	}
	c.apply.SetText(settingsText("Apply", "&Apply"))
	c.ok.SetText(i18n.Msg("vtui.Ok"))
	c.cancel.SetText(i18n.Msg("vtui.Cancel"))
	c.previous.SetText(settingsText("Previous", "Previous match"))
	c.next.SetText(settingsText("Next", "Next match"))
	c.previous.ScreenObject.SetText("[←]")
	c.next.ScreenObject.SetText("[→]")
	c.clearSearch.SetText(settingsText("ClearSearch", "Clear search"))
	id := c.category
	c.offsets[id] = c.page.scroll
	focused := ""
	if item := c.page.GetFocusedItem(); item != nil {
		focused = item.GetId()
	}
	c.category = ""
	c.selectCategory(id)
	c.layoutWindow()
	for _, row := range c.page.rows {
		if row.control != nil && row.control.GetId() == focused {
			c.page.SetFocusedItem(row.control)
			c.describe(row)
			break
		}
	}
}

func (c *settingsCenter) addCollections(category string) {
	for _, s := range c.sessions {
		for _, col := range s.catalog.Collections {
			if col.Category != category {
				continue
			}
			if col.ID == "filegroups" {
				c.addFileGroupContext(s)
			}
			meta := f4settings.Field{ID: col.ID, Category: category, Group: col.Group, Label: col.Label, Description: col.Description}
			actionCollection := isFileGroupActionCollection(col.ID)
			visible := c.collectionRecordIndices(s, col.ID)
			listHeight := 5
			if actionCollection {
				listHeight = max(1, min(listHeight, len(visible)))
			}
			if c.fullLists {
				listHeight = max(listHeight, len(s.draft.Records[col.ID]))
			}
			table := vtui.NewTable(0, 0, 20, listHeight, []vtui.TableColumn{{Width: 0}})
			table.ShowHeader = false
			table.ShowSeparators = false
			settingsDialogTable(table)
			featureDisabled := actionCollection && !fileGroupFeatureEnabled(s.draft.Values, "Associations")
			table.SetDisabled(featureDisabled)
			// Record lists are editable settings surfaces, like the adjacent inputs.
			table.ColorTextIdx = vtui.ColDialogEdit
			// The cursor row is the record the fields below edit. The dialog
			// cursor colour is the same black on cyan as the edit surface, so
			// a clicked record looked like all the others (#1148). Mark it the
			// way a combo dropdown marks its cursor on that surface, and keep
			// the mark while the focus is in those fields, as far2l's dialog
			// lists do: that is when it tells which record is being edited.
			table.ColorSelectedTextIdx = vtui.ColDialogComboSelectedText
			table.AlwaysShowCursor = true
			table.SetId("collection:" + col.ID)
			var rows []vtui.TableRow
			for _, index := range visible {
				record := s.draft.Records[col.ID][index]
				rows = append(rows, settingsRecordRow{c, col, record})
			}
			table.SetRows(rows)
			key := "record:" + col.ID
			selected := c.offsets[key]
			visualSelected := 0
			if len(visible) > 0 {
				selected = visible[0]
				for i, index := range visible {
					if index == c.offsets[key] {
						selected = index
						visualSelected = i
						break
					}
				}
				c.offsets[key] = selected
			}
			table.SetSelectPos(visualSelected)
			if col.ID == "filegroups" {
				table.QuickSearch = true
				table.SetSearchText(c.fileGroupSearch)
				for position := 0; position < table.ItemCount; position++ {
					if table.RowAt(position) == visualSelected {
						table.SetSelectPos(position)
						break
					}
				}
			}
			if c.fullLists {
				// The whole list is on the page: the table must not scroll
				// inside itself to keep a low row in sight (f4#1148).
				table.TopPos = 0
			}
			r := &settingsRow{field: meta, session: s, control: table, controlHeight: listHeight, match: true}
			if n := len(c.page.rows); (category == driveBookmarksPage || category == driveLinksPage) && n > 0 && !c.page.rows[n-1].heading {
				// A blank line between a section switch and its list (f4#1148).
				r.padTop = 1
			}
			if !c.recordOnly {
				c.page.AddItem(table)
				c.page.rows = append(c.page.rows, r)
			}
			table.OnSelect = func(i int) {
				i = table.RowAt(i)
				if i < 0 || i >= len(visible) {
					return
				}
				i = visible[i]
				if c.offsets[key] != i {
					c.offsets[key] = i
					c.rebuildCategory()
				}
			}
			if col.ID == "filegroups" {
				table.OnSearchChange = func(text string) {
					c.fileGroupSearch = text
					if row := table.RowAt(table.SelectPos); row >= 0 && row < len(visible) {
						c.offsets[key] = visible[row]
					}
					c.rebuildCategory()
				}
			}
			bar := &settingsButtonRow{Group: vtui.NewGroup(0, 0, 20, 1)}
			bar.SetId("collection-actions:" + col.ID)
			button := func(label string, run func()) *vtui.Button {
				b := vtui.NewButton(0, 0, Phrase(label))
				b.SetDisabled(featureDisabled)
				b.SetId(fmt.Sprintf("collection-action:%s:%d", col.ID, len(bar.buttons)))
				b.OnClick = run
				bar.buttons = append(bar.buttons, b)
				bar.AddItem(b)
				return b
			}
			if !col.Fixed && !c.recordOnly {
				button("Add", func() {
					if col.ID == "filegroups" {
						c.fileGroupSearch = ""
					}
					values := map[string]string{}
					for _, f := range col.Fields {
						value := f.Default
						if value == "" {
							switch f.Kind {
							case f4settings.Boolean:
								value = "false"
							case f4settings.Integer:
								value = "0"
							case f4settings.ChoiceKind:
								if len(f.Choices) > 0 {
									value = f.Choices[0].Value
								}
							}
						}
						values[f.ID] = value
					}
					record := f4settings.Record{ID: fmt.Sprintf("new:%s:%d", col.ID, settingsRecordCounter.Add(1)), Values: values}
					if col.ID == "filegroups" || actionCollection {
						record.ID = filegroups.NewID()
					}
					if col.ID == "filegroups" {
						record.Values["group.IconTheme"] = ""
						if c.fileGroupScopeFilter == "theme" {
							record.Values["group.IconTheme"] = fileGroupActiveTheme
						}
					}
					if col.ID == "filegroups" {
						c.appendFileGroup(s, record)
					} else {
						s.draft.Records[col.ID] = append(s.draft.Records[col.ID], record)
						c.offsets[key] = len(s.draft.Records[col.ID]) - 1
					}
					settingsTraceRecords(s, col.ID, "add", record.ID)
					c.rebuildCategory()
				})
				remove := button("Delete", func() {
					if len(visible) == 0 {
						return
					}
					records := s.draft.Records[col.ID]
					if selected >= len(records) {
						return
					}
					// Removing a record is the one destructive button on
					// this page, and the row it acts on is a single click
					// away from the one next to it, so it asks first
					// (#1148). The shared Delete.* resources keep the
					// wording in every bundled language.
					name := strings.TrimSpace(records[selected].Values[col.NameField])
					if name == "" {
						name = Phrase("(unnamed)")
					}
					confirm := vtui.ShowMessageOn(c, i18n.Msg("Delete.Title"), fmt.Sprintf(i18n.Msg("Delete.Confirm"), name), []string{i18n.Msg("Delete.Btn"), i18n.Msg("vtui.Cancel")})
					confirm.OnResult = func(choice int) {
						if choice != 0 {
							return
						}
						records := s.draft.Records[col.ID]
						if selected < len(records) {
							removed := records[selected].ID
							s.draft.Records[col.ID] = append(records[:selected], records[selected+1:]...)
							if col.ID == "filegroups" {
								removeFileGroupCommands(s.draft, removed)
							}
							settingsTraceRecords(s, col.ID, "delete", removed)
							c.rebuildCategory()
						}
					}
				})
				if actionCollection && len(visible) == 0 {
					remove.SetDisabled(true)
				}
			}
			if col.Ordered && !c.recordOnly {
				for _, direction := range []int{-1, 1} {
					label := "Down"
					if direction < 0 {
						label = "Up"
					}
					next := -1
					if position := visualSelected + direction; position >= 0 && position < len(visible) {
						next = visible[position]
					}
					move := button(label, func() {
						records := s.draft.Records[col.ID]
						if col.ID == "filegroups" && selected >= 0 && selected < len(records) && next >= 0 &&
							records[selected].Values["group.IconTheme"] != records[next].Values["group.IconTheme"] {
							return
						}
						if selected >= 0 && selected < len(records) && next >= 0 && next < len(records) {
							records[selected], records[next] = records[next], records[selected]
							settingsTraceRecords(s, col.ID, "move "+label, records[next].ID)
							if col.ID == "bookmarks" {
								for i := range records {
									records[i].Values["bookmark.Name"] = fmt.Sprintf("%d: %s", i, records[i].Values["bookmark.Path"])
								}
							}
							c.offsets[key] = next
							c.rebuildCategory()
						}
					})
					if actionCollection && next < 0 {
						move.SetDisabled(true)
					}
				}
			}

			for _, action := range col.Actions {
				button(action.Label.Resolve(config.App.Language, i18n.Msg), func() {
					if len(visible) == 0 {
						return
					}
					if action.ID == "filegroups.reset" {
						c.resetFileGroup(s, selected)
						c.rebuildCategory()
						return
					}
					if action.RequiresApplied {
						for _, session := range c.sessions {
							if len(session.draft.Changed()) > 0 {
								c.status = Phrase("Apply pending changes before running this operation.")
								return
							}
						}
					}
					if selected >= len(s.draft.Records[col.ID]) {
						return
					}
					if s.contributed && !settingsProviderAlive(s.provider) {
						c.status = Phrase("Provider is no longer loaded.")
						return
					}
					original := s.draft.Records[col.ID][selected]
					snapshot := original
					snapshot.Values = map[string]string{}
					for k, v := range original.Values {
						snapshot.Values[k] = v
					}
					var updates map[string]string
					c.runBackground(func(ctx context.Context) error { var err error; updates, err = action.Run(ctx, snapshot); return err }, func(err error) {
						if err == nil {
							for k, v := range updates {
								original.Values[k] = v
							}
							c.status = Phrase("Operation completed. Apply to save staged changes.")
							c.rebuildCategory()
						}
					})
				})
			}
			if len(bar.buttons) > 0 {
				c.page.AddItem(bar)
				c.page.rows = append(c.page.rows, &settingsRow{field: f4settings.Field{Category: category, Group: col.Group, Label: f4settings.Text{English: "Edit records"}, Description: col.Description}, session: s, control: bar, match: true})
			}
			if len(visible) > 0 && selected < len(s.draft.Records[col.ID]) {
				record := s.draft.Records[col.ID][selected]
				for _, field := range col.Fields {
					f := field
					if featureDisabled {
						f.Unavailable = "Enable associations to edit commands."
					}
					if f.ID == "group.IconTheme" {
						f.Choices = []f4settings.Choice{
							{Value: "", Label: f4settings.Text{English: "Universal"}},
							{Value: fileGroupActiveTheme, Label: f4settings.Text{English: "Current theme: " + fileGroupThemeName(fileGroupActiveTheme), Literal: true}},
						}
					}
					if strings.HasPrefix(col.ID, "usermenu.") && strings.HasSuffix(f.ID, ".Parent") {
						prefix := strings.TrimSuffix(f.ID, "Parent")
						f.Kind = f4settings.ChoiceKind
						f.Label = f4settings.Text{English: "Parent submenu"}
						f.Choices = []f4settings.Choice{{Value: "", Label: f4settings.Text{English: "Root"}}}
						for _, parent := range s.draft.Records[col.ID] {
							if parent.ID != record.ID && parent.Values[prefix+"Submenu"] == "true" {
								f.Choices = append(f.Choices, f4settings.Choice{Value: parent.ID, Label: f4settings.Text{English: parent.Values[prefix+"Label"], Literal: true}})
							}
						}
					}
					f.Category = category
					f.Group = col.Group
					if col.ID == "filegroups" {
						f.Group = fileGroupFieldSection(f.ID)
					}
					r := &settingsRow{field: f, session: s, match: true}
					r.values = func() map[string]string { return record.Values }
					r.matchFunc = func() bool {
						meta := f
						meta.Aliases = append(append([]string(nil), f.Aliases...), record.Values[col.NameField])
						return c.matches(meta)
					}
					r.traceRecord = record.ID
					r.read = func() string {
						if f.ID == "group.Enabled" {
							if _, exists := record.Values[f.ID]; !exists {
								return "true"
							}
						}
						return record.Values[f.ID]
					}
					r.write = func(value string) {
						if f.ID == "group.IconTheme" && record.Values[f.ID] != value {
							c.moveFileGroupScope(s, record.ID, value)
							return
						}
						record.Values[f.ID] = value
						if col.ID == "bookmarks" {
							record.Values["bookmark.Name"] = fmt.Sprintf("%d: %s", selected, record.Values["bookmark.Path"])
						}
					}
					r.control = c.makeControl(r)
					r.control.SetId("record-field:" + col.ID + ":" + f.ID)
					if help, ok := r.control.(interface{ SetHelp(string) }); ok {
						help.SetHelp("Setting." + f.ID)
					}
					c.page.AddItem(r.control)
					c.page.rows = append(c.page.rows, r)
				}
			}
			if col.ID == "filegroups" {
				c.addFileGroupTools(s)
			}
		}
	}
}

func (c *settingsCenter) addCommands(category string) {
	for _, s := range c.sessions {
		for _, cmd := range s.catalog.Commands {
			if cmd.Category != category {
				continue
			}
			f := f4settings.Field{ID: cmd.ID, Category: category, Group: cmd.Group, Label: cmd.Label, Description: cmd.Description}
			button := vtui.NewButton(0, 0, cmd.Label.Resolve(config.App.Language, i18n.Msg))
			f.Enabled = func(map[string]string) string { return c.commandReason(cmd.Requires) }
			button.OnClick = func() {
				if reason := c.commandReason(cmd.Requires); reason != "" {
					c.status = reason
					return
				}
				if s.contributed && !settingsProviderAlive(s.provider) {
					c.status = Phrase("Provider is no longer loaded.")
					return
				}
				if cmd.ID == "usermenu.importFar3" {
					c.importFar3UserMenu()
					return
				}
				if cmd.Background {
					c.runBackground(cmd.Run, func(err error) {
						if err == nil && cmd.ID == "syntax.download" {
							c.refreshSchemeChoices()
						}
					})
					return
				}
				if err := cmd.Run(context.Background()); err != nil {
					c.status = err.Error()
				} else if cmd.ID == "syntax.reload" {
					c.refreshSchemeChoices()
				} else if cmd.ID == terminalColorDefaultsCommand {
					c.resetTerminalColors()
				}
			}
			button.SetId("settings-command:" + cmd.ID)
			c.page.AddItem(button)
			c.page.rows = append(c.page.rows, &settingsRow{field: f, session: s, control: button, match: true})
		}
	}
}

func settingsCollectionField(col f4settings.Collection) f4settings.Field {
	f := f4settings.Field{Category: col.Category, Group: col.Group, Label: col.Label, Description: col.Description}
	for _, field := range col.Fields {
		f.Aliases = append(f.Aliases, field.Label.Resolve(config.App.Language, i18n.Msg), field.Description.Resolve(config.App.Language, i18n.Msg))
		for _, choice := range field.Choices {
			f.Aliases = append(f.Aliases, choice.Label.Resolve(config.App.Language, i18n.Msg))
		}
	}
	return f
}
func settingsCollectionMatches(c *settingsCenter, s *settingsSession, col f4settings.Collection) bool {
	if strings.TrimSpace(c.query) == "" {
		return true
	}
	meta := settingsCollectionField(col)
	if c.matches(meta) {
		return true
	}
	for _, record := range s.draft.Records[col.ID] {
		f := meta
		f.Aliases = append(append([]string(nil), meta.Aliases...), record.Values[col.NameField])
		if c.matches(f) {
			return true
		}
	}
	return false
}

func settingsSingleLine(value string) error {
	if strings.ContainsAny(value, "\r\n") {
		return settingsError("value must be on one line")
	}
	return nil
}
