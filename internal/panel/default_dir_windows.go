package panel

import "golang.org/x/sys/windows"

func defaultPanelDir() string {
	if dir, err := windows.KnownFolderPath(windows.FOLDERID_Documents, 0); err == nil && dir != "" {
		return dir
	}
	return panelHomeDir()
}
