package popupkeys

// InsertAliases adds the printable and keypad shortcuts understood by
// vtui.DialogInsertKey to a popup's Insert action.
func InsertAliases(actions []Action) []Action {
	for _, a := range actions {
		if a.Key == "Ins" && a.Label != "" {
			for _, key := range []string{"=", "+", "Add"} {
				actions = append(actions, Action{Key: key, Label: a.Label, Icon: a.Icon, Disabled: a.Disabled})
			}
			break
		}
	}
	return actions
}
