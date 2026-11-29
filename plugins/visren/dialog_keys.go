package visren

import (
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

// PopupKeys follows the same focus, preview and undo states as ProcessKey.
func (d *Dialog) PopupKeys() []popupkeys.Action {
	var actions []popupkeys.Action
	add := func(enabled bool, key, caption, icon string) {
		actions = append(actions, popupkeys.Action{Key: key, Label: caption, Icon: icon, Disabled: !enabled})
	}
	if vtui.GlobalHelpEngine != nil {
		add(true, "F1", tr("KeyBar.F1", "Help"), "circle-question-mark")
	}
	add(true, "F2", tr("VisRen.Log", "Log renaming"), "notebook-pen")
	add(len(d.rows) > 0, "F3", tr("VisRen.FullName", "Full name"), "info")
	add(d.selectedTemplateIsTitle(), "F4", tr("VisRen.WordDivTitle", "Word delimiters"), "pilcrow")
	add(!d.selectedTemplateIsTitle() && !d.editorButton.IsDisabled(), "F4", d.editorButton.GetText(), "pencil")
	if d.maximized {
		add(true, "F5", tr("VisRen.RestoreSize", "Restore size"), "minimize")
	} else {
		add(true, "F5", tr("VisRen.Maximize", "Maximize"), "maximize")
	}
	add(d.plugin.hasUndo() && !d.undoMode, "F6", d.undoButton.GetText(), "undo-2")
	add(d.plugin.hasUndo(), "F8", tr("VisRen.ClearHistory", "Clear log"), "eraser")
	focus := d.GetFocusedItem()
	preview := focus == d.preview
	add(!preview, "F12", tr("VisRen.FocusPreview", "Preview"), "list")
	add(preview && !d.nameEdit.IsDisabled(), "F12", tr("VisRen.Name", "Name"), "text-cursor-input")
	add(focus == d.nameCombo || focus == d.extCombo, "Ins", tr("VisRen.InsertTemplate", "Insert template"), "list-plus")
	add(focus == d.namePlus || focus == d.extPlus, "Space", tr("VisRen.InsertTemplate", "Insert template"), "list-plus")
	add(focus == d.namePlus || focus == d.extPlus, "Enter", tr("VisRen.InsertTemplate", "Insert template"), "list-plus")
	editable := preview && !d.undoMode && len(d.engine.Items) > 0
	add(editable, "Del", tr("VisRen.RemoveFromList", "Remove from list"), "list-minus")
	add(editable && d.preview.cursor > 0, "CtrlUp", tr("Action.DriveMenu.MoveUp", "Move up"), "arrow-up")
	add(editable && d.preview.cursor+1 < len(d.engine.Items), "CtrlDown", tr("Action.DriveMenu.MoveDown", "Move down"), "arrow-down")
	add(preview && len(d.rows) > 0, "CtrlPgUp", tr("VisRen.Locate", "Locate file"), "folder-search")
	add(preview, "Left", tr("VisRen.ScrollTargetLeft", "Scroll target left"), "arrow-left")
	add(preview, "Right", tr("VisRen.ScrollTargetRight", "Scroll target right"), "arrow-right")
	add(preview, "AltLeft", tr("VisRen.ScrollSourceLeft", "Scroll source left"), "arrow-left")
	add(preview, "AltRight", tr("VisRen.ScrollSourceRight", "Scroll source right"), "arrow-right")
	add(preview, "CtrlLeft", tr("VisRen.MoveDividerLeft", "Move divider left"), "arrow-left")
	add(preview, "CtrlRight", tr("VisRen.MoveDividerRight", "Move divider right"), "arrow-right")
	add(preview, "CtrlNum5", tr("VisRen.ResetColumns", "Reset columns"), "rotate-ccw")
	return popupkeys.InsertAliases(actions)
}
