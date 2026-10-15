package panel

import (
	"context"
	"testing"
	"time"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestFileMenuHoldProgressAndPalette(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(40, 10)
	vtui.FrameManager.Init(scr)
	pf := &PanelsFrame{ShowPanels: true, fileMenuHold: &fileMenuHold{x: 5, y: 3}}
	old := vtui.Palette[theme.ColPanelCursor]
	t.Cleanup(func() { vtui.Palette[theme.ColPanelCursor] = old })
	for step, char := range []rune("⡆⡇⣇⣧⣷⣿") {
		elapsed := time.Duration(step+2) * fileMenuHoldDuration / 8
		pf.fileMenuHold.started = time.Now().Add(-elapsed)
		vtui.Palette[theme.ColPanelCursor] = uint64(0xABC000 + step)
		pf.showFileMenuHold(scr)
		cell := scr.GetCell(5, 3)
		if cell.Char != uint64(char) || cell.Attributes != vtui.Palette[theme.ColPanelCursor] {
			t.Fatalf("step %d: got %+v", step, cell)
		}
	}
	if fileMenuHoldStep(fileMenuHoldDuration-time.Nanosecond) != 7 || fileMenuHoldStep(fileMenuHoldDuration) != 8 {
		t.Fatal("hold threshold is incorrect")
	}
}

func TestFileMenuHoldIndicatorDelay(t *testing.T) {
	for _, elapsed := range []time.Duration{0, 100 * time.Millisecond, fileMenuHoldIndicatorDelay - time.Nanosecond} {
		if got := fileMenuHoldGlyph(elapsed); got != 0 {
			t.Fatalf("indicator visible at %v: %c", elapsed, got)
		}
	}
	if fileMenuHoldGlyph(fileMenuHoldIndicatorDelay) == 0 {
		t.Fatal("indicator still hidden after 150 ms")
	}
	if fileMenuHoldStep(699*time.Millisecond) != 7 || fileMenuHoldStep(700*time.Millisecond) != 8 {
		t.Fatal("indicator delay changed the hold threshold")
	}
	t.Cleanup(swapFrameManager(t))
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(40, 10)
	vtui.FrameManager.Init(scr)
	pf := &PanelsFrame{ShowPanels: true, fileMenuHold: &fileMenuHold{x: 5, y: 3, started: time.Now()}}
	before := scr.GetCell(5, 3)
	pf.showFileMenuHold(scr)
	if scr.GetCell(5, 3) != before {
		t.Fatal("initial press painted an indicator")
	}
}

func TestFileMenuHoldCancellation(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	for _, tc := range []struct {
		name   string
		e      vtinput.InputEvent
		cancel bool
	}{
		{"release", vtinput.InputEvent{MouseX: 5, MouseY: 3}, true},
		{"drag", vtinput.InputEvent{MouseX: 6, MouseY: 3, MouseEventFlags: vtinput.MouseMoved}, true},
		{"stationary move without buttons", vtinput.InputEvent{MouseX: 5, MouseY: 3, MouseEventFlags: vtinput.MouseMoved}, false},
		{"wheel", vtinput.InputEvent{MouseX: 5, MouseY: 3, WheelDirection: 1}, true},
		{"other button", vtinput.InputEvent{MouseX: 5, MouseY: 3, KeyDown: true, ButtonState: vtinput.FromLeft1stButtonPressed}, true},
	} {
		t.Run(tc.name, func(t *testing.T) {
			pf := &PanelsFrame{fileMenuHold: &fileMenuHold{x: 5, y: 3}}
			pf.updateFileMenuHold(&tc.e)
			if (pf.fileMenuHold == nil) != tc.cancel {
				t.Fatal("unexpected cancellation state")
			}
		})
	}
}

func TestFileMenuHoldIgnoresNonFileGestures(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf, fp := menuTestPanels(t)
	fp.Table = vtui.NewTable(1, 2, 35, 10, []vtui.TableColumn{{Width: 34}})
	fp.Table.ViewHeight = 8
	row := int16(fp.Table.Y1 + fp.Table.MarginTop)
	for _, e := range []vtinput.InputEvent{
		{MouseX: 5, MouseY: row, ButtonState: vtinput.RightmostButtonPressed},     // parent
		{MouseX: 5, MouseY: row + 5, ButtonState: vtinput.RightmostButtonPressed}, // empty
		{MouseX: 5, MouseY: row - 1, ButtonState: vtinput.RightmostButtonPressed}, // header
		{MouseX: 5, MouseY: row + 1, ButtonState: vtinput.FromLeft1stButtonPressed},
		{MouseX: 5, MouseY: row + 1, ButtonState: vtinput.RightmostButtonPressed, MouseEventFlags: vtinput.DoubleClick},
	} {
		pf.beginFileMenuHold(fp, &e)
		if pf.fileMenuHold != nil {
			pf.cancelFileMenuHold()
			t.Fatalf("unexpected hold for %+v", e)
		}
	}
}

func TestFileMenuHoldOpensOnceAndReleasesCapture(t *testing.T) {
	t.Cleanup(swapFrameManager(t))
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := NewPanelsFrame()
	t.Cleanup(pf.Close)
	pf.ResizeConsole(80, 25)
	vtui.FrameManager.Push(pf)
	_, fp := menuTestPanels(t)
	fp.Table = vtui.NewTable(1, 2, 35, 10, []vtui.TableColumn{{Width: 34}})
	fp.Table.ViewHeight = 8
	pf.Panels[pf.ActiveIdx] = fp
	oldRunner, oldMenu, oldOwner := FileMenuRunner, activeFileMenu, activeFileMenuOwner
	t.Cleanup(func() { FileMenuRunner = oldRunner; activeFileMenu = oldMenu; activeFileMenuOwner = oldOwner })
	called := make(chan filemenu.Request, 4)
	FileMenuRunner = func(_ context.Context, r filemenu.Request) filemenu.Result {
		called <- r
		return filemenu.Result{Outcome: filemenu.Cancelled}
	}
	e := &vtinput.InputEvent{Type: vtinput.MouseEventType, KeyDown: true, MouseX: 5,
		MouseY: int16(fp.Table.Y1 + fp.Table.MarginTop + 1), ButtonState: vtinput.RightmostButtonPressed}
	pf.PanelMouseCapture = fp
	fp.rightDragActive = true
	fp.rowDragButton = vtinput.RightmostButtonPressed
	pf.beginFileMenuHold(fp, e)
	if pf.fileMenuHold == nil {
		t.Fatal("valid file hold did not start")
	}
	// Advance the deadline without sleeping through the gesture.
	pf.fileMenuHold.started = time.Now().Add(-fileMenuHoldDuration)
	runInfoPanelUITasksUntil(t, func() bool { return pf.fileMenuHold == nil })
	if pf.PanelMouseCapture != nil || fp.rightDragActive || fp.rowDragButton != 0 {
		t.Fatal("hold left a panel drag captured")
	}
	runInfoPanelUITasksUntil(t, func() bool { return activeFileMenu != nil && (activeFileMenu.IsDone() || !activeFileMenu.pending) })
	activeFileMenu.Close()
	if len(called) != 1 {
		t.Fatalf("runner invoked %d times", len(called))
	}
}
