package panel

import (
	"github.com/unxed/f4/internal/navtrace"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/terminal"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func (pf *PanelsFrame) pendingDocumentOpenOwnsKey(event *vtinput.InputEvent) bool {
	return HasPendingDocumentOpen(pf) && event != nil &&
		event.Type == vtinput.KeyEventType && event.KeyDown && event.VirtualKeyCode == vtinput.VK_ESCAPE &&
		event.ControlKeyState&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed|vtinput.LeftAltPressed|vtinput.RightAltPressed|vtinput.ShiftPressed) == 0
}

func (pf *PanelsFrame) terminalWorkspaceActive() bool {
	if vtui.FrameManager == nil {
		return true
	}
	for _, frame := range vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx) {
		if frame == pf {
			return true
		}
	}
	for _, screen := range vtui.FrameManager.Screens {
		for _, frame := range screen.Frames {
			if frame == pf {
				return false
			}
		}
	}
	return true
}

func (pf *PanelsFrame) negotiatePTYGeometry(pty terminal.PtyBackend, columns, rows, cellWidth, cellHeight int) {
	if pty == nil {
		return
	}
	if _, pixels := pty.(terminal.PtyPixelSizer); !pixels {
		cellWidth, cellHeight = 0, 0
	}
	geometry := PtyGeometry{columns, rows, cellWidth, cellHeight}
	if previous, known := pf.lastPTYGeometry[pty]; known && previous == geometry {
		return
	}
	acknowledged, err := terminal.SetPtySize(pty, columns, rows, cellWidth, cellHeight)
	if err != nil || !acknowledged {
		delete(pf.lastPTYGeometry, pty)
		if err != nil {
			vtui.DebugLog("PTY: resize to %dx%d failed: %v", columns, rows, err)
		}
		return
	}
	if pf.lastPTYGeometry == nil {
		pf.lastPTYGeometry = make(map[terminal.PtyBackend]PtyGeometry)
	}
	pf.lastPTYGeometry[pty] = geometry
	navtrace.NavigationBenchmarkUIEvent("terminal.geometry.negotiated", "columns", columns, "rows", rows)
}

func (pf *PanelsFrame) resizeTerminalGrid(columns, rows int) {
	pty := pf.localPTY()
	if pty != nil && terminal.WindowsShellSyntax() && pf.localShellIsActive() {
		pf.TermView.ResizeConPTY(columns, rows)
	} else {
		pf.TermView.Resize(columns, rows)
	}
	if pty == nil {
		return
	}
	pf.PtyMutex.Lock()
	defer pf.PtyMutex.Unlock()
	cw, ch := pf.TermView.CellSize()
	pf.negotiatePTYGeometry(pty, columns, rows, cw, ch)
	for _, remotePTY := range pf.RemotePtys {
		pf.negotiatePTYGeometry(remotePTY, columns, rows, cw, ch)
	}
}

func qtTerminalRefreshHz(value any) int {
	hz := float64(semantic.Int(value))
	switch n := value.(type) {
	case float64: // JSON numbers arrive as float64.
		hz = n
	case float32:
		hz = float64(n)
	}
	if hz >= 24 && hz <= 1000 && hz == float64(int(hz)) {
		return int(hz)
	}
	return defaultTerminalRefreshHz
}

func (pf *PanelsFrame) applyQtTerminalViewport(columns, rows, refreshHz int) {
	refreshChanged := pf.setTerminalOutputRefreshHz(refreshHz)
	// Only the fully exposed alternate screen negotiates PTY dimensions.
	// The primary-screen view can shrink independently for multiline input
	// or to show history underneath either panel.
	if !pf.TermView.OnAltScreen() {
		if pf.qtAltScreenGeometry.rows > 0 {
			pf.ResizeConsole(pf.LastW, pf.LastH)
		}
		return
	}
	if refreshChanged && rows > 0 && !pf.ShowPanels {
		// Publish pending output as the window changes displays, then start
		// the next burst on the new display's cadence.
		pf.requestTerminalOutputRedraw(true)
	}
	if columns <= 0 || rows <= 0 || pf.ShowPanels || !GUIViewModesAvailable() ||
		pf.ShellMode != terminal.ShellModeOwn || !pf.terminalWorkspaceActive() {
		return
	}
	pf.qtAltScreenGeometry = PtyGeometry{columns: columns, rows: rows}
	pf.resizeTerminalGrid(columns, rows)
}
