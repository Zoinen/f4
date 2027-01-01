package viewer

import (
	"bytes"
	"context"
	"fmt"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/dialog"
	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/numeric"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/textlayout"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/internal/wheel"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
	"golang.org/x/arch/x86/x86asm"
	"io"
	"path/filepath"
	"strconv"
	"strings"
	"time"
)

// ViewerView is a high-performance file viewer component.
type ViewerView struct {
	vtui.BaseFrame
	DocumentSession
	TopBar  *TopBar
	menuBar *vtui.MenuBar
	Backend *ViewerBackend
	VFS     vfs.VFS
	Path    string
	// MacroID identifies this viewer in the ViewerEvent of Lua macros;
	// closeNotified is set once EventClose has been raised.
	MacroID       int
	closeNotified bool

	// Syntax highlighting (see highlight.go): the colorizer, created once,
	// and the window last handed to it.
	highlight      WindowColorizer
	highlightTried bool
	highlightKey   uint64

	menuRefresh menuRefresh
	HexMode     bool
	// HexAuto records that hex mode came from the binary check rather than
	// from the user. Only an automatic verdict may be revisited when the
	// codepage changes: a hex view the user asked for has to survive an F8.
	HexAuto    bool
	DecodeMode bool
	WrapMode   bool
	// LeftColumn is the horizontal text offset used while wrapping is disabled.
	LeftColumn int
	// AnsiMode draws the colour sequences of terminal output (SGR) as colours
	// instead of showing them as text (f4#1705); see ansi.go.
	AnsiMode bool
	// DisasmMode is the processor mode the decode view disassembles in:
	// 16, 32 or 64, or 0 while undecided. See disasm.go.
	DisasmMode int
	TopOffset  int64 // Current byte offset of the first visible line

	selectionAnchor   int64
	selectionCurrent  int64
	selectionActive   bool
	selectionDragging bool
	OnCopySelection   func(string)
	selectionRows     []viewerSelectionRow
	unitSelection     *viewerUnitSelection

	// ansiCache keeps the last ansiStateAt result (see ansi.go).
	ansiCache ansiStateCache
	// ansiScan is the background scan that is filling ansiCache, if any.
	ansiScan *ansiScan
	// lineEndCache and lineEndScan keep long-line lookahead out of the display
	// cache and off the UI thread.
	lineEndCache lineEndCache
	lineEndScan  *lineEndScan
	lineMoveScan *lineMoveScan

	// For Text mode: offsets of lines currently on screen
	LineOffsets      []int64
	pageEnd          int64 // First byte after the fully rendered viewport.
	previousPage     int64 // First byte of the preceding native viewport.
	previousPageRows int
	rowCells         []vtui.CharInfo
	visibleURLRows   [][]UrlCellRange
	hoverURL         string
	EofVisible       bool
	// eofVisible is the upstream spelling kept alongside EofVisible for
	// compatibility with the fork's existing callers and tests. Access it
	// through eof/setEOF so direct writes to either spelling stay coherent.
	eofVisible          bool
	eofVisibleLast      bool
	lastKnownSize       int64
	LastSearch          string
	LastSearchOffset    int64
	LastSearchTopOffset int64
	LastSearchFound     bool
	LastSearchMatchLen  int64
	LastSearchCase      bool
	LastSearchReverse   bool
	LastSearchRegexp    bool
	LastSearchWholeWord bool
	// semanticWindowGeneration acknowledges GUI window/scroll requests even
	// when clamping leaves TopOffset unchanged at BOF/EOF.
	semanticWindowGeneration        uint64
	semanticWindowRequestGeneration uint64
	SemanticPendingScroll           bool
	semanticPendingOffset           int64
	SemanticPendingGeneration       uint64
	SemanticWrapSeek                SemanticWrapSeekState
	wrapCheckpoints                 *viewerWrapCheckpoints
	semanticLoadError               string
	SemanticNeedsReflow             bool
	SemanticProjection              *viewerWindowConstruction
	ConsoleProjection               *viewerWindowConstruction
	projectionContinuationPending   bool
	projectionContinuationKey       viewerWindowConstructionKey
	// viewerNavigationGeneration is the UI-thread ordering fence between a
	// direct keyboard destination and older asynchronous/native scrolling.
	// endNavigationAttempt distinguishes retries of the same logical End after
	// a viewport reflow from obsolete calculations using the previous layout.
	viewerNavigationGeneration uint64
	endNavigationAttempt       uint64
	endNavigationCancel        context.CancelFunc
	// nativeViewportRows is the number of complete text rows that fit in the
	// semantic frontend after its pixel-sized chrome has been laid out. The
	// terminal geometry remains authoritative when this is zero.
	NativeViewportRows     int
	NativeViewportColumns  int
	NativeViewportRevision uint64
	minimumTrailingRows    int
	SemanticLayoutRevision uint64
	layoutTabSize          int
	layoutANSI             bool

	ScrollBar *vtui.ScrollBar

	// tailStop closes when the viewer stops watching the file for changes.
	// Nil means nothing is watching -- a ViewerView built directly, as the
	// tests do, never starts the poll.
	tailStop chan struct{}

	Codepage int

	// wheelCoast is what a fast wheel spin leaves behind: lines the viewer
	// still owes the scroll position (see internal/wheel).
	wheelCoast wheel.Coast
}

func (vv *ViewerView) setEOF(value bool) {
	vv.EofVisible = value
	vv.eofVisible = value
	vv.eofVisibleLast = value
}

func (vv *ViewerView) eof() bool {
	switch {
	case vv.EofVisible != vv.eofVisibleLast && vv.eofVisible == vv.eofVisibleLast:
		vv.eofVisible = vv.EofVisible
	case vv.eofVisible != vv.eofVisibleLast && vv.EofVisible == vv.eofVisibleLast:
		vv.EofVisible = vv.eofVisible
	case vv.EofVisible != vv.eofVisible:
		// Both compatibility fields changed independently. Prefer the public
		// fork spelling, which is what older callers write.
		vv.eofVisible = vv.EofVisible
	}
	vv.eofVisibleLast = vv.eofVisible
	vv.EofVisible = vv.eofVisible
	return vv.eofVisible
}

// semanticWrapSeekState keeps only the scalar cursor needed to resume a
// non-blocking wrapped-row seek plus a tiny ring of preceding fragment starts.
// The ring is sized from the semantic top overscan, never from file size.
type SemanticWrapSeekState struct {
	active         bool
	ready          bool
	target         int64
	width          int
	curr           int64
	resolved       int64
	currColumn     int
	resolvedColumn int
	lineStartReady bool
	history        []viewerRowPosition
	historyHead    int
	historyCount   int
}

type viewerRowPosition struct {
	offset int64
	column int
}

func viewerCodepage(v vfs.VFS, path string, header []byte, size int64) int {
	if remembered, ok := fileops.RememberedCodepage(v, path); ok {
		return remembered
	}
	return vfs.DetectEncodingPrefix(header, size, config.App.ViewerAutodetectCodePage, config.App.ViewerDefaultCodePage)
}

func NewViewerView(ctx context.Context, v vfs.VFS, path string) (*ViewerView, error) {
	f, err := v.Open(ctx, path)
	if err != nil {
		return nil, err
	}

	size := f.Size()
	detectLen := 16 * 1024
	if int64(detectLen) > size {
		detectLen = int(size)
	}
	header := make([]byte, detectLen)
	n, err := fileops.ReadDocumentBytes(ctx, f, header, 0)
	if err != nil && err != io.EOF {
		_ = f.Close()
		return nil, err
	}
	header = header[:n]

	cpID := viewerCodepage(v, path, header, size)
	binary := viewerHeaderLooksBinary(header, cpID)
	if binary {
		// Binary data has no text codepage to materialize. Keeping the remote
		// handle lets the hex viewer fetch only its small visible windows.
		cpID = 65001
	}
	dataOffset := int64(0)
	if cpID == 65001 && !binary && vfs.HasUTF8BOM(header) {
		dataOffset = vfs.UTF8BOMSize
	}

	backend, err := newViewerBackend(ctx, v, path, f, cpID, dataOffset)
	if err != nil {
		_ = f.Close()
		return nil, err
	}
	if cpID == 65001 {
		// Detection already fetched these source bytes. Reuse the logical
		// prefix (excluding a BOM) for the first visible window.
		prefix := int(dataOffset)
		if prefix <= len(header) {
			backend.cacheData = header[prefix:]
			backend.cacheOff = 0
		}
	}

	vv := &ViewerView{
		Backend:                backend,
		VFS:                    v,
		Path:                   path,
		HexMode:                binary,
		WrapMode:               true,
		Codepage:               cpID,
		SemanticLayoutRevision: 1,
		layoutTabSize:          effectiveViewerTabSize(),
		layoutANSI:             ansiViewMode(path, v),
		HexAuto:                binary,
		DisasmMode:             DetectX86Mode(header),
		AnsiMode:               ansiViewMode(path, v),
	}
	vv.ScrollBar = vtui.NewScrollBar(0, 0, 0)
	vv.ScrollBar.ColorIdx = theme.ColViewerScrollbar
	vv.ScrollBar.Attr = func() uint64 {
		return theme.OnTextBackground(theme.ColViewerScrollbar, theme.ColViewerText, vv.textAttr())
	}
	vv.ScrollBar.SetOwner(vv)
	vv.ScrollBar.OnScroll = func(v int) {
		newOff := int64(v)
		if vv.HexMode {
			newOff &= ^int64(0xF)
		} else {
			// Optimization: during fast drag, don't FindLineStart every pixel
			// unless we are close to the target or moving slowly.
			// For now, simple snap.
			newOff = vv.clampTextScrollOffset(newOff)
			newOff = vv.Backend.FindLineStart(newOff)
		}
		if newOff != vv.TopOffset {
			vv.beginViewerNavigationIntent()
			vv.TopOffset = newOff
			vv.setEOF(false)
			vtui.FrameManager.Redraw()
		}
	}
	vv.ScrollBar.OnStep = func(step int) {
		// Used for arrows and track clicks: perform logical steps
		switch step {
		case -1:
			vv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_UP})
		case 1:
			vv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_DOWN})
		case -2:
			vv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_PRIOR})
		case 2:
			vv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_NEXT})
		}
		vtui.FrameManager.Redraw()
	}
	vv.menuBar = vtui.NewMenuBar(nil)
	vv.menuBar.SetOwner(vv)
	vv.TopBar = NewTopBar(
		func() string {
			base := DisplayFileTitle(vv.VFS, vv.Path)
			return " " + base
		},
		func() string {
			percent := 0
			size := vv.Backend.Size()
			if size > 0 {
				viewHeightBytes := int64(vv.viewportHeight())
				if vv.HexMode {
					viewHeightBytes *= 16
				} else {
					viewHeightBytes *= 80
				}
				if size <= viewHeightBytes {
					percent = 100
				} else {
					denominator := size - viewHeightBytes
					percent = int((vv.TopOffset * 100) / denominator)
				}
				if percent < 0 {
					percent = 0
				}
				if percent > 100 {
					percent = 100
				}
			}
			mode := i18n.Msg("Viewer.ModeText")
			if vv.DecodeMode {
				mode = DisasmModeLabel(vv.disasmMode())
			} else if vv.HexMode {
				mode = i18n.Msg("Viewer.ModeHex")
			}
			cpName := vfs.DisplayCodepageName(vv.Codepage)
			return fmt.Sprintf(" %s │ %s │ %d%%     ", cpName, mode, percent)
		},
	)
	vv.TopBar.SetVisible(true)
	vv.SetCanFocus(true)
	vv.SetFocus(true)
	vv.startTailWatch()
	vv.MacroID = int(lastViewerID.Add(1))
	vv.notify(EventRead)
	return vv, nil
}

// viewerTailPollInterval is how often an open viewer looks at the file it is
// showing to see whether it changed. tail -f sleeps a second between looks;
// half of that keeps a log on screen feeling live without the poll itself
// becoming the workload.
const viewerTailPollInterval = 500 * time.Millisecond

// startTailWatch begins watching the file for changes. What it costs is one
// re-measure of an already-open handle per tick, and on a file system whose
// handles cannot do that -- a remote one -- it costs nothing at all, because
// ViewerBackend.Refresh is then a no-op. Nothing is read, and nothing is
// redrawn, until the file actually moves.
func (vv *ViewerView) startTailWatch() {
	if vv.tailStop != nil {
		return
	}
	stop := make(chan struct{})
	vv.tailStop = stop

	// Read the frame manager here, on the goroutine that starts the poll: the
	// poll outlives this call, and reading the global from inside it races
	// anything that reassigns vtui.FrameManager while it is still running.
	frames := vtui.FrameManager
	go func() {
		ticker := time.NewTicker(viewerTailPollInterval)
		defer ticker.Stop()
		for {
			select {
			case <-stop:
				return
			case <-ticker.C:
				// A frame manager that was shut down runs no task, so a
				// viewer left open on it would be polled until the process
				// ends (found by goleak over internal/app's tests).
				if frames.IsShutdown() {
					return
				}
				frames.PostTask(func() {
					// The viewer may have closed between the tick and this
					// task reaching the UI thread.
					if vv.tailStop == stop {
						vv.refreshFromFile()
					}
				})
			}
		}
	}()
}

// stopTailWatch puts the poll away. Closing the channel is what the goroutine
// is waiting on, so it stops at once rather than at the end of the interval,
// and a closed viewer leaves nothing running behind it.
func (vv *ViewerView) stopTailWatch() {
	if vv.tailStop == nil {
		return
	}
	close(vv.tailStop)
	vv.tailStop = nil
}

// Following belongs to the viewer lifecycle: native frontends may publish
// semantic state without ever calling the console painter.
// refreshFromFile re-measures the file and redraws when it moved. A viewer
// sitting at the end of the file follows it, and one parked further up stays
// exactly where the reader left it and only gets an honest scrollbar and
// percentage.
//
// Either way the refresh dropped the window cache, so the rows on screen have
// to be fetched again before they can be painted. The viewer is held unpainted
// until they are (holdUntilCached): a plain Redraw painted the frame in
// between, with the text replaced by "[ Loading... ]", once per growth of the
// file -- a log being written to made the whole viewer blink about once a
// second while it was read from the top (#1624).
func (vv *ViewerView) refreshFromFile() {
	if vv.Backend == nil || vv.Busy {
		return
	}
	if !vv.Backend.Refresh(context.Background()) {
		return
	}
	size := vv.Backend.Size()
	follow := vv.eof() && size > vv.lastKnownSize
	vv.lastKnownSize = size
	if vv.TopOffset > size {
		// The file was truncated or rotated away under the viewport, and the
		// offset it was showing no longer exists.
		vv.TopOffset = 0
		vv.lastKnownSize = size
		vv.setEOF(false)
	}
	if follow {
		vv.followTail()
		return
	}
	vv.holdUntilCached(vv.TopOffset)
}

func (vv *ViewerView) followTail() {
	vv.jumpToEnd()
	if !vv.Busy {
		vv.holdUntilCached(vv.TopOffset)
	}
}

// Keep the old rows painted until a refresh's replacement bytes are ready.
func (vv *ViewerView) holdUntilCached(off int64) {
	backend := vv.Backend
	if _, err := backend.ReadAt(off, 1); err != piecetable.ErrLoading {
		vtui.FrameManager.Redraw()
		return
	}
	intent := vv.viewerNavigationGeneration
	vv.Busy = true
	vtui.RunAsync(func(ctx *vtui.TaskContext) {
		defer ctx.RunOnUIWithRedrawDecision(func() bool {
			if vv.IsDone() || vv.Backend != backend || vv.viewerNavigationGeneration != intent {
				return false
			}
			vv.Busy = false
			return true
		})
		for ctx.Err() == nil && backend.ctx.Err() == nil {
			if _, err := backend.ReadAt(off, 1); err != piecetable.ErrLoading {
				return
			}
			time.Sleep(10 * time.Millisecond)
		}
	})
}

// Reload rereads the file on demand. Unlike the poll it drops the window cache
// even when the length did not change, so a file rewritten in place -- same
// size, different bytes -- also shows its new contents. Like the poll, it keeps
// the old contents on screen until the new ones are there to paint.
func (vv *ViewerView) Reload() {
	if vv.Backend == nil {
		return
	}
	vv.Backend.Refresh(context.Background())
	vv.Backend.DropCache()
	vv.beginViewerNavigationIntent()
	vv.LineOffsets = nil
	if size := vv.Backend.Size(); vv.TopOffset > size {
		vv.TopOffset = 0
		vv.setEOF(false)
	}
	if vv.eof() {
		vv.followTail()
		return
	}
	vv.holdUntilCached(vv.TopOffset)
}

// viewerDetectionHeader reads the prefix every codepage decision is made on.
// One helper so that opening a file, switching its codepage and going back to
// auto-detect all look at exactly the same bytes.
func viewerDetectionHeader(ctx context.Context, f vfs.ReadAtCloser) ([]byte, error) {
	size := f.Size()
	detectLen := 16 * 1024
	if int64(detectLen) > size {
		detectLen = int(size)
	}
	header := make([]byte, detectLen)
	n, err := f.ReadAt(ctx, header, 0)
	if err != nil && err != io.EOF {
		return nil, fmt.Errorf("read file header: %w", err)
	}
	return header[:n], nil
}

func viewerHeaderLooksBinary(header []byte, cpID int) bool {
	decoded := header
	if cpID != 65001 {
		if converted, err := vfs.DecodeBytes(header, cpID); err == nil {
			decoded = converted
		}
	}
	return LooksBinary(decoded)
}

func (vv *ViewerView) SetPosition(x1, y1, x2, y2 int) {
	previousWidth := vv.viewportWidth()
	vv.ScreenObject.SetPosition(x1, y1, x2, y2)
	if vv.viewportWidth() != previousWidth {
		vv.SemanticNeedsReflow = true
		vv.SemanticWrapSeek = SemanticWrapSeekState{}
		vv.SemanticLayoutRevision++
		vv.LineOffsets = nil
	}
	if vv.TopBar != nil {
		vv.TopBar.SetPosition(x1, y1, x2, y1)
	}
	if vv.menuBar != nil {
		vv.menuBar.SetPosition(x1, y1, x2, y1)
	}
	if vv.ScrollBar != nil {
		vv.ScrollBar.SetPosition(x2, y1+1, x2, y2)
	}
}

// menuBarPinned reports whether ResizeConsole has given the menu bar a row of
// its own above the title bar. A bar positioned on the title row is not
// pinned, even though it still exists for keyboard access.
func (vv *ViewerView) menuBarPinned() bool {
	if vv.menuBar == nil {
		return false
	}
	_, menuY, _, _ := vv.menuBar.GetPosition()
	_, y1, _, _ := vv.GetPosition()
	return menuY < y1
}

// viewportHeight returns the height used by navigation and semantic windows.
// Native chrome is measured in pixels and is not necessarily an integral
// number of terminal cells, so the QML surface reports the complete rows that
// actually remain visible.
func (vv *ViewerView) viewportHeight() int {
	height := vv.Y2 - vv.Y1
	if vv.NativeViewportRows > 0 {
		return vv.NativeViewportRows
	}
	return height
}

func (vv *ViewerView) viewportWidth() int {
	if vv.NativeViewportColumns > 0 {
		return vv.NativeViewportColumns
	}
	width := vv.X2 - vv.X1 + 1
	if vv.ScrollBar != nil {
		width--
	}
	return max(1, width)
}

// GetMenuBar returns the viewer's menu bar. Items are regenerated from
// the action registry on every call, so shortcuts and toggle states are
// always current.
func (vv *ViewerView) GetMenuBar() *vtui.MenuBar {
	if now := time.Now(); App != nil && vv.menuRefresh.due(vv.menuBar.Active, now) {
		vv.menuBar.Items = App.MenuBarItems("Viewer")
		vv.menuRefresh.built(now)
	}
	return vv.menuBar
}

// ResetMenuForF9 restores the viewer's native F9 entry point to File after a
// previous menu has been opened and closed.
func (vv *ViewerView) ResetMenuForF9() {
	if vv.menuBar != nil {
		vv.menuBar.SelectPos = 0
	}
}

func (vv *ViewerView) HandleCommand(cmd int, args any) bool {
	if cmd == vtui.CmClose {
		vv.Close()
		return true
	}
	if App != nil && App.HandleCommand(vv, cmd, args) {
		return true
	}
	return vv.BaseFrame.HandleCommand(cmd, args)
}

func (vv *ViewerView) Show(scr *vtui.ScreenBuf) {
	vv.eof()
	vv.ScreenObject.Show(scr)
	if vv.TopBar != nil {
		vv.TopBar.Show(scr)
	}
	if vv.menuBarPinned() {
		vv.GetMenuBar().Show(scr)
	}
	vv.DisplayObject(scr)
}

func (vv *ViewerView) DisplayObject(scr *vtui.ScreenBuf) {
	if !vv.IsVisible() {
		return
	}
	vv.eof()
	vv.ensureTextLayoutSettings()

	// AUTO-SCROLL LOGIC (tail -f)
	currentSize := vv.Backend.Size()
	if vv.eof() && currentSize > vv.lastKnownSize && !vv.Busy {
		vv.lastKnownSize = currentSize
		vv.jumpToEnd()
		return
	}
	vv.lastKnownSize = currentSize
	if semantic.NativeDocumentCellPaintOwned(scr) {
		return
	}

	width := vv.viewportWidth()
	// Rendering also adjusts TopOffset and EOF state. Use the same complete-row
	// viewport as navigation, or the hidden terminal render scrolls native EOF
	// pages backwards and leaves the last lines below the QML viewport.
	contentHeight := vv.viewportHeight()

	bgAttr := vv.textAttr()

	// 1. Draw Background
	scr.FillRect(vv.X1, vv.Y1+1, vv.X2, vv.Y2, ' ', bgAttr)

	if vv.Busy {
		scr.Write(vv.X1, vv.Y1+1, vtui.StringToCharInfo(" [ Loading... ] ", bgAttr))
		return
	}

	if contentHeight > 0 {
		if vv.DecodeMode {
			vv.renderDecode(scr, width, contentHeight)
		} else if vv.HexMode {
			vv.renderHex(scr, width, contentHeight)
		} else {
			vv.renderText(scr, width, contentHeight)
		}
	}

	if vv.ScrollBar != nil && vv.Backend.Size() > 0 {
		maxOffset := int(vv.Backend.Size())
		if vv.HexMode {
			if contentHeight > 0 {
				lastLineOffset := int((vv.Backend.Size() - 1) &^ 0xF)
				maxOffset = lastLineOffset - (contentHeight-1)*16
				if maxOffset < 0 {
					maxOffset = 0
				}
			}
		}
		vv.ScrollBar.SetParams(int(vv.TopOffset), 0, maxOffset)
		vv.ScrollBar.Show(scr)
	}
}

func (vv *ViewerView) renderHex(scr *vtui.ScreenBuf, width, contentHeight int) {
	attr := vtui.Palette[theme.ColViewerText]
	currOffset := vv.TopOffset &^ 0xF
	for y := 0; y < contentHeight && currOffset < vv.Backend.Size(); y++ {
		row, err := vv.projectRow(currOffset, width)
		if err != nil {
			message := fmt.Sprintf(" [ Error: %v ] ", err)
			if viewerProjectionLoading(err) {
				message = " [ Loading... ] "
			}
			scr.Write(vv.X1, vv.Y1+1+y, vtui.StringToCharInfo(message, attr))
			break
		}
		scr.Write(vv.X1, vv.Y1+1+y, row.cells)
		currOffset = row.end
	}
	vv.setEOF(currOffset >= vv.Backend.Size())
}

func (vv *ViewerView) effectiveDisasmMode() int {
	if !vv.DecodeMode {
		return 0
	}
	if vv.DisasmMode == 0 {
		if vv.Backend != nil {
			header, _ := vv.Backend.ReadAt(0, 1024)
			vv.DisasmMode = DetectX86Mode(header)
		}
	}
	if vv.DisasmMode == 0 {
		return 64
	}
	return vv.DisasmMode
}

func (vv *ViewerView) findPrecedingInstructionOffset(target int64) int64 {
	if target <= 0 || vv.Backend == nil {
		return 0
	}
	if build := vv.SemanticProjection; build != nil {
		for i := len(build.rows) - 1; i >= 0; i-- {
			if build.rows[i].projection.end == target {
				return build.rows[i].start
			}
		}
	}
	for i := 1; i < len(vv.LineOffsets); i++ {
		if vv.LineOffsets[i] == target {
			return vv.LineOffsets[i-1]
		}
	}
	mode := vv.effectiveDisasmMode()
	minAnchor := max(int64(0), target-64)
	for anchor := minAnchor; anchor < target; anchor++ {
		curr := anchor
		var prev int64 = -1
		for curr < target {
			data, err := vv.Backend.ReadAt(curr, 15)
			if err != nil && len(data) == 0 {
				break
			}
			instLen := 1
			inst, decErr := x86asm.Decode(data, mode)
			if decErr == nil {
				instLen = inst.Len
			}
			prev = curr
			curr += int64(instLen)
		}
		if curr == target && prev >= 0 {
			return prev
		}
	}
	return max(int64(0), target-1)
}

func (vv *ViewerView) renderDecode(scr *vtui.ScreenBuf, width, contentHeight int) {
	attr := vtui.Palette[theme.ColViewerText]
	currOffset := vv.TopOffset
	for y := 0; y < contentHeight && currOffset < vv.Backend.Size(); y++ {
		row, err := vv.projectRow(currOffset, width)
		if err != nil {
			message := fmt.Sprintf(" [ Error: %v ] ", err)
			if viewerProjectionLoading(err) {
				message = " [ Loading... ] "
			}
			scr.Write(vv.X1, vv.Y1+1+y, vtui.StringToCharInfo(message, attr))
			break
		}
		scr.Write(vv.X1, vv.Y1+1+y, row.cells)
		currOffset = row.end
	}
	vv.setEOF(currOffset >= vv.Backend.Size())
}

// disasmMode returns the processor mode the decode view uses. A view built
// without a header (NewViewerView reads one) decides it here, from the
// file's first bytes, the first time an instruction is needed.
func (vv *ViewerView) disasmMode() int {
	if !DisasmModeValid(vv.DisasmMode) {
		header, _ := vv.Backend.ReadAt(0, 1024)
		vv.DisasmMode = DetectX86Mode(header)
	}
	return vv.DisasmMode
}

// CycleDisasmMode switches the decode view to the next processor mode in
// the 64 -> 32 -> 16 -> 64 cycle and returns the mode now in effect.
func (vv *ViewerView) CycleDisasmMode() int {
	vv.DisasmMode = NextDisasmMode(vv.disasmMode())
	return vv.DisasmMode
}

// decodeStep returns how many bytes the instruction at off occupies in the
// current mode: the distance to the next line of the decode view. It is
// zero while the bytes at off are still being fetched.
func (vv *ViewerView) decodeStep(off int64) int64 {
	data, _ := vv.Backend.ReadAt(off, DisasmMaxInstLen)
	return int64(DisasmInstLen(data, vv.disasmMode()))
}

// pageUpWrappedText skips a viewport-sized byte range when the previous page
// contains no logical line break. FindLineStart cannot identify wrapped rows
// in that case, and an asynchronously loaded range can otherwise move back
// only one byte per attempted row.
func (vv *ViewerView) pageUpWrappedText(contentHeight int64) bool {
	if !vv.WrapMode || contentHeight <= 0 {
		return false
	}
	width := vv.viewportWidth()
	if previous, ready := vv.finalTextPageOffset(vv.TopOffset, width, int(contentHeight)); ready {
		vv.TopOffset = previous
		return true
	}

	pageBytes := int64(width) * contentHeight
	probeBytes := int64(vv.rowReadSize(width)) * contentHeight
	if probeBytes > vv.TopOffset {
		probeBytes = vv.TopOffset
	}
	data, err := vv.Backend.ReadAt(vv.TopOffset-probeBytes, int(probeBytes))
	if err == nil {
		for _, b := range data {
			if b == '\n' {
				return false
			}
		}
	}

	vv.TopOffset -= pageBytes
	if vv.TopOffset < 0 {
		vv.TopOffset = 0
	}
	return true
}

// rowReadSize is how many bytes to read to lay out one screen row. Escape
// sequences take bytes and no room, so an ANSI-mode row needs a longer read.
func (vv *ViewerView) rowReadSize(width int) int {
	if vv.AnsiMode {
		return width * 16
	}
	return width * 4
}

func (vv *ViewerView) renderText(scr *vtui.ScreenBuf, width, contentHeight int) {
	vv.renderTextRows(scr, width, contentHeight, true)
}

// renderTextRows renders a bounded set of visual rows.  alignEnd is enabled
// for the real viewer and disabled for semantic off-screen rendering: the
// latter must keep its requested row-to-byte mapping intact.
func (vv *ViewerView) renderTextRows(scr *vtui.ScreenBuf, width, contentHeight int, alignEnd bool) {
	vv.ensureTextLayoutSettings()
	hl := vv.windowColorizer()
	if vv.AnsiMode {
		// The colours are the file's own.
		hl = nil
	}
	attr := vv.textAttr()
	var hlLines []WindowLine
	hlTexts := make(map[int64]string)
	if vv.SemanticNeedsReflow {
		resolved, ready := vv.semanticResolveTextWindowOffset(vv.TopOffset)
		if !ready {
			message := " [ Loading... ] "
			if vv.semanticLoadError != "" {
				message = " [ Error: " + vv.semanticLoadError + " ] "
			}
			scr.Write(vv.X1, vv.Y1+1, vtui.StringToCharInfo(message, attr))
			return
		}
		vv.TopOffset, vv.SemanticNeedsReflow = resolved, false
	}
	vv.LineOffsets = vv.LineOffsets[:0]
	vv.visibleURLRows = vv.visibleURLRows[:0]
	build, _, err := vv.constructWindow(width, contentHeight, 0, &vv.ConsoleProjection)
	for y, constructed := range build.rows {
		// Only ready rows participate in paging and EOF alignment.
		vv.LineOffsets = append(vv.LineOffsets, constructed.start)
		vv.visibleURLRows = append(vv.visibleURLRows, constructed.projection.links)
		row := &constructed.projection
		if hl != nil {
			if lineStart, ok := vv.highlightLineStart(constructed.start); ok {
				lineText, seen := hlTexts[lineStart]
				if !seen {
					lineText, ok = vv.highlightLineAt(lineStart)
					if ok {
						hlTexts[lineStart] = lineText
						hlLines = append(hlLines, WindowLine{Offset: lineStart, Text: lineText})
					}
				}
				if ok {
					if attrs := hl.LineAttrs(lineStart, lineText); attrs != nil {
						applyViewerHighlight(row.cells, row.text, row.cellByteOffsets,
							lineText, int(constructed.start-lineStart), attrs)
					}
				}
			}
		}
		// Highlighting is applied before these two decorations so a selected
		// search match or hovered link remains visually authoritative.
		if vv.LastSearchFound && vv.LastSearch != "" {
			matchLength := vv.LastSearchMatchLen
			if matchLength <= 0 {
				matchLength = int64(len(vv.LastSearch))
			}
			applyViewerSearchAttr(row.cells, row.text, row.cellByteOffsets,
				int(vv.LastSearchOffset-constructed.start),
				int(vv.LastSearchOffset+matchLength-constructed.start),
				vtui.Palette[theme.ColViewerSelectedText])
		}
		vv.applyTextSelection(row.cells, row.cellByteOffsets, constructed.start)
		ApplyURLHoverAttr(row.cells, row.links, vv.hoverURL)
		scr.Write(vv.X1, vv.Y1+1+y, row.cells)
	}
	if hl != nil && len(hlLines) > 0 {
		if key := highlightWindowKey(hlLines); key != vv.highlightKey {
			vv.highlightKey = key
			hl.Request(vv.highlightLinesBefore(hlLines[0].Offset, viewerHighlightContextLines), hlLines)
		}
	}
	if err != nil {
		message := fmt.Sprintf(" [ Error: %v ] ", err)
		if viewerProjectionLoading(err) {
			message = " [ Loading... ] "
		}
		scr.Write(vv.X1, vv.Y1+1+len(build.rows), vtui.StringToCharInfo(message, attr))
	}
	vv.pageEnd = build.current
	reachedEOF := build.current >= vv.Backend.Size()
	if alignEnd && reachedEOF && len(vv.LineOffsets) < contentHeight && vv.TopOffset > 0 {
		aligned, ready := vv.finalTextPageOffset(vv.TopOffset, width,
			contentHeight-len(vv.LineOffsets))
		if !ready {
			// The tail is already drawable, but finding the preceding visual rows
			// may have started an asynchronous cache fill.  Leave EOF unset so a
			// redraw can retry the alignment instead of freezing an incomplete
			// final page.
			vv.setEOF(false)
			return
		}
		if aligned < vv.TopOffset {
			vv.TopOffset = aligned
			vv.renderTextRows(scr, width, contentHeight, false)
			return
		}
	}
	vv.setEOF(reachedEOF)
}

// finalTextPageOffset returns the first visual row needed to fill the final
// page whose current top row is offset.  It walks only the missing rows, so
// reaching the end of a large file remains proportional to the viewport.
func (vv *ViewerView) finalTextPageOffset(offset int64, width, rows int) (int64, bool) {
	if rows <= 0 || offset <= 0 {
		return offset, true
	}

	current := offset
	for i := 0; i < rows && current > 0; i++ {
		var previous int64
		var ready bool
		if vv.WrapMode {
			previous, ready = vv.semanticPreviousTextRowStart(current, width)
		} else {
			previous, ready = vv.Backend.TryFindLineStart(current - 1)
		}
		if !ready || previous >= current {
			return offset, false
		}
		current = previous
	}
	return current, true
}

// IsViewToggle identifies the plain viewer shortcut for specialized frames
// outside the Viewer hotkey area. Clear is keypad 5 with Num Lock off.
func IsViewToggle(e *vtinput.InputEvent) bool {
	const modifiers = vtinput.ShiftPressed | vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed |
		vtinput.LeftAltPressed | vtinput.RightAltPressed
	return e.ControlKeyState&modifiers == 0 && (e.VirtualKeyCode == vtinput.VK_F3 ||
		e.VirtualKeyCode == vtinput.VK_NUMPAD5 || e.VirtualKeyCode == vtinput.VK_CLEAR)
}

func (vv *ViewerView) ProcessKey(e *vtinput.InputEvent) bool {
	vv.eof()
	if !e.KeyDown {
		return false
	}
	vv.ensureTextLayoutSettings()

	ctrl := (e.ControlKeyState & (vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed)) != 0
	if e.VirtualKeyCode == vtinput.VK_INSERT && ctrl && vv.selectionActive {
		if vv.unitSelection != nil {
			vv.resolveUnitSelection(true)
		} else if vv.OnCopySelection != nil {
			vv.OnCopySelection(vv.SelectedText())
		}
		return true
	}
	alt := (e.ControlKeyState & (vtinput.LeftAltPressed | vtinput.RightAltPressed)) != 0
	if e.VirtualKeyCode == vtinput.VK_TAB && ctrl {
		return false
	}

	//height := int64(vv.Y2 - vv.Y1 + 1)
	step := int64(1)
	if vv.HexMode {
		step = 16
	}

	contentHeight := int64(vv.viewportHeight())

	switch e.VirtualKeyCode {
	case vtinput.VK_DOWN:
		// Arrow and wheel navigation are direct destinations too. Retire any
		// native window request before changing TopOffset, otherwise its
		// delayed acknowledgement can replay over this input.
		vv.beginViewerNavigationIntent()
		if vv.eof() {
			return true // Prevent scrolling past End of File
		}
		if vv.DecodeMode {
			vv.TopOffset += vv.decodeStep(vv.TopOffset)
		} else if vv.HexMode {
			if vv.TopOffset+16 < vv.Backend.Size() {
				vv.TopOffset += 16
			}
		} else if len(vv.LineOffsets) > 1 {
			vv.TopOffset = vv.LineOffsets[1]
		} else {
			// Fail-safe: if lineOffsets not populated (e.g. before first render),
			// try to proactively find the next line start from current offset.
			width := vv.viewportWidth()
			data, err := vv.Backend.ReadAt(vv.TopOffset, vv.rowReadSize(width))
			if err == nil && len(data) > 0 {
				tabSize := 8
				if config.App.EditorTabSize > 0 {
					tabSize = config.App.EditorTabSize
				}
				row := layoutViewerTextRowANSI(data, width, tabSize, vv.WrapMode, vv.AnsiMode)
				if row.lineLen > 0 {
					vv.TopOffset += int64(row.lineLen)
				}
			}
		}
		vv.setEOF(false)
		return true

	case vtinput.VK_UP:
		vv.beginViewerNavigationIntent()
		if vv.DecodeMode {
			vv.TopOffset = vv.findPrecedingInstructionOffset(vv.TopOffset)
		} else if vv.HexMode {
			vv.TopOffset -= step
		} else if !vv.WrapMode {
			vv.moveUpRows(1)
		} else if previous, ready := vv.semanticPreviousTextRowStart(vv.TopOffset, vv.viewportWidth()); ready {
			vv.TopOffset = previous
		} else {
			// The preceding byte belongs to the previous visual row. Finish
			// resolving its start on redraw if the read or scan is pending.
			vv.TopOffset--
			vv.SemanticNeedsReflow = true
		}
		if vv.TopOffset < 0 {
			vv.TopOffset = 0
		}
		vv.setEOF(false)
		return true

	case vtinput.VK_NEXT: // PgDn
		vv.beginViewerNavigationIntent()
		oldOffset := vv.TopOffset
		if vv.DecodeMode {
			for i := 0; i < int(contentHeight); i++ {
				vv.TopOffset += vv.decodeStep(vv.TopOffset)
			}
			if vv.TopOffset >= vv.Backend.Size() {
				vv.TopOffset = vv.Backend.Size() - 1
				if vv.TopOffset < 0 {
					vv.TopOffset = 0
				}
			}
		} else if vv.HexMode {
			vv.TopOffset += 16 * contentHeight
			if vv.TopOffset >= vv.Backend.Size() {
				vv.TopOffset = (vv.Backend.Size() - 1) &^ 0xF
				if vv.TopOffset < 0 {
					vv.TopOffset = 0
				}
			}
		} else {
			// Both modes advance by the full number of visible rows, matching
			// PageUp. The last visible row is still part of the current page.
			if vv.eof() {
				return true
			}
			if contentHeight > 0 && int64(len(vv.LineOffsets)) == contentHeight &&
				vv.LineOffsets[0] == vv.TopOffset && vv.pageEnd > vv.TopOffset && vv.pageEnd < vv.Backend.Size() {
				vv.TopOffset = vv.pageEnd
			} else if !vv.WrapMode {
				vv.moveDownRows(contentHeight)
			}
		}
		if vv.TopOffset != oldOffset {
			vv.setEOF(false)
		}
		return true

	case vtinput.VK_PRIOR: // PgUp
		vv.beginViewerNavigationIntent()
		oldOffset := vv.TopOffset
		if vv.DecodeMode {
			for i := 0; i < int(contentHeight); i++ {
				vv.TopOffset = vv.findPrecedingInstructionOffset(vv.TopOffset)
				if vv.TopOffset == 0 {
					break
				}
			}
		} else if vv.HexMode {
			vv.TopOffset -= step * contentHeight
		} else if vv.previousPageRows == int(contentHeight) && len(vv.LineOffsets) > 0 &&
			vv.LineOffsets[0] == vv.TopOffset && vv.previousPage < vv.TopOffset {
			vv.TopOffset = vv.previousPage
		} else {
			if !vv.WrapMode {
				vv.moveUpRows(contentHeight)
			} else if !vv.pageUpWrappedText(contentHeight) {
				for i := 0; i < int(contentHeight); i++ {
					vv.TopOffset = vv.Backend.FindLineStart(vv.TopOffset - 1)
				}
			}
		}
		if vv.TopOffset < 0 {
			vv.TopOffset = 0
		}
		if vv.TopOffset != oldOffset {
			vv.setEOF(false)
		}
		return true

	case vtinput.VK_HOME:
		vv.beginViewerNavigationIntent()
		vv.TopOffset = 0
		vv.setEOF(false)
		return true

	case vtinput.VK_END:
		vv.jumpToEnd()
		return true

	case vtinput.VK_F8:
		if alt {
			vv.AskGoto()
			return true
		}
	}

	// Injected-event fallback: KeyBar mouse clicks reach ProcessKey via
	// InjectEvents, which skips FrameManager.EventFilter and therefore the
	// hotkey manager. Route them through the same lookup so clicking F2/F5/
	// F7/… on the bottom bar triggers the configured Viewer action.
	if App != nil && App.LookupHotkey(e) {
		return true
	}

	return false
}

// ScrollHorizontal moves unwrapped text by columns or by one viewport.
func (vv *ViewerView) ScrollHorizontal(step int, page bool) {
	if vv.WrapMode || vv.HexMode || vv.DecodeMode {
		return
	}
	if step == 0 {
		return
	}
	width := vv.X2 - vv.X1
	if width < 1 {
		width = 1
	}
	if vv.ScrollBar != nil {
		width--
	}
	next := vv.LeftColumn + step
	if page {
		next = vv.LeftColumn + step*width
	}
	if next < 0 {
		next = 0
	}
	if next > 65536 {
		next = 65536
	}
	if next != vv.LeftColumn {
		vv.LeftColumn = next
		vv.hoverURL = ""
		vtui.FrameManager.Redraw()
	}
}

// AskGoto prompts for a position. In text mode that is a line number, which
// only means something once someone has counted the newlines; in hex mode it
// is a byte offset, which needs no counting at all.
func (vv *ViewerView) AskGoto() {
	if vv.HexMode || vv.DecodeMode {
		title, prompt := dialog.GotoText("Viewer.GotoOffsetTitle", " Go to offset "), dialog.GotoText("Viewer.GotoOffsetPrompt", "Byte offset:")
		dialog.ShowGotoOffset(vv, title, prompt, vv.TopOffset, func(offset int64) {
			vv.gotoPosition(offset)
		})
		return
	}
	title, prompt := " Go to line ", "Line number:"
	vtui.InputBoxOn(vv, title, prompt, "", func(s string) {
		n, err := strconv.ParseInt(strings.TrimSpace(s), 10, 64)
		if err != nil || n < 0 {
			return
		}
		vv.gotoPosition(n)
	})
}

func (vv *ViewerView) gotoPosition(n int64) {
	intent := vv.beginViewerNavigationIntent()
	if vv.HexMode || vv.DecodeMode {
		size := vv.Backend.Size()
		if size == 0 {
			n = 0
		}
		if n >= size {
			n = size - 1
		}
		if n < 0 {
			n = 0
		}
		if vv.HexMode {
			vv.TopOffset = n &^ 0xF
		} else {
			vv.TopOffset = n
		}
		vtui.FrameManager.Redraw()
		return
	}

	// Finding a line can mean a remote round trip or, on a file system that
	// cannot index, a walk over the file, so it does not happen on the UI
	// thread and the user can cancel it.
	vv.Busy = true
	backend := vv.Backend
	vtui.RunAsync(func(ctx *vtui.TaskContext) {
		stop := context.AfterFunc(backend.ctx, ctx.Cancel)
		defer stop()
		off, ok := backend.LineStart(ctx.Context, n)
		ctx.RunOnUIWithRedrawDecision(func() bool {
			if vv.IsDone() || vv.Backend != backend ||
				vv.viewerNavigationGeneration != intent || backend.ctx.Err() != nil {
				return false
			}
			vv.Busy = false
			if !ok {
				if ctx.Err() == nil {
					vtui.ShowMessageOn(vv, " Go to line ",
						fmt.Sprintf("Line %d is past the end of the file.", n), []string{"&Ok"})
				}
				return true
			}
			vv.TopOffset = off
			vv.setEOF(false)
			vtui.FrameManager.Redraw()
			return true
		})
	})
}

// tailRowData is the part of rest that jumpToEnd lays out as one row. Laying a
// row out strips the ANSI sequences of everything it is given and allocates a
// map of its bytes, so handing it the whole remainder of the 64 KiB read made
// the cost of Ctrl+End, and of opening the terminal log at its end, grow with
// rows times window: a large log of short lines kept the viewer on
// "Loading..." for minutes (unxed/f4#2268). A wrapped row needs at most rowRead
// bytes; an unwrapped one is a single line, so the data stops at its newline.
func tailRowData(rest []byte, wrap bool, rowRead int) []byte {
	if wrap {
		if rowRead < len(rest) {
			return rest[:rowRead]
		}
		return rest
	}
	if nl := bytes.IndexByte(rest, '\n'); nl >= 0 {
		return rest[:nl+1]
	}
	return rest
}

// beginViewerNavigationIntent makes a direct keyboard destination newer than
// any native window request that was already accepted by the core. Advancing
// the acknowledgement is important: the native surface may still be waiting
// for that generation and would otherwise reject the keyboard-produced scene
// as older, then replay its pending destination over Home/End.
func (vv *ViewerView) beginViewerNavigationIntent() uint64 {
	if vv.endNavigationCancel != nil {
		vv.endNavigationCancel()
		vv.endNavigationCancel = nil
	}
	vv.viewerNavigationGeneration++
	// A direct keyboard destination is itself a new presentation generation.
	// Merely acknowledging the newest native request is insufficient: QML may
	// have one replaceable destination that has not been sent yet.  The native
	// surface cancels that local intent synchronously on Home/End and rejects
	// the in-flight request generation, so the keyboard-produced window must be
	// newer than both the last published and last accepted native generations.
	latestGeneration := max(vv.semanticWindowGeneration,
		vv.semanticWindowRequestGeneration, vv.SemanticPendingGeneration)
	if latestGeneration != ^uint64(0) {
		latestGeneration++
	}
	vv.semanticWindowGeneration = latestGeneration
	vv.semanticWindowRequestGeneration = latestGeneration
	vv.SemanticPendingScroll = false
	vv.semanticPendingOffset = 0
	vv.SemanticPendingGeneration = 0
	vv.SemanticProjection = nil
	vv.ConsoleProjection = nil
	vv.projectionContinuationPending = false
	vv.SemanticWrapSeek = SemanticWrapSeekState{}
	// A superseded End computation may still finish on a source that cannot
	// cancel an issued read. Its generation fence below prevents publication;
	// it must not keep the replacement keyboard destination visually busy.
	vv.Busy = false
	return vv.viewerNavigationGeneration
}

func (vv *ViewerView) jumpToEnd() {
	backend := vv.Backend
	if backend == nil {
		return
	}
	intent := vv.beginViewerNavigationIntent()
	if _, canRefresh := backend.File.(vfs.SizeRefresher); !canRefresh {
		vv.jumpToEndForIntent(intent)
		return
	}
	vv.Busy = true
	ctx, cancel := context.WithCancel(backend.ctx)
	vv.endNavigationCancel = cancel
	vtui.RunAsync(func(task *vtui.TaskContext) {
		defer cancel()
		backend.Refresh(ctx)
		task.RunOnUIWithRedrawDecision(func() bool {
			if vv.IsDone() || vv.Backend != backend || vv.viewerNavigationGeneration != intent {
				return false
			}
			vv.Busy = false
			vv.lastKnownSize = backend.Size()
			vv.jumpToEndForIntent(intent)
			if !vv.Busy && vv.HexMode {
				vv.holdUntilCached(vv.TopOffset)
			}
			return true
		})
	})
}

func (vv *ViewerView) jumpToEndForIntent(intent uint64) {
	if intent != vv.viewerNavigationGeneration || vv.Backend == nil {
		return
	}
	if vv.endNavigationCancel != nil {
		vv.endNavigationCancel()
		vv.endNavigationCancel = nil
	}
	vv.ensureTextLayoutSettings()
	vv.endNavigationAttempt++
	attempt := vv.endNavigationAttempt
	contentHeight := int64(max(1, vv.viewportHeight()))
	if vv.HexMode {
		if vv.Backend.Size() == 0 {
			vv.TopOffset = 0
		} else {
			lastLineOffset := (vv.Backend.Size() - 1) &^ 0xF
			vv.TopOffset = lastLineOffset - (contentHeight-1)*16
			if vv.TopOffset < 0 {
				vv.TopOffset = 0
			}
		}
		return
	}
	if vv.DecodeMode {
		if vv.Backend.Size() == 0 {
			vv.TopOffset = 0
		} else {
			curr := max(int64(0), vv.Backend.Size()-1)
			for i := int64(0); i < contentHeight-1 && curr > 0; i++ {
				prev := vv.findPrecedingInstructionOffset(curr)
				if prev >= curr {
					break
				}
				curr = prev
			}
			vv.TopOffset = curr
		}
		return
	}

	if vv.Backend.Size() == 0 {
		vv.TopOffset = 0
		return
	}

	vv.Busy = true
	width := vv.viewportWidth()
	backend := vv.Backend
	size := backend.Size()
	wrapMode := vv.WrapMode
	ansiMode := vv.AnsiMode
	layoutRevision := vv.SemanticLayoutRevision
	viewportRevision := vv.NativeViewportRevision
	layoutTabSize := effectiveViewerTabSize()
	requestGeneration := vv.semanticWindowRequestGeneration
	scanContext, cancelScan := context.WithCancel(backend.ctx)
	vv.endNavigationCancel = cancelScan
	vtui.RunAsync(func(ctx *vtui.TaskContext) {
		stopTaskCancellation := context.AfterFunc(ctx.Context, cancelScan)
		defer stopTaskCancellation()
		defer cancelScan()
		defer ctx.RunOnUIWithRedrawDecision(func() bool {
			if !vv.IsDone() && vv.Backend == backend &&
				vv.viewerNavigationGeneration == intent &&
				vv.endNavigationAttempt == attempt {
				vv.endNavigationCancel = nil
				changed := vv.Busy
				vv.Busy = false
				return changed
			}
			return false
		})

		// The common End path remains one bounded tail range. If that arbitrary
		// byte boundary cuts a logical line whose suffix cannot fill the
		// viewport, correctness requires resolving a real newline/BOF anchor;
		// that explicit fallback remains cancellable and uses fixed-size reads.
		tailLength := int(min(size, int64(viewerEndTailWindow)))
		startOff := size - int64(tailLength)
		tail, err := backend.ReadContext(scanContext, startOff, tailLength)
		if err != nil || len(tail) != tailLength {
			return
		}

		endResult, ready, err := viewerFastEndOffset(scanContext, tail, startOff, size,
			width, int(contentHeight), wrapMode, layoutTabSize, ansiMode)
		if err != nil {
			return
		}
		if !ready {
			// A tail boundary inside a logical line has no trustworthy wrap or
			// tab origin. Prefer a remote line index when one exists; otherwise
			// seek backward in cancellable bounded slices until a real line
			// start (and enough preceding logical rows) is proven.
			anchor, indexed := backend.LineStartFromEnd(scanContext, contentHeight)
			if !indexed || anchor < 0 || anchor >= size {
				anchor, err = viewerEndLogicalAnchor(scanContext, backend, size,
					int(contentHeight), startOff, tail)
				if err != nil {
					return
				}
			}
			endResult, err = viewerEndOffsetFromAnchor(scanContext, backend, anchor,
				startOff, size, tail, width, int(contentHeight), wrapMode, layoutTabSize, ansiMode)
			if err != nil {
				return
			}
		}

		ctx.RunOnUIWithRedrawDecision(func() bool {
			if vv.IsDone() || vv.Backend != backend || backend.ctx.Err() != nil ||
				vv.viewerNavigationGeneration != intent ||
				vv.endNavigationAttempt != attempt ||
				vv.semanticWindowRequestGeneration != requestGeneration {
				return false
			}
			// End names a logical destination, not coordinates in the layout
			// that happened to exist when its bounded tail read began. If native
			// geometry or wrapping changed meanwhile, keep the same one-press
			// intent and recalculate against the current complete-row viewport.
			if vv.SemanticLayoutRevision != layoutRevision ||
				vv.NativeViewportRevision != viewportRevision ||
				vv.viewportWidth() != width ||
				int64(vv.viewportHeight()) != contentHeight ||
				vv.WrapMode != wrapMode || vv.AnsiMode != ansiMode || effectiveViewerTabSize() != layoutTabSize ||
				backend.Size() != size {
				vv.jumpToEndForIntent(intent)
				return false
			}
			vv.Busy = false
			cancelScan()
			vv.endNavigationCancel = nil
			vv.TopOffset = endResult.top.offset
			if wrapMode {
				vv.seedViewerEndWrapSeek(endResult, width)
			}
			vtui.FrameManager.Redraw()
			return true
		})
	})
}
func (vv *ViewerView) ReloadWithCodepage(cpID int) {
	if vv.Codepage == cpID {
		return
	}

	f, err := vv.VFS.Open(context.Background(), vv.Path)
	if err != nil {
		return
	}

	header, err := viewerDetectionHeader(context.Background(), f)
	if err != nil {
		_ = f.Close()
		return
	}

	hexMode := vv.HexMode
	if vv.HexAuto {
		// The hex view was the binary check's guess, so the codepage the
		// user just picked gets to overturn it. Without this, a file the
		// check misread -- UTF-16 with no byte-order mark, say -- had no way
		// back to text: choosing its codepage relabelled the status bar and
		// changed nothing else on screen.
		hexMode = viewerHeaderLooksBinary(header, cpID)
	}

	backendCP := cpID
	if hexMode {
		// Hex mode displays raw bytes; changing the label must not replace
		// those bytes with a decoded text stream.
		backendCP = 65001
	}
	dataOffset := int64(0)
	if backendCP == 65001 && !hexMode &&
		!viewerHeaderLooksBinary(header, backendCP) && vfs.HasUTF8BOM(header) {
		dataOffset = vfs.UTF8BOMSize
	}
	backend, err := newViewerBackend(context.Background(), vv.VFS, vv.Path, f, backendCP, dataOffset)
	if err != nil {
		_ = f.Close()
		return
	}

	oldBackend := vv.Backend
	oldOffset := vv.TopOffset
	oldSize := int64(0)
	if oldBackend != nil {
		oldSize = oldBackend.Size()
	}
	vv.Backend = backend
	vv.lineMoveScan = nil
	vv.Busy = false
	vv.Codepage = cpID
	vv.SemanticLayoutRevision++
	vv.HexMode = hexMode
	newSize := vv.Backend.Size()
	if newSize <= 0 {
		vv.TopOffset = 0
	} else {
		// TopOffset is an offset in the decoded stream. Its byte density can
		// change when the same raw file is viewed as CP1251, CP866, UTF-8,
		// or UTF-16, so carrying the old value verbatim can put the viewport
		// past EOF. Preserve the relative position first, then snap to a line.
		if oldSize > 0 && oldSize != newSize {
			oldOffset = oldOffset * newSize / oldSize
		}
		if oldOffset < 0 {
			oldOffset = 0
		}
		if oldOffset >= newSize {
			oldOffset = newSize - 1
		}
		if vv.HexMode {
			vv.TopOffset = oldOffset &^ 0xF
		} else {
			vv.TopOffset = vv.Backend.FindLineStart(oldOffset)
		}
	}

	if oldBackend != nil {
		oldBackend.Close()
	}
	vtui.FrameManager.Redraw()
}

// newViewerBackend gives text mode one consistent coordinate system. A
// ViewerView's offsets are offsets in the UTF-8 stream it renders, not offsets
// in the raw file. Keeping a raw CP1251/CP866/UTF-16 window while exposing its
// decoded bytes made every multi-byte character change the meaning of the
// next offset; the cursor eventually ran past EOF, especially after Ctrl+End
// followed by an F8 switch. Non-UTF-8 files are materialized into the same
// memory-backed stream that the old viewer used, while UTF-8 keeps the lazy
// windowed backend for large files and remote VFSes.
func newViewerBackend(ctx context.Context, owner vfs.VFS, path string, f vfs.ReadAtCloser, cpID int, dataOffset int64) (*ViewerBackend, error) {
	if cpID != 65001 {
		size := f.Size()
		maxInt := int64(int(^uint(0) >> 1))
		if size < 0 || size > maxInt {
			return nil, fmt.Errorf("viewer: file is too large to decode: %d bytes", size)
		}
		raw := make([]byte, int(size))
		n, err := f.ReadAt(ctx, raw, 0)
		if err != nil && err != io.EOF {
			return nil, err
		}
		decoded, err := vfs.DecodeBytes(raw[:n], cpID)
		if err != nil {
			return nil, err
		}
		_ = f.Close()
		bCtx, bCancel := context.WithCancel(context.Background())
		backend := &ViewerBackend{
			File:         &vfs.MemoryReadAtCloser{Data: decoded},
			size:         int64(len(decoded)),
			path:         path,
			totalLines:   -1,
			totalForSize: -1,
			ctx:          bCtx,
			cancelCtx:    bCancel,
		}
		backend.cacheData = decoded[:min(len(decoded), 16*1024)]
		return backend, nil
	}

	logicalSize := f.Size() - dataOffset
	if logicalSize < 0 {
		logicalSize = 0
	}
	bCtx, bCancel := context.WithCancel(context.Background())
	backend := &ViewerBackend{
		File:         f,
		size:         logicalSize,
		path:         path,
		owner:        owner,
		codepage:     cpID,
		DataOffset:   dataOffset,
		totalLines:   -1,
		totalForSize: -1,
		ctx:          bCtx,
		cancelCtx:    bCancel,
	}
	if indexer, ok := owner.(vfs.LineIndexer); ok {
		backend.indexer = indexer
	}
	return backend, nil
}

func (vv *ViewerView) ReloadWithAutoDetect() {
	f, err := vv.VFS.Open(context.Background(), vv.Path)
	if err != nil {
		return
	}
	defer f.Close()

	header, err := viewerDetectionHeader(context.Background(), f)
	if err != nil {
		return
	}

	// The user asked for this file to be detected, so detect it -- the
	// global switch decides what happens at open, not here (#875).
	cpID := vfs.DetectEncodingPrefix(header, f.Size(), true, config.App.ViewerDefaultCodePage)
	fileops.SaveCodepageOverride(vv.VFS, vv.Path, 0)
	vv.ReloadWithCodepage(cpID)
}

func (vv *ViewerView) ShowCodepageDialog() {
	_, overridden := fileops.RememberedCodepage(vv.VFS, vv.Path)
	items, currIdx := vfs.BuildCodepageMenuItems(vv.Codepage, !overridden)
	menu := dialog.NewCodepageMenu(i18n.Msg("Codepage.Title"), items)

	// This menu is about the file on screen, as Shift+F8 is in Far: a
	// codepage picked here is remembered for this file, and Auto-detect
	// forgets that and detects it again. Neither touches the global
	// viewer settings -- flipping AutodetectCodePage off and rewriting the
	// default codepage from here is what made every later file open in
	// whatever the previous one was switched to (#875).
	menu.OnAction = func(idx int) {
		menu.Close()
		if idx >= 0 && idx < len(menu.Items) {
			if cpID, ok := menu.Items[idx].UserData.(int); ok {
				if cpID == vfs.CodepageAutoDetect {
					vv.ReloadWithAutoDetect()
				} else {
					fileops.SaveCodepageOverride(vv.VFS, vv.Path, cpID)
					vv.ReloadWithCodepage(cpID)
				}
			}
		}
	}
	menu.SetSelectPos(currIdx)
	vtui.FrameManager.PushMenu(menu)
}

func (vv *ViewerView) ProcessMouse(e *vtinput.InputEvent) bool {
	if e.Type != vtinput.MouseEventType {
		return false
	}
	if e.WheelDirection == 0 {
		if vv.selectionDragging {
			if e.MouseEventFlags&vtinput.MouseMoved != 0 {
				if e.ButtonState&vtinput.FromLeft1stButtonPressed == 0 {
					vv.selectionDragging = false
					return true
				}
				vv.updateMouseSelection(int(e.MouseX), int(e.MouseY))
				vtui.FrameManager.Redraw()
				return true
			}
			if e.ButtonState&vtinput.FromLeft1stButtonPressed == 0 || !e.KeyDown {
				vv.selectionDragging = false
				return true
			}
		}
		if e.KeyDown && e.ButtonState == vtinput.FromLeft1stButtonPressed && !vv.HexMode && !vv.DecodeMode &&
			int(e.MouseX) >= vv.X1 && int(e.MouseX) < vv.X2 && int(e.MouseY) > vv.Y1 && int(e.MouseY) <= vv.Y2 {
			vv.selectionDragging = true
			offset := vv.mouseTextOffset(int(e.MouseX), int(e.MouseY))
			if e.MouseEventFlags&(vtinput.DoubleClick|vtui.TripleClick) != 0 {
				vv.beginUnitSelection(offset, e.MouseEventFlags&vtui.TripleClick != 0)
			} else {
				vv.clearUnitSelection()
				vv.selectionActive = true
				vv.selectionAnchor, vv.selectionCurrent = offset, offset
			}
			vtui.FrameManager.Redraw()
			return true
		}
		if changed := vv.updateURLHover(int(e.MouseX), int(e.MouseY)); changed {
			vtui.FrameManager.Redraw()
		}
		if CtrlMouseClick(e) {
			if link, ok := vv.urlLinkAtMouse(int(e.MouseX), int(e.MouseY)); ok {
				OpenExternalURLAsync(link.URL)
				return true
			}
		}
	}
	if vv.ScrollBar != nil && vv.ScrollBar.ProcessMouse(e) {
		return true
	}
	if e.WheelDirection != 0 {
		vv.hoverURL = ""
		direction := 1
		speed := config.App.WheelViewerDown
		if e.WheelDirection > 0 {
			direction = -1
			speed = config.App.WheelViewerUp
		}
		if e.ControlKeyState&vtinput.ShiftPressed != 0 && !vv.HexMode && !vv.DecodeMode && !vv.WrapMode {
			vv.ScrollHorizontal(direction*config.WheelScrollLines(speed), false)
			return true
		}
		// A spin faster than one notch per spin window queues extra lines
		// the viewer keeps scrolling on its own (see internal/wheel).
		vv.wheelCoast.Notch(direction, vv.scrollWheelLines)
		vv.scrollWheelLines(direction * config.WheelScrollLines(speed))
		return true
	}
	return false
}

func (vv *ViewerView) mouseTextOffset(mx, my int) int64 {
	if len(vv.LineOffsets) == 0 || vv.Backend == nil {
		return vv.TopOffset
	}
	row := my - (vv.Y1 + 1)
	if row < 0 {
		row = 0
	}
	if row >= len(vv.LineOffsets) {
		row = len(vv.LineOffsets) - 1
	}
	start := vv.LineOffsets[row]
	width := vv.X2 - vv.X1
	layoutWidth := width
	if !vv.WrapMode {
		layoutWidth += vv.LeftColumn
	}
	data, err := vv.Backend.ReadAt(start, vv.rowReadSize(layoutWidth))
	if err != nil || len(data) == 0 {
		return start
	}
	tabSize := config.App.EditorTabSize
	if tabSize < 1 {
		tabSize = 8
	}
	rowLayout := layoutViewerTextRow(data, layoutWidth, tabSize, vv.WrapMode)
	_, offsets := viewerTextCells(string(data[:rowLayout.textLen]), vv.textAttr(), tabSize, layoutWidth)
	col := mx - vv.X1
	if !vv.WrapMode {
		col += vv.LeftColumn
	}
	if col < 0 {
		col = 0
	}
	if col >= len(offsets) {
		if len(offsets) == 0 {
			return start
		}
		col = len(offsets) - 1
	}
	return start + int64(offsets[col])
}

func (vv *ViewerView) updateMouseSelection(mx, my int) {
	viewportTop, viewportBottom := vv.Y1+1, vv.Y2
	if my < viewportTop {
		vv.scrollWheelLines(-1)
		my = viewportTop
	} else if my > viewportBottom {
		vv.scrollWheelLines(1)
		my = viewportBottom
	}
	if mx < vv.X1 {
		mx = vv.X1
	} else if mx >= vv.X2 {
		mx = vv.X2 - 1
	}
	offset := vv.mouseTextOffset(mx, my)
	if vv.unitSelection != nil {
		vv.unitSelection.focus = offset
		vv.resolveUnitSelection(false)
	} else {
		vv.selectionCurrent = offset
	}
}

func (vv *ViewerView) applyTextSelection(cells []vtui.CharInfo, offsets []int, rowStart int64) {
	if !vv.selectionActive || len(cells) == 0 || len(offsets) == 0 {
		return
	}
	lo, hi := vv.selectionAnchor, vv.selectionCurrent
	if lo > hi {
		lo, hi = hi, lo
	}
	attr := vtui.Palette[theme.ColViewerSelectedText]
	for i, off := range offsets {
		at := rowStart + int64(off)
		if at >= lo && at <= hi {
			cells[i].Attributes = attr
		}
	}
}

// SelectedText returns the selected viewer bytes, including the complete
// grapheme at the drag endpoint and any newlines between wrapped rows.
func (vv *ViewerView) SelectedText() string {
	if !vv.selectionActive || vv.Backend == nil {
		return ""
	}
	lo, hi := vv.selectionAnchor, vv.selectionCurrent
	if lo > hi {
		lo, hi = hi, lo
	}
	if lo < 0 {
		lo = 0
	}
	if hi >= vv.Backend.Size() {
		hi = vv.Backend.Size() - 1
	}
	if hi < lo {
		return ""
	}
	if vv.unitSelection != nil {
		// Unit boundaries already include the entire final character. A
		// display cluster can also contain a following zero-width newline.
		data, err := vv.Backend.ReadAt(lo, int(hi-lo+1))
		if err != nil {
			return ""
		}
		return unitText(data, vv.AnsiMode)
	}
	data, err := vv.Backend.ReadAt(lo, int(hi-lo)+4096)
	if err != nil && len(data) == 0 {
		return ""
	}
	end := int(hi - lo + 1)
	for _, cluster := range textlayout.VisualClustersInVisualOrder(string(data)) {
		if int64(cluster.Start) <= hi-lo && int64(cluster.End) > int64(end) {
			end = cluster.End
		}
	}
	if end > len(data) {
		end = len(data)
	}
	return string(data[:end])
}

// scrollWheelLines moves the view by step lines, positive down the file,
// the way one wheel notch does, and reports whether anything moved so a
// coast stops at the end of the file instead of spinning in place.
func (vv *ViewerView) scrollWheelLines(step int) bool {
	if step == 0 {
		return false
	}
	before := vv.TopOffset
	vk := uint16(vtinput.VK_DOWN)
	if step < 0 {
		vk = vtinput.VK_UP
		step = -step
	}
	for i := 0; i < step; i++ {
		vv.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vk})
	}
	return vv.TopOffset != before
}

func (vv *ViewerView) urlLinkAtMouse(mx, my int) (UrlCellRange, bool) {
	if vv.HexMode || vv.DecodeMode || mx < vv.X1 || mx > vv.X2 || my < vv.Y1+1 || my > vv.Y2 {
		return UrlCellRange{}, false
	}
	row := my - (vv.Y1 + 1)
	if row < 0 || row >= len(vv.visibleURLRows) {
		return UrlCellRange{}, false
	}
	col := mx - vv.X1
	for _, link := range vv.visibleURLRows[row] {
		if col >= link.Start && col < link.End {
			return link, true
		}
	}
	return UrlCellRange{}, false
}

func (vv *ViewerView) updateURLHover(mx, my int) bool {
	var next string
	if link, ok := vv.urlLinkAtMouse(mx, my); ok {
		next = link.URL
	}
	if next == vv.hoverURL {
		return false
	}
	vv.hoverURL = next
	return true
}
func (vv *ViewerView) ResizeConsole(w, h int) {
	top := vtui.FrameManager.WorkspaceTopInset()
	if !config.App.AlwaysShowMenuBar || vv.menuBar == nil {
		vv.SetPosition(0, top, w-1, h-2)
		return
	}
	// AlwaysShowMenuBar keeps the menu bar on the workspace's top row, the row
	// it has over the panels and the terminal too, and the viewer starts below
	// it with its title bar, which the bar would otherwise cover.
	vv.SetPosition(0, top+1, w-1, h-2)
	vv.menuBar.SetPosition(0, top, w-1, top)
}

func (vv *ViewerView) Close() {
	vv.clearUnitSelection()
	vv.selectionRows = nil
	// A coast already posted to the UI loop has no view left to scroll.
	vv.wheelCoast.Stop()
	if !vv.closeNotified {
		vv.closeNotified = true
		vv.notify(EventClose)
	}
	if vv.highlight != nil {
		vv.highlight.Close()
		vv.highlight = nil
	}
	vv.stopTailWatch()
	vv.SemanticProjection, vv.ConsoleProjection = nil, nil
	if vv.IsDone() {
		return
	}
	if fileops.GlobalFileState != nil && vv.Path != "" {
		fileops.GlobalFileState.SaveViewerStateAsync(fileops.FileStateKey(vv.VFS, vv.Path), vv.TopOffset, vv.WrapMode, vv.HexMode)
	}
	var size int64
	if vv.Backend != nil {
		size = vv.Backend.Size()
		// Closing on the way out; a failure here has nothing left to report to.
		_ = vv.Backend.Close()
	}
	vv.LineOffsets = nil
	vv.rowCells = nil
	vv.ScrollBar = nil
	vv.BaseFrame.Close()
	vv.Finish(vv)
	numeric.ReleaseHeavyMemory(size)
}

func (vv *ViewerView) GetKeyLabels() *vtui.KeySet {
	mode := DocumentKeyBar{Codepage: vv.Codepage, HexMode: vv.HexMode, DisasmBits: vv.effectiveDisasmMode(), Wrap: vv.WrapMode}
	fallbacks := &vtui.KeySet{
		Normal: vtui.KeyBarLabels{
			0: i18n.Msg("KeyBar.ViewerF1"), 2: i18n.Msg("KeyBar.ViewerF3"), 5: i18n.Msg("KeyBar.F4"),
			6: i18n.Msg("KeyBar.ViewerF7"), 9: i18n.Msg("KeyBar.ViewerF10"),
		},
		NormalIcons: vtui.KeyBarIconNames{
			0: "circle-question-mark", 2: "x", 5: "file-pen-line", 6: "search", 9: "x",
		},
		Alt: vtui.KeyBarLabels{
			"", "", "", "", "", "", "", i18n.Msg("KeyBar.ViewerAltF8"), "", "",
		},
		AltIcons: vtui.KeyBarIconNames{"", "", "", "", "", "", "", "locate-fixed", "", "", "", ""},
	}
	mode.ApplyDefaults("Viewer", fallbacks)
	if App == nil {
		return fallbacks
	}
	return App.KeyBarLabels("Viewer", fallbacks, mode.Button)
}

func (vv *ViewerView) GetType() vtui.FrameType { return vtui.TypeUser + 3 }
func (vv *ViewerView) GetTitle() string {
	if vv.Path != "" {
		return "View: " + filepath.Base(vv.Path)
	}
	return "Viewer"
}

// GetWorkspaceTabTitle provides a compact title for the workspace
// tab bar while leaving GetTitle available for contexts that need the fuller
// textual description.
func (vv *ViewerView) GetWorkspaceTabTitle() string {
	if vv.Path != "" {
		return filepath.Base(vv.Path)
	}
	return "Viewer"
}
func (vv *ViewerView) GetWorkspaceTabMarker() string { return "V" }

func (vv *ViewerView) GetWorkspaceTabSurfaceKind() string { return "viewer" }
