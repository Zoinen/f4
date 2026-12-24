//go:build !darwin

package panel

import (
	"github.com/unxed/vtui"
)

func macOSLocationsMenuItem(*PanelsFrame, int, *vtui.VMenu) (vtui.MenuItem, bool) {
	return vtui.MenuItem{}, false
}
