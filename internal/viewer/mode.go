package viewer

import (
	"context"
	"path/filepath"
	"strings"

	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

// DocumentSession follows a file between the plain and formatted readers.
// In particular a change of reader must not release a temporary backing file
// or invoke the workspace's final close hook.
type DocumentSession struct {
	SourceItem      *vfs.ViewerPanelItem
	OnClose         func()
	OnDocumentClose func(vtui.Frame)
	pending         *vtui.TaskContext
	target          string
}

func (s *DocumentSession) Finish(frame vtui.Frame) {
	s.CancelSwitch()
	onClose, onDocumentClose := s.OnClose, s.OnDocumentClose
	s.OnClose, s.OnDocumentClose = nil, nil
	if onClose != nil {
		onClose()
	}
	if onDocumentClose != nil {
		onDocumentClose(frame)
	}
}

func (s *DocumentSession) CancelSwitch() {
	if s.pending != nil {
		s.pending.Cancel()
		s.pending = nil
	}
}

// PrepareMode leaves the old reader on screen while the VFS is busy. A late
// completion still gets to release its resources, but cannot take over a tab.
func (s *DocumentSession) PrepareMode(from vtui.Frame, mode string, load func(context.Context) error, complete func(error)) {
	if s.pending != nil && s.target == mode {
		return
	}
	s.CancelSwitch()
	s.target = mode
	fm := vtui.FrameManager
	s.pending = vtui.RunAsync(func(task *vtui.TaskContext) {
		err := load(vfs.WithElevationScope(task.Context))
		task.RunOnUIWithRedrawDecision(func() bool {
			defer task.Cancel()
			current := s.pending == task
			if current {
				s.pending = nil
			}
			if !current || from.IsDone() || fm != vtui.FrameManager || fm.GetTopFrame() != from {
				complete(context.Canceled)
				return false
			}
			complete(err)
			return true
		})
	})
}

// ViewerModes describes manual choices. File extensions and the automatic
// F3 preference only control which reader opens initially.
func ViewerModes(fs vfs.VFS, path string) []extui.ViewerModeModel {
	modes := []extui.ViewerModeModel{
		{ID: "text", Text: i18n.Msg("Viewer.ModeText"), Icon: "file-text"},
		{ID: "hex", Text: i18n.Msg("Viewer.ModeHex"), Icon: "binary"},
		{ID: "decode", Text: i18n.Msg("Viewer.ModeDisasm"), Icon: "file-code"},
	}
	if fs == nil || path == "" {
		return modes
	}
	if semantic.MarkdownViewerEnabled.Load() {
		label := "Markdown"
		if strings.EqualFold(filepath.Ext(path), ".pdf") {
			label = "PDF"
		}
		modes = append(modes, extui.ViewerModeModel{ID: "markdown", Text: label, Icon: "book-open"})
	}
	if OfficeAvailable() {
		modes = append(modes, extui.ViewerModeModel{ID: "office", Text: "Office", Icon: "file-type"})
	}
	return modes
}

func (vv *ViewerView) ViewMode() string {
	if vv.DecodeMode {
		return "decode"
	}
	if vv.HexMode {
		return "hex"
	}
	return "text"
}

// CycleViewMode advances text, hex and disassembly while invalidating unfinished layout work.
func (vv *ViewerView) CycleViewMode() {
	switch vv.ViewMode() {
	case "text":
		vv.SetViewMode("hex")
	case "hex":
		vv.SetViewMode("decode")
	default:
		vv.SetViewMode("text")
	}
}

// SetViewMode selects a plain reader directly, avoiding intermediate F4 steps.
func (vv *ViewerView) SetViewMode(mode string) bool {
	if mode != "text" && mode != "hex" && mode != "decode" {
		return false
	}
	vv.CancelSwitch()
	vv.HexAuto = false
	if mode == vv.ViewMode() {
		return true
	}
	vv.SemanticLayoutRevision++
	vv.SemanticNeedsReflow = true
	vv.SemanticPendingScroll = false
	vv.SemanticProjection, vv.ConsoleProjection = nil, nil
	vv.SemanticWrapSeek = SemanticWrapSeekState{}
	vv.HexMode = mode == "hex"
	vv.DecodeMode = mode == "decode"
	if vv.HexMode {
		vv.TopOffset &= ^int64(0xF)
	}
	return true
}
