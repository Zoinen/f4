package theme

import (
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
)

// ApplyDocumentIcon uses the same rules as panel rows, including plugin icons.
// A direct open or Save As has no matching row. Use name-only rules then,
// without requesting filesystem metadata during painting.
func ApplyDocumentIcon(surface *extui.SurfaceModel, source *vfs.ViewerPanelItem) {
	item := &vfs.VFSItem{Name: surface.BaseName}
	known := source != nil && source.URI == surface.Path
	if known {
		item = &source.Item
	}
	if id, style := GlobalFileHighlighter.SemanticStyle(item, known); id != "" {
		surface.FileStyle = &style
		surface.IconColor = style.Normal.Foreground
	}
}
