package visren

import (
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

// PopupKeys follows the same focus, preview and undo states as ProcessKey.
func (d *Dialog) PopupKeys() []popupkeys.Action {
	var actions []popupkeys.Action
	add := func(key, caption, icon string) {
		actions = append(actions, popupkeys.Action{Key: key, Label: caption, Icon: icon})
	}
	if vtui.GlobalHelpEngine != nil {
		add("F1", tr("KeyBar.F1", "Help"), "circle-question-mark")
	}
	add("F2", tr("VisRen.Log", "Log renaming"), "notebook-pen")
	if len(d.rows) != 0 {
		add("F3", tr("VisRen.FullName", "Full name"), "info")
	}
	if d.selectedTemplateIsTitle() {
		add("F4", tr("VisRen.WordDivTitle", "Word delimiters"), "pilcrow")
	} else if !d.editorButton.IsDisabled() {
		add("F4", d.editorButton.GetText(), "pencil")
	}
	if d.maximized {
		add("F5", tr("VisRen.RestoreSize", "Restore size"), "minimize")
	} else {
		add("F5", tr("VisRen.Maximize", "Maximize"), "maximize")
	}
	if d.plugin.hasUndo() {
		if !d.undoMode {
			add("F6", d.undoButton.GetText(), "undo-2")
		}
		add("F8", tr("VisRen.ClearHistory", "Clear log"), "eraser")
	}
	focus := d.GetFocusedItem()
	if focus != d.preview {
		add("F12", tr("VisRen.FocusPreview", "Preview"), "list")
	} else if !d.nameEdit.IsDisabled() {
		add("F12", tr("VisRen.Name", "Name"), "text-cursor-input")
	}
	if focus == d.nameCombo || focus == d.extCombo {
		add("Ins", tr("VisRen.InsertTemplate", "Insert template"), "list-plus")
		actions = popupkeys.InsertAliases(actions)
	}
	if focus == d.namePlus || focus == d.extPlus {
		add("Space", tr("VisRen.InsertTemplate", "Insert template"), "list-plus")
		add("Enter", tr("VisRen.InsertTemplate", "Insert template"), "list-plus")
	}
	if focus != d.preview {
		return actions
	}
	if !d.undoMode && len(d.engine.Items) != 0 {
		add("Del", tr("VisRen.RemoveFromList", "Remove from list"), "list-minus")
		if d.preview.cursor > 0 {
			add("CtrlUp", tr("Action.DriveMenu.MoveUp", "Move up"), "arrow-up")
		}
		if d.preview.cursor+1 < len(d.engine.Items) {
			add("CtrlDown", tr("Action.DriveMenu.MoveDown", "Move down"), "arrow-down")
		}
	}
	if len(d.rows) != 0 {
		actions = append(actions, popupkeys.Navigation()...)
		add("CtrlPgUp", tr("VisRen.Locate", "Locate file"), "folder-search")
	}
	add("Left", tr("VisRen.ScrollTargetLeft", "Scroll target left"), "arrow-left")
	add("Right", tr("VisRen.ScrollTargetRight", "Scroll target right"), "arrow-right")
	add("AltLeft", tr("VisRen.ScrollSourceLeft", "Scroll source left"), "arrow-left")
	add("AltRight", tr("VisRen.ScrollSourceRight", "Scroll source right"), "arrow-right")
	add("CtrlLeft", tr("VisRen.MoveDividerLeft", "Move divider left"), "arrow-left")
	add("CtrlRight", tr("VisRen.MoveDividerRight", "Move divider right"), "arrow-right")
	add("CtrlNum5", tr("VisRen.ResetColumns", "Reset columns"), "rotate-ccw")
	return actions
}
