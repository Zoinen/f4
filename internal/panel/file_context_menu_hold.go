package panel

import (
	"time"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

const fileMenuHoldDuration = 700 * time.Millisecond
const fileMenuHoldIndicatorDelay = 150 * time.Millisecond

type fileMenuHold struct {
	x, y      int
	started   time.Time
	step      int
	selection *fileMenuSelection
	timer     *time.Timer
}

func (pf *PanelsFrame) cancelFileMenuHold() {
	if h := pf.fileMenuHold; h != nil {
		if h.timer != nil {
			h.timer.Stop()
		}
		pf.fileMenuHold = nil
		vtui.FrameManager.Redraw()
	}
}

func (pf *PanelsFrame) updateFileMenuHold(e *vtinput.InputEvent) {
	h := pf.fileMenuHold
	if h == nil {
		return
	}
	move := e.MouseEventFlags&vtinput.MouseMoved != 0
	release := !move && (!e.KeyDown || e.ButtonState == 0)
	if release || e.WheelDirection != 0 || int(e.MouseX) != h.x || int(e.MouseY) != h.y ||
		(e.ButtonState != 0 && e.ButtonState != vtinput.RightmostButtonPressed) {
		pf.cancelFileMenuHold()
	}
}

func (pf *PanelsFrame) beginFileMenuHold(fp *FileSystemPanel, e *vtinput.InputEvent) {
	pf.cancelFileMenuHold()
	if e.ButtonState != vtinput.RightmostButtonPressed || e.WheelDirection != 0 ||
		e.MouseEventFlags&(vtinput.DoubleClick|vtinput.MouseMoved) != 0 || fp.ProviderOpenTask != nil ||
		fp.scrollMouseActive || fp.headerMouseActive {
		return
	}
	idx := fp.mouseEntryIndex(int(e.MouseX), int(e.MouseY))
	if idx < 0 || fp.Entries[idx].Name == ".." {
		return
	}
	s := captureFileMenuSelection(pf)
	if s == nil {
		return
	}
	h := &fileMenuHold{x: int(e.MouseX), y: int(e.MouseY), started: time.Now(), selection: s}
	pf.fileMenuHold = h
	pf.scheduleFileMenuHold(h)
	vtui.FrameManager.Redraw()
}

func (pf *PanelsFrame) scheduleFileMenuHold(h *fileMenuHold) {
	fm := vtui.FrameManager
	elapsed := time.Since(h.started)
	delay := min(fileMenuHoldDuration/8, max(0, fileMenuHoldDuration-elapsed))
	if elapsed < fileMenuHoldIndicatorDelay {
		delay = fileMenuHoldIndicatorDelay - elapsed
	}
	h.timer = time.AfterFunc(delay, func() {
		fm.PostTask(func() {
			if pf.fileMenuHold != h {
				return
			}
			if !pf.ShowPanels || pf.Closed || fm.GetTopFrame() != pf ||
				pf.GetActivePanel() != h.selection.panel || !h.selection.valid() {
				pf.cancelFileMenuHold()
				return
			}
			h.step = fileMenuHoldStep(time.Since(h.started))
			if h.step < 8 {
				fm.Redraw()
				pf.scheduleFileMenuHold(h)
				return
			}
			pf.cancelFileMenuHold()
			// Native menus own the button release. End the panel's selection
			// drag first so it cannot remain captured after menu dismissal.
			h.selection.panel.ProcessMouse(&vtinput.InputEvent{Type: vtinput.MouseEventType})
			pf.PanelMouseCapture = nil
			ShowFileContextMenuAt(pf, h.x, h.y, filemenu.PointerPoint())
		})
	})
}

func fileMenuHoldStep(elapsed time.Duration) int {
	return min(8, max(0, int(elapsed*8/fileMenuHoldDuration)))
}

func fileMenuHoldGlyph(elapsed time.Duration) rune {
	if elapsed < fileMenuHoldIndicatorDelay {
		return 0
	}
	progress := [...]rune{'⡀', '⡄', '⡆', '⡇', '⣇', '⣧', '⣷', '⣿'}
	return progress[min(fileMenuHoldStep(elapsed), len(progress)-1)]
}

func (pf *PanelsFrame) showFileMenuHold(scr *vtui.ScreenBuf) {
	h := pf.fileMenuHold
	if h == nil || !pf.ShowPanels || pf.Closed {
		return
	}
	char := fileMenuHoldGlyph(time.Since(h.started))
	if char == 0 {
		return
	}
	x := max(0, h.x)
	scr.Write(x, h.y, []vtui.CharInfo{{Char: uint64(char), Attributes: vtui.Palette[theme.ColPanelCursor]}})
}
