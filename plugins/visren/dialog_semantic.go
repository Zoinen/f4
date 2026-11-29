package visren

import (
	"slices"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtui"
)

// SemanticNode describes the controls that Visual Rename paints itself in the console.
func (d *Dialog) SemanticNode(ctx *vtui.SemanticContext) map[string]any {
	node := d.Window.SemanticNode(ctx)
	node["layout"], node["zoomed"] = "visualRename", d.maximized
	children := slices.DeleteFunc(semantic.AppMapSlice(node["children"]), func(child map[string]any) bool {
		return child["id"] == vtui.SemanticID(d.logLeft) || child["id"] == vtui.SemanticID(d.logRight)
	})
	node["children"] = children
	for _, child := range children {
		switch child["id"] {
		case vtui.SemanticID(d.preview):
			d.preview.describeTable(child)
			child["rowDetails"], child["reorderRows"] = true, !d.undoMode
		case vtui.SemanticID(d.namePlus), vtui.SemanticID(d.extPlus):
			child["kind"], child["variant"], child["text"] = "button", "tool", "+"
			child["toolTipText"] = tr("VisRen.InsertTemplate", "Insert template")
		case vtui.SemanticID(d.separators[6]):
			child["kind"], child["text"] = "separator", ""
		case vtui.SemanticID(d.separators[7]):
			child["kind"], child["text"] = "separator", tr("VisRen.BeforeAfter", "name before - name after")
		case vtui.SemanticID(d.logCheck):
			child["layoutRole"], child["activateRule"] = "ruled-checkbox", true
			child["x"], child["w"] = d.X1+2, d.X2-d.X1-3
		case vtui.SemanticID(d.searchEdit), vtui.SemanticID(d.replaceEdit):
			child["preserveColumn"] = true
		}
	}
	return node
}

func (p *previewList) describeTable(node map[string]any) {
	node["kind"], node["showHeader"], node["layoutRole"] = "table", false, "rename-preview"
	node["cursor"], node["top"] = p.cursor, p.top
	node["columns"] = []map[string]any{{"width": p.divider, "title": ""}, {"width": max(1, p.contentWidth()-p.divider-1), "title": ""}}
	rows := make([]map[string]any, len(p.rows))
	for i, row := range p.rows {
		rows[i] = map[string]any{"cells": []string{row.Item.Source, row.Destination}}
		if len(row.Matches)+len(row.ReplacementMatches) != 0 {
			rows[i]["matches"] = [][]TextRange{row.Matches, row.ReplacementMatches}
		}
	}
	node["rows"], node["columnOffsets"] = rows, []int{p.srcOffset, p.dstOffset}
}

func (d *Dialog) HandleSemanticAction(action map[string]any) bool {
	name := action["action"]
	switch action["target"] {
	case vtui.SemanticID(d.Window), vtui.SemanticID(d):
		switch name {
		case "dialog.zoom":
			if zoomed, ok := action["zoomed"].(bool); ok && zoomed != d.maximized {
				d.toggleZoom()
			}
			return true
		case "dialog.geometry":
			width, height := d.X2-d.X1+1, d.Y2-d.Y1+1
			if !d.Window.HandleSemanticAction(map[string]any{
				"action": name, "target": vtui.SemanticID(d.Window),
				"x": action["x"], "y": action["y"], "w": action["w"], "h": action["h"],
			}) {
				return false
			}
			if width != d.X2-d.X1+1 || height != d.Y2-d.Y1+1 {
				d.recordResize()
			}
			return true
		}
	case vtui.SemanticID(d.namePlus), vtui.SemanticID(d.extPlus):
		button := d.namePlus
		if action["target"] == vtui.SemanticID(d.extPlus) {
			button = d.extPlus
		}
		if name == "control.activate" {
			return button.fire()
		}
	case vtui.SemanticID(d.logCheck):
		if name == "control.activate" {
			d.clearUndoLog()
			return true
		}
	case vtui.SemanticID(d.preview):
		switch name {
		case "control.scroll":
			d.preview.setTop(d.preview.top + semantic.Int(action["delta"]))
			return true
		case "control.select", "control.activate", "control.move", "control.details":
			idx := semantic.Int(action["index"])
			if action["index"] == nil || idx < 0 || idx >= len(d.preview.rows) {
				return false
			}
			d.SetFocusedItem(d.preview)
			if name == "control.move" {
				if d.undoMode {
					return false
				}
				d.movePreviewRow(d.preview.cursor, idx)
			}
			d.preview.cursor = idx
			d.preview.ensureVisible()
			if name == "control.activate" {
				d.navigateToCurrent()
			} else if name == "control.details" {
				d.showDetails()
			}
			return true
		}
	}
	return d.Window.HandleSemanticAction(action)
}
