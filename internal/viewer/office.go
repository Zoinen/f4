package viewer

import (
	"context"
	"errors"
	"io"
	"path/filepath"
	"strings"

	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// OfficeView keeps the renderer alive across workspace switches. The Qt host
// requests only the selected sheet or page over the authenticated media channel.
type OfficeView struct {
	vtui.BaseFrame
	name, path, resource string
	command              string
	sequence             int
	release              func()
	OnClose, OnSource    func()
}

func CanViewOffice(path string) bool {
	switch strings.ToLower(filepath.Ext(path)) {
	case ".doc", ".docx", ".xls", ".xlsx":
		return officeFactory != nil && semantic.OfficeViewerEnabled.Load() && plughost.CurrentExtUiMediaBroker() != nil
	}
	return false
}

func NewOfficeView(ctx context.Context, fs vfs.VFS, path string) (*OfficeView, error) {
	return newOfficeView(ctx, fs, path, plughost.CurrentExtUiMediaBroker())
}

func newOfficeView(ctx context.Context, fs vfs.VFS, path string, b *plughost.ExtUiMediaBroker) (*OfficeView, error) {
	if b == nil || officeFactory == nil {
		return nil, errors.New("Office viewer unavailable")
	}
	f, err := fs.Open(ctx, path)
	if err != nil {
		return nil, err
	}
	defer func() { _ = f.Close() }()
	size := f.Size()
	if size < 1 || size > 64<<20 {
		return nil, errors.New("Office input outside size limit")
	}
	data := make([]byte, size)
	for pos := 0; pos < len(data); {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		n, err := f.ReadAt(ctx, data[pos:min(len(data), pos+(1<<20))], int64(pos))
		pos += n
		if err != nil && !(errors.Is(err, io.EOF) && pos == len(data)) {
			return nil, err
		}
		if n == 0 {
			return nil, io.ErrNoProgress
		}
	}
	name := fs.Base(path)
	id, release := b.RegisterOffice(officeFactory(name, data))
	if id == "" {
		return nil, errors.New("Office session closed")
	}
	return &OfficeView{name: name, path: path, resource: id, release: release}, nil
}

func (v *OfficeView) GetWorkspaceTabSurfaceKind() string { return "viewer" }
func (v *OfficeView) GetWorkspaceTabTitle() string       { return v.name }
func (v *OfficeView) GetTitle() string                   { return "View: " + v.name }
func (v *OfficeView) GetType() vtui.FrameType            { return vtui.TypeUser + 3 }
func (v *OfficeView) ResizeConsole(w, h int) {
	top := 0
	if vtui.FrameManager != nil {
		top = vtui.FrameManager.WorkspaceTopInset()
	}
	v.SetPosition(0, top, w-1, h-2)
}

func (v *OfficeView) SemanticNode(_ *vtui.SemanticContext) map[string]any {
	return extui.SurfaceModel{ID: vtui.SemanticID(v), Kind: "viewer", Mode: "office",
		DocumentKey: v.resource, Title: v.GetTitle(), Path: v.path, BaseName: v.name,
		OfficeCommand: v.command, OfficeSequence: v.sequence}.ToMap()
}

func (v *OfficeView) ProcessKey(e *vtinput.InputEvent) bool {
	if e == nil || e.Type != vtinput.KeyEventType || !e.KeyDown || App == nil {
		return false
	}
	return v.Perform(App.ActionForKey("Viewer", keymap.EventToHotkeyString(e)))
}

// Perform is also used by the command palette and key bar. Native navigation
// stays local to Qt, while each explicit command gets a distinct sequence.
func (v *OfficeView) Perform(command string) bool {
	if v.IsDone() {
		return false
	}
	switch command {
	case "Viewer.Quit":
		v.Close()
	case "Viewer.HexMode":
		v.Close()
		if v.OnSource != nil {
			v.OnSource()
		}
	case "Viewer.Search", "Viewer.SearchNext", "Viewer.SearchPrevious",
		"Viewer.OfficeNavigate", "Viewer.OfficePrevious", "Viewer.OfficeNext",
		"Viewer.OfficeZoomIn", "Viewer.OfficeZoomOut", "Viewer.OfficeZoomReset", "Viewer.OfficeCopy":
		v.command = command
		v.sequence++
		if vtui.FrameManager != nil {
			vtui.FrameManager.Redraw()
		}
	default:
		return false
	}
	return true
}

func (v *OfficeView) GetKeyLabels() *vtui.KeySet {
	return &vtui.KeySet{Normal: vtui.KeyBarLabels{2: i18n.Msg("KeyBar.ViewerF3"), 3: i18n.Msg("KeyBar.ViewerF4"),
		6: i18n.Msg("KeyBar.ViewerF7"), 9: i18n.Msg("KeyBar.ViewerF10")}}
}

func (v *OfficeView) Close() {
	if v.IsDone() {
		return
	}
	if v.release != nil {
		v.release()
	}
	v.BaseFrame.Close()
	if v.OnClose != nil {
		v.OnClose()
	}
}
