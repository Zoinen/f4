package panel

import (
	"github.com/unxed/vtui"
)

func (f *DriveMenuFrame) SemanticMenuControl() (*vtui.VMenu, string) { return f.VMenu, "" }
func (f *BookmarksFrame) SemanticMenuControl() (*vtui.VMenu, string) { return f.VMenu, "" }
func (f *UserMenuFrame) SemanticMenuControl() (*vtui.VMenu, string)  { return f.VMenu, "" }
