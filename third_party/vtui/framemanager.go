package vtui

import (
	"fmt"
	"github.com/mattn/go-runewidth"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui/vreactive"
	"golang.org/x/term"
	"os"
	"os/signal"
	"path/filepath"
	"reflect"
	"runtime"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"
)

// FrameType defines the type of a frame for introspection.
type FrameType int

const (
	TypeDesktop FrameType = iota
	TypeDialog
	TypeMenu
	TypeUser
)

// WorkspaceTabMode controls how the workspace tab bar is presented.
type WorkspaceTabMode int

const (
	WorkspaceTabsAlways WorkspaceTabMode = iota
	WorkspaceTabsMultiple
	WorkspaceTabsOnCtrl
	WorkspaceTabsNever
	// WorkspaceTabsWhileCtrl shows the strip for as long as Ctrl alone is
	// held, without the Ctrl+Tab WorkspaceTabsOnCtrl waits for (f4#1870).
	// It comes last so the stored values of the other modes keep meaning
	// what they meant; it does flicker on every Ctrl shortcut, which is why
	// WorkspaceTabsOnCtrl stopped doing this (f4#496).
	WorkspaceTabsWhileCtrl
)

// WorkspaceCtrlTabMode controls whether Ctrl+Tab cycles immediately or opens
// the existing Screens switcher and commits the selection on Ctrl release.
type WorkspaceCtrlTabMode int

const (
	WorkspaceCtrlTabDirect WorkspaceCtrlTabMode = iota
	WorkspaceCtrlTabMenu
)

type workspaceTabHit struct {
	x1, x2 int
	index  int
}

// Frame is the interface that all top-level screen objects (windows, dialogs, menus) must implement.
type Frame interface {
	ProcessKey(e *vtinput.InputEvent) bool
	ProcessMouse(e *vtinput.InputEvent) bool
	Show(scr *ScreenBuf)
	ResizeConsole(w, h int)
	GetType() FrameType
	SetExitCode(code int)
	IsDone() bool
	GetHelp() string
	IsBusy() bool // If true, FrameManager may skip the rendering phase
	HasShadow() bool
	GetKeyLabels() *KeySet
	HandleCommand(cmd int, args any) bool // Turbo Vision style command routing
	HandleBroadcast(cmd int, args any) bool
	Valid(cmd int) bool
	HitTest(x, y int) bool

	// MDI Methods
	GetMenuBar() *MenuBar
	SetPosition(x1, y1, x2, y2 int)
	GetPosition() (x1, y1, x2, y2 int)
	IsModal() bool
	GetWindowNumber() int
	SetWindowNumber(n int)
	RequestFocus() bool
	Close()
	GetTitle() string
	GetProgress() int // Returns 0-100, or -1 if no progress
}

// KeyBarProvider supplies workspace-owned global chrome without painting its
// cells. A nil bar explicitly hides it (for example an alternate-screen app).
// Frames without a provider retain the inherited global bar and may still
// override its labels through GetKeyLabels, including modal dialogs.
type KeyBarProvider interface {
	GetKeyBar() *KeyBar
}

// CloseVetoer lets a frame veto workspace closing. ConfirmClose is consulted
// before frames are closed; returning false aborts the close, and the frame may
// have pushed its own confirmation dialog.
type CloseVetoer interface {
	ConfirmClose() bool
}

// AppScreen represents an isolated workspace with its own frame stack.
type AppScreen struct {
	TabName       string // Empty follows the current frame title.
	TabIcon       string // Optional frontend icon identifier.
	tabGroup      uint64 // Shared by related workspaces, independent of display numbers and order.
	Number        int    // Stable workspace number; never changes during its lifetime.
	Frames        []Frame
	CapturedFrame Frame
	Transparent   bool // Если true, под этим экраном будет рисоваться предыдущий
}

// WorkspaceTabTitleProvider lets an application provide a compact title for
// the tab strip without changing the fuller title used by the Screens menu.
type WorkspaceTabTitleProvider interface {
	GetWorkspaceTabTitle() string
}

// WorkspaceTabMarkerProvider exposes a short workspace-type marker that is
// rendered separately from the title so it can use a subdued foreground.
type WorkspaceTabMarkerProvider interface {
	GetWorkspaceTabMarker() string
}

// WorkspaceTabSurfaceProvider identifies the surface represented by a
// workspace tab.  The value is deliberately presentation-neutral: native
// clients use it to select their own icon and do not have to infer a tab kind
// from a localized title or from the compact marker used by the cell renderer.
// Implementations should return an empty string when the frame has no
// surface-specific identity.
type WorkspaceTabSurfaceProvider interface {
	GetWorkspaceTabSurfaceKind() string
}

// WorkspaceMenuInfo describes the richer, full-width representation of a
// workspace used by the Screens popup. Secondary is shown as an aligned second
// column when present (for example, the right panel path).
type WorkspaceMenuInfo struct {
	Icon      string
	Primary   string
	Secondary string
}

// WorkspaceMenuInfoProvider lets an application expose structured workspace
// information without overloading its window or compact tab title.
type WorkspaceMenuInfoProvider interface {
	GetWorkspaceMenuInfo() WorkspaceMenuInfo
}

func (s *AppScreen) GetTitle() string {
	if len(s.Frames) == 0 {
		return "Workspace"
	}
	// Возвращаем заголовок самого верхнего фрейма, очищенный от декоративных пробелов
	return strings.TrimSpace(s.Frames[len(s.Frames)-1].GetTitle())
}

// GetWorkspaceTitle returns the title of the active non-modal frame. Menus and
// dialogs are transient overlays and must not replace the host terminal's tab
// title while they are open.
func (s *AppScreen) GetWorkspaceTitle() string {
	for i := len(s.Frames) - 1; i >= 0; i-- {
		if s.Frames[i].IsModal() {
			continue
		}
		if title := strings.TrimSpace(s.Frames[i].GetTitle()); title != "" {
			return title
		}
	}
	return s.GetTitle()
}

func (s *AppScreen) getTabContentTitle() string {
	if s.TabName != "" {
		return s.TabName
	}
	for i := len(s.Frames) - 1; i >= 0; i-- {
		if provider, ok := s.Frames[i].(WorkspaceTabTitleProvider); ok {
			if title := strings.TrimSpace(provider.GetWorkspaceTabTitle()); title != "" {
				return title
			}
		}
	}
	return s.GetTitle()
}

func (s *AppScreen) GetTabMarker() string {
	for i := len(s.Frames) - 1; i >= 0; i-- {
		if provider, ok := s.Frames[i].(WorkspaceTabMarkerProvider); ok {
			if marker := strings.TrimSpace(provider.GetWorkspaceTabMarker()); marker != "" {
				return marker
			}
		}
	}
	return ""
}

func (s *AppScreen) GetTabTitle() string {
	title := s.getTabContentTitle()
	if marker := s.GetTabMarker(); marker != "" {
		return marker + " " + title
	}
	return title
}

func (s *AppScreen) GetMenuInfo() WorkspaceMenuInfo {
	for i := len(s.Frames) - 1; i >= 0; i-- {
		if provider, ok := s.Frames[i].(WorkspaceMenuInfoProvider); ok {
			info := provider.GetWorkspaceMenuInfo()
			if strings.TrimSpace(info.Primary) != "" {
				return info
			}
		}
	}
	return WorkspaceMenuInfo{Icon: "▣", Primary: s.GetTitle()}
}

func (s *AppScreen) GetProgress() int {
	for i := len(s.Frames) - 1; i >= 0; i-- {
		if p := s.Frames[i].GetProgress(); p >= 0 {
			return p
		}
	}
	return -1
}

func (s *AppScreen) NeedsAttention() bool {
	if len(s.Frames) == 0 {
		return false
	}
	top := s.Frames[len(s.Frames)-1]
	// Проверяем флаг подавления внимания
	suppressed := false
	if bf, ok := top.(interface{ IsAttentionSuppressed() bool }); ok {
		suppressed = bf.IsAttentionSuppressed()
	}
	return top.IsModal() && !suppressed && top.GetType() != TypeMenu
}

type postedTaskExecution struct {
	redrawDecisionSet bool
	needsRedraw       bool
	benchmarkTaskID   uint64
	benchmarkSource   string
}

// frameManager manages multiple screens and the main application loop.
type frameManager struct {
	renderLogCount           uint
	Screens                  []*AppScreen
	nextTabGroup             uint64
	ActiveIdx                int
	activationHistory        []*AppScreen
	activationTraversal      []*AppScreen
	activationTraversalIndex int

	frames            []Frame // Points to the active screen's frame stack
	scr               *ScreenBuf
	RedrawChan        chan struct{}
	redrawGeneration  atomic.Uint64
	TaskChan          chan func()
	taskChanIn        chan func()
	taskDone          chan struct{}
	taskMu            sync.Mutex
	taskWG            sync.WaitGroup
	PriorityTaskChan  chan func()
	currentPostedTask *postedTaskExecution
	inputUpdateActive bool
	inputUnchanged    bool

	semanticTransitionDeclared bool
	benchmarkTaskSeq           atomic.Uint64
	EventChan                  chan *vtinput.InputEvent
	EventFilter                func(*vtinput.InputEvent) bool
	lastRender                 time.Time // when the screen was last drawn by the event loop
	pasting                    bool      // between the marks of a bracketed paste: the keys are not logged one by one
	// needsRender is set from background goroutines as well as the UI one --
	// Redraw is part of the public surface and the toast timer calls it while
	// the render loop is reading this same flag -- so it cannot be a plain
	// bool.
	needsRender         atomic.Bool
	pasteRenderDeadline time.Time
	pendingPastes       sync.Map // *vtinput.InputEvent -> complete clipboard text
	injectedEvents      []*vtinput.InputEvent
	injectedMu          sync.Mutex
	OnRender            func(scr *ScreenBuf)
	AfterFrameShow      func(scr *ScreenBuf, frame Frame)
	// ExportPopupKeyBar fills the key bar and reports whether the popup owns it.
	ExportPopupKeyBar   func(scene map[string]any) bool
	lifecycleGeneration atomic.Uint64

	pendingFar2l map[uint8]chan *vtinput.Far2lStack
	far2lMu      sync.Mutex
	// Far2lEnabled is the startup default. Negotiation completes after Run has
	// started, so its result belongs to this manager rather than that global.
	far2lEnabled    atomic.Bool
	far2lConfigured atomic.Bool
	// far2lNegotiated records that a terminal acknowledged the extensions.
	// Init resets the rest of this manager for a fresh screen, and used to
	// reset far2lEnabled with it: a second Init -- the session picker before
	// the main screen, a host that re-inits for its own buffer -- silently
	// put the process back to no far2l at all, because the terminal only
	// acknowledges once. The acknowledgement outlives the screen it arrived
	// on, so it is kept here and Init honours it.
	far2lNegotiated atomic.Bool

	// Global standard UI components
	DisabledCommands CommandSet
	MenuBar          *MenuBar
	StatusLine       *StatusLine
	KeyBar           *KeyBar

	// HideBars lets the frame on top claim the rows the global bars sit on.
	// ScreenObject.Show forces an object visible, so a frame cannot hide the
	// key bar on its own: it has to say so here.
	HideBars bool

	capturedFrame Frame // Points to the active screen's captured frame

	// Switcher State
	ctrlPressed          bool
	workspaceTabPreview  bool
	switcherMenu         *VMenu
	WorkspaceTabMode     WorkspaceTabMode
	WorkspaceCtrlTabMode WorkspaceCtrlTabMode
	workspaceTabsHidden  bool
	// WorkspaceTabOverlay keeps the transient WorkspaceTabsOnCtrl strip on
	// top of the first frame row instead of reserving a row for it.
	WorkspaceTabOverlay      bool
	WorkspaceAltNumberSwitch bool
	WorkspaceNumbersByOrder  bool
	// A native shell may expose a screen separately from the tab strip.
	WorkspaceTabHidden     func(*AppScreen) bool
	WorkspaceTabBarAttr    uint64
	WorkspaceActiveAttr    uint64
	WorkspaceAccentAttr    uint64
	WorkspaceAttentionAttr uint64
	workspaceColorsSet     bool
	workspaceTabHits       []workspaceTabHit
	// workspaceDrag is a drag of files resting on the workspace tabs
	// (dragdrop_workspace.go).
	workspaceDrag        workspaceDragState
	workspaceNewTabX     int
	workspaceTabDrag     *AppScreen
	workspaceTabDragHits []workspaceTabHit
	// The UI graph itself stays single-goroutine-owned. These atomics only
	// coordinate callers which need to stop that goroutine or observe that its
	// shutdown has completed.
	running       atomic.Bool
	stopRequested atomic.Bool
	shutdown      atomic.Bool
	// uiOwnershipMu serializes direct UI access with transitions into and out
	// of Run. It must never span the event loop because callOnUI waits on it.
	uiOwnershipMu sync.Mutex
	lifecycleMu   sync.Mutex
	runDone       chan struct{}
	shutdownDone  bool
	lastTitle     string

	lastMouseClickTime        time.Time
	lastMouseX, lastMouseY    int
	lastMouseButton           uint32
	lastMouseClickCount       int
	lastMouseEventX           int
	lastMouseEventY           int
	lastMouseEventButtons     uint32
	mousePositionKnown        bool
	Reader                    *vtinput.Reader
	currentToast              *Toast
	semanticMenuTailKey       uint16
	semanticMenuTailModifiers vtinput.ControlKeyState
	semanticMenuDeclared      bool
	animations                []func(dt float64) bool
	animMu                    sync.Mutex
	lastAnim                  time.Time
	animWake                  chan struct{} // heartbeat wakes on new animations
	eventSink                 func(UIEvent)
	eventSinkMu               sync.RWMutex
	hostMode                  bool
	keyRepeat                 keyRepeatState
	blinkWake                 chan struct{} // heartbeat re-plans the blink: a frame was rendered or focus changed
	windowUnfocused           atomic.Bool   // the host reported the window lost the keyboard (FocusEventType)
}

// SetHostMode configures whether FrameManager keeps running when frames slice is initially empty (used by vtui-host).
func (fm *frameManager) SetHostMode(enabled bool) {
	fm.hostMode = enabled
}

type Toast struct {
	Message string
	Expires time.Time
	Style   ToastStyle
}

// ToastStyle is the optional presentation of a toast: colours and row.
// The zero value is the default: white on dark grey at the top row.
type ToastStyle struct {
	// Attr overrides the default toast colours; zero keeps the default.
	Attr uint64
	// Row places the toast vertically: 0 = top (default), a positive value
	// is an absolute row, a negative one counts from the bottom (-1 = last).
	Row int
}

// ShowToast displays a non-blocking popup message at the top of the screen that disappears after the duration.
func ShowToast(msg string, dur time.Duration) {
	ShowToastStyled(msg, dur, ToastStyle{})
}

// ShowToastStyled is ShowToast with an explicit style (colours and row).
func ShowToastStyled(msg string, dur time.Duration, style ToastStyle) {
	fm := FrameManager
	if fm == nil {
		return
	}
	fm.PostTask(func() {
		fm.currentToast = &Toast{Message: msg, Expires: time.Now().Add(dur), Style: style}
		fm.Redraw()
		// The redraw that clears the toast happens after the toast's lifetime,
		// long after this call returned. Reading the global from that sleeping
		// goroutine races anything that reassigns FrameManager in the
		// meantime, so redraw the manager the toast was actually shown on.
		go func() {
			time.Sleep(dur)
			fm.Redraw()
		}()
	})
}

// GetActiveToast returns the message of the currently active toast if it hasn't expired yet.
func (fm *frameManager) GetActiveToast() string {
	if fm.currentToast != nil && time.Now().Before(fm.currentToast.Expires) {
		return fm.currentToast.Message
	}
	return ""
}

// ClearToast immediately dismisses any active toast.
func (fm *frameManager) ClearToast() {
	fm.currentToast = nil
}

// DismissToast removes the currently visible notification and reports whether
// there was one to dismiss. Semantic frontends use the result for pointer
// actions that can avoid a redundant scene rebuild.
func (fm *frameManager) DismissToast() bool {
	if fm == nil || fm.currentToast == nil {
		return false
	}
	fm.currentToast = nil
	return true
}

// FrameManager is the global instance of the frame manager.
var FrameManager = &frameManager{}

// FrameManagerType is the exported type for the frame manager.
type FrameManagerType = frameManager

// NewFrameManager creates a new, independent FrameManager instance.
func NewFrameManager() *FrameManagerType {
	return &frameManager{}
}

func (fm *frameManager) AddAnimation(anim func(dt float64) bool) {
	fm.animMu.Lock()
	defer fm.animMu.Unlock()
	if len(fm.animations) == 0 {
		fm.lastAnim = time.Time{}
	}
	fm.animations = append(fm.animations, anim)
	// Wake the heartbeat at once: a 250ms poll would miss short animations
	// such as the viewer toast's wall flash.
	if fm.animWake != nil {
		select {
		case fm.animWake <- struct{}{}:
		default:
		}
	}
}

func (fm *frameManager) tickAnimations() {
	fm.animMu.Lock()
	if len(fm.animations) == 0 {
		fm.animMu.Unlock()
		return
	}

	now := time.Now()
	if fm.lastAnim.IsZero() {
		fm.lastAnim = now
	}
	dt := now.Sub(fm.lastAnim).Seconds()
	fm.lastAnim = now

	var active []func(float64) bool
	for _, anim := range fm.animations {
		done := anim(dt)
		if !done {
			active = append(active, anim)
		}
	}
	fm.animations = active
	fm.animMu.Unlock()

	fm.Redraw()
}

// WorkspaceTopInset is the number of rows reserved above application frames
// for the persistent workspace tab bar.
func (fm *frameManager) WorkspaceTopInset() int {
	if fm.workspaceTabsHidden {
		return 0
	}
	if fm.WorkspaceTabMode == WorkspaceTabsAlways ||
		(fm.WorkspaceTabMode == WorkspaceTabsMultiple && len(fm.Screens) > 1) ||
		(fm.transientWorkspaceStripShown() && !fm.WorkspaceTabOverlay) {
		return 1
	}
	return 0
}

// WorkspaceTabsHidden reports whether the tab bar has been manually hidden.
func (fm *frameManager) WorkspaceTabsHidden() bool { return fm.workspaceTabsHidden }

// ToggleWorkspaceTabs temporarily hides or restores the configured tab bar.
func (fm *frameManager) ToggleWorkspaceTabs() {
	oldInset := fm.WorkspaceTopInset()
	fm.workspaceTabsHidden = !fm.workspaceTabsHidden
	if oldInset != fm.WorkspaceTopInset() {
		fm.ResizeAllScreens()
	}
	fm.Redraw()
}

// ConfigureWorkspaceTabs applies workspace presentation and Ctrl+Tab policy.
// Frames are resized because the persistent modes can add or remove a top row.
func (fm *frameManager) ConfigureWorkspaceTabs(tabMode WorkspaceTabMode, ctrlTabMode WorkspaceCtrlTabMode) {
	if tabMode < WorkspaceTabsAlways || tabMode > WorkspaceTabsWhileCtrl {
		tabMode = WorkspaceTabsMultiple
	}
	if ctrlTabMode < WorkspaceCtrlTabDirect || ctrlTabMode > WorkspaceCtrlTabMenu {
		ctrlTabMode = WorkspaceCtrlTabDirect
	}
	oldInset := fm.WorkspaceTopInset()
	fm.WorkspaceTabMode = tabMode
	fm.WorkspaceCtrlTabMode = ctrlTabMode
	if oldInset != fm.WorkspaceTopInset() {
		fm.ResizeAllScreens()
	}
	fm.Redraw()
}

// ConfigureWorkspaceTabOverlay controls whether the transient
// WorkspaceTabsOnCtrl strip overlays the first frame row. When disabled, the
// strip reserves its own row after the first Ctrl+Tab, preserving the default
// layout-safe behavior for full-screen frame content.
func (fm *frameManager) ConfigureWorkspaceTabOverlay(enabled bool) {
	oldInset := fm.WorkspaceTopInset()
	fm.WorkspaceTabOverlay = enabled
	if oldInset != fm.WorkspaceTopInset() {
		fm.ResizeAllScreens()
	}
	fm.Redraw()
}

// ConfigureWorkspaceAltNumberSwitch controls direct Alt+digit activation by
// displayed workspace number. Applications opt in explicitly to avoid taking
// existing Alt combinations from embedders that do not expose workspace tabs.
func (fm *frameManager) ConfigureWorkspaceAltNumberSwitch(enabled bool) {
	fm.WorkspaceAltNumberSwitch = enabled
}

// WorkspaceTabNumbers returns the displayed number at each screen index.
// Hidden tabs have no number. AppScreen.Number remains the identity used by
// pending close, drag and activation requests even when tabs move.
func (fm *frameManager) WorkspaceTabNumbers() []int {
	numbers := make([]int, len(fm.Screens))
	position := 0
	for i, screen := range fm.Screens {
		if screen == nil || fm.WorkspaceTabHidden != nil && fm.WorkspaceTabHidden(screen) {
			continue
		}
		position++
		if fm.WorkspaceNumbersByOrder {
			numbers[i] = position
		} else {
			numbers[i] = screen.Number
		}
	}
	return numbers
}

// AdjacentWorkspaceTab skips screens outside the strip and wraps at both ends.
func (fm *frameManager) AdjacentWorkspaceTab(from int, forward bool) (int, bool) {
	delta := 1
	if !forward {
		delta = -1
	}
	for i, step := from, 1; step < len(fm.Screens); step++ {
		i = (i + delta + len(fm.Screens)) % len(fm.Screens)
		if screen := fm.Screens[i]; screen != nil && (fm.WorkspaceTabHidden == nil || !fm.WorkspaceTabHidden(screen)) {
			return i, true
		}
	}
	return from, false
}

// WorkspacePageKeysActive lets the application keep its usual Ctrl+PgUp/Dn
// actions in a single workspace and in dialogs that own page navigation.
func (fm *frameManager) WorkspacePageKeysActive() bool {
	if fm.switcherMenu != nil {
		return true
	}
	if top := fm.GetTopFrameType(); top == TypeDialog || top == TypeMenu {
		return false
	}
	_, ok := fm.AdjacentWorkspaceTab(fm.ActiveIdx, true)
	return ok
}

// ConfigureWorkspaceTabColors lets the host application match the tab strip
// to its theme-specific panel colors.
func (fm *frameManager) ConfigureWorkspaceTabColors(barAttr, activeAttr, accentAttr, attentionAttr uint64) {
	fm.WorkspaceTabBarAttr = barAttr
	fm.WorkspaceActiveAttr = activeAttr
	fm.WorkspaceAccentAttr = accentAttr
	fm.WorkspaceAttentionAttr = attentionAttr
	fm.workspaceColorsSet = true
	fm.Redraw()
}

// ResizeAllScreens reapplies the current terminal dimensions to every frame.
func (fm *frameManager) ResizeAllScreens() {
	if fm.scr == nil {
		return
	}
	for _, screen := range fm.Screens {
		for _, frame := range screen.Frames {
			frame.ResizeConsole(fm.scr.width, fm.scr.height)
		}
	}
	if fm.MenuBar != nil {
		top := fm.WorkspaceTopInset()
		fm.MenuBar.SetPosition(0, top, fm.scr.width-1, top)
	}
}

func (fm *frameManager) SyncCurrentScreen() {
	if len(fm.Screens) > 0 {
		fm.Screens[fm.ActiveIdx].Frames = fm.frames
		fm.Screens[fm.ActiveIdx].CapturedFrame = fm.capturedFrame
	}
}

func (fm *frameManager) screenIndex(target *AppScreen) int {
	for i, screen := range fm.Screens {
		if screen == target {
			return i
		}
	}
	return -1
}

func (fm *frameManager) rememberActiveScreen() {
	fm.activationTraversal = nil
	if fm.ActiveIdx < 0 || fm.ActiveIdx >= len(fm.Screens) {
		return
	}
	active := fm.Screens[fm.ActiveIdx]
	if n := len(fm.activationHistory); n == 0 || fm.activationHistory[n-1] != active {
		fm.activationHistory = append(fm.activationHistory, active)
	}
}

func (fm *frameManager) fallbackScreenIndex(defaultIdx int) int {
	for len(fm.activationHistory) > 0 {
		last := len(fm.activationHistory) - 1
		screen := fm.activationHistory[last]
		fm.activationHistory = fm.activationHistory[:last]
		if idx := fm.screenIndex(screen); idx >= 0 {
			return idx
		}
	}
	if defaultIdx >= len(fm.Screens) {
		defaultIdx = len(fm.Screens) - 1
	}
	if defaultIdx < 0 {
		defaultIdx = 0
	}
	return defaultIdx
}

func (fm *frameManager) GetActiveFrames(sIdx int) []Frame {
	if sIdx == fm.ActiveIdx {
		return fm.frames
	}
	if sIdx >= 0 && sIdx < len(fm.Screens) {
		return fm.Screens[sIdx].Frames
	}
	return nil
}

func (fm *frameManager) SwitchScreen(idx int) {
	fm.switchScreen(idx, true)
}

func (fm *frameManager) switchScreen(idx int, recordActivation bool) {
	if idx < 0 || idx >= len(fm.Screens) {
		return
	}
	if idx == fm.ActiveIdx && len(fm.frames) > 0 {
		return
	}

	// 1. Notify current screen it's losing focus
	if len(fm.frames) > 0 {
		fm.frames[len(fm.frames)-1].ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: false})
	}

	fm.SyncCurrentScreen()
	if recordActivation {
		fm.rememberActiveScreen()
	}

	// Workspace order is stable. Activation changes only the active index;
	// it never moves a workspace or changes its persistent Number.
	fm.ActiveIdx = idx
	fm.frames = fm.Screens[fm.ActiveIdx].Frames
	fm.capturedFrame = fm.Screens[fm.ActiveIdx].CapturedFrame
	DebugLog("FM: Switched to Screen %d (Workspace: %s)", fm.ActiveIdx, fm.Screens[fm.ActiveIdx].GetTitle())

	// 2. Notify new screen it's gaining focus
	if len(fm.frames) > 0 {
		fm.frames[len(fm.frames)-1].ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
	}

	fm.Redraw()
}

func (fm *frameManager) createScreen(f Frame, transparent bool) *AppScreen {
	number := 1
	for _, screen := range fm.Screens {
		if screen.Number >= number {
			number = screen.Number + 1
		}
	}
	newScreen := &AppScreen{Number: number, Frames: make([]Frame, 0, 10), Transparent: transparent}
	if !transparent {
		newScreen.Frames = append(newScreen.Frames, NewDesktop())
	}
	newScreen.Frames = append(newScreen.Frames, f)
	return newScreen
}

// A delayed open can complete after the user has switched to another tab.
func (fm *frameManager) workspaceOrigin(origin Frame) int {
	if origin != nil {
		for i, screen := range fm.Screens {
			for _, frame := range screen.Frames {
				if frame == origin {
					return i
				}
			}
		}
		return -1
	}
	return fm.ActiveIdx
}

func (fm *frameManager) insertScreen(screen *AppScreen, parent int, independent bool) int {
	idx := min(max(fm.ActiveIdx+1, 0), len(fm.Screens))
	if parent >= 0 && parent < len(fm.Screens) {
		source := fm.Screens[parent]
		idx = parent + 1
		if independent {
			// A new panel tab must not split an existing run of related tabs.
			for source.tabGroup != 0 && idx < len(fm.Screens) && fm.Screens[idx].tabGroup == source.tabGroup {
				idx++
			}
		} else {
			if source.tabGroup == 0 {
				fm.nextTabGroup++
				source.tabGroup = fm.nextTabGroup
			}
			screen.tabGroup = source.tabGroup
		}
	}
	fm.Screens = append(fm.Screens, nil)
	copy(fm.Screens[idx+1:], fm.Screens[idx:])
	fm.Screens[idx] = screen
	if idx <= fm.ActiveIdx {
		fm.ActiveIdx++
	}
	return idx
}

func (fm *frameManager) AddScreen(f Frame) {
	fm.AddScreenFrom(nil, f)
}

// AddIndependentScreen starts a new workspace without inheriting the active tab's group.
func (fm *frameManager) AddIndependentScreen(f Frame) {
	fm.addScreen(nil, f, true)
}

// AddScreenFrom attaches a workspace to its originating frame, or the active tab for nil.
func (fm *frameManager) AddScreenFrom(origin, f Frame) {
	fm.addScreen(origin, f, false)
}

func (fm *frameManager) addScreen(origin, f Frame, independent bool) {
	// If we are already shutting down or in an inconsistent state, bail out.
	if fm.Screens == nil {
		return
	}

	oldInset := fm.WorkspaceTopInset()
	fm.SyncCurrentScreen()
	newIdx := fm.insertScreen(fm.createScreen(f, false), fm.workspaceOrigin(origin), independent)
	// The outgoing workspace is already hidden when the tab-strip inset is
	// reapplied. Resource-owning frames can defer hidden terminal negotiation.
	fm.SwitchScreen(newIdx)
	if oldInset != fm.WorkspaceTopInset() {
		fm.ResizeAllScreens()
	}
	fm.Redraw()
}

func (fm *frameManager) AddScreenHeadless(f Frame) {
	fm.AddScreenHeadlessFrom(nil, f)
}

// AddScreenHeadlessFrom keeps a delayed progress dialog with its source workspace.
func (fm *frameManager) AddScreenHeadlessFrom(origin, f Frame) {
	if fm.Screens == nil {
		return
	}
	oldInset := fm.WorkspaceTopInset()
	fm.SyncCurrentScreen()
	fm.rememberActiveScreen()
	fm.ActiveIdx = fm.insertScreen(fm.createScreen(f, true), fm.workspaceOrigin(origin), false)
	fm.frames = fm.Screens[fm.ActiveIdx].Frames
	fm.capturedFrame = nil
	if oldInset != fm.WorkspaceTopInset() {
		fm.ResizeAllScreens()
	}
	f.ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
	fm.Redraw()
}

func (fm *frameManager) AddScreenBackground(f Frame) {
	oldInset := fm.WorkspaceTopInset()
	fm.SyncCurrentScreen()
	// Place it next to its source workspace and leave focus unchanged.
	newIdx := fm.insertScreen(fm.createScreen(f, false), -1, false)
	if oldInset != fm.WorkspaceTopInset() {
		fm.ResizeAllScreens()
	}
	DebugLog("FM: Added background screen at index %d. Current ActiveIdx: %d", newIdx, fm.ActiveIdx)
	fm.Redraw()
}

// RestoreScreenNumbers restores stable display numbers in workspace order.
// New workspaces derive their number from the current maximum when created.
func (fm *frameManager) RestoreScreenNumbers(numbers []int) {
	for i, number := range numbers {
		if i >= len(fm.Screens) || number < 1 {
			continue
		}
		fm.Screens[i].Number = number
	}
}

func (fm *frameManager) CloseActiveScreen() {
	fm.CloseScreen(fm.ActiveIdx)
}

// CloseScreen closes one workspace by index. Background workspaces can be
// closed without activating them first, which is used by middle-click tabs.
func (fm *frameManager) CloseScreen(idx int) {
	if idx < 0 || idx >= len(fm.Screens) {
		return
	}
	fm.SyncCurrentScreen()
	screenToClose := fm.Screens[idx]
	for _, frame := range screenToClose.Frames {
		if vetoer, ok := frame.(CloseVetoer); ok && !vetoer.ConfirmClose() {
			return
		}
	}
	if len(fm.Screens) <= 1 {
		fm.EmitCommand(CmQuit, nil)
		return
	}

	oldInset := fm.WorkspaceTopInset()
	closedIdx := idx
	activeScreen := fm.Screens[fm.ActiveIdx]
	closingActive := closedIdx == fm.ActiveIdx
	for i := len(screenToClose.Frames) - 1; i >= 0; i-- {
		screenToClose.Frames[i].Close()
	}

	fm.Screens = append(fm.Screens[:closedIdx], fm.Screens[closedIdx+1:]...)
	newIdx := fm.screenIndex(activeScreen)
	if closingActive || newIdx < 0 {
		newIdx = fm.fallbackScreenIndex(closedIdx)
	}
	fm.ActiveIdx = newIdx
	fm.frames = fm.Screens[newIdx].Frames
	fm.capturedFrame = fm.Screens[newIdx].CapturedFrame
	if oldInset != fm.WorkspaceTopInset() {
		fm.ResizeAllScreens()
	}
	if closingActive && len(fm.frames) > 0 {
		fm.frames[len(fm.frames)-1].ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
	}
	fm.Redraw()
}

// GetActiveMenuBar returns the menu bar of the topmost frame that provides one,
// or the global MenuBar if none do.
func (fm *frameManager) GetActiveMenuBar() *MenuBar {
	for i := len(fm.frames) - 1; i >= 0; i-- {
		if mb := fm.frames[i].GetMenuBar(); mb != nil {
			return mb
		}
	}
	return fm.MenuBar
}

// Screen returns the ScreenBuf the frames are painted into. A frame needs it
// outside of its Show method, for example to find out whether the backend can
// display images before it offers to open a picture.
func (fm *frameManager) Screen() *ScreenBuf {
	return fm.scr
}

// LifecycleGeneration changes whenever Init replaces the active screen and
// frame stack. Deferred callbacks can use it to avoid delivering work from a
// previous embedding/test lifecycle into the newly initialized UI.
func (fm *frameManager) LifecycleGeneration() uint64 {
	return fm.lifecycleGeneration.Load()
}

// Init initializes the FrameManager with a ScreenBuf.
func (fm *frameManager) Init(scr *ScreenBuf) {
	fm.lifecycleGeneration.Add(1)
	fm.shutdown.Store(false)
	fm.stopRequested.Store(false)
	fm.lifecycleMu.Lock()
	fm.shutdownDone = false
	fm.lifecycleMu.Unlock()
	fm.scr = scr
	fm.frames = make([]Frame, 0, 10)
	fm.Screens = []*AppScreen{{Number: 1, Frames: fm.frames}}
	fm.ActiveIdx = 0
	fm.activationHistory = nil
	fm.activationTraversal = nil
	fm.activationTraversalIndex = 0
	fm.mousePositionKnown = false
	fm.keyRepeat = keyRepeatState{}
	fm.WorkspaceTabMode = WorkspaceTabsMultiple
	fm.WorkspaceCtrlTabMode = WorkspaceCtrlTabDirect
	fm.WorkspaceAltNumberSwitch = false
	fm.WorkspaceNumbersByOrder = false
	fm.WorkspaceTabHidden = nil
	fm.workspaceColorsSet = false
	fm.workspaceTabHits = nil
	fm.workspaceNewTabX = -1
	fm.workspaceTabDrag = nil
	fm.workspaceTabDragHits = nil
	fm.currentToast = nil
	fm.semanticMenuTailKey = 0
	fm.semanticMenuTailModifiers = 0
	fm.semanticMenuDeclared = false
	fm.pasteRenderDeadline = time.Time{}
	fm.pendingPastes.Clear()
	fm.needsRender.Store(true)
	fm.far2lEnabled.Store(Far2lEnabled || fm.far2lNegotiated.Load())
	fm.far2lConfigured.Store(true)

	if fm.RedrawChan == nil {
		fm.RedrawChan = make(chan struct{}, 1)
	}

	if fm.animWake == nil {
		fm.animWake = make(chan struct{}, 1)
	}
	if fm.PriorityTaskChan == nil {
		// Native semantic input must not wait behind catalog metadata and other
		// background bookkeeping. A direct buffered lane also avoids the relay
		// goroutine scheduling delay of the unbounded ordinary task queue.
		PriorityTaskChanSize := 1024
		fm.PriorityTaskChan = make(chan func(), PriorityTaskChanSize)
	}
	if fm.blinkWake == nil {
		fm.blinkWake = make(chan struct{}, 1)
	}

	fm.startTaskPump()

	fm.injectedEvents = make([]*vtinput.InputEvent, 0)
	SetDefaultPalette()

	fm.scr.ThemePalette = &ThemePalette

	// Hide cursor globally at start
	fm.scr.SetCursorVisible(false)

	vreactive.GlobalUpdateQueue = fm
	vreactive.GlobalAnimationManager = fm
	// Ensure terminal is in a known state before sending escape sequences
	if _, ok := fm.scr.Renderer.(*AnsiRenderer); ok {
		initTerminalOS()
		// Reset terminal palette to default to clear state from possible previous crashes
		os.Stdout.WriteString("\x1b]104\x07")
	}

}

// startTaskPump creates one queue pump for this manager. The goroutine uses
// captured channels because Init and Shutdown replace the lifecycle fields.
func (fm *frameManager) startTaskPump() {
	fm.taskMu.Lock()
	defer fm.taskMu.Unlock()
	if fm.taskChanIn != nil {
		return
	}

	in := make(chan func())
	out := make(chan func())
	done := make(chan struct{})
	fm.taskChanIn = in
	fm.TaskChan = out
	fm.taskDone = done
	fm.taskWG.Add(1)
	go func() {
		defer fm.taskWG.Done()
		var queue []func()
		for {
			if len(queue) == 0 {
				select {
				case task := <-in:
					queue = append(queue, task)
				case <-done:
					return
				}
				continue
			}

			select {
			case task := <-in:
				queue = append(queue, task)
			case out <- queue[0]:
				queue[0] = nil
				queue = queue[1:]
			case <-done:
				return
			}
		}
	}()
}

func (fm *frameManager) stopTaskPump() {
	fm.taskMu.Lock()
	done := fm.taskDone
	if done != nil {
		close(done)
		fm.taskDone = nil
		fm.taskChanIn = nil
		fm.TaskChan = nil
	}
	fm.taskMu.Unlock()

	// The pump never takes taskMu. Waiting after the unlock also keeps a task
	// which was already posting from being trapped behind this teardown.
	if done != nil {
		fm.taskWG.Wait()
	}
}

// Push adds a new frame to the top of the stack and assigns a number if it's non-modal.
func (fm *frameManager) Push(f Frame) {
	// Bind the actual host identity before focus or semantic export. Plain
	// VMenus bind to themselves; custom frames embedding a VMenu retain their
	// wrapper identity for stack removal and nested parent relationships.
	bindMenuFrame(f)
	if !f.IsModal() && f.GetType() != TypeDesktop {
		// Find a free number from 1 to 9
		used := make(map[int]bool)
		for _, frame := range fm.frames {
			if frame.GetWindowNumber() > 0 {
				used[frame.GetWindowNumber()] = true
			}
		}
		for i := 1; i <= 9; i++ {
			if !used[i] {
				f.SetWindowNumber(i)
				break
			}
		}
	}

	if len(fm.frames) > 0 {
		fm.frames[len(fm.frames)-1].ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: false})
	}

	fm.frames = append(fm.frames, f)
	fm.SyncCurrentScreen() // Ensure the Screen object is aware of the new frame immediately
	f.ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
}

// PushMenu opens a popup whose creation is the complete presentation mutation
// of the current input/task transaction. That explicit contract lets semantic
// renderers publish only menu/global chrome without inspecting the underlying
// frame tree. Callers which also edit a document, command line, shell, or panel
// in the same transaction must use Push instead.
func (fm *frameManager) PushMenu(f Frame) {
	fm.Push(f)
	fm.declareSemanticMenuState()
}

// declareSemanticMenuState marks the current input/task transaction as a
// bounded popup/global-chrome mutation. Menu controls call it only after they
// have handled a built-in presentation operation; item callbacks and custom
// handlers deliberately do not inherit that proof.
func (fm *frameManager) declareSemanticMenuState() {
	if fm != nil {
		fm.semanticMenuDeclared = true
	}
}

// DeclareSemanticMenuState marks the current input or posted-task transaction
// as changing only popup/global-menu presentation. Native frontends use this
// for semantic pointer actions which do not pass through VMenu.ProcessMouse.
// The declaration remains conservative: FrameManager verifies that the
// non-menu frame stack stayed identical before publishing a compact update.
func (fm *frameManager) DeclareSemanticMenuState() {
	fm.declareSemanticMenuState()
}

// PushToFrameScreen adds a frame to the screen that contains the anchor frame.
func (fm *frameManager) PushToFrameScreen(anchor Frame, f Frame) {
	fm.SyncCurrentScreen()
	for i, s := range fm.Screens {
		for _, existing := range s.Frames {
			if existing == anchor {
				if i == fm.ActiveIdx {
					// Target is active screen, use standard Push to ensure proper focus and slice update
					fm.Push(f)
				} else {
					// Target is background screen
					s.Frames = append(s.Frames, f)
					// Modality is local to this screen. Focus is acquired when the
					// user activates its tab, not when a background task completes.
					f.ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: false})
					fm.Redraw()
				}
				return
			}
		}
	}
	// Fallback to active screen if anchor is lost
	fm.Push(f)
}

// Flash provides visual feedback for screen transitions (fork/close).
func (fm *frameManager) Flash() {
	if fm.scr == nil {
		return
	}
	prevOverlay := fm.scr.OverlayMode
	fm.scr.SetOverlayMode(false)

	// Pure black blink
	fm.scr.FillRect(0, 0, fm.scr.width-1, fm.scr.height-1, ' ', SetRGBBoth(0, 0, 0))
	fm.scr.Flush()

	time.Sleep(30 * time.Millisecond)

	fm.scr.SetOverlayMode(prevOverlay)
	fm.Redraw()
}

// Broadcast sends a command to ALL frames in ALL screens, bypassing focus and modality.
// Returns true if at least one element handled the broadcast.
func (fm *frameManager) Broadcast(cmd int, args any) bool {
	if fm.Screens == nil {
		return false
	}
	handled := false
	for _, s := range fm.Screens {
		for i := len(s.Frames) - 1; i >= 0; i-- {
			if s.Frames[i].HandleBroadcast(cmd, args) {
				handled = true
			}
		}
	}
	if handled {
		fm.Redraw()
	}
	return handled
}

// RequestFocus moves the given frame to the top of the stack (brings it to front).
// Returns false if a modal dialog blocks the focus change.
func (fm *frameManager) RequestFocus(f Frame) bool {
	// If there's a modal dialog on top, we cannot change focus
	for i := len(fm.frames) - 1; i >= 0; i-- {
		if fm.frames[i] == f {
			break
		}
		if fm.frames[i].IsModal() {
			return false
		}
	}

	idx := -1
	for i, frame := range fm.frames {
		if frame == f {
			idx = i
			break
		}
	}

	if idx == -1 || idx == len(fm.frames)-1 {
		return true // Already on top or not found
	}

	// Tell current top frame it lost focus
	fm.frames[len(fm.frames)-1].ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: false})

	// Move the frame to the end of the slice
	fm.frames = append(fm.frames[:idx], fm.frames[idx+1:]...)
	fm.frames = append(fm.frames, f)

	// Tell new top frame it got focus
	f.ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})

	fm.Redraw()
	return true
}

// Pop removes the top-most frame from the stack.
func (fm *frameManager) Pop() {
	if len(fm.frames) > 0 {
		top := fm.frames[len(fm.frames)-1]
		if fm.capturedFrame == top {
			fm.capturedFrame = nil
		}
		fm.frames = fm.frames[:len(fm.frames)-1]
		if len(fm.frames) > 0 {
			fm.frames[len(fm.frames)-1].ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
		}
	}
}

// RemoveFrame deletes a specific frame from the stack, regardless of its position.
func (fm *frameManager) RemoveFrame(f Frame) {
	isTop := len(fm.frames) > 0 && fm.frames[len(fm.frames)-1] == f
	for i, frame := range fm.frames {
		if frame == f {
			if fm.capturedFrame == f {
				fm.capturedFrame = nil
			}
			fm.frames = append(fm.frames[:i], fm.frames[i+1:]...)
			fm.SyncCurrentScreen() // Critical: update the slice header in Screens array
			if isTop && len(fm.frames) > 0 {
				fm.frames[len(fm.frames)-1].ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
			}
			return
		}
	}
}

// PopFramesAbove removes all frames above the given frame from the stack.
// Used when a drag starts on a window, to close popups (combobox dropdowns, menus) on top.
func (fm *frameManager) PopFramesAbove(f Frame) {
	for i := len(fm.frames) - 1; i >= 0; i-- {
		if fm.frames[i] == f {
			if i < len(fm.frames)-1 {
				fm.frames = fm.frames[:i+1]
				fm.SyncCurrentScreen()
				f.ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
			}
			return
		}
	}
}

// HardRefresh clears the terminal shadow buffer and forces a complete redraw.
func (fm *frameManager) HardRefresh() {
	if fm.scr != nil {
		fm.scr.HardReset()
	}
	fm.Redraw()
}

// blinkIdleStep is one idle round of the heartbeat for a blinkStepper
// renderer. The renderer blinks the caret on the frame it holds, so nothing
// asks for a new screen: the heartbeat wakes exactly when the phase flips,
// and not at all while the caret holds still, until a render or a focus
// change (blinkWake) or an animation (animWake) re-plans. idleTmr is stopped
// and drained on entry and on return. It reports false once done is closed.
func (fm *frameManager) blinkIdleStep(stepper blinkStepper, idleTmr *time.Timer, done <-chan struct{}) bool {
	wait := stepper.StepBlink(time.Now(), !fm.windowUnfocused.Load())
	var tick <-chan time.Time
	if wait > 0 {
		idleTmr.Reset(wait)
		tick = idleTmr.C
	}
	select {
	case <-tick:
		return true
	case <-fm.animWake:
	case <-fm.blinkWake:
	case <-done:
		return false
	}
	if wait > 0 && !idleTmr.Stop() {
		select {
		case <-idleTmr.C:
		default:
		}
	}
	return true
}

// wakeBlink makes the idle heartbeat re-plan the caret blink now: after a
// render, which may have moved, shown or hidden the caret, and on a change of
// window focus.
func (fm *frameManager) wakeBlink() {
	if fm.blinkWake == nil {
		return
	}
	select {
	case fm.blinkWake <- struct{}{}:
	default:
	}
}

// Redraw triggers an asynchronous redraw request.
func (fm *frameManager) Redraw() {
	fm.needsRender.Store(true)
	generation := fm.redrawGeneration.Add(1)
	queued := fm.notifyRedraw()
	if frameManagerBenchmarkEnabled() {
		source := frameManagerBenchmarkCaller(2)
		frameManagerBenchmarkEvent("redraw.requested",
			"generation", generation,
			"notificationQueued", queued,
			"queueDepth", len(fm.RedrawChan),
			"source", source)
	}
}

// notifyRedraw wakes the render loop without claiming a new redraw generation.
func (fm *frameManager) notifyRedraw() bool {
	select {
	case fm.RedrawChan <- struct{}{}:
		DebugLog("FM: Redraw requested")
		return true
	default:
		return false
	}
}

func frameManagerBenchmarkEnabled() bool {
	hooks := FrameManagerLifecycleBenchmarkHooks
	return hooks != nil && hooks.Event != nil
}

func frameManagerBenchmarkEvent(event string, fields ...any) {
	hooks := FrameManagerLifecycleBenchmarkHooks
	if hooks != nil && hooks.Event != nil {
		hooks.Event(event, fields...)
	}
}

func frameManagerBenchmarkCaller(skip int) string {
	pc, file, line, ok := runtime.Caller(skip)
	if !ok {
		return "unknown"
	}
	name := "unknown"
	if fn := runtime.FuncForPC(pc); fn != nil {
		name = fn.Name()
	}
	return fmt.Sprintf("%s:%d %s", filepath.Base(file), line, name)
}

// coalescePendingRedrawWithReadyTask gives already-queued authoritative UI
// work priority specifically over a stale redraw token. It deliberately checks
// RedrawChan first: without a pending redraw, the main select below retains its
// normal fairness between tasks, input, and resize signals.
func (fm *frameManager) coalescePendingRedrawWithReadyTask() bool {
	select {
	case <-fm.RedrawChan:
		var task func()
		select {
		case task = <-fm.PriorityTaskChan:
		default:
			select {
			case task = <-fm.TaskChan:
			default:
			}
		}
		if task != nil {
			// Keep the older request observable to runPostedTask. A direct
			// transition may own redraws created by this task, but must not claim
			// unrelated work merely because this priority check consumed its
			// capacity-one notification first.
			fm.notifyRedraw()
			result := fm.runPostedTask(task)
			if !result.taskRedrawOmitted {
				fm.Redraw()
			}
		}
		return true
	default:
		return false
	}
}

// PostTask schedules a function to be executed safely on the main UI thread.
func (fm *frameManager) wrapPostedTask(task func(), callerSkip int) func() {
	if task == nil {
		return nil
	}
	if frameManagerBenchmarkEnabled() {
		taskID := fm.benchmarkTaskSeq.Add(1)
		source := frameManagerBenchmarkCaller(callerSkip)
		frameManagerBenchmarkEvent("task.queued",
			"taskId", taskID,
			"generation", fm.redrawGeneration.Load(),
			"redrawQueueDepth", len(fm.RedrawChan),
			"source", source)
		original := task
		task = func() {
			if execution := fm.currentPostedTask; execution != nil {
				execution.benchmarkTaskID = taskID
				execution.benchmarkSource = source
			}
			frameManagerBenchmarkEvent("task.started",
				"taskId", taskID,
				"generation", fm.redrawGeneration.Load(),
				"redrawQueueDepth", len(fm.RedrawChan),
				"source", source)
			original()
		}
	}
	return task
}

func (fm *frameManager) postTask(task func(), callerSkip int) {
	task = fm.wrapPostedTask(task, callerSkip)
	fm.enqueueTask(task)
}

func (fm *frameManager) PostTask(task func()) {
	fm.postTask(task, 4)
}

func (fm *frameManager) enqueueTask(task func()) bool {
	if task == nil {
		return false
	}
	fm.taskMu.Lock()
	in, done := fm.taskChanIn, fm.taskDone
	fm.taskMu.Unlock()
	if in == nil || done == nil {
		return false
	}
	select {
	case in <- task:
		return true
	case <-done:
		return false
	}
}

func (fm *frameManager) hasTaskPump() bool {
	fm.taskMu.Lock()
	defer fm.taskMu.Unlock()
	return fm.taskChanIn != nil && fm.taskDone != nil
}

// callOnUI runs fn on the event-loop goroutine and waits for its result. Before
// Run starts, uiOwnershipMu makes direct setup calls and Run mutually exclusive.
func (fm *frameManager) callOnUI(fn func() error) error {
	fm.uiOwnershipMu.Lock()
	if !fm.running.Load() {
		defer fm.uiOwnershipMu.Unlock()
		if fm.shutdown.Load() {
			return fmt.Errorf("frame manager is shut down")
		}
		return fn()
	}
	fm.uiOwnershipMu.Unlock()

	result := make(chan error, 1)
	fm.lifecycleMu.Lock()
	runDone := fm.runDone
	if !fm.running.Load() || runDone == nil {
		fm.lifecycleMu.Unlock()
		return fmt.Errorf("frame manager stopped before scheduling task")
	}
	fm.lifecycleMu.Unlock()
	if !fm.enqueueTask(func() { result <- fn() }) {
		return fmt.Errorf("frame manager task pump is stopped")
	}
	select {
	case err := <-result:
		return err
	case <-runDone:
		return fmt.Errorf("frame manager stopped before running task")
	}
}

// postPriorityTask schedules authoritative native input ahead of background
// UI bookkeeping while preserving FIFO order among input actions themselves.
func (fm *frameManager) postPriorityTask(task func(), callerSkip int) {
	task = fm.wrapPostedTask(task, callerSkip)
	if task == nil {
		return
	}
	if fm.PriorityTaskChan != nil {
		select {
		case fm.PriorityTaskChan <- task:
			return
		default:
		}
	}
	fm.enqueueTask(task)
}

func (fm *frameManager) PostPriorityTask(task func()) {
	fm.postPriorityTask(task, 4)
}

// PostPriorityTaskWithRedrawDecision is the input-priority counterpart of
// PostTaskWithRedrawDecision. It is used by a freshly enumerated viewport
// preview, whose stale generation must neither mutate nor redraw the panel.
func (fm *frameManager) PostPriorityTaskWithRedrawDecision(task func() bool) {
	if task == nil {
		return
	}
	fm.postPriorityTask(func() {
		needsRedraw := task()
		if execution := fm.currentPostedTask; execution != nil {
			execution.redrawDecisionSet = true
			execution.needsRedraw = needsRedraw
		}
	}, 4)
}

// PostTaskWithRedrawDecision schedules a UI task whose return value states
// whether the task changed visible or semantic state. Returning false is an
// explicit proof that the task is unchanged; FrameManager may then omit only
// the redraw owned by that task. A pending or concurrent Redraw, frame cleanup,
// or a renderer which cannot validate unchanged mutation boundaries still
// takes the ordinary conservative render path. Plain PostTask behavior is
// unaffected.
func (fm *frameManager) PostTaskWithRedrawDecision(task func() bool) {
	if task == nil {
		return
	}
	fm.postTask(func() {
		needsRedraw := task()
		if execution := fm.currentPostedTask; execution != nil {
			execution.redrawDecisionSet = true
			execution.needsRedraw = needsRedraw
		}
	}, 4)
}

// DeclareCurrentInputUnchanged records an application-level proof that the
// active input handler only scheduled asynchronous work and has not changed
// the current presentation. Native semantic actions are delivered as posted
// UI tasks, so they share the same unchanged boundary instead of forcing an
// intermediate placeholder scene before their asynchronous result arrives.
func (fm *frameManager) DeclareCurrentInputUnchanged() bool {
	if fm == nil {
		return false
	}
	if fm.inputUpdateActive {
		fm.inputUnchanged = true
		return true
	}
	if execution := fm.currentPostedTask; execution != nil {
		execution.redrawDecisionSet = true
		execution.needsRedraw = false
		return true
	}
	return false
}

// CurrentTaskDeclaredUnchanged reports whether the active posted UI task has
// supplied an unchanged proof. Callers which ordinarily append a generic
// redraw after dispatch use this to avoid invalidating that proof.
func (fm *frameManager) CurrentTaskDeclaredUnchanged() bool {
	if fm == nil || fm.currentPostedTask == nil {
		return false
	}
	execution := fm.currentPostedTask
	return execution.redrawDecisionSet && !execution.needsRedraw
}

// EmitCommand broadcasts a command starting from the top-most frame
// and going down the stack until a frame handles it. (Turbo Vision style)
func (fm *frameManager) EmitCommand(cmd int, args any) bool {
	if fm.DisabledCommands.IsDisabled(cmd) {
		DebugLog("COMMAND: %d is DISABLED, ignoring", cmd)
		return false
	}
	DebugLog("COMMAND: Emitting %d", cmd)
	// First, if MenuBar is active, give it a chance
	activeMenu := fm.GetActiveMenuBar()
	if activeMenu != nil && activeMenu.Active {
		if activeMenu.HandleCommand(cmd, args) {
			DebugLog("COMMAND: Handled by MenuBar")
			return true
		}
	}

	// Route down the frame stack
	for i := len(fm.frames) - 1; i >= 0; i-- {
		DebugLog("COMMAND: Checking frame %d (type %d)", i, fm.frames[i].GetType())
		if fm.frames[i].HandleCommand(cmd, args) {
			DebugLog("COMMAND: Handled by frame %d", i)
			fm.Redraw()
			return true
		}
	}
	DebugLog("COMMAND: No one handled %d", cmd)
	srcID := ""
	if s, ok := args.(string); ok {
		srcID = s
	}
	forwarded := fm.hasEventSink()
	fm.emitEventSink(UIEvent{
		Kind:  "command",
		Cmd:   cmd,
		SrcID: srcID,
	})
	// When running under a bindings host (vtui-host), an unhandled command is
	// still "handled" in the sense that it was forwarded to the client over
	// the protocol. Reporting it as unhandled here made the fallback Enter
	// key path in BaseWindow.ProcessKey (case vtinput.VK_RETURN ->
	// TriggerDefaultAction) fire a *second* synthetic Enter at the very same
	// button, because Button.ProcessKey -> FireAction -> EmitCommand had
	// already forwarded the "Ok" click once. That produced two "command"
	// events per real keypress/click, which is why Python/Node bindings
	// callbacks such as u.message(...) fired twice (see
	// bindings/KNOWN_BUGS.md: double Enter/Esc on the Result dialog, "два
	// окна вместо одного"). Plain in-process Go apps never registered an
	// event sink, so this only changes behavior for the hosted/bindings
	// case where it actually fixes the double dispatch.
	if forwarded {
		return true
	}
	return false
}

// hasEventSink reports whether a host event sink (e.g. the bindings
// protocol session) is currently registered.
func (fm *frameManager) hasEventSink() bool {
	fm.eventSinkMu.RLock()
	defer fm.eventSinkMu.RUnlock()
	return fm.eventSink != nil
}

// InjectEvents adds simulated input events to the front of the queue.
func (fm *frameManager) InjectEvents(events []*vtinput.InputEvent) {
	fm.injectedMu.Lock()
	fm.injectedEvents = append(fm.injectedEvents, events...)
	fm.injectedMu.Unlock()
}

// PostEvent queues a synthetic event into the input queue. Thread-safe.
func (fm *frameManager) PostEvent(ev vtinput.InputEvent) {
	evCopy := ev
	fm.InjectEvents([]*vtinput.InputEvent{&evCopy})
}

// Step processes at most one event or task from the queue.
// timeout < 0 blocks until an event/task is processed or shutdown.
// timeout == 0 processes an available event/task or returns immediately.
// timeout > 0 waits up to the given duration.
// Returns false when the application should terminate (no frames left or shutdown).
func (fm *frameManager) Step(timeout time.Duration) bool {
	return fm.stepWithSize(timeout, GetTerminalSize)
}

func (fm *frameManager) stepWithSize(timeout time.Duration, getSize func() (int, int, error)) bool {
	if fm.IsShutdown() {
		return false
	}
	if !fm.hostMode && len(fm.frames) == 0 {
		return false
	}

	// Bracketed paste is one visible edit even though terminal readers deliver
	// its characters separately. Keep dispatch/filter order unchanged, but do
	// not export every intermediate buffer. Bound the delay so an interrupted
	// stream without its closing marker cannot leave the UI frozen.
	var pasteRemaining time.Duration
	if !fm.pasteRenderDeadline.IsZero() {
		pasteRemaining = time.Until(fm.pasteRenderDeadline)
		if pasteRemaining <= 0 {
			fm.pasteRenderDeadline = time.Time{}
		}
	}
	if fm.pasteRenderDeadline.IsZero() && fm.needsRender.Swap(false) {
		if fm.shouldDeferRender(time.Now()) {
			fm.needsRender.Store(true)
		} else {
			fm.renderPhase()
			fm.lastRender = time.Now()
			// The renderer now holds this frame's caret; the blink is
			// planned from it (blinkStepper).
			fm.wakeBlink()
		}
	}
	if pasteRemaining > 0 && (timeout < 0 || timeout > pasteRemaining) {
		timeout = pasteRemaining
	}

	var e *vtinput.InputEvent
	injected := false

	fm.injectedMu.Lock()
	if len(fm.injectedEvents) > 0 {
		e = fm.injectedEvents[0]
		fm.injectedEvents = fm.injectedEvents[1:]
		injected = true
	}
	fm.injectedMu.Unlock()

	if injected {
		if fm.consumeEvent(e, true, getSize) {
			fm.needsRender.Store(true)
		}
		fm.cleanupDoneFrames()
		return !fm.IsShutdown() && len(fm.frames) > 0
	}

	if timeout == 0 {
		select {
		case task := <-fm.PriorityTaskChan:
			fm.runQueuedTask(task)
			fm.cleanupDoneFrames()
			return !fm.IsShutdown() && len(fm.frames) > 0
		default:
		}
		select {
		case <-fm.RedrawChan:
			fm.needsRender.Store(true)
		case task := <-fm.PriorityTaskChan:
			fm.runQueuedTask(task)
		case task := <-fm.TaskChan:
			fm.runQueuedTask(task)
		case ev, ok := <-fm.EventChan:
			if !ok {
				return false
			}
			if fm.consumeEvent(ev, false, getSize) {
				fm.needsRender.Store(true)
			}
		default:
		}
		fm.cleanupDoneFrames()
		return !fm.IsShutdown() && len(fm.frames) > 0
	}

	if timeout < 0 {
		select {
		case task := <-fm.PriorityTaskChan:
			fm.runQueuedTask(task)
			fm.cleanupDoneFrames()
			return !fm.IsShutdown() && len(fm.frames) > 0
		default:
		}
		select {
		case <-fm.RedrawChan:
			fm.needsRender.Store(true)
		case task := <-fm.PriorityTaskChan:
			fm.runQueuedTask(task)
		case task := <-fm.TaskChan:
			fm.runQueuedTask(task)
		case ev, ok := <-fm.EventChan:
			if !ok {
				return false
			}
			if fm.consumeEvent(ev, false, getSize) {
				fm.needsRender.Store(true)
			}
		}
		fm.cleanupDoneFrames()
		return !fm.IsShutdown() && len(fm.frames) > 0
	}

	timer := time.NewTimer(timeout)
	defer timer.Stop()

	select {
	case <-timer.C:
	case <-fm.RedrawChan:
		fm.needsRender.Store(true)
	case task := <-fm.PriorityTaskChan:
		fm.runQueuedTask(task)
	case task := <-fm.TaskChan:
		fm.runQueuedTask(task)
	case ev, ok := <-fm.EventChan:
		if !ok {
			return false
		}
		if fm.consumeEvent(ev, false, getSize) {
			fm.needsRender.Store(true)
		}
	}
	fm.cleanupDoneFrames()
	return !fm.IsShutdown() && len(fm.frames) > 0
}

// consumeEvent feeds one event from the input queue into the frame manager
// and reports whether it may have changed something on screen. Resizes and
// delivered events do; a nil event or a repeated stationary mouse move does
// not, and must not cost a frame.
func (fm *frameManager) consumeEvent(ev *vtinput.InputEvent, injected bool, getSize func() (int, int, error)) bool {
	if ev == nil {
		return false
	}
	if value, ok := fm.pendingPastes.LoadAndDelete(ev); ok {
		text := value.(string)
		return fm.dispatchEventWithPaste(ev, injected, &text)
	}
	if ev.Type == vtinput.PasteEventType {
		if ev.PasteStart {
			fm.pasteRenderDeadline = time.Now().Add(100 * time.Millisecond)
		} else {
			fm.pasteRenderDeadline = time.Time{}
		}
	} else if ev.Type != vtinput.KeyEventType {
		// Resizes, focus changes, and pointer input are separate interactions.
		fm.pasteRenderDeadline = time.Time{}
	}
	if ev.Type == vtinput.ResizeEventType {
		fm.handleResizeWith(getSize)
		return true
	}
	return fm.dispatchEvent(ev, injected)
}

func (fm *frameManager) handleResize() {
	fm.handleResizeWith(GetTerminalSize)
}

func (fm *frameManager) handleResizeWith(getSize func() (int, int, error)) {
	width, height, err := getSize()
	DebugLog("FM_RESIZE: handleResize triggered. GetTerminalSize returned: %dx%d (err: %v). Current scr: %dx%d", width, height, err, fm.scr.width, fm.scr.height)
	if err != nil {
		return
	}
	fm.Resize(width, height)
}

// Shutdown clears all frames, stops the event loop, and cleanly restores the terminal state. Safe and idempotent.
func (fm *frameManager) Shutdown() {
	fm.shutdown.Store(true)
	fm.pendingPastes.Clear()
	fm.stopRequested.Store(true)
	select {
	case fm.RedrawChan <- struct{}{}:
	default:
	}
	if fm.running.Load() {
		return
	}

	fm.uiOwnershipMu.Lock()
	if !fm.running.Load() {
		fm.finishShutdown()
	}
	fm.uiOwnershipMu.Unlock()
}

// shutdownAndWait is for owners outside the UI goroutine, such as a protocol
// session. Shutdown itself cannot always wait because UI callbacks call it too.
func (fm *frameManager) shutdownAndWait() {
	fm.Shutdown()
	fm.lifecycleMu.Lock()
	done := fm.runDone
	fm.lifecycleMu.Unlock()
	if done != nil {
		<-done
	}
}

func (fm *frameManager) finishShutdown() {
	fm.lifecycleMu.Lock()
	if fm.shutdownDone {
		fm.lifecycleMu.Unlock()
		return
	}
	fm.shutdownDone = true
	fm.Screens = nil
	fm.frames = nil
	fm.capturedFrame = nil
	fm.lifecycleMu.Unlock()

	if fm.scr != nil {
		fm.scr.SetCursorVisible(true)
		// If a Suspend already restored the terminal (quit path), this flush
		// would paint a full frame -- including the theme palette OSC 4 dump
		// -- onto the user's shell screen, and the Suspend() below is a
		// no-op that never resets it back.
		if _, ansi := fm.scr.Renderer.(*AnsiRenderer); !ansi || IsPrepared() {
			fm.scr.Flush()
		}
	}
	Suspend()
	CleanupStderrLog()
	fm.stopTaskPump()
}

// IsShutdown returns true if the FrameManager has been shut down explicitly.
func (fm *frameManager) IsShutdown() bool {
	return fm.shutdown.Load()
}

func (fm *frameManager) RegisterFar2lWaiter(id uint8) chan *vtinput.Far2lStack {
	ch := make(chan *vtinput.Far2lStack, 1)
	fm.far2lMu.Lock()
	if fm.pendingFar2l == nil {
		fm.pendingFar2l = make(map[uint8]chan *vtinput.Far2lStack)
	}
	fm.pendingFar2l[id] = ch
	fm.far2lMu.Unlock()
	return ch
}

func (fm *frameManager) UnregisterFar2lWaiter(id uint8) {
	fm.far2lMu.Lock()
	if fm.pendingFar2l != nil {
		delete(fm.pendingFar2l, id)
	}
	fm.far2lMu.Unlock()
}

// WaitFar2lResponse blocks until a response with the given ID is received,
// while pumping the event and task queues to prevent deadlocks on the UI thread.
func (fm *frameManager) WaitFar2lResponse(id uint8, timeout time.Duration) *vtinput.Far2lStack {
	ch := fm.RegisterFar2lWaiter(id)
	defer fm.UnregisterFar2lWaiter(id)

	deadline := time.Now().Add(timeout)
	for {
		select {
		case res := <-ch:
			return res
		case task := <-fm.PriorityTaskChan:
			if result := fm.runPostedTask(task); !result.taskRedrawOmitted {
				fm.Redraw()
			}
		case task := <-fm.TaskChan:
			if result := fm.runPostedTask(task); !result.taskRedrawOmitted {
				fm.Redraw()
			}
		case e, ok := <-fm.EventChan:
			if !ok {
				return nil
			}
			if e == nil {
				continue
			}
			fm.dispatchEvent(e, false)
		case <-time.After(10 * time.Millisecond):
			if time.Now().After(deadline) {
				DebugLog("FM: WaitFar2lResponse TIMEOUT for ID=%d", id)
				return nil
			}
		}
	}
}

// CycleWindows updates the selection in the switcher overlay
func (fm *frameManager) CycleWindows(forward bool) bool {
	if len(fm.Screens) < 2 {
		return false
	}

	if fm.switcherMenu == nil {
		if fm.GetTopFrameType() == TypeMenu && strings.TrimSpace(fm.GetTopFrame().GetTitle()) == "Screens" {
			fm.switcherMenu = fm.GetTopFrame().(*VMenu)
		} else {
			fm.showScreensMenu()
			fm.switcherMenu = fm.frames[len(fm.frames)-1].(*VMenu)
			fm.switcherMenu.SetSelectPos(fm.ActiveIdx)
		}
	}

	menu := fm.switcherMenu
	if next, ok := fm.AdjacentWorkspaceTab(menu.SelectPos, forward); ok {
		menu.SetSelectPos(next)
	}
	fm.Redraw()
	return true
}

func (fm *frameManager) getScreenInfo(idx int, maxTitleLen int) (prefix, title, suffix string, needsAttn bool) {
	s := fm.Screens[idx]
	rawTitle := s.GetTitle()
	needsAttn = s.NeedsAttention()
	isCurrent := (idx == fm.ActiveIdx)

	prefix = "  "
	if isCurrent && needsAttn {
		prefix = "? "
	} else if isCurrent {
		prefix = "* "
	} else if needsAttn {
		prefix = "! "
	}

	suffix = ""
	if p := s.GetProgress(); p >= 0 {
		barLen := 10
		filled := (p * barLen) / 100
		bar := "["
		for b := 0; b < barLen; b++ {
			if b < filled {
				bar += "#"
			} else {
				bar += "."
			}
		}
		suffix = " " + bar + "]"
	}

	title = TruncateMiddle(rawTitle, maxTitleLen)
	return
}

func (fm *frameManager) workspaceCounterText() string {
	if len(fm.Screens) < 2 {
		return ""
	}
	return fmt.Sprintf("[%d/%d]", fm.ActiveIdx+1, len(fm.Screens))
}

func withForeground(backgroundAttr, foregroundAttr uint64) uint64 {
	if foregroundAttr&IsFgRGB != 0 {
		return SetRGBFore(backgroundAttr, GetRGBFore(foregroundAttr))
	}
	return SetIndexFore(backgroundAttr, GetIndexFore(foregroundAttr))
}

func workspaceTitleSeparatorAttr(attr uint64) uint64 {
	if attr&IsFgRGB == 0 {
		return DimColor(attr)
	}

	foreground := GetRGBFore(attr)
	background := uint32(0)
	if attr&IsBgRGB != 0 {
		background = GetRGBBack(attr)
	}
	blend := func(foreground, background uint32) uint32 {
		return (foreground + background) / 2
	}
	return SetRGBFore(attr,
		blend((foreground>>16)&0xFF, (background>>16)&0xFF)<<16|
			blend((foreground>>8)&0xFF, (background>>8)&0xFF)<<8|
			blend(foreground&0xFF, background&0xFF),
	)
}

func (fm *frameManager) workspaceBarAttr() uint64 {
	if fm.workspaceColorsSet {
		return fm.WorkspaceTabBarAttr
	}
	return Palette[ColMenuBarItem]
}

func (fm *frameManager) workspaceActiveAttr() uint64 {
	if fm.workspaceColorsSet {
		return fm.WorkspaceActiveAttr
	}
	return Palette[ColMenuBarSelected]
}

func (fm *frameManager) workspaceNumberAttr(backgroundAttr uint64) uint64 {
	accentAttr := Palette[ColMenuBarHighlight]
	if fm.workspaceColorsSet {
		accentAttr = fm.WorkspaceAccentAttr
	}
	return withForeground(backgroundAttr, accentAttr)
}

func (fm *frameManager) workspaceAttentionAttr(backgroundAttr uint64) uint64 {
	attentionAttr := Palette[ColMenuBarSelectedHighlight]
	if fm.workspaceColorsSet {
		attentionAttr = fm.WorkspaceAttentionAttr
	}
	return withForeground(backgroundAttr, attentionAttr)
}

func (fm *frameManager) hasBackgroundAttention() bool {
	for i, screen := range fm.Screens {
		if i != fm.ActiveIdx && screen.NeedsAttention() {
			return true
		}
	}
	return false
}

func (fm *frameManager) drawWorkspaceCounter() {
	indicator := fm.workspaceCounterText()
	if indicator == "" || fm.scr == nil {
		return
	}

	baseAttr := Palette[ColMenuBarItem]
	if fm.workspaceTabsVisible() {
		baseAttr = fm.workspaceBarAttr()
	}
	currentAttr := fm.workspaceNumberAttr(baseAttr)
	if fm.hasBackgroundAttention() {
		currentAttr = fm.workspaceAttentionAttr(baseAttr)
	}

	current := strconv.Itoa(fm.ActiveIdx + 1)
	total := strconv.Itoa(len(fm.Screens))
	x := fm.scr.width - runewidth.StringWidth(indicator)
	fm.scr.Write(x, 0, StringToCharInfo("[", baseAttr))
	x++
	fm.scr.Write(x, 0, StringToCharInfo(current, currentAttr))
	x += runewidth.StringWidth(current)
	fm.scr.Write(x, 0, StringToCharInfo("/"+total+"]", baseAttr))
}

// syncTransientWorkspaceTabs relayouts and repaints only when the transient
// WorkspaceTabsOnCtrl strip actually appeared or disappeared. The strip takes
// and releases the top row as Ctrl is held after the first Ctrl+Tab, so frames
// must relayout then; a plain redraw would leave the image where it was and let
// it paint over the tabs. Ctrl alone never reveals the strip, and resizing every
// frame of every workspace for an unchanged picture is expensive for embedders
// that carry a terminal: each pass reaches the PTY behind the frame, so a stray
// Ctrl tap made a shell repaint its prompt.
func (fm *frameManager) syncTransientWorkspaceTabs(wasVisible bool) {
	if wasVisible == fm.workspaceTabsVisible() {
		return
	}
	fm.ResizeAllScreens()
	fm.Redraw()
}

func (fm *frameManager) workspaceTabsVisible() bool {
	if fm.workspaceTabsHidden {
		return false
	}
	switch fm.WorkspaceTabMode {
	case WorkspaceTabsAlways:
		return true
	case WorkspaceTabsMultiple:
		return len(fm.Screens) > 1
	case WorkspaceTabsOnCtrl, WorkspaceTabsWhileCtrl:
		return fm.transientWorkspaceStripShown()
	default:
		return false
	}
}

// transientWorkspaceTabMode reports a mode whose strip comes and goes with Ctrl.
func (fm *frameManager) transientWorkspaceTabMode() bool {
	return fm.WorkspaceTabMode == WorkspaceTabsOnCtrl || fm.WorkspaceTabMode == WorkspaceTabsWhileCtrl
}

// transientWorkspaceStripShown reports the Ctrl strip up: Ctrl is held and,
// in WorkspaceTabsOnCtrl, Ctrl+Tab has been pressed since.
func (fm *frameManager) transientWorkspaceStripShown() bool {
	switch fm.WorkspaceTabMode {
	case WorkspaceTabsOnCtrl:
		return fm.ctrlPressed && fm.workspaceTabPreview
	case WorkspaceTabsWhileCtrl:
		return fm.ctrlPressed
	}
	return false
}

func (fm *frameManager) drawWorkspaceTabs() {
	fm.workspaceTabHits = fm.workspaceTabHits[:0]
	fm.workspaceNewTabX = -1
	if fm.scr == nil || !fm.workspaceTabsVisible() || len(fm.Screens) == 0 {
		return
	}

	baseAttr := fm.workspaceBarAttr()
	fm.scr.FillRect(0, 0, fm.scr.width-1, 0, ' ', baseAttr)
	counterWidth := runewidth.StringWidth(fm.workspaceCounterText())
	available := fm.scr.width - counterWidth
	if available <= 0 {
		return
	}

	tabsLimit := available
	if tabsLimit >= 2 {
		tabsLimit -= 2 // Reserve │+ after the compact tab sequence.
	}

	x := 0
	numbers := fm.WorkspaceTabNumbers()
	for i, screen := range fm.Screens {
		if numbers[i] == 0 {
			continue
		}
		remaining := tabsLimit - x
		if remaining < 1 {
			break
		}
		tabsRemaining := len(fm.Screens) - i
		separatorsWidth := tabsRemaining - 1
		contentAvailable := remaining - separatorsWidth
		maxTabWidth := 0
		if contentAvailable > 0 {
			maxTabWidth = contentAvailable / tabsRemaining
		}
		if maxTabWidth < 1 {
			maxTabWidth = remaining
		}

		number := strconv.Itoa(numbers[i])
		numberWidth := runewidth.StringWidth(number)
		marker := screen.GetTabMarker()
		markerWidth := runewidth.StringWidth(marker)
		titleWidth := maxTabWidth - numberWidth - 3
		if markerWidth > 0 {
			titleWidth -= markerWidth
		}
		if titleWidth < 0 {
			titleWidth = 0
		}
		title := TruncateMiddle(screen.getTabContentTitle(), titleWidth)

		attr := baseAttr
		if i == fm.ActiveIdx {
			attr = fm.workspaceActiveAttr()
		} else if screen.NeedsAttention() {
			attr = fm.workspaceAttentionAttr(baseAttr)
		}
		numberAttr := fm.workspaceNumberAttr(attr)
		if i != fm.ActiveIdx && screen.NeedsAttention() {
			numberAttr = fm.workspaceAttentionAttr(attr)
		}
		tabStart := x
		fm.scr.Write(x, 0, StringToCharInfo(" ", attr))
		x++
		fm.scr.Write(x, 0, StringToCharInfo(number, numberAttr))
		x += numberWidth
		if marker != "" && x < tabsLimit {
			fm.scr.Write(x, 0, StringToCharInfo(marker, workspaceTitleSeparatorAttr(attr)))
			x += markerWidth
		}
		if title != "" && x < tabsLimit {
			parts := strings.Split(" "+title, "─")
			for partIndex, part := range parts {
				if part != "" {
					fm.scr.Write(x, 0, StringToCharInfo(part, attr))
					x += runewidth.StringWidth(part)
				}
				if partIndex < len(parts)-1 && x < tabsLimit {
					fm.scr.Write(x, 0, StringToCharInfo("─", workspaceTitleSeparatorAttr(attr)))
					x++
				}
			}
		}
		if x < tabsLimit {
			fm.scr.Write(x, 0, StringToCharInfo(" ", attr))
			x++
		}
		fm.workspaceTabHits = append(fm.workspaceTabHits, workspaceTabHit{x1: tabStart, x2: x - 1, index: i})
		if i < len(fm.Screens)-1 && x < tabsLimit {
			fm.scr.Write(x, 0, StringToCharInfo("│", baseAttr))
			x++
		}
	}
	if x+2 <= available {
		fm.scr.Write(x, 0, StringToCharInfo("│", baseAttr))
		fm.scr.Write(x+1, 0, StringToCharInfo("+", fm.workspaceNumberAttr(baseAttr)))
		fm.workspaceNewTabX = x + 1
	}
}

func workspaceTabAt(hits []workspaceTabHit, x int) int {
	for _, hit := range hits {
		if x <= hit.x2 {
			return hit.index
		}
	}
	if len(hits) > 0 {
		return hits[len(hits)-1].index
	}
	return -1
}

// reorderWorkspaceTabs uses stable IDs because Qt may hide the queue tab and
// the workspace list can change between pointer press and release.
func (fm *frameManager) reorderWorkspaceTabs(target, anchor string, after, detach bool) bool {
	var source, neighbor *AppScreen
	for _, screen := range fm.Screens {
		id := fmt.Sprintf("workspace-tab-%d", screen.Number)
		if id == target {
			source = screen
		}
		if id == anchor {
			neighbor = screen
		}
	}
	if source == nil || neighbor == nil || source == neighbor || fm.ActiveIdx < 0 || fm.ActiveIdx >= len(fm.Screens) {
		return false
	}
	if !detach && source.tabGroup != 0 && source.tabGroup == neighbor.tabGroup {
		return false
	}

	// Remove the moving block first. Drop at a boundary of the destination
	// group, including when a single tab leaves its own group.
	var moving, remaining []*AppScreen
	slot := -1
	for _, screen := range fm.Screens {
		if screen == source || (!detach && source.tabGroup != 0 && screen.tabGroup == source.tabGroup) {
			moving = append(moving, screen)
			continue
		}
		if screen == neighbor || (neighbor.tabGroup != 0 && screen.tabGroup == neighbor.tabGroup) {
			if after {
				slot = len(remaining) + 1
			} else if slot < 0 {
				slot = len(remaining)
			}
		}
		remaining = append(remaining, screen)
	}
	if detach {
		source.tabGroup = 0
	}
	fm.SyncCurrentScreen()
	active := fm.Screens[fm.ActiveIdx]
	copy(fm.Screens, remaining[:slot])
	copy(fm.Screens[slot:], moving)
	copy(fm.Screens[slot+len(moving):], remaining[slot:])
	fm.ActiveIdx = fm.screenIndex(active)
	fm.Redraw()
	return true
}

func (fm *frameManager) moveWorkspaceTab(screen *AppScreen, target int) bool {
	from := fm.screenIndex(screen)
	if from < 0 || target < 0 || target >= len(fm.Screens) || from == target {
		return false
	}
	activeScreen := fm.Screens[fm.ActiveIdx]
	if from < target {
		copy(fm.Screens[from:target], fm.Screens[from+1:target+1])
	} else {
		copy(fm.Screens[target+1:from+1], fm.Screens[target:from])
	}
	fm.Screens[target] = screen
	fm.ActiveIdx = fm.screenIndex(activeScreen)
	fm.frames = fm.Screens[fm.ActiveIdx].Frames
	fm.capturedFrame = fm.Screens[fm.ActiveIdx].CapturedFrame
	// Refresh hit targets immediately so several move events arriving before
	// the next render continue to reorder against the new visual order.
	fm.drawWorkspaceTabs()
	fm.drawWorkspaceCounter()
	fm.Redraw()
	return true
}

func (fm *frameManager) processWorkspaceTabDrag(ev *vtinput.InputEvent, mx int) bool {
	if fm.workspaceTabDrag == nil {
		return false
	}
	if ev.ButtonState == 0 {
		fm.workspaceTabDrag = nil
		fm.workspaceTabDragHits = nil
		return true
	}
	if ev.ButtonState&vtinput.FromLeft1stButtonPressed == 0 {
		fm.workspaceTabDrag = nil
		fm.workspaceTabDragHits = nil
		return true
	}
	if ev.MouseEventFlags&vtinput.MouseMoved != 0 {
		// Use the slot geometry captured on mouse-down. Re-rendering after a
		// reorder can move the boundary dramatically when a short tab trades
		// places with a long one; using the new boundary would immediately move
		// it back on the next one-pixel mouse event.
		fm.moveWorkspaceTab(fm.workspaceTabDrag, workspaceTabAt(fm.workspaceTabDragHits, mx))
	}
	return true
}

func (fm *frameManager) cycleWorkspace(forward bool) bool {
	idx, ok := fm.AdjacentWorkspaceTab(fm.ActiveIdx, forward)
	if !ok {
		return false
	}
	if fm.WorkspaceTabMode == WorkspaceTabsOnCtrl && !fm.workspaceTabPreview {
		fm.workspaceTabPreview = true
		fm.ResizeAllScreens()
		fm.Redraw()
	}
	if fm.WorkspaceCtrlTabMode == WorkspaceCtrlTabMenu || fm.WorkspaceTabMode == WorkspaceTabsNever {
		return fm.CycleWindows(forward)
	}
	fm.SwitchScreen(idx)
	return true
}

func (fm *frameManager) switchScreenNumber(number int) bool {
	for idx, displayed := range fm.WorkspaceTabNumbers() {
		if displayed > 0 && displayed == number {
			if idx == fm.ActiveIdx {
				// Already on that workspace, so switching would do nothing
				// and swallowing the key costs whatever is below it. This is
				// the single workspace case in particular: it is always
				// number 1 and always active, so reporting a switch here
				// would make Alt+1 permanently unreachable for the panel's
				// quick search while Alt+2 and the rest still worked.
				return false
			}
			fm.SwitchScreen(idx)
			return true
		}
	}
	return false
}

func (fm *frameManager) showScreensMenu() {
	fm.SyncCurrentScreen()
	menu := NewVMenu(" Screens ")

	scrW := fm.GetScreenSize()
	scrH := 25
	if fm.scr != nil {
		scrH = fm.scr.height
	}
	// Silent/headless screens used by embedders and tests may not have been
	// allocated yet. Keep the popup layout valid until a real size arrives.
	if scrW < 20 {
		scrW = 40
	}

	maxNumberWidth := 1
	maxLeftWidth := 0
	maxRightWidth := 0
	maxIconWidth := 1
	infos := make([]WorkspaceMenuInfo, len(fm.Screens))
	numbers := fm.WorkspaceTabNumbers()
	for _, number := range numbers {
		if width := len(strconv.Itoa(number)); width > maxNumberWidth {
			maxNumberWidth = width
		}
	}
	for i, screen := range fm.Screens {
		infos[i] = screen.GetMenuInfo()
		if width := runewidth.StringWidth(infos[i].Primary); width > maxLeftWidth {
			maxLeftWidth = width
		}
		if width := runewidth.StringWidth(infos[i].Secondary); width > maxRightWidth {
			maxRightWidth = width
		}
		if width := runewidth.StringWidth(infos[i].Icon); width > maxIconWidth {
			maxIconWidth = width
		}
	}

	// number + marker + icon + primary + optional separator/secondary + frame
	contentWidth := maxNumberWidth + 3 + maxIconWidth + 1 + maxLeftWidth
	if maxRightWidth > 0 {
		contentWidth += 3 + maxRightWidth
	}
	menuW := contentWidth + 4
	if menuW < 40 {
		menuW = 40
	}
	maxMenuW := scrW - 4
	if maxMenuW < 20 {
		maxMenuW = scrW
	}
	if menuW > maxMenuW {
		menuW = maxMenuW
	}
	availablePaths := menuW - 4 - maxNumberWidth - 3 - maxIconWidth - 1
	if maxRightWidth > 0 {
		availablePaths -= 3
		if maxLeftWidth+maxRightWidth > availablePaths {
			leftShare := availablePaths / 2
			if leftShare < 4 {
				leftShare = 4
			}
			maxLeftWidth = min(maxLeftWidth, leftShare)
			maxRightWidth = max(0, availablePaths-maxLeftWidth)
		}
	} else {
		maxLeftWidth = min(maxLeftWidth, availablePaths)
	}

	for i := range fm.Screens {
		pre, _, suf, _ := fm.getScreenInfo(i, 0)
		info := infos[i]
		primary := truncateMiddleCells(info.Primary, maxLeftWidth)
		marker := strings.TrimSpace(pre)
		line := " " + marker + strings.Repeat(" ", 1-runewidth.StringWidth(marker)) + " "
		line += info.Icon + strings.Repeat(" ", maxIconWidth-runewidth.StringWidth(info.Icon)) + " "
		line += primary + strings.Repeat(" ", maxLeftWidth-runewidth.StringWidth(primary))
		if maxRightWidth > 0 {
			secondary := truncateMiddleCells(info.Secondary, maxRightWidth)
			line += " ─ " + secondary
		}
		line += suf
		prefix := ""
		if numbers[i] > 0 {
			prefix = fmt.Sprintf("%*d", maxNumberWidth, numbers[i])
		}
		menu.AddItem(MenuItem{
			AccentPrefix: prefix,
			Text:         line,
			UserData:     i,
		})
	}

	menu.OnAction = func(idx int) {
		fm.SwitchScreen(menu.Items[idx].UserData.(int))
	}

	menuH := len(fm.Screens) + 2
	if menuH > 15 {
		menuH = 15
	}
	x := (scrW - menuW) / 2
	y := (scrH - menuH) / 2
	menu.SetPosition(x, y, x+menuW-1, y+menuH-1)
	fm.PushMenu(menu)
}

func truncateMiddleCells(value string, width int) string {
	if width <= 0 {
		return ""
	}
	if runewidth.StringWidth(value) <= width {
		return value
	}
	if width == 1 {
		return "…"
	}
	leftWidth := (width - 1) / 2
	rightWidth := width - 1 - leftWidth
	left := runewidth.Truncate(value, leftWidth, "")
	runes := []rune(value)
	start := len(runes)
	used := 0
	for start > 0 {
		cellWidth := runewidth.RuneWidth(runes[start-1])
		if used+cellWidth > rightWidth {
			break
		}
		start--
		used += cellWidth
	}
	return left + "…" + string(runes[start:])
}

func (fm *frameManager) cleanupDoneFrames() bool {
	changed := false
	oldInset := fm.WorkspaceTopInset()
	fm.SyncCurrentScreen()
	oldActiveIdx := fm.ActiveIdx
	var activeScreen *AppScreen
	if fm.ActiveIdx >= 0 && fm.ActiveIdx < len(fm.Screens) {
		activeScreen = fm.Screens[fm.ActiveIdx]
	}

	var oldTop Frame
	if len(fm.frames) > 0 {
		oldTop = fm.frames[len(fm.frames)-1]
	}

	for sIdx := len(fm.Screens) - 1; sIdx >= 0; sIdx-- {
		s := fm.Screens[sIdx]
		wasModified := false
		for i := len(s.Frames) - 1; i >= 0; i-- {
			if s.Frames[i].IsDone() {
				if s.CapturedFrame == s.Frames[i] {
					s.CapturedFrame = nil
				}
				s.Frames = append(s.Frames[:i], s.Frames[i+1:]...)
				wasModified = true
				changed = true
				DebugLog("FM: Frame removed from Screen %d. Remaining: %d", sIdx, len(s.Frames))
			}
		}

		// Экран считается мертвым, если:
		// 1. В нем вообще нет фреймов.
		// 2. В нем остался только Desktop, и МЫ ТОЛЬКО ЧТО закрыли в нем
		//    последнее окно (wasModified), и это НЕ единственный экран.
		isDead := len(s.Frames) == 0
		if !isDead && wasModified && len(s.Frames) == 1 && s.Frames[0].GetType() == TypeDesktop && len(fm.Screens) > 1 {
			isDead = true
		}

		if isDead {
			DebugLog("FM: Removing dead Screen %d (Total screens: %d)", sIdx, len(fm.Screens))
			fm.Screens = append(fm.Screens[:sIdx], fm.Screens[sIdx+1:]...)
			changed = true
		}
	}

	if len(fm.Screens) > 0 {
		if idx := fm.screenIndex(activeScreen); idx >= 0 {
			fm.ActiveIdx = idx
		} else {
			fm.ActiveIdx = fm.fallbackScreenIndex(oldActiveIdx)
		}
		fm.frames = fm.Screens[fm.ActiveIdx].Frames
		fm.capturedFrame = fm.Screens[fm.ActiveIdx].CapturedFrame

		var newTop Frame
		if len(fm.frames) > 0 {
			newTop = fm.frames[len(fm.frames)-1]
		}
		if newTop != nil && newTop != oldTop {
			newTop.ProcessKey(&vtinput.InputEvent{Type: vtinput.FocusEventType, SetFocus: true})
		}
		if oldInset != fm.WorkspaceTopInset() {
			fm.ResizeAllScreens()
		}
	} else {
		changed = true
		fm.Shutdown()
	}
	return changed
}
func (fm *frameManager) cleanupOrphanedMenus() {
	activeMenu := fm.GetActiveMenuBar()
	if activeMenu != nil && !activeMenu.Active && activeMenu.activeSubMenu != nil {
		activeMenu.closeSub()
	}
}

// SetWindowTitle updates the terminal or application window title.
func (fm *frameManager) SetWindowTitle(title string) {
	if title == fm.lastTitle {
		return
	}
	fm.lastTitle = title
	if fm.scr != nil && fm.scr.Renderer != nil {
		fm.scr.Renderer.SetWindowTitle(title)
	}
}

// SetWindowTitle changes the terminal or GUI window title globally.
func SetWindowTitle(title string) {
	if FrameManager != nil {
		FrameManager.SetWindowTitle(title)
	}
}

// GetWindowPosition returns the native GUI window's top-left screen position.
// It reports ok=false for terminal renderers and GUI backends that do not
// expose a desktop position.
func (fm *frameManager) GetWindowPosition() (x, y int, ok bool) {
	if fm.scr == nil || fm.scr.Renderer == nil {
		return 0, 0, false
	}
	if r, ok := fm.scr.Renderer.(interface {
		WindowPosition() (int, int, bool)
	}); ok {
		return r.WindowPosition()
	}
	return 0, 0, false
}

// SetWindowPosition moves the native GUI window when the active backend
// supports desktop positioning. Terminal renderers simply ignore the call.
func (fm *frameManager) SetWindowPosition(x, y int) {
	if fm.scr == nil || fm.scr.Renderer == nil {
		return
	}
	if r, ok := fm.scr.Renderer.(interface {
		SetWindowPosition(int, int)
	}); ok {
		r.SetWindowPosition(x, y)
	}
}

// GetWindowPosition returns the active GUI window's top-left screen position.
func GetWindowPosition() (x, y int, ok bool) {
	if FrameManager == nil {
		return 0, 0, false
	}
	return FrameManager.GetWindowPosition()
}

// SetWindowPosition moves the active GUI window when its backend supports it.
func SetWindowPosition(x, y int) {
	if FrameManager != nil {
		FrameManager.SetWindowPosition(x, y)
	}
}

// SetEventSink registers a unified callback receiving all semantic UI events.
func (fm *frameManager) SetEventSink(fn func(UIEvent)) {
	fm.eventSinkMu.Lock()
	defer fm.eventSinkMu.Unlock()
	fm.eventSink = fn
}

func (fm *frameManager) emitEventSink(ev UIEvent) {
	fm.eventSinkMu.RLock()
	sink := fm.eventSink
	fm.eventSinkMu.RUnlock()
	if sink != nil {
		sink(ev)
	}
}

// Resize updates the terminal/screen buffer dimensions and adjusts all frames.
func (fm *frameManager) Resize(width, height int) {
	if width <= 0 || height <= 0 || fm.scr == nil {
		return
	}
	if width == fm.scr.width && height == fm.scr.height {
		// A pixel renderer can replace its backing buffer without changing the
		// terminal grid (for example after a Wayland fractional-scale update).
		// Frames still need to recalculate their geometry in that case; a plain
		// redraw leaves the startup layout sized for the old backing buffer.
		fm.ResizeAllScreens()
		fm.Redraw()
		return
	}
	fm.scr.AllocBuf(width, height)
	for _, s := range fm.Screens {
		for _, f := range s.Frames {
			f.ResizeConsole(width, height)
		}
	}
	if fm.MenuBar != nil {
		top := fm.WorkspaceTopInset()
		fm.MenuBar.SetPosition(0, top, width-1, top)
	}
	if fm.KeyBar != nil {
		fm.KeyBar.SetPosition(0, height-1, width-1, height-1)
	}
	if fm.StatusLine != nil {
		fm.StatusLine.SetPosition(0, height-1, width-1, height-1)
	}
	fm.emitEventSink(UIEvent{
		Kind:  "resize",
		Index: width,
		Value: PropValInt(height),
	})
	fm.Redraw()
}

// GetTopFrameType returns the type of the topmost frame or -1 if empty.
func (fm *frameManager) GetTopFrameType() FrameType {
	if len(fm.frames) == 0 {
		DebugLog("FRAMEWORK: GetTopFrameType(), len(fm.frames) == 0")
		return -1
	}
	return fm.frames[len(fm.frames)-1].GetType()
}
func (fm *frameManager) GetTopFrame() Frame {
	if len(fm.frames) == 0 {
		return nil
	}
	return fm.frames[len(fm.frames)-1]
}

func frameMatchesID(f Frame, id string) bool {
	if so, ok := f.(interface{ ID() string }); ok && so.ID() == id {
		return true
	}
	if so, ok := f.(interface{ GetId() string }); ok && so.GetId() == id {
		return true
	}
	return false
}

// Lookup finds an element by its ID within the specified frame (or active frame if frameID is empty).
func (fm *frameManager) Lookup(frameID, objID string) (UIElement, bool) {
	fm.SyncCurrentScreen()
	var targetFrame Frame

	if frameID == "" {
		targetFrame = fm.GetTopFrame()
	} else {
		for _, s := range fm.Screens {
			for _, f := range s.Frames {
				if frameMatchesID(f, frameID) {
					targetFrame = f
					break
				}
			}
			if targetFrame != nil {
				break
			}
		}
	}

	if targetFrame == nil {
		return nil, false
	}

	el, ok := targetFrame.(UIElement)
	if !ok {
		return nil, false
	}

	if objID == "" || frameMatchesID(targetFrame, objID) {
		return el, true
	}

	var found UIElement
	walk(el, func(child UIElement) bool {
		if child.GetId() == objID || child.ID() == objID {
			found = child
			return false
		}
		return true
	})

	if found != nil {
		return found, true
	}
	return nil, false
}

func (fm *frameManager) GetScreenSize() int {
	if fm.scr == nil {
		return 80
	}
	return fm.scr.width
}
func (fm *frameManager) GetScreenHeight() int {
	if fm.scr == nil {
		return 25
	}
	return fm.scr.height
}

// GetBackendName returns the name of the active rendering backend.
func (fm *frameManager) GetBackendName() string {
	if fm.scr == nil || fm.scr.Renderer == nil {
		return "Console"
	}
	rName := fmt.Sprintf("%T", fm.scr.Renderer)
	if strings.Contains(rName, "Win32Console") {
		return "Console (WinAPI)"
	}
	if strings.Contains(rName, "Win32Gui") {
		return "GUI (Win32)"
	}
	if strings.Contains(rName, "Ansi") {
		return "Console (ANSI)"
	}
	if strings.Contains(rName, "Gogpu") {
		return "GUI (GoGPU)"
	}
	if strings.Contains(rName, "Ebiten") {
		return "GUI (Ebiten)"
	}
	if strings.Contains(rName, "X11") {
		return "GUI (X11)"
	}
	if strings.Contains(rName, "Wayland") {
		return "GUI (Wayland)"
	}
	return "Console"
}
func (fm *frameManager) GetSyncStats() string {
	tLen, tCap := 0, 0
	fm.taskMu.Lock()
	if fm.TaskChan != nil {
		tLen, tCap = len(fm.TaskChan), cap(fm.TaskChan)
	}
	fm.taskMu.Unlock()
	eLen, eCap := 0, 0
	if fm.EventChan != nil {
		eLen, eCap = len(fm.EventChan), cap(fm.EventChan)
	}
	return fmt.Sprintf("Tasks:%d/%d, Events:%d/%d", tLen, tCap, eLen, eCap)
}

// GetTerminalSize is a variable to allow mocking terminal size in tests.
var GetTerminalSize = func() (int, int, error) {
	w, h, _ := term.GetSize(int(os.Stdout.Fd()))
	if w <= 0 || h <= 0 {
		w, h, _ = term.GetSize(int(os.Stdin.Fd()))
	}
	if w <= 0 || h <= 0 {
		if cols, errC := strconv.Atoi(os.Getenv("COLUMNS")); errC == nil && cols > 0 {
			w = cols
		}
		if lines, errL := strconv.Atoi(os.Getenv("LINES")); errL == nil && lines > 0 {
			h = lines
		}
	}
	if w <= 0 || h <= 0 {
		w, h = 80, 25
	}
	return w, h, nil
}

func (fm *frameManager) ResizeWindow(cols, rows int) {
	if fm.scr != nil && fm.scr.Renderer != nil {
		if r, ok := fm.scr.Renderer.(interface{ ResizeWindow(int, int) }); ok {
			r.ResizeWindow(cols, rows)
		}
	}
}

func rendererWantsPeriodicRedraw(renderer SurfaceRenderer) bool {
	if renderer, ok := renderer.(PeriodicRedrawRenderer); ok {
		return renderer.WantsPeriodicRedraw()
	}
	return true
}

func rendererUsesEventDrivenResize(renderer SurfaceRenderer) bool {
	if renderer, ok := renderer.(EventDrivenResizeRenderer); ok {
		return renderer.UsesEventDrivenResize()
	}
	return false
}

// fontSetter is implemented by renderers that can hot-swap the font of an
// already-open native window: reload the face, recompute the cell size and
// repaint, without recreating the window. Not every GUI backend supports
// this yet (vtui #136); a renderer that does not implement it leaves the
// setting exactly where it is, and the caller (as of writing, f4's "Шрифт"
// settings group) treats the change as needing a restart.
type fontSetter interface {
	// SetFont reports whether it applied the change.
	SetFont(fontName string, fontSize float64) bool
}

// SetFont changes the font of an already-open GUI window, without
// recreating it, when the active backend supports live font changes. It
// reports false when the backend does not (yet) support this, in which case
// the caller should fall back to whatever it does today -- typically
// telling the user the change needs a restart.
func (fm *frameManager) SetFont(fontName string, fontSize float64) bool {
	if fm.scr == nil || fm.scr.Renderer == nil {
		return false
	}
	if r, ok := fm.scr.Renderer.(fontSetter); ok {
		return r.SetFont(fontName, fontSize)
	}
	return false
}

type semanticMenuInputState struct {
	activeScreen int
	active       bool
	nonMenus     []Frame
}

func (fm *frameManager) semanticMenuInputState() semanticMenuInputState {
	if fm == nil {
		return semanticMenuInputState{}
	}
	state := semanticMenuInputState{activeScreen: fm.ActiveIdx}
	if menuBar := fm.GetActiveMenuBar(); menuBar != nil && menuBar.Active {
		state.active = true
	}
	for _, frame := range fm.frames {
		if frame != nil && frame.GetType() == TypeMenu {
			state.active = true
			continue
		}
		state.nonMenus = append(state.nonMenus, frame)
	}
	return state
}

func semanticMenuSameFrame(a, b Frame) bool {
	if a == nil || b == nil {
		return a == nil && b == nil
	}
	av, bv := reflect.ValueOf(a), reflect.ValueOf(b)
	if av.Type() != bv.Type() || av.Kind() != reflect.Pointer || bv.Kind() != reflect.Pointer {
		return false
	}
	return av.Pointer() == bv.Pointer()
}

func semanticMenuNonMenuStackEqual(a, b semanticMenuInputState) bool {
	if a.activeScreen != b.activeScreen || len(a.nonMenus) != len(b.nonMenus) {
		return false
	}
	for index := range a.nonMenus {
		if !semanticMenuSameFrame(a.nonMenus[index], b.nonMenus[index]) {
			return false
		}
	}
	return true
}

func semanticMenuModifierForKey(vk uint16) vtinput.ControlKeyState {
	switch vk {
	case vtinput.VK_SHIFT, vtinput.VK_LSHIFT, vtinput.VK_RSHIFT:
		return vtinput.ShiftPressed
	case vtinput.VK_CONTROL, vtinput.VK_LCONTROL, vtinput.VK_RCONTROL:
		return vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed
	case vtinput.VK_MENU, vtinput.VK_LMENU, vtinput.VK_RMENU:
		return vtinput.LeftAltPressed | vtinput.RightAltPressed
	default:
		return 0
	}
}

func (fm *frameManager) semanticMenuTailAllowsKeyUp(vk uint16) bool {
	if fm == nil {
		return false
	}
	if fm.semanticMenuTailKey != 0 && fm.semanticMenuTailKey == vk {
		return true
	}
	modifier := semanticMenuModifierForKey(vk)
	return modifier != 0 && fm.semanticMenuTailModifiers&modifier != 0
}

func (fm *frameManager) clearSemanticMenuTail() {
	fm.semanticMenuTailKey = 0
	fm.semanticMenuTailModifiers = 0
}

// semanticMenuInputCanPublish recognizes only popup presentation gestures.
// Enter, printable hotkeys, and pointer presses on an existing popup are
// excluded because they may invoke an item callback which mutates the shell or
// a catalog while leaving the same non-menu frame object in place.
func (fm *frameManager) semanticMenuInputCanPublish(before, after semanticMenuInputState,
	ev *vtinput.InputEvent,
) bool {
	if fm == nil || ev == nil || !semanticMenuNonMenuStackEqual(before, after) {
		return false
	}
	if ev.Type == vtinput.KeyEventType {
		if !ev.KeyDown {
			// The exact releases belonging to a previously accepted menu gesture
			// are no-change/global-chrome tails. Arbitrary key-up handlers receive
			// no such proof.
			return fm.semanticMenuTailAllowsKeyUp(ev.VirtualKeyCode)
		}
		if !fm.semanticMenuDeclared {
			return false
		}
		if !before.active {
			// A newly materialized popup is the complete result of an open-menu
			// gesture only when its caller used PushMenu's explicit contract.
			// Standalone modifier events are also bounded: they can only alter
			// global chrome such as the key bar or transient workspace tabs.
			return after.active || semanticMenuModifierForKey(ev.VirtualKeyCode) != 0
		}
		return before.active || after.active
	}
	if ev.Type == vtinput.MouseEventType {
		return fm.semanticMenuDeclared && (before.active || after.active)
	}
	return false
}

// SetFont changes the font of the active GUI window; see
// frameManager.SetFont.
func SetFont(fontName string, fontSize float64) bool {
	if FrameManager != nil {
		return FrameManager.SetFont(fontName, fontSize)
	}
	return false
}

func (fm *frameManager) publishSemanticMenuState() bool {
	if fm == nil || fm.scr == nil || fm.scr.Renderer == nil {
		return false
	}
	renderer, ok := fm.scr.Renderer.(SemanticMenuStateRenderer)
	if !ok {
		return false
	}
	return renderer.SetSemanticMenuState(&SemanticContext{
		Width: fm.scr.width, Height: fm.scr.height, ActiveScreen: fm.ActiveIdx,
	})
}

// DeclareSemanticSceneTransition requests immediate semantic publication for
// an input that changes the active surface without replacing its frame.
func (fm *frameManager) DeclareSemanticSceneTransition() bool {
	if !fm.inputUpdateActive || fm.scr == nil {
		return false
	}
	_, supported := fm.scr.Renderer.(SemanticSceneTransitionRenderer)
	fm.semanticTransitionDeclared = supported
	return supported
}

func (fm *frameManager) publishSemanticSceneTransition(
	before semanticMenuInputState,
) bool {
	if fm == nil || fm.scr == nil || fm.scr.Renderer == nil {
		return false
	}
	if !fm.semanticTransitionDeclared &&
		semanticMenuNonMenuStackEqual(before, fm.semanticMenuInputState()) {
		return false
	}
	renderer, ok := fm.scr.Renderer.(SemanticSceneTransitionRenderer)
	if !ok {
		return false
	}
	fm.refreshKeyBarState()
	return renderer.SetSemanticSceneTransition(&SemanticContext{
		Width: fm.scr.width, Height: fm.scr.height, ActiveScreen: fm.ActiveIdx,
	})
}

// refreshKeyBarState is layout state, not rendering. Both normal painting and
// direct semantic transitions must resolve the same active owner/labels so a
// document close cannot leave the departed viewer's shortcuts on the panels.
func (fm *frameManager) refreshKeyBarState() {
	fm.refreshKeyBarOwner()
	fm.refreshKeyBarLabels()
}

func (fm *frameManager) refreshKeyBarOwner() {
	for i := len(fm.frames) - 1; i >= 0; i-- {
		if provider, ok := fm.frames[i].(KeyBarProvider); ok {
			fm.KeyBar = provider.GetKeyBar()
			break
		}
	}
	if fm.KeyBar != nil {
		fm.KeyBar.SetVisible(!fm.HideBars)
	}
}

func (fm *frameManager) refreshKeyBarLabels() {
	if fm.KeyBar == nil {
		return
	}
	for i := len(fm.frames) - 1; i >= 0; i-- {
		if ks := fm.frames[i].GetKeyLabels(); ks != nil {
			fm.KeyBar.Normal, fm.KeyBar.Shift = ks.Normal, ks.Shift
			fm.KeyBar.Ctrl, fm.KeyBar.Alt = ks.Ctrl, ks.Alt
			fm.KeyBar.CtrlShift, fm.KeyBar.AltShift, fm.KeyBar.CtrlAlt = ks.CtrlShift, ks.AltShift, ks.CtrlAlt
			fm.KeyBar.NormalDisabled, fm.KeyBar.ShiftDisabled = ks.NormalDisabled, ks.ShiftDisabled
			fm.KeyBar.CtrlDisabled, fm.KeyBar.AltDisabled = ks.CtrlDisabled, ks.AltDisabled
			fm.KeyBar.CtrlShiftDisabled, fm.KeyBar.AltShiftDisabled, fm.KeyBar.CtrlAltDisabled = ks.CtrlShiftDisabled, ks.AltShiftDisabled, ks.CtrlAltDisabled
			fm.KeyBar.NormalIcons, fm.KeyBar.ShiftIcons = ks.NormalIcons, ks.ShiftIcons
			fm.KeyBar.CtrlIcons, fm.KeyBar.AltIcons = ks.CtrlIcons, ks.AltIcons
			fm.KeyBar.CtrlShiftIcons, fm.KeyBar.AltShiftIcons, fm.KeyBar.CtrlAltIcons = ks.CtrlShiftIcons, ks.AltShiftIcons, ks.CtrlAltIcons
			break
		}
	}
}

// finishDeclaredSemanticInputUnchanged returns true when the renderer closed
// the unchanged transaction. The input then owns no redraw; an independent
// Redraw requested by a PTY or another worker remains pending.
func (fm *frameManager) finishDeclaredSemanticInputUnchanged(
	before semanticMenuInputState,
) bool {
	if fm == nil || !fm.inputUnchanged || fm.scr == nil ||
		fm.scr.Renderer == nil {
		return false
	}
	after := fm.semanticMenuInputState()
	if before.active != after.active ||
		!semanticMenuNonMenuStackEqual(before, after) {
		return false
	}
	if tracker, ok := fm.scr.Renderer.(interface {
		SemanticSceneUpdateTracker
		SemanticSceneUnchangedUpdateTracker
	}); ok {
		return tracker.EndSemanticSceneUpdateUnchanged()
	}
	if renderer, ok := fm.scr.Renderer.(SemanticInputUnchangedRenderer); ok {
		renderer.SetSemanticInputUnchanged()
	}
	return false
}

func (fm *frameManager) finishDeclaredSemanticMenuUpdate(before semanticMenuInputState) bool {
	declared := fm.semanticMenuDeclared
	fm.semanticMenuDeclared = false
	if !declared {
		return false
	}
	after := fm.semanticMenuInputState()
	if (!before.active && !after.active) || !semanticMenuNonMenuStackEqual(before, after) {
		return false
	}
	return fm.publishSemanticMenuState()
}

func (fm *frameManager) finishSemanticMenuInput(before semanticMenuInputState,
	ev *vtinput.InputEvent,
) {
	after := fm.semanticMenuInputState()
	eligible := fm.semanticMenuInputCanPublish(before, after, ev)
	accepted := false
	if eligible {
		accepted = fm.publishSemanticMenuState()
	}
	fm.semanticMenuDeclared = false
	if ev == nil || ev.Type != vtinput.KeyEventType {
		if !eligible || !accepted {
			fm.clearSemanticMenuTail()
		}
		return
	}
	if ev.KeyDown {
		fm.clearSemanticMenuTail()
		if accepted {
			fm.semanticMenuTailKey = ev.VirtualKeyCode
			fm.semanticMenuTailModifiers = ev.ControlKeyState &
				(vtinput.ShiftPressed | vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed |
					vtinput.LeftAltPressed | vtinput.RightAltPressed)
		}
		return
	}
	if !accepted {
		fm.clearSemanticMenuTail()
		return
	}
	if fm.semanticMenuTailKey == ev.VirtualKeyCode {
		fm.semanticMenuTailKey = 0
	}
	if modifier := semanticMenuModifierForKey(ev.VirtualKeyCode); modifier != 0 {
		fm.semanticMenuTailModifiers &^= modifier
	}
}

func (fm *frameManager) beginSemanticSceneUpdate() func(bool) {
	if fm == nil || fm.scr == nil || fm.scr.Renderer == nil {
		return func(bool) {}
	}
	renderer := fm.scr.Renderer
	tracker, ok := renderer.(SemanticSceneUpdateTracker)
	if !ok {
		return func(bool) {}
	}
	tracker.BeginSemanticSceneUpdate()
	return func(provenUnchanged bool) {
		if provenUnchanged {
			if unchanged, ok := renderer.(SemanticSceneUnchangedUpdateTracker); ok &&
				unchanged.EndSemanticSceneUpdateUnchanged() {
				return
			}
		}
		tracker.EndSemanticSceneUpdate()
		if deferrer, ok := renderer.(SemanticRenderPhaseDeferrer); ok {
			deferrer.BindSemanticRenderPhaseDeferral(
				fm.redrawGeneration.Load())
		}
	}
}

func (fm *frameManager) runSemanticSceneUpdate(update func()) {
	end := fm.beginSemanticSceneUpdate()
	defer end(false)
	update()
}

// redrawPending observes the capacity-one wakeup without consuming it. Redraw
// generation protects requests which were coalesced while the channel was
// already full; restoring the token here preserves the request for Run.
func (fm *frameManager) redrawPending() bool {
	select {
	case <-fm.RedrawChan:
		fm.notifyRedraw()
		return true
	default:
		return false
	}
}

type postedTaskResult struct {
	// taskRedrawOmitted proves only that this task owns no redraw. A redraw that
	// was already pending still has to render, but must not be duplicated merely
	// because it made the stronger renderOmitted result false.
	taskRedrawOmitted bool
	renderOmitted     bool
}

// runPostedTask executes one TaskChan item under the same semantic mutation
// boundary as production Run. The two result levels deliberately distinguish
// a proven unchanged task from an entirely idle render boundary: an older
// redraw must still render, but it is not a reason to manufacture another
// generation on behalf of the unchanged task.
func (fm *frameManager) runPostedTask(task func()) postedTaskResult {
	redrawGeneration := fm.redrawGeneration.Load()
	redrawPendingBefore := len(fm.RedrawChan) != 0
	menuStateBefore := fm.semanticMenuInputState()
	fm.semanticMenuDeclared = false
	execution := &postedTaskExecution{}
	previousExecution := fm.currentPostedTask
	fm.currentPostedTask = execution
	defer func() { fm.currentPostedTask = previousExecution }()

	var renderer SurfaceRenderer
	var tracker SemanticSceneUpdateTracker
	if fm.scr != nil && fm.scr.Renderer != nil {
		renderer = fm.scr.Renderer
		tracker, _ = renderer.(SemanticSceneUpdateTracker)
	}
	if tracker != nil {
		tracker.BeginSemanticSceneUpdate()
	}

	task()
	cleanupChanged := fm.cleanupDoneFrames()
	directMenuPublished := fm.finishDeclaredSemanticMenuUpdate(menuStateBefore)
	directTransitionPublished := fm.publishSemanticSceneTransition(menuStateBefore)
	unchangedRequested := execution.redrawDecisionSet && !execution.needsRedraw && !cleanupChanged
	unchangedAccepted := false
	if tracker != nil {
		if unchangedRequested {
			if unchangedTracker, ok := renderer.(SemanticSceneUnchangedUpdateTracker); ok {
				unchangedAccepted = unchangedTracker.EndSemanticSceneUpdateUnchanged()
			}
		}
		if !unchangedAccepted {
			tracker.EndSemanticSceneUpdate()
			if deferrer, ok := renderer.(SemanticRenderPhaseDeferrer); ok {
				deferrer.BindSemanticRenderPhaseDeferral(fm.redrawGeneration.Load())
			}
		}
	}
	generationAfter := fm.redrawGeneration.Load()
	directDeferralOwnsTaskRedraw := false
	if !cleanupChanged && !redrawPendingBefore &&
		generationAfter != redrawGeneration {
		if state, ok := renderer.(SemanticRenderPhaseDeferralState); ok {
			directDeferralOwnsTaskRedraw =
				state.SemanticRenderPhaseDeferralBound(generationAfter)
		}
	}
	directMenuOwnsTaskRedraw := directMenuPublished && !cleanupChanged &&
		generationAfter == redrawGeneration
	// A stack transition commonly calls Redraw itself (Push/RemoveFrame). The
	// direct scene patch already owns that task mutation, so do not add another
	// generation here. The normal render boundary still runs once: it consumes
	// the bound direct-render permit, or falls back conservatively if another
	// redraw raced it.
	directTransitionOwnsTaskRedraw := directTransitionPublished &&
		!redrawPendingBefore
	pendingRedraw := false
	if (unchangedAccepted && generationAfter == redrawGeneration) ||
		directMenuOwnsTaskRedraw {
		pendingRedraw = fm.redrawPending()
	}
	// A direct menu publication already delivered this task's complete visible
	// result. Omit the task-owned redraw only when no older render is pending;
	// otherwise the caller advances the generation and forces that older work
	// through the conservative render path instead of consuming the menu permit.
	taskRedrawOmitted := unchangedAccepted && generationAfter == redrawGeneration
	if directMenuOwnsTaskRedraw && !pendingRedraw {
		taskRedrawOmitted = true
	}
	if directTransitionOwnsTaskRedraw {
		taskRedrawOmitted = true
	}
	if directDeferralOwnsTaskRedraw {
		taskRedrawOmitted = true
	}
	omitRender := taskRedrawOmitted && !pendingRedraw &&
		!directTransitionOwnsTaskRedraw && !directDeferralOwnsTaskRedraw
	frameManagerBenchmarkEvent("task.finished",
		"taskId", execution.benchmarkTaskID,
		"source", execution.benchmarkSource,
		"generationBefore", redrawGeneration,
		"generationAfter", generationAfter,
		"redrawDecisionSet", execution.redrawDecisionSet,
		"needsRedraw", execution.needsRedraw,
		"cleanupChanged", cleanupChanged,
		"unchangedRequested", unchangedRequested,
		"unchangedAccepted", unchangedAccepted,
		"directMenuPublished", directMenuPublished,
		"directTransitionPublished", directTransitionPublished,
		"directDeferralOwnsTaskRedraw", directDeferralOwnsTaskRedraw,
		"redrawPending", pendingRedraw,
		"taskRedrawOmitted", taskRedrawOmitted,
		"omitRender", omitRender)
	return postedTaskResult{
		taskRedrawOmitted: taskRedrawOmitted,
		renderOmitted:     omitRender,
	}
}

func (fm *frameManager) runQueuedTask(task func()) {
	if task == nil {
		return
	}
	if result := fm.runPostedTask(task); !result.taskRedrawOmitted {
		fm.Redraw()
	}
}

// windowMaximizer is implemented by renderers that draw into a native window
// the platform can maximize.
type windowMaximizer interface {
	// ToggleMaximized maximizes the window, or restores it when it is
	// maximized already. It reports false when it could not ask for either.
	ToggleMaximized() bool
}

// ToggleWindowMaximized is far2l's Alt+F9 (ToggleVideoMode): maximize the
// window f4 is drawn in, or restore it when it is maximized already.
//
// A GUI backend toggles its own window. In a terminal, the windows within
// reach are a classic Windows console window and, under a pseudoconsole, the
// terminal window that owns it (Windows Terminal); both are maximized the way
// Far Manager does it. It reports false when nothing could be asked -- a
// terminal emulator on another platform, a pseudoconsole without an owner --
// so the caller can fall back to something weaker, like the xterm resize
// sequence.
func (fm *frameManager) ToggleWindowMaximized() bool {
	if fm.scr != nil && fm.scr.Renderer != nil {
		if r, ok := fm.scr.Renderer.(windowMaximizer); ok {
			return r.ToggleMaximized()
		}
	}
	if ActiveBackend() != "" {
		// A GUI host whose renderer cannot maximize: the console behind it,
		// if any, is not the window the user is looking at.
		return false
	}
	return toggleConsoleMaximizedOS()
}

// Stop signals the main loop to exit.
func (fm *frameManager) Stop() {
	DebugLog("FM: Stop() requested. Deactivating menus and exiting loop.")
	fm.stopRequested.Store(true)
	// Wake up the select loop immediately
	fm.Redraw()
}

// postQuitCommand schedules a native-window close on the UI event-loop
// goroutine. Native window callbacks run on a backend-owned goroutine or
// thread, while EmitCommand walks and mutates the frame stack. Keeping that
// traversal on the same goroutine as keyboard and terminal input prevents a
// close request from racing session/settings updates.
func postQuitCommand() {
	fm := FrameManager
	if fm == nil || fm.IsShutdown() {
		return
	}
	fm.PostTask(func() {
		fm.EmitCommand(CmQuit, nil)
	})
}

// Run starts the main application event loop.
// softwareBlinkRenderer is implemented by renderers that draw their own
// cursor in pixels (rather than relying on a native console/terminal
// blink) and therefore need the idle heartbeat in Run() to keep it
// blinking while otherwise idle. Each such renderer declares the marker
// method in its own file, under its own build tag -- see Run()'s
// needsSoftwareBlinkHeartbeat check for why a direct type switch doesn't
// work here.
type softwareBlinkRenderer interface {
	needsIdleBlinkHeartbeat()
}

// blinkStepper is implemented by software-blink renderers that keep their
// last frame and can blink the caret on it. For them the idle heartbeat calls
// StepBlink instead of Redraw. A Redraw re-runs every frame's Show() to
// rebuild a screen that has not changed, four times a second; in f4 that was
// most of the idle CPU, with every Show() doing its system calls. Only the
// caret changes when idle, and the renderer already has everything else.
type blinkStepper interface {
	// StepBlink advances the caret's blink phase to now and repaints the
	// caret if the phase changed. focused says whether the window has the
	// keyboard: an unfocused window holds its caret steady and drawn, as
	// terminal emulators do. It returns how long until the next phase
	// change, or 0 when the caret does not blink: hidden, steady by
	// setting, or unfocused. The heartbeat then sleeps until the next
	// render or focus change.
	StepBlink(now time.Time, focused bool) time.Duration
}

func (fm *frameManager) Run(readers ...*vtinput.Reader) {
	// Only hold uiOwnershipMu while publishing the running transition. Never
	// extend it across the event loop: callOnUI may be waiting for this lock.
	fm.uiOwnershipMu.Lock()
	if fm.shutdown.Load() {
		fm.uiOwnershipMu.Unlock()
		return
	}
	fm.lifecycleMu.Lock()
	if fm.running.Load() {
		fm.lifecycleMu.Unlock()
		fm.uiOwnershipMu.Unlock()
		return
	}
	runDone := make(chan struct{})
	fm.running.Store(true)
	fm.runDone = runDone
	fm.lifecycleMu.Unlock()
	fm.uiOwnershipMu.Unlock()
	fm.stopRequested.Store(false)

	if len(readers) > 0 && readers[0] != nil {
		fm.Reader = readers[0]
		// Nothing has read stdin yet -- the pump starts with GetEventChan
		// below -- so everything the console accumulated while the
		// application was starting up is still in the input buffer: mouse
		// reports the terminal kept sending (it was told about the mouse
		// by the previous occupant of the console) plus native mouse
		// records from this application's own init. Drop it all: it was
		// aimed at a reader that did not exist yet, and the panel would
		// otherwise show it as typed text or act on phantom clicks.
		vtinput.DrainInput()
		fm.EventChan = readers[0].GetEventChan()
		defer readers[0].Close()
	}
	workersDone := make(chan struct{})
	var workers sync.WaitGroup
	// Restore cursor visibility on exit
	defer func() {
		close(workersDone)
		workers.Wait()
		if fm.stopRequested.Load() && fm.MenuBar != nil {
			fm.MenuBar.Active = false
		}
		if r := recover(); r != nil {
			// Note: RecordCrash now generates its own full stack dump
			DebugLog("FATAL PANIC IN RUN LOOP: %v", r)
			crashPath := RecordCrash(r, nil)
			Suspend()
			fmt.Fprintf(os.Stderr, "\n[%s] FATAL PANIC: %v\n", AppName, r)
			if crashPath != "" {
				fmt.Fprintf(os.Stderr, "[%s] Crash report saved to: %s\n", AppName, crashPath)
			}
			CleanupStderrLog()
			os.Exit(2)
		}
		fm.uiOwnershipMu.Lock()
		fm.running.Store(false)
		if fm.shutdown.Load() {
			fm.finishShutdown()
			// Suspend's writes above flushed the mouse-off announcement to
			// the terminal; drop whatever it sent before that arrived, plus
			// anything that raced in behind it, so the shell prompt that
			// takes the console next starts with an empty input buffer.
			vtinput.DrainInput()
		} else if fm.scr != nil {
			fm.scr.SetCursorVisible(true)
			// Skip the flush if Suspend already restored the terminal: this
			// defer runs after the quit path's Suspend(), and a frame written
			// now lands on the user's shell screen and re-applies the theme
			// palette OSC 4 that Suspend's OSC 104 just reset.
			if _, ansi := fm.scr.Renderer.(*AnsiRenderer); !ansi || IsPrepared() {
				fm.scr.Flush()
			}
		}
		CleanupStderrLog()
		fm.lifecycleMu.Lock()
		if fm.runDone == runDone {
			close(runDone)
			fm.runDone = nil
		}
		fm.lifecycleMu.Unlock()
		fm.uiOwnershipMu.Unlock()
	}()

	// Configure channel for tracking window resizing
	sigChan := make(chan os.Signal, 1)
	watchResizeSignal(sigChan)
	defer signal.Stop(sigChan)
	getTerminalSize := GetTerminalSize

	// Heartbeat for animations and cursor blinking: ticks at ~30fps while
	// animations are active. The lighter 250ms idle tick only exists for
	// backends that draw their own cursor in software (the GUI-pixel
	// renderers: gogpu, ebiten, X11, Wayland, Win32 GUI) -- their blink
	// toggling lives in Render/DrawToScreen and only runs when something
	// calls Redraw/Flush, so without this idle tick the cursor freezes
	// wherever its blink phase happened to be when the last animation
	// ended.
	//
	// Native console/terminal backends (Win32 console API, ANSI/VT to a
	// real terminal) must NOT get this idle tick: they have no blink state
	// of their own to advance, so every idle Redraw() is a pure no-op
	// SetConsoleCursorInfo/cursor-position call -- and under Wine those
	// redundant calls visibly disturb the console frontend's own native
	// blink timer (jittery, uneven, or stopped entirely depending on the
	// frontend). This is exactly how real FAR2 for Windows behaves: it
	// only touches the cursor on genuine state changes and otherwise lets
	// the OS blink it, with no periodic poking at all. See f4 issue #518.
	//
	// Checked via the softwareBlinkRenderer marker interface rather than a
	// type switch on concrete renderer types: several of those types
	// (WaylandRenderer, EbitenRenderer) only exist under their own
	// platform build tags, and a type switch naming them directly fails to
	// compile on platforms where they're absent (e.g. Windows lacks
	// WaylandRenderer entirely). Each renderer file declares its own
	// marker method under its own build tag instead.
	needsSoftwareBlinkHeartbeat := false
	var stepper blinkStepper
	if fm.scr != nil {
		if _, ok := fm.scr.Renderer.(softwareBlinkRenderer); ok {
			needsSoftwareBlinkHeartbeat = true
		}
		stepper, _ = fm.scr.Renderer.(blinkStepper)
	}

	workers.Add(1)
	go func() {
		defer workers.Done()
		tmr := time.NewTimer(33 * time.Millisecond)
		if !tmr.Stop() {
			select {
			case <-tmr.C:
			default:
			}
		}
		defer tmr.Stop()

		idleTmr := time.NewTimer(250 * time.Millisecond)
		if !idleTmr.Stop() {
			select {
			case <-idleTmr.C:
			default:
			}
		}
		defer idleTmr.Stop()

		for {
			fm.animMu.Lock()
			hasAnims := len(fm.animations) > 0
			fm.animMu.Unlock()

			if !hasAnims {
				if !needsSoftwareBlinkHeartbeat {
					// No animations and this backend blinks its own
					// cursor natively: sleep until a real animation
					// wakes us, exactly like before dfe297a.
					select {
					case <-fm.animWake:
						continue
					case <-workersDone:
						return
					}
				}
				if stepper != nil {
					if !fm.blinkIdleStep(stepper, idleTmr, workersDone) {
						return
					}
					continue
				}
				idleTmr.Reset(250 * time.Millisecond)
				select {
				case <-fm.animWake:
					if !idleTmr.Stop() {
						select {
						case <-idleTmr.C:
						default:
						}
					}
					continue
				case <-idleTmr.C:
					fm.Redraw()
					continue
				case <-workersDone:
					return
				}
			}

			tmr.Reset(33 * time.Millisecond)
			select {
			case <-fm.animWake:
				if !tmr.Stop() {
					select {
					case <-tmr.C:
					default:
					}
				}
			case <-tmr.C:
				fm.PostTask(func() { fm.tickAnimations() })
			case <-workersDone:
				return
			}
		}
	}()

	// Terminal size polling: skipped in event-driven backends; adaptive fallback in TTY.
	sizeChan := make(chan struct{}, 1)
	if !fm.isGUI() && !rendererUsesEventDrivenResize(fm.scr.Renderer) {
		workers.Add(1)
		go func() {
			defer workers.Done()
			lastW, lastH, _ := getTerminalSize()
			interval := 200 * time.Millisecond
			for {
				timer := time.NewTimer(interval)
				select {
				case <-timer.C:
				case <-workersDone:
					if !timer.Stop() {
						select {
						case <-timer.C:
						default:
						}
					}
					return
				}
				w, h, err := getTerminalSize()
				if err == nil && w > 0 && h > 0 && (w != lastW || h != lastH) {
					lastW, lastH = w, h
					interval = 200 * time.Millisecond
					select {
					case sizeChan <- struct{}{}:
					default:
					}
				} else if interval < 2*time.Second {
					interval += 200 * time.Millisecond
				}
			}
		}()
	}

	// Forward resize notifications to the event queue
	workers.Add(1)
	go func() {
		defer workers.Done()
		for {
			select {
			case <-sigChan:
				fm.PostTask(func() { fm.handleResizeWith(getTerminalSize) })
			case <-sizeChan:
				fm.PostTask(func() { fm.handleResizeWith(getTerminalSize) })
			case <-workersDone:
				return
			}
		}
	}()

	for !fm.stopRequested.Load() && !fm.IsShutdown() {
		if !fm.hostMode && len(fm.frames) == 0 {
			break
		}
		if !fm.stepWithSize(-1, getTerminalSize) {
			if !fm.hostMode {
				break
			}
		}
	}
}

// renderLogEvery is how many renders pass between two debug lines.
const renderLogEvery = 300

func (fm *frameManager) renderPhase() {
	if len(fm.frames) == 0 {
		return
	}
	// The render about to start satisfies every redraw request that was already
	// queued. In particular, UI tasks commonly request a redraw themselves and
	// the task dispatcher requests one again before immediately looping here.
	// Leaving that coalesced token in RedrawChan makes the next select consume it
	// and render the same semantic scene a second time.
	//
	// Consume only at the render boundary: once this receive completes the
	// channel is empty, so a redraw requested while or after this render remains
	// queued and still schedules a subsequent pass.
	renderGeneration := fm.redrawGeneration.Load()
	redrawTokenConsumed := false
	select {
	case <-fm.RedrawChan:
		redrawTokenConsumed = true
	default:
	}
	frameManagerBenchmarkEvent("render.boundary.begin",
		"generation", renderGeneration,
		"redrawTokenConsumed", redrawTokenConsumed,
		"redrawQueueDepth", len(fm.RedrawChan))
	// A native semantic renderer may have already published the entire visible
	// result of the preceding mutation directly from its input/task boundary.
	// Consume that one-shot proof before Frame.Show: rebuilding a hidden cell
	// grid would only keep the event loop unavailable for the next key repeat.
	// The renderer binds its proof to the redraw generation at the end of that
	// mutation. Any earlier unrelated request makes the generations differ; a
	// request racing this boundary is restored below if channel coalescing hid
	// its notification.
	if fm.scr != nil && fm.scr.Renderer != nil {
		if deferrer, ok := fm.scr.Renderer.(SemanticRenderPhaseDeferrer); ok &&
			deferrer.ConsumeSemanticRenderPhaseDeferral(renderGeneration) {
			// Redraw increments even when its capacity-1 notification coalesces.
			// If one raced our snapshot/drain, restore a notification before
			// returning so the unrelated state gets an ordinary render.
			if fm.redrawGeneration.Load() != renderGeneration {
				fm.notifyRedraw()
			}
			frameManagerBenchmarkEvent("render.boundary.end",
				"generation", renderGeneration,
				"generationAfter", fm.redrawGeneration.Load(),
				"redrawQueueDepth", len(fm.RedrawChan),
				"result", "deferred_direct")
			return
		}
	}
	benchmarkHooks := SemanticSceneBenchmarkHooks
	if benchmarkHooks != nil && benchmarkHooks.RenderBegin != nil {
		benchmarkHooks.RenderBegin()
	}
	if benchmarkHooks != nil && benchmarkHooks.RenderEnd != nil {
		defer benchmarkHooks.RenderEnd()
	}
	renderPhaseStart := time.Now()
	if fm.scr != nil && fm.scr.Renderer != nil {
		// Only log periodically to avoid performance hit. A counter, not the
		// wall clock: which second a render fell in decided whether this line
		// ran, and with it the coverage of the package from run to run.
		fm.renderLogCount++
		if fm.renderLogCount%renderLogEvery == 1 {
			DebugLog("FM: renderPhase() for screen %dx%d, stack depth: %d, top frame: %q",
				fm.scr.width, fm.scr.height, len(fm.frames), fm.frames[len(fm.frames)-1].GetTitle())
		}
	}
	topFrame := fm.frames[len(fm.frames)-1]

	// Update global status line context automatically
	if fm.StatusLine != nil {
		topic := ""
		// Priority: Focused item's help -> Frame's help -> Menu context
		if fm.MenuBar != nil && fm.MenuBar.Active {
			topic = "menu"
		} else {
			if fc, ok := topFrame.(FocusContainer); ok {
				if foc := fc.GetFocusedItem(); foc != nil && foc.GetHelp() != "" {
					topic = foc.GetHelp()
				}
			}
			if topic == "" {
				topic = topFrame.GetHelp()
			}
		}
		fm.StatusLine.UpdateContext(topic)
	}

	fm.refreshKeyBarState()

	// If the frame is "busy" (e.g., mass insertion in progress), skip drawing
	// and Flush to avoid flickering and save CPU.
	if !topFrame.IsBusy() {
		// This is exactly the "large multi-step redraw" the render lock
		// (f4#254) exists for: the frame stack, menu bar, key bar, status
		// line, toast and workspace chrome below are painted through many
		// separate ScreenBuf.Write/FillRect/ApplyColor calls. Lock defers
		// any actual flush to the backend until Unlock, at the bottom of
		// this block, so nothing -- not even a Flush called concurrently
		// from elsewhere while this composition is in progress -- can
		// observe or present a half-drawn intermediate frame while an
		// entire panel is toggled (e.g. Ctrl+O).
		fm.scr.Lock()
		defer fm.scr.Unlock()

		// Cleanup orphaned menus safely outside the frames iteration loop
		// to avoid "index out of range" during rendering.
		fm.cleanupOrphanedMenus()

		fm.scr.Graphics().BeginFrame()
		fm.scr.SetCursorVisible(false)
		fm.scr.ActivePalette = nil
		// By default, we use OverlayMode (Early Binding) for host UI elements.
		// Desktop and TerminalView will explicitly disable it during their render.
		fm.scr.SetOverlayMode(true)

		// 1. Находим "базовый" экран (первый непрозрачный, идя назад от активного)
		baseIdx := fm.ActiveIdx
		for baseIdx > 0 && fm.Screens[baseIdx].Transparent {
			baseIdx--
		}

		// If even the bottom screen of the painted stack is transparent,
		// nothing below will paint the background: clear the pending buffer
		// so cells vacated by moved frames do not leave stale content.
		if fm.Screens[baseIdx].Transparent {
			fm.scr.ClearBuf()
		}

		// 2. Отрисовываем стэк экранов от базового до текущего
		isTopFrame := func(sIdx int, frame Frame) bool {
			if sIdx != fm.ActiveIdx {
				return false
			}
			top := fm.GetActiveFrames(sIdx)
			return len(top) > 0 && top[len(top)-1] == frame
		}
		for sIdx := baseIdx; sIdx <= fm.ActiveIdx; sIdx++ {
			frames := fm.GetActiveFrames(sIdx)
			for _, frame := range frames {
				if frame.HasShadow() {
					x1, y1, x2, y2 := frame.GetPosition()
					isFullScreen := x1 <= 0 && y1 <= 0 && x2 >= fm.scr.width-1 && y2 >= fm.scr.height-1
					if !isFullScreen {
						fm.scr.ApplyShadow(x1+2, y2+1, x2+2, y2+1)
						fm.scr.ApplyShadow(x2+1, y1+1, x2+2, y2)
					}
				}
				frame.Show(fm.scr)
				if fm.AfterFrameShow != nil {
					fm.AfterFrameShow(fm.scr, frame)
				}

				// Only the topmost frame owns the caret. Frames are
				// painted bottom-up, and a frame under the top one has no
				// way of knowing something was pushed over it: it keeps
				// setting the screen cursor from its own state (an editor
				// at its caret, a panel at its command line). Normally the
				// frame above overwrites that with its own focused input
				// field, so nothing shows -- but a top frame whose focus
				// sits on a control with no caret of its own (a checkbox,
				// a button, a DropdownOnly combobox) overwrites nothing,
				// and the caret from below stays on screen, painted in
				// whatever the dialog is covering. See f4 issue #518.
				if !isTopFrame(sIdx, frame) {
					fm.scr.SetCursorVisible(false)
				}
			}
		}

		// Render Standard Global UI
		activeMenu := fm.GetActiveMenuBar()
		if activeMenu != nil && activeMenu.Active {
			activeMenu.Show(fm.scr)
			fm.scr.SetCursorVisible(false) // Hide underlying cursor when menu is active
		}
		if fm.KeyBar != nil {
			if fm.HideBars {
				// Hide rather than merely skip the drawing: an invisible bar
				// that still reports itself visible keeps eating clicks on
				// the bottom row in dispatchEvent.
				fm.KeyBar.Hide(fm.scr)
			} else {
				fm.KeyBar.Show(fm.scr)
			}
		}
		if fm.StatusLine != nil {
			fm.StatusLine.Show(fm.scr)
		}

		if fm.OnRender != nil {
			fm.OnRender(fm.scr)
		}
		fm.drawWorkspaceTabs()
		fm.drawWorkspaceCounter()

		// Draw the toast after the workspace tab bar so it overlays the top row
		// instead of being erased by drawWorkspaceTabs' FillRect.
		if fm.currentToast != nil {
			if time.Now().After(fm.currentToast.Expires) {
				fm.currentToast = nil
			} else {
				msg := " " + fm.currentToast.Message + " "
				attr := SetRGBBoth(0, 0xFFFFFF, 0x444444) // White on Dark Gray
				row := 0
				if fm.currentToast.Style.Attr != 0 {
					attr = fm.currentToast.Style.Attr
				}
				switch {
				case fm.currentToast.Style.Row < 0:
					row = fm.scr.height + fm.currentToast.Style.Row
				case fm.currentToast.Style.Row > 0:
					row = fm.currentToast.Style.Row
				}
				if row < 0 {
					row = 0
				} else if row >= fm.scr.height {
					row = fm.scr.height - 1
				}
				x := (fm.scr.width - runewidth.StringWidth(msg)) / 2
				if x < 0 {
					x = 0
				}
				fm.scr.Write(x, row, StringToCharInfo(msg, attr))
			}
		}

		fm.scr.Graphics().EndFrame()
		if semanticRenderer, ok := fm.scr.Renderer.(SemanticSceneRenderer); ok {
			suppressExport := false
			if suppressor, ok := fm.scr.Renderer.(SemanticSceneExportSuppressor); ok {
				suppressExport = suppressor.ConsumeSemanticSceneExportSuppression()
			}
			incrementalHandled := false
			if !suppressExport {
				if incremental, ok := fm.scr.Renderer.(SemanticSceneIncrementalRenderer); ok {
					incrementalHandled = incremental.SetSemanticSceneIncremental(&SemanticContext{
						Width: fm.scr.width, Height: fm.scr.height, ActiveScreen: fm.ActiveIdx,
					})
				}
			}
			if !suppressExport && !incrementalHandled {
				if benchmarkHooks != nil && benchmarkHooks.ExportBegin != nil {
					benchmarkHooks.ExportBegin()
				}
				scene := fm.ExportSemanticScene()
				if benchmarkHooks != nil && benchmarkHooks.ExportEnd != nil {
					benchmarkHooks.ExportEnd(scene)
				}
				semanticRenderer.SetSemanticScene(scene)
			}
		}

		// fm.scr.Unlock() (deferred above) delivers the fully composed
		// frame here.
	}
	renderPhaseDur := time.Since(renderPhaseStart)
	if renderPhaseDur > 10*time.Millisecond {
		DebugLog("FM_PERF: renderPhase took %v", renderPhaseDur)
	}
	frameManagerBenchmarkEvent("render.boundary.end",
		"generation", renderGeneration,
		"generationAfter", fm.redrawGeneration.Load(),
		"redrawQueueDepth", len(fm.RedrawChan),
		"result", "rendered")
}

// isDuplicateMouseMove filters backend motion notifications that do not change
// the pointer's cell position. Windows consoles can emit many such records
// while the pointer is stationary; treating the first one after a menu opens as
// hover would unexpectedly move the menu selection.
func (fm *frameManager) captureMousePress(frame Frame) {
	if menu, ok := fm.GetTopFrame().(*VMenu); ok && menu != frame && menu.mouseSelecting {
		if owner, ok := frame.(interface{ ReleaseMouseCapture() }); ok {
			owner.ReleaseMouseCapture()
		}
		fm.capturedFrame = nil
		return
	}
	fm.capturedFrame = frame
}

func (fm *frameManager) isDuplicateMouseMove(ev *vtinput.InputEvent) bool {
	if ev.Type != vtinput.MouseEventType {
		return false
	}

	x, y := int(ev.MouseX), int(ev.MouseY)
	isMove := ev.MouseEventFlags&vtinput.MouseMoved != 0
	duplicate := isMove && fm.mousePositionKnown && x == fm.lastMouseEventX && y == fm.lastMouseEventY && uint32(ev.ButtonState) == fm.lastMouseEventButtons
	fm.lastMouseEventX = x
	fm.lastMouseEventY = y
	fm.lastMouseEventButtons = uint32(ev.ButtonState)
	fm.mousePositionKnown = true
	return duplicate
}

func (fm *frameManager) dispatchEvent(ev *vtinput.InputEvent, is_injected bool) bool {
	return fm.dispatchEventWithPaste(ev, is_injected, nil)
}

func (fm *frameManager) dispatchEventWithPaste(ev *vtinput.InputEvent, is_injected bool, pasteText *string) (needsRender bool) {
	menuStateBefore := fm.semanticMenuInputState()
	fm.semanticMenuDeclared = false
	previousInputUpdateActive := fm.inputUpdateActive
	previousInputUnchanged := fm.inputUnchanged
	previousTransitionDeclared := fm.semanticTransitionDeclared
	fm.semanticTransitionDeclared = false
	fm.inputUpdateActive = true
	fm.inputUnchanged = false
	semanticInputUnchanged := false
	endSemanticUpdate := fm.beginSemanticSceneUpdate()
	defer func() {
		fm.finishSemanticMenuInput(menuStateBefore, ev)
		if !fm.publishSemanticSceneTransition(menuStateBefore) && fm.semanticTransitionDeclared {
			fm.HardRefresh()
		}
		fm.semanticTransitionDeclared = previousTransitionDeclared
		closedUnchanged := fm.finishDeclaredSemanticInputUnchanged(menuStateBefore)
		fm.inputUpdateActive = previousInputUpdateActive
		fm.inputUnchanged = previousInputUnchanged
		if closedUnchanged {
			needsRender = false
		} else {
			endSemanticUpdate(semanticInputUnchanged)
		}
	}()
	benchmarkHooks := InputEventBenchmarkHooks
	if benchmarkHooks != nil && benchmarkHooks.DispatchBegin != nil {
		benchmarkHooks.DispatchBegin(ev)
	}
	if benchmarkHooks != nil && benchmarkHooks.DispatchEnd != nil {
		defer benchmarkHooks.DispatchEnd(ev)
	}
	if fm.isDuplicateMouseMove(ev) {
		return false
	}
	fm.keyRepeat.observe(ev, is_injected)
	// Only streamed pastes span dispatches. QueuePaste delivers both marks
	// and all literal text to the frame within this one dispatch.
	if ev.Type == vtinput.PasteEventType && pasteText == nil {
		fm.pasting = ev.PasteStart
	}
	if ev.Type == vtinput.FocusEventType {
		// Only the host sends focus through here; workspace switches hand
		// it to frames directly. So this is the window's own focus.
		fm.windowUnfocused.Store(!ev.SetFocus)
		fm.wakeBlink()
	}
	// The keys of a paste are logged by the marks around them: a paste of a
	// megabyte is a million events, and formatting three log lines for each of
	// them took a quarter of the time of the loop (unxed/f4#2157).
	if !fm.pasting {
		DebugLog("FM_DISPATCH: Received event: %s", ev.String())
	}
	// Translator Tool: Ctrl+Alt+RightClick
	if ev.Type == vtinput.MouseEventType && ev.ButtonState == vtinput.RightmostButtonPressed && ev.KeyDown {
		ctrl := (ev.ControlKeyState & (vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed)) != 0
		alt := (ev.ControlKeyState & (vtinput.LeftAltPressed | vtinput.RightAltPressed)) != 0
		if ctrl && alt {
			mx, my := int(ev.MouseX), int(ev.MouseY)

			// Find the top-most frame under the mouse
			var hitFrame Frame
			for i := len(fm.frames) - 1; i >= 0; i-- {
				if fm.frames[i].HitTest(mx, my) {
					hitFrame = fm.frames[i]
					break
				}
			}

			if hitFrame != nil {
				var target UIElement
				if c, ok := hitFrame.(interface{ GetElementAt(x, y int) UIElement }); ok {
					target = c.GetElementAt(mx, my)
				}

				if target != nil {
					// 1. Extract text (using interfaces)
					text := ""
					if txtObj, ok := target.(interface{ GetText() string }); ok {
						text = txtObj.GetText()
					}

					// 2. Reverse lookup key
					key := ""
					if text != "" {
						key = ReverseLookup(text)
					}

					// 3. Build Help Context Stack
					var contexts []string
					if target.GetHelp() != "" {
						contexts = append(contexts, target.GetHelp())
					}
					owner := target.GetOwner()
					for owner != nil {
						if owner.GetHelp() != "" {
							contexts = append([]string{owner.GetHelp()}, contexts...) // Prepend
						}
						if obj, ok := owner.(interface{ GetOwner() CommandHandler }); ok {
							owner = obj.GetOwner()
						} else {
							break
						}
					}

					// 4. Format and copy to clipboard
					report := "--- f4 Translator Tool ---\n"
					if key != "" {
						report += fmt.Sprintf("Key:  %s\nText: %s\n", key, text)
					} else if text != "" {
						report += fmt.Sprintf("Key:  <HARDCODED>\nText: %s\n", text)
					} else {
						report += "Key:  <NO TEXT>\n"
					}

					ctxStr := "None"
					if len(contexts) > 0 {
						ctxStr = strings.Join(contexts, " -> ")
					}
					report += fmt.Sprintf("Help Context: %s\n", ctxStr)

					SetClipboard(report)
					ShowToast("Translator info copied to clipboard", 3*time.Second)
					return true // Consume event
				}
			}
		}
	}
	RecordEvent(ev.String())
	if ev.Type == vtinput.Far2lEventType {
		DebugLog("FM_DISPATCH: Processing Far2l event: cmd=%q", ev.Far2lCommand)
		if ev.Far2lCommand == "ok" {
			DebugLog("FM_DISPATCH: Far2l extensions successfully negotiated with host")
			fm.far2lNegotiated.Store(true)
			fm.far2lEnabled.Store(true)
			// A screen may have asked for its graphics protocol before the
			// asynchronous far2l acknowledgement arrived. Switch it now so
			// image viewers do not retain the initial GraphicsNone/kitty choice.
			if fm.scr != nil {
				fm.scr.Graphics().SetProtocol(GraphicsFar2l)
			}
			return true
		}
		if ev.Far2lCommand == "reply" {
			DebugLog("FM_DISPATCH: Processing Far2l reply...")
			stk := vtinput.Far2lStack(ev.Far2lData)
			id := stk.PopU8()
			fm.far2lMu.Lock()
			if fm.pendingFar2l != nil {
				if ch, ok := fm.pendingFar2l[id]; ok {
					ch <- &stk
					delete(fm.pendingFar2l, id)
				}
			}
			fm.far2lMu.Unlock()
			return true
		}

		// Interaction requests (from remote terminal to app) are handled by the active frame
		// (usually PanelsFrame) which manages the terminal view.
	}

	if len(fm.frames) == 0 {
		return true
	}

	fm.markMultiClick(ev, time.Now())

	topFrame := fm.frames[len(fm.frames)-1]
	activeMenu := fm.GetActiveMenuBar()
	if ev.Type == vtinput.KeyEventType && ev.VirtualKeyCode == vtinput.VK_TAB {
		frameManagerBenchmarkEvent("input.route",
			"keyDown", ev.KeyDown, "topType", int(topFrame.GetType()),
			"topTitle", topFrame.GetTitle(), "stackDepth", len(fm.frames),
			"menuBarActive", activeMenu != nil && activeMenu.Active)
	}
	// Track input for XLat transliteration
	if ev.Type == vtinput.KeyEventType && ev.KeyDown && ev.Char != 0 {
		GlobalXlator.Track(ev.Char)
	}

	// Update KeyBar modifiers automatically if present.
	// Reset modifiers to a clean state on FocusEvents to prevent modifiers
	// from getting stuck during focus transitions (such as system layout switching).
	//
	// Only a modifier key's own event may light a row up (LatchModifiers);
	// every other event may only put one out (SetModifiers). A terminal
	// without key release reporting delivers Shift+F1 as one F1 keypress
	// carrying the Shift bit and says nothing at all when Shift is let go, so
	// a row lit from that bit would never be put out again. See the
	// SetModifiers comment and f4 issue #983.
	if fm.KeyBar != nil {
		if ev.Type == vtinput.FocusEventType {
			fm.KeyBar.LatchModifiers(false, false, false)
		} else {
			shift := (ev.ControlKeyState & vtinput.ShiftPressed) != 0
			ctrl := (ev.ControlKeyState & (vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed)) != 0
			alt := (ev.ControlKeyState & (vtinput.LeftAltPressed | vtinput.RightAltPressed)) != 0

			// Workaround for X11/macOS where the event's modifier state reflects the
			// logical state *prior* to the keypress/keyrelease of the modifier itself:
			// the modifier the event is about comes from KeyDown, its companions
			// from the reported state.
			switch {
			case ev.Type != vtinput.KeyEventType:
				fm.KeyBar.SetModifiers(shift, ctrl, alt)
			case ev.VirtualKeyCode == vtinput.VK_SHIFT || ev.VirtualKeyCode == vtinput.VK_LSHIFT || ev.VirtualKeyCode == vtinput.VK_RSHIFT:
				fm.KeyBar.LatchModifiers(ev.KeyDown, ctrl, alt)
			case ev.VirtualKeyCode == vtinput.VK_CONTROL || ev.VirtualKeyCode == vtinput.VK_LCONTROL || ev.VirtualKeyCode == vtinput.VK_RCONTROL:
				fm.KeyBar.LatchModifiers(shift, ev.KeyDown, alt)
			case ev.VirtualKeyCode == vtinput.VK_MENU || ev.VirtualKeyCode == vtinput.VK_LMENU || ev.VirtualKeyCode == vtinput.VK_RMENU:
				fm.KeyBar.LatchModifiers(shift, ctrl, ev.KeyDown)
			default:
				fm.KeyBar.SetModifiers(shift, ctrl, alt)
			}
		}
	}

	// The queued start mark passes through the filter, but dispatchFramePaste
	// sends the closing mark directly to the frame. Balance the filter too,
	// even if it consumes the start or the target frame goes away.
	if pasteText != nil && !is_injected && fm.EventFilter != nil {
		defer fm.EventFilter(&vtinput.InputEvent{Type: vtinput.PasteEventType, InputSource: ev.InputSource})
	}
	// User-defined filter has first say
	if !is_injected && fm.EventFilter != nil && fm.EventFilter(ev) {
		DebugLog("FM_DISPATCH: Event CONSUMED by EventFilter (Macro?).")
		// A macro/filter may mutate arbitrary application state, so it never
		// inherits the release-tail proof from an earlier menu gesture. Preserve,
		// however, an explicit PushMenu declaration made by the action in this
		// transaction: PushMenu is the caller's contract that the popup/global
		// chrome is the complete presentation mutation. Plain Push remains
		// conservative because semanticMenuDeclared was reset at dispatch start.
		fm.clearSemanticMenuTail()
		// Filters may execute actions that close a frame. Preserve the normal
		// end-of-dispatch cleanup even though the event itself is consumed.
		fm.cleanupDoneFrames()
		return true
	}

	// Track Ctrl state for Switcher logic
	if ev.Type == vtinput.FocusEventType && !ev.SetFocus {
		// A GUI backend may lose the modifier key release together with
		// keyboard focus. Clear the manager-side state as well as the backend
		// tracker, otherwise the transient workspace UI can remain visible
		// until an unrelated key event arrives.
		wasTabsVisible := fm.workspaceTabsVisible()
		fm.ctrlPressed = false
		fm.workspaceTabPreview = false
		fm.syncTransientWorkspaceTabs(wasTabsVisible)
	} else if ev.Type == vtinput.KeyEventType {
		wasCtrlPressed := fm.ctrlPressed
		wasTabsVisible := fm.transientWorkspaceStripShown()
		ctrl := (ev.ControlKeyState & (vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed)) != 0
		if ev.VirtualKeyCode == vtinput.VK_CONTROL || ev.VirtualKeyCode == vtinput.VK_LCONTROL || ev.VirtualKeyCode == vtinput.VK_RCONTROL {
			ctrl = ev.KeyDown
		}
		fm.ctrlPressed = ctrl
		if wasCtrlPressed != fm.ctrlPressed && fm.transientWorkspaceTabMode() {
			if !fm.ctrlPressed {
				fm.workspaceTabPreview = false
			}
			fm.syncTransientWorkspaceTabs(wasTabsVisible)
		}

		// Commit Switcher selection on Ctrl release
		if !fm.ctrlPressed && fm.switcherMenu != nil {
			if !fm.switcherMenu.IsDone() {
				idx := fm.switcherMenu.SelectPos
				if idx >= 0 && idx < len(fm.switcherMenu.Items) {
					userData := fm.switcherMenu.Items[idx].UserData.(int)
					fm.switcherMenu.Close()
					fm.SwitchScreen(userData)
				}
			}
			fm.switcherMenu = nil
		}
	}

	// --- Menu Interception ---
	if ev.Type == vtinput.KeyEventType && ev.KeyDown {

		if !fm.pasting {
			DebugLog("INPUT: KeyPress VK=%s Char=%d (Stack: %d frames, ActiveIdx: %d)", vtinput.VKString(ev.VirtualKeyCode), ev.Char, len(fm.frames), fm.ActiveIdx)
		}

		// 1. If Menu is Active, it has priority.
		// We allow it even if topFrame is modal, provided topFrame IS the menu itself
		// or the frame that owns the menu.
		isMenuRelated := topFrame.GetType() == TypeMenu || topFrame.GetMenuBar() == activeMenu
		if activeMenu != nil && activeMenu.Active && (!topFrame.IsModal() || isMenuRelated) {
			// Exception: if a VMenu is open, it MUST handle navigation keys
			if fm.GetTopFrameType() == TypeMenu {
				menuFrame := fm.frames[len(fm.frames)-1]
				if menuFrame.ProcessKey(ev) {
					if menuFrame.IsDone() {
						fm.RemoveFrame(menuFrame)
					}
					return true
				}
			}
			// Otherwise, MenuBar processes keys (Arrows, Esc, Hotkeys)
			if ev.VirtualKeyCode == vtinput.VK_ESCAPE || ev.VirtualKeyCode == vtinput.VK_F10 {
				activeMenu.Active = false
				fm.declareSemanticMenuState()
				return true
			}
			if activeMenu.ProcessKey(ev) {
				return true
			}
			return true // Don't pass keys to background frames when menu is active
		}
	} else if ev.Type == vtinput.KeyEventType && !ev.KeyDown {
		if !fm.pasting {
			DebugLog("INPUT: KeyRelease VK=%s Char=%d (Stack: %d frames, ActiveIdx: %d)", vtinput.VKString(ev.VirtualKeyCode), ev.Char, len(fm.frames), fm.ActiveIdx)
		}
	}

	// Page keys also have frame-local meanings. Once application bindings
	// and menus have declined them, switch tabs before the frame consumes them.
	if !ev.TextInput && ev.Type == vtinput.KeyEventType && ev.KeyDown && fm.ctrlPressed &&
		(ev.VirtualKeyCode == vtinput.VK_PRIOR || ev.VirtualKeyCode == vtinput.VK_NEXT) &&
		ev.ControlKeyState&(vtinput.ShiftPressed|vtinput.LeftAltPressed|vtinput.RightAltPressed) == 0 &&
		fm.WorkspacePageKeysActive() && fm.cycleWorkspace(ev.VirtualKeyCode == vtinput.VK_NEXT) {
		return true
	}

	// Alt+digit selects the displayed number (0 selects 10).
	// In the transient Ctrl-only tab-bar mode, Ctrl+Alt+digit does the
	// same: Ctrl is already being held to reveal the bar, so requiring its
	// release before choosing a tab would make the visible shortcuts awkward.
	// Menus retain priority above, and a missing number falls through so
	// applications and terminals can keep using that combination.
	if fm.WorkspaceAltNumberSwitch && !ev.TextInput && ev.Type == vtinput.KeyEventType && ev.KeyDown &&
		ev.VirtualKeyCode >= vtinput.VK_0 && ev.VirtualKeyCode <= vtinput.VK_9 {
		mods := ev.ControlKeyState & (vtinput.LeftAltPressed | vtinput.RightAltPressed |
			vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed | vtinput.ShiftPressed)
		alt := mods&(vtinput.LeftAltPressed|vtinput.RightAltPressed) != 0
		ctrl := mods&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed) != 0
		shift := mods&vtinput.ShiftPressed != 0
		validModifiers := alt && !shift && (!ctrl || fm.transientWorkspaceTabMode())
		if validModifiers {
			number := int(ev.VirtualKeyCode - vtinput.VK_0)
			if number == 0 {
				number = 10
			}
			if fm.switchScreenNumber(number) {
				return true
			}
		}
	}

	// 3. Regular Dispatch (MDI Hit-Testing)
	handled := false
	titleHoverChanged := false

	if ev.Type == vtinput.KeyEventType || ev.Type == vtinput.PasteEventType || ev.Type == vtinput.FocusEventType {
		if pasteText != nil {
			handled = dispatchFramePaste(topFrame, *pasteText)
		} else {
			handled = topFrame.ProcessKey(ev)
		}
		if handled && ev.Type == vtinput.KeyEventType && !ev.KeyDown {
			// Custom key-up handlers are outside VMenu's bounded presentation
			// contract even when this release followed a direct menu gesture.
			fm.clearSemanticMenuTail()
		}
		if !handled && ev.Type == vtinput.KeyEventType &&
			semanticMenuModifierForKey(ev.VirtualKeyCode) != 0 {
			// Physical chords arrive as separate modifier events. An unhandled
			// modifier changes only bounded global chrome; publishing it directly
			// keeps the later PushMenu gesture in the same safe scene revision.
			fm.declareSemanticMenuState()
		}
		if !fm.pasting {
			DebugLog("FM_DISPATCH: TopFrame.ProcessKey handled=%v", handled)
		}
	} else if ev.Type == vtinput.MouseEventType {
		mx, my := int(ev.MouseX), int(ev.MouseY)
		if ev.MouseEventFlags&vtinput.MouseMoved != 0 {
			hoveredFrame := -1
			for i := len(fm.frames) - 1; i >= 0; i-- {
				if fm.frames[i].HitTest(mx, my) {
					hoveredFrame = i
					break
				}
			}
			for i, frame := range fm.frames {
				if hover, ok := frame.(interface{ updateTitleButtonHover(int, int) bool }); ok {
					hx, hy := -1, -1
					if i == hoveredFrame {
						hx, hy = mx, my
					}
					titleHoverChanged = hover.updateTitleButtonHover(hx, hy) || titleHoverChanged
				}
			}
		}
		if ev.ButtonState != 0 || ev.WheelDirection != 0 {
			DebugLog("FM: Mouse Event at (%d,%d) State:%X Wheel:%d", mx, my, ev.ButtonState, ev.WheelDirection)
		}
		// Workspace-tab dragging is global capture: once a press starts on a
		// tab, no part of the held gesture may leak into a frame or menu. Handle
		// it before bounds checks so releasing outside the window still clears
		// the capture.
		if fm.processWorkspaceTabDrag(ev, mx) {
			return true
		}
		// Menus opened on mouse-down own the rest of that gesture, even
		// outside their bounds. A menu-bar drag can cross top-level items.
		if activeMenu != nil && activeMenu.mouseSelecting {
			if IsMouseRelease(ev) {
				activeMenu.mouseSelecting = false
			}
			if activeMenu.HitTest(mx, my) && !IsMouseRelease(ev) {
				activeMenu.ProcessMouse(ev)
				if menu, ok := fm.GetTopFrame().(*VMenu); ok {
					menu.BeginMouseSelection()
				}
				return true
			}
			if menu, ok := fm.GetTopFrame().(*VMenu); ok {
				menu.BeginMouseSelection()
				menu.ProcessMouse(ev)
				if menu.IsDone() {
					fm.RemoveFrame(menu)
				}
			}
			return true
		}
		if menu, ok := fm.GetTopFrame().(*VMenu); ok && menu.mouseSelecting {
			menu.ProcessMouse(ev)
			if menu.IsDone() {
				fm.RemoveFrame(menu)
			}
			return true
		}

		if fm.capturedFrame == nil && (mx < -1 || my < -1) {
			return true
		}
		if fm.capturedFrame == nil && fm.scr != nil && fm.scr.width > 0 && fm.scr.height > 0 {
			if mx > fm.scr.width || my > fm.scr.height {
				return true
			}
		}

		// 3.1. Active Mouse Capture (Dragging/Resizing)
		if fm.capturedFrame != nil {
			handled = fm.capturedFrame.ProcessMouse(ev)
			// A release is !KeyDown, not an empty ButtonState. The SGR mouse
			// report names the button that was let go, so vtinput hands the
			// release on with that button still in ButtonState; reading the
			// release out of ButtonState alone therefore never sees one, and
			// the capture is held forever. That is fatal where a tap is the
			// only input there is: the first tap captures, and nothing but a
			// wheel event -- which carries no button at all -- lets go again.
			if IsMouseRelease(ev) {
				fm.capturedFrame = nil // Release capture
			}
		} else {
			if my == 0 && ev.KeyDown && ev.ButtonState&vtinput.FromLeft2ndButtonPressed != 0 {
				for _, hit := range fm.workspaceTabHits {
					if mx >= hit.x1 && mx <= hit.x2 {
						fm.CloseScreen(hit.index)
						return true
					}
				}
			}
			// 3.1.2. Hit test for workspace counter [current/total] and tabs.
			if len(fm.Screens) > 1 && my == 0 {
				indicatorLen := runewidth.StringWidth(fm.workspaceCounterText())
				if mx >= fm.scr.width-indicatorLen && mx < fm.scr.width {
					if ev.ButtonState == vtinput.FromLeft1stButtonPressed && ev.KeyDown {
						fm.showScreensMenu()
						return true
					}
				}
			}
			if my == 0 && ev.ButtonState == vtinput.FromLeft1stButtonPressed && ev.KeyDown {
				if mx == fm.workspaceNewTabX {
					fm.EmitCommand(CmResize, "fork")
					return true
				}
				for _, hit := range fm.workspaceTabHits {
					if mx >= hit.x1 && mx <= hit.x2 {
						fm.workspaceTabDrag = fm.Screens[hit.index]
						fm.workspaceTabDragHits = append(fm.workspaceTabDragHits[:0], fm.workspaceTabHits...)
						if hit.index == fm.ActiveIdx {
							fm.switchPreviousScreen()
						} else {
							fm.SwitchScreen(hit.index)
						}
						return true
					}
				}
			}
			// 3.1.5. Global UI components hit-testing (MenuBar, KeyBar)
			if fm.KeyBar != nil && fm.KeyBar.IsVisible() && fm.KeyBar.HitTest(mx, my) {
				if fm.KeyBar.ProcessMouse(ev) {
					return true
				}
			}
			canActivateMenu := !topFrame.IsModal() || topFrame.GetType() == TypeMenu || topFrame.GetMenuBar() == activeMenu
			if activeMenu != nil && canActivateMenu && activeMenu.HitTest(mx, my) {
				if activeMenu.ProcessMouse(ev) {
					return true
				}
			}

			// 3.2. Mouse Hit-Testing: check frames from top to bottom
			for i := len(fm.frames) - 1; i >= 0; i-- {
				f := fm.frames[i]

				// Desktop always gets mouse if nothing above it handled it
				if f.GetType() == TypeDesktop {
					handled = f.ProcessMouse(ev)
					if handled && IsMousePress(ev) {
						fm.captureMousePress(f)
					}
					break
				}

				// Account for shadow dimensions in the hit test (+2 X, +1 Y)
				x1, y1, x2, y2 := f.GetPosition()
				hitShadow := f.HasShadow() && mx >= x1 && mx <= x2+2 && my >= y1 && my <= y2+1

				if f.HitTest(mx, my) || hitShadow {
					if i != len(fm.frames)-1 {
						DebugLog("FM: Mouse hit background frame %d (type %d), requesting focus.", i, f.GetType())
						// Try to bring it to front before passing the event
						if fm.RequestFocus(f) {
							handled = f.ProcessMouse(ev)
						}
					} else {
						handled = f.ProcessMouse(ev)
					}

					// If a frame handled a click, it captures the mouse until release
					if handled && IsMousePress(ev) {
						fm.captureMousePress(f)
					}

					// If the frame is modal, it eats the click even if it didn't handle it
					// (to prevent clicking on windows behind it)
					if f.IsModal() || handled {
						break
					}
				}

				if f.IsModal() {
					// A modal dialog owns wheel input even when the pointer is
					// outside its frame. Dialogs can use it for global actions
					// such as opening an input-history list; outside clicks keep
					// their existing cancel/ignore behavior below.
					if ev.WheelDirection != 0 {
						f.ProcessMouse(ev)
						break
					}
					// A frame that opts out swallows the click: nothing
					// behind it is reachable, and nothing is cancelled.
					if oc, ok := f.(interface{ IsOutsideClickIgnored() bool }); ok && oc.IsOutsideClickIgnored() {
						break
					}
					// Logic for clicking OUTSIDE of a modal frame:
					// LMB -> ESC (cancel).
					// RMB -> ENTER (confirm the default action) for a
					//        regular dialog, but ESC for a menu — an
					//        outside click on a drop-down / context
					//        menu should dismiss, not silently activate
					//        whichever row happens to be under the
					//        cursor (typically the first item, e.g.
					//        "Other panel" for f4's drive menu — the
					//        exact symptom reported in unxed/f4#396).
					if IsMousePress(ev) {
						if menu, ok := f.(*VMenu); ok {
							menu.CloseChain()
							break
						}
						if ev.ButtonState == vtinput.FromLeft1stButtonPressed {
							f.ProcessKey(&vtinput.InputEvent{
								Type:           vtinput.KeyEventType,
								KeyDown:        true,
								VirtualKeyCode: vtinput.VK_ESCAPE,
							})
						} else if ev.ButtonState == vtinput.RightmostButtonPressed {
							vk := uint16(vtinput.VK_RETURN)
							if f.GetType() == TypeMenu {
								vk = vtinput.VK_ESCAPE
							}
							f.ProcessKey(&vtinput.InputEvent{
								Type:           vtinput.KeyEventType,
								KeyDown:        true,
								VirtualKeyCode: vk,
							})
						}
					}
					break
				}
			}
		}
	}

	// 3. Fallbacks (F9, Alt+Hotkey, Global Shortcuts) if top frame didn't want the key
	if !handled && !ev.TextInput && ev.Type == vtinput.KeyEventType && ev.KeyDown {

		// Workspace cycling (Ctrl+Tab / Ctrl+Shift+Tab).
		if ev.VirtualKeyCode == vtinput.VK_TAB && (fm.ctrlPressed || fm.switcherMenu != nil) {
			shift := (ev.ControlKeyState & vtinput.ShiftPressed) != 0
			if fm.cycleWorkspace(!shift) {
				return true
			}
		}
		// Screen Dump (Ctrl+Shift+P)
		if ev.VirtualKeyCode == 'P' && fm.ctrlPressed && (ev.ControlKeyState&vtinput.ShiftPressed) != 0 {
			home, _ := os.UserHomeDir()
			if home != "" {
				dumpPath := filepath.Join(home, "vtui.screen.log")
				f, err := os.Create(dumpPath)
				if err == nil {
					fm.scr.Dump(f)
					f.Close()
					DebugLog("FM: Screen dump saved to %s", dumpPath)
				}
			}
			return true
		}

		// Ctrl+N - Fork Active Frame into new Screen
		if ev.VirtualKeyCode == vtinput.VK_N && fm.ctrlPressed {
			fm.Flash()
			// We need a way to clone the top-level frame.
			// For now, let's trigger a Command that Panels can handle.
			fm.EmitCommand(CmResize, "fork") // Temporary hack or use specialized Command
			return true
		}

		// Ctrl+W - Close Active Screen
		if ev.VirtualKeyCode == vtinput.VK_W && fm.ctrlPressed {
			fm.Flash()
			fm.CloseActiveScreen()
			return true
		}

		// F12 - Screens Menu (Window List)
		// We must ignore NumLock, CapsLock, and EnhancedKey flags
		modifierMask := vtinput.ControlKeyState(vtinput.LeftAltPressed | vtinput.RightAltPressed | vtinput.LeftCtrlPressed | vtinput.RightCtrlPressed | vtinput.ShiftPressed)
		if ev.VirtualKeyCode == vtinput.VK_F1 && (ev.ControlKeyState&modifierMask) == 0 {
			DebugLog("FM: F1 triggered Help for topic context.")
			topic := topFrame.GetHelp()
			if fc, ok := topFrame.(FocusContainer); ok {
				if foc := fc.GetFocusedItem(); foc != nil && foc.GetHelp() != "" {
					topic = foc.GetHelp()
				}
			}
			if topic == "" {
				topic = "Contents"
			}
			if topic != "" && GlobalHelpEngine != nil {
				hv := NewHelpView(GlobalHelpEngine, topic)
				fm.Push(hv)
				return true
			}
		}
		if ev.VirtualKeyCode == vtinput.VK_F12 && (ev.ControlKeyState&modifierMask) == 0 {
			if fm.GetTopFrameType() != TypeMenu {
				fm.showScreensMenu()
				return true
			}
		}

		// Allow F9 if not modal, OR if the modal frame itself has a menu
		canActivateMenu := !topFrame.IsModal() || topFrame.GetType() == TypeMenu || topFrame.GetMenuBar() != nil
		if ev.VirtualKeyCode == vtinput.VK_F9 {
			if activeMenu == nil {
				DebugLog("FM: F9 pressed but activeMenu is NIL")
			} else if activeMenu.Active {
				DebugLog("FM: F9 pressed but Menu is already active")
			} else if !canActivateMenu {
				DebugLog("FM: F9 pressed but Menu activation blocked by modal frame")
			} else {
				DebugLog("FM: F9 accepted, activating menu")
				activeMenu.Active = true
				if len(activeMenu.Items) > 0 {
					// Editor and viewer menus are rebuilt by far2l-style F9
					// handlers with File selected. Keep that policy out of
					// vtui's concrete frame types by using a tiny optional hook.
					if resetter, ok := topFrame.(interface{ ResetMenuForF9() }); ok {
						resetter.ResetMenuForF9()
					}
					if activeMenu.SelectPos < 0 || activeMenu.SelectPos >= len(activeMenu.Items) {
						activeMenu.SelectPos = 0
					}
					activeMenu.ActivateSubMenu(activeMenu.SelectPos)
				}
				return true
			}
		}
		if activeMenu != nil && !activeMenu.Active && canActivateMenu {
			alt := (ev.ControlKeyState & (vtinput.LeftAltPressed | vtinput.RightAltPressed)) != 0
			if alt && ev.Char != 0 {
				if activeMenu.ProcessKey(ev) {
					return true
				}
				DebugLog("FM: Hotkey Alt+%c matched MenuBar item.", ev.Char)
			}
		}
	}

	// A non-modifier release which no frame handled has no application-level
	// effect. Mark that exact case as unchanged so it cannot invalidate a
	// compact update sent by the matching key-down earlier in the drained batch.
	// Modifier releases are excluded because Ctrl release can commit a workspace
	// switch; handled key-up callbacks retain the conservative full fallback.
	if ev.Type == vtinput.KeyEventType && !ev.KeyDown && !handled &&
		semanticMenuModifierForKey(ev.VirtualKeyCode) == 0 {
		semanticInputUnchanged = true
	}

	// 4. Cleanup: Remove all frames that are marked as done.
	fm.cleanupDoneFrames()
	if titleHoverChanged {
		fm.Redraw()
	}
	return true
}

func (fm *frameManager) markMultiClick(ev *vtinput.InputEvent, now time.Time) {
	if ev.Type != vtinput.MouseEventType || ev.ButtonState == 0 || !ev.KeyDown || ev.MouseEventFlags&vtinput.MouseMoved != 0 {
		return
	}

	sameClick := ev.ButtonState == fm.lastMouseButton &&
		int(ev.MouseX) == fm.lastMouseX && int(ev.MouseY) == fm.lastMouseY &&
		now.Sub(fm.lastMouseClickTime) < 400*time.Millisecond
	if sameClick {
		fm.lastMouseClickCount++
	} else {
		fm.lastMouseClickCount = 1
	}

	fm.lastMouseButton = ev.ButtonState
	fm.lastMouseX = int(ev.MouseX)
	fm.lastMouseY = int(ev.MouseY)
	fm.lastMouseClickTime = now

	switch fm.lastMouseClickCount {
	case 2:
		ev.MouseEventFlags |= vtinput.DoubleClick
		DebugLog("FM: DoubleClick generated at (%d,%d)", ev.MouseX, ev.MouseY)
	case 3:
		ev.MouseEventFlags &^= vtinput.DoubleClick
		ev.MouseEventFlags |= TripleClick
		fm.lastMouseClickCount = 0
		DebugLog("FM: TripleClick generated at (%d,%d)", ev.MouseX, ev.MouseY)
	}
}

func (fm *frameManager) isGUI() bool {
	if ActiveBackend() != "" {
		return true
	}
	if fm.scr != nil && fm.scr.Renderer != nil {
		switch fm.scr.Renderer.(type) {
		case *AnsiRenderer, *Win32ConsoleRenderer:
			return false
		default:
			return true
		}
	}
	return false
}

// pasteRenderGap is the longest the screen stays as it was while the keys of a
// paste are still coming.
const pasteRenderGap = 50 * time.Millisecond

// shouldDeferRender reports whether the redraw can wait for input that is
// already queued, while keeping the last drawing no older than pasteRenderGap.
// This batches bracketed-paste characters (docs/FAR2L_COMPAT.md, B-01) and
// drains a held-key backlog without rendering a potentially slow frame for
// every repeat. Drawing after every character of a paste made a 100 KiB paste
// into f4's command line take 16 seconds (unxed/f4#2157).
func (fm *frameManager) shouldDeferRender(now time.Time) bool {
	inputBurst := fm.pasting || fm.keyRepeat.lastDownKnown
	return inputBurst && len(fm.EventChan) > 0 && now.Sub(fm.lastRender) < pasteRenderGap
}
