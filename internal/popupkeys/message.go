package popupkeys

import "github.com/unxed/f4/internal/i18n"

// Msg uses an existing UI caption as the label of a popup shortcut.
func Msg(key, message, icon string) Action {
	return Action{Key: key, Label: i18n.Msg(message), Icon: icon}
}
