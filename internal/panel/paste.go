package panel

import (
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// processCommandLinePaste keeps bracketed clipboard text in the editor's
// transaction. Paste markers have no KeyDown flag and must reach the editor
// before the normal key-only routing. Contents are literal text, not shortcuts
// or autocomplete requests.
func (pf *PanelsFrame) processCommandLinePaste(event *vtinput.InputEvent) bool {
	if pf.CmdLine == nil {
		return false
	}
	if event.Type == vtinput.PasteEventType && event.PasteStart {
		if pf.ShowPanels {
			if panel := pf.GetActivePanel(); panel != nil && panel.FastFindMode {
				return false
			}
			if panel := pf.AltPanels[pf.ActiveIdx]; panel != nil && panel.IsFocused() {
				return false
			}
		}
		ownsInput := pf.hiddenConsoleCommandLineOwnsInput() ||
			(pf.ShowPanels && pf.CmdLine.IsVisible() && (!pf.SearchFirstMode() || pf.CommandLineFocused))
		if !ownsInput {
			return false
		}
		pf.commandLinePasting = true
		pf.commandLinePasteCR = false
		pf.CmdLine.SyncInputOptions()
		return pf.CmdLine.Edit.ProcessKey(event)
	}
	if !pf.commandLinePasting {
		return false
	}
	if event.Type != vtinput.KeyEventType && event.Type != vtinput.PasteEventType {
		return false
	}
	if event.Type == vtinput.KeyEventType {
		if !event.KeyDown {
			return true
		}
		if isPasteLineBreak(event) {
			// Terminal input may report a raw LF as Ctrl+J. Supply the
			// character that a clipboard paste would have delivered.
			ch := '\n'
			if event.Char == '\r' || event.VirtualKeyCode == vtinput.VK_RETURN {
				ch = '\r'
			}
			if !pf.CmdLine.Edit.Multiline && ch == '\n' && pf.commandLinePasteCR {
				pf.commandLinePasteCR = false
				return true
			}
			pf.commandLinePasteCR = ch == '\r'
			return pf.CmdLine.Edit.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: ch})
		}
		pf.commandLinePasteCR = false
		if event.Char == 0 {
			// Apply the pending text before moving the cursor, then resume
			// the transaction for the remaining paste.
			pf.CmdLine.Edit.ProcessKey(&vtinput.InputEvent{Type: vtinput.PasteEventType})
			pf.CmdLine.Edit.ProcessKey(event)
			pf.CmdLine.Edit.ProcessKey(&vtinput.InputEvent{Type: vtinput.PasteEventType, PasteStart: true})
			return true
		}
	}
	handled := pf.CmdLine.Edit.ProcessKey(event)
	if event.Type == vtinput.PasteEventType && !event.PasteStart {
		pf.commandLinePasting = false
		pf.CmdLine.Edit.HistoryPos = -1
		vtui.DebugLog("[FIX] command-line clipboard paste committed")
	}
	return handled
}

// isPasteLineBreak: the Enter key, a CR or LF character, or the Ctrl+J a
// terminal driver shows for the byte 0x0A.
func isPasteLineBreak(e *vtinput.InputEvent) bool {
	if e.VirtualKeyCode == vtinput.VK_RETURN || e.Char == '\r' || e.Char == '\n' {
		return true
	}
	ctrl := e.ControlKeyState&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed) != 0
	return ctrl && e.VirtualKeyCode == vtinput.VK_J
}
