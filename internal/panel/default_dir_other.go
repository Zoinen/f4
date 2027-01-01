//go:build !windows

package panel

func defaultPanelDir() string {
	return panelHomeDir()
}
