package dialog

import (
	"fmt"

	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/update"
	"github.com/unxed/vtui"
)

// ShowQtUpdate keeps the release notes at index 1 in every state. Only a
// packaged application with an installation host offers the install action.
func ShowQtUpdate(current string, candidate update.Candidate, canInstall bool) *vtui.Window {
	key := "UpdateSettings.QtCurrent"
	buttons := []string{i18n.Msg("vtui.Ok"), i18n.Msg("UpdateSettings.Notes")}
	ids := []string{"close", "notes"}
	if candidate.NeedsUpdate {
		key = "UpdateSettings.QtAvailable"
	}
	if canInstall {
		buttons[0] = i18n.Msg("UpdateSettings.Install")
		buttons = append(buttons, i18n.Msg("UpdateSettings.Later"))
		ids[0] = "install"
		ids = append(ids, "later")
	}
	message := fmt.Sprintf(i18n.Msg(key), current, candidate.DisplayVersion, update.QtRepository)
	dlg := vtui.ShowMessage(i18n.Msg("UpdateSettings.QtTitle"), message, buttons)
	dlg.SetId("qt-update")
	dlg.BodyIcon = "refresh-cw"
	for _, child := range dlg.GetChildren() {
		if button, ok := child.(*vtui.Button); ok {
			button.SetId("qt-update-" + ids[0])
			ids = ids[1:]
		}
	}
	return dlg
}
