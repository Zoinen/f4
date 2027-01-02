package panel

import (
	"strconv"

	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
)

// A preset is immutable so the deferred metadata reader can use the same
// formatting as the first page even after another panel mode is selected.
type galleryPanelPreset struct {
	mode       ViewMode
	settings   PanelViewSettings
	stripes    int
	fields     []string
	generation uint64
}

// Optional, immutable enrichment for local rows. Do not put these values into
// the directory listing itself: an ordinary refresh has no such fields.
type panelModeMetadata struct {
	owner, group string
	physical     int64
	links        uint64
	known        vfs.MetadataFields
}

func (p *galleryPanelPreset) shows(kind PanelColumnType) bool {
	return panelColumnsShow(p.settings.Columns, kind) || panelColumnsShow(p.settings.StatusColumns, kind)
}

func (pf *PanelsFrame) wideFromPanelPreset() bool {
	if !pf.Wide || pf.WidePanel < 0 || pf.WidePanel > 1 {
		return false
	}
	fp, ok := pf.Panels[pf.WidePanel].(*FileSystemPanel)
	return ok && fp.galleryPreset != nil && fp.galleryPreset.settings.FullScreen
}

func (fp *FileSystemPanel) usesGalleryPanelMode(mode ViewMode) bool {
	if fp.galleryPreset != nil {
		return fp.galleryPreset.mode == mode
	}
	switch fp.effectiveGalleryLayoutMode() {
	case GalleryLayoutDetails:
		return mode == ViewModeDetailed
	case GalleryLayoutColumns:
		return (mode == ViewModeMedium && fp.effectiveGalleryColumnCount() == 2) ||
			(mode == ViewModeBrief && fp.effectiveGalleryColumnCount() == 3)
	}
	return false
}

func nativePanelPreset(mode ViewMode) *galleryPanelPreset {
	settings := PanelViewModeSettings(mode)
	// Keep the ordinary GUI views (including the user's Details columns)
	// until a mode has an explicit definition of its own.
	if mode < ViewModeWide && !PanelViewModeCustomized(mode) {
		return nil
	}
	if len(settings.Columns) == 0 {
		return nil
	}
	_, stripes := panelColumnStripes(settings.Columns)
	fields := make([]string, len(settings.Columns))
	for i, col := range settings.Columns {
		token, _ := ViewSettingsToText([]PanelColumn{col})
		if col.Width == 0 {
			col.Width = panelColumnDefaultWidth(col)
			settings.Columns[i].Width = col.Width
		}
		if col.Percent {
			col.Width = panelColumnDefaultWidth(col)
		}
		fields[i] = "panel." + token + "." + strconv.Itoa(col.Width)
	}
	return &galleryPanelPreset{mode: mode, settings: settings, stripes: stripes, fields: fields, generation: panelViewModes.generation}
}

func (fp *FileSystemPanel) setGalleryPanelMode(mode ViewMode) {
	preset := nativePanelPreset(mode)
	layout, count := GalleryLayoutDetails, 0
	switch {
	case preset != nil:
		if preset.stripes > 1 {
			layout, count = GalleryLayoutColumns, preset.stripes
		}
	case mode == ViewModeMedium:
		layout, count = GalleryLayoutColumns, 2
	case mode == ViewModeBrief:
		layout, count = GalleryLayoutColumns, 3
	}
	fp.setGalleryLayoutState(layout, count, preset)
}

func (p *galleryPanelPreset) widthKey(id string) string {
	return "preset." + strconv.Itoa(p.mode.Key()) + "." + id
}

func (p *galleryPanelPreset) columns(widths map[string]int) []extui.PanelColumnModel {
	roles := [...]string{
		NameColumn: "name", SizeColumn: "size", PhysicalColumn: "physical",
		DateColumn: "date", TimeColumn: "time", WDateColumn: "modified",
		CDateColumn: "created", ADateColumn: "accessed", ChDateColumn: "changed",
		AttrColumn: "attributes", OwnerColumn: "owner", GroupColumn: "group", LinkCountColumn: "links",
	}
	perStripe := len(p.fields) / p.stripes
	columns := make([]extui.PanelColumnModel, 0, perStripe)
	seen := make(map[string]bool)
	for i, col := range p.settings.Columns[:perStripe] {
		role := roles[col.Type]
		if seen[role] {
			role += strconv.Itoa(i)
		}
		seen[role] = true
		c := extui.PanelColumnModel{
			ID: role, Role: role, Index: i, Title: panelColumnTitle(col.Type),
			Width: col.Width, AutoWidth: true, Alignment: "left", PresetField: p.fields[i],
			Percent: col.Percent, Mark: col.Flags&ColumnMark != 0, UppercaseDirs: p.settings.UppercaseDirs,
		}
		if width := widths[p.widthKey(role)]; width > 0 {
			c.Width, c.AutoWidth, c.Percent = width, false, false
		}
		if col.Type == SizeColumn || col.Type == PhysicalColumn || col.Type == LinkCountColumn {
			c.Alignment = "right"
		}
		if sort, ok := panelColumnSortMode(col.Type); ok {
			c.SortMode, c.Sortable = sortModeName(sort), true
		}
		if p.stripes > 1 {
			for j := i; j < len(p.fields); j += perStripe {
				c.StripeFields = append(c.StripeFields, p.fields[j])
			}
		}
		columns = append(columns, c)
	}
	return columns
}

func (p *galleryPanelPreset) displayFields(filesystem vfs.VFS, entry *FileEntry) extui.M {
	if p == nil {
		return nil
	}
	var fields extui.M
	for i, col := range p.settings.Columns {
		if col.Type == NameColumn && i%(len(p.fields)/p.stripes) == 0 {
			continue
		}
		if _, alreadyFormatted := fields[p.fields[i]]; alreadyFormatted {
			continue
		}
		if col.Percent {
			col.Width = panelColumnDefaultWidth(col)
		}
		if fields == nil {
			fields = make(extui.M, len(p.fields))
		}
		value := ""
		switch {
		case col.Type == NameColumn:
			value = entry.catalogName(filesystem)
		case col.Type == SizeColumn && !entry.IsDir && semanticFileSizeValue(entry) < 0:
			// A phased directory listing has not reported this size yet.
		default:
			value = panelMetadataText(filesystem, entry, col)
		}
		fields[p.fields[i]] = value
	}
	return fields
}

func (fp *FileSystemPanel) galleryPresetSignature() string {
	if p := fp.galleryPreset; p != nil {
		return strconv.Itoa(p.mode.Key()) + ":" + strconv.FormatUint(p.generation, 10)
	}
	return ""
}
