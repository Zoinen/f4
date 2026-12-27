package fileops

import (
	"context"
	"errors"
	"fmt"
	"github.com/unxed/f4/internal/popupkeys"
	"strings"
	"sync"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/internal/toast"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

type OpPrecondition struct {
	Vfs   vfs.VFS
	Path  string
	MTime time.Time
	Size  int64
	IsDir bool
}

type TaskReporter interface {
	UpdateScan(currentPath string, files, dirs int64)
	UpdateTransfer(action string, filename string, currentPct int, totalText string, totalPct int, speedText string)
	IsCancelled() bool
}

type DialogReporter struct {
	dlg       *FileOpProgressDialog
	scheduler *dialogProgressScheduler
}

const dialogProgressUpdateInterval = 100 * time.Millisecond

type dialogProgressUpdateKind uint8

const (
	dialogProgressScan dialogProgressUpdateKind = iota + 1
	dialogProgressTransfer
)

type dialogProgressUpdate struct {
	kind dialogProgressUpdateKind

	currentPath string
	files       int64
	dirs        int64

	action     string
	filename   string
	currentPct int
	totalText  string
	totalPct   int
	speedText  string
}

// dialogProgressScheduler keeps progress updates lossless from the worker's
// perspective while limiting UI work to one latest-state update per interval.
// This matters especially for archive extraction with many small files: the
// worker can report thousands of intermediate states, but rendering every one
// of them starves keyboard events and makes the UI queue grow without bound.
type dialogProgressScheduler struct {
	mu        sync.Mutex
	latest    dialogProgressUpdate
	dirty     bool
	scheduled bool
	stopped   bool
	post      func(func())
	schedule  func(time.Duration, func())
	interval  time.Duration
	apply     func(dialogProgressUpdate)
}

func newDialogProgressScheduler(post func(func()), schedule func(time.Duration, func()), interval time.Duration, apply func(dialogProgressUpdate)) *dialogProgressScheduler {
	return &dialogProgressScheduler{
		post:     post,
		schedule: schedule,
		interval: interval,
		apply:    apply,
	}
}

func (s *dialogProgressScheduler) request(update dialogProgressUpdate) {
	s.mu.Lock()
	if s.stopped {
		s.mu.Unlock()
		return
	}
	s.latest = update
	s.dirty = true
	if s.scheduled {
		s.mu.Unlock()
		return
	}
	s.scheduled = true
	s.dirty = false
	s.mu.Unlock()

	s.post(s.run)
}

func (s *dialogProgressScheduler) run() {
	s.mu.Lock()
	update := s.latest
	s.mu.Unlock()
	s.apply(update)

	s.schedule(s.interval, func() {
		s.mu.Lock()
		if s.stopped || !s.dirty {
			s.scheduled = false
			s.mu.Unlock()
			return
		}
		s.dirty = false
		s.mu.Unlock()
		s.post(s.run)
	})
}

func (s *dialogProgressScheduler) stop() {
	s.mu.Lock()
	s.stopped = true
	s.dirty = false
	s.mu.Unlock()
}

func NewDialogReporter(dlg *FileOpProgressDialog) *DialogReporter {
	r := &DialogReporter{dlg: dlg}
	// Taken once, here, rather than inside the closures below. The scheduler
	// posts and redraws from a timer goroutine that keeps running for as long
	// as the operation does, and reading the global from there races anything
	// that reassigns vtui.FrameManager meanwhile -- in the tests, the next
	// test's swapFrameManager, including the one in its cleanup.
	frames := vtui.FrameManager
	r.scheduler = newDialogProgressScheduler(
		func(task func()) { frames.PostTask(task) },
		func(delay time.Duration, task func()) { time.AfterFunc(delay, task) },
		dialogProgressUpdateInterval,
		func(update dialogProgressUpdate) {
			if r.dlg.IsDone() {
				return
			}
			switch update.kind {
			case dialogProgressScan:
				r.dlg.UpdateScan(update.currentPath, update.files, update.dirs)
			case dialogProgressTransfer:
				r.dlg.UpdateTransfer(update.action, update.filename, update.currentPct, update.totalText, update.totalPct, update.speedText)
			}
			frames.Redraw()
		},
	)
	return r
}

func (r *DialogReporter) UpdateScan(currentPath string, files, dirs int64) {
	r.scheduler.request(dialogProgressUpdate{
		kind:        dialogProgressScan,
		currentPath: currentPath,
		files:       files,
		dirs:        dirs,
	})
}

func (r *DialogReporter) UpdateTransfer(action, filename string, currentPct int, totalText string, totalPct int, speedText string) {
	r.scheduler.request(dialogProgressUpdate{
		kind:       dialogProgressTransfer,
		action:     action,
		filename:   filename,
		currentPct: currentPct,
		totalText:  totalText,
		totalPct:   totalPct,
		speedText:  speedText,
	})
}

func (r *DialogReporter) Stop() {
	r.scheduler.stop()
}

func (r *DialogReporter) IsCancelled() bool {
	return r.dlg.IsDone()
}

type DummyReporter struct{}

func (r *DummyReporter) UpdateScan(currentPath string, files, dirs int64) {}
func (r *DummyReporter) UpdateTransfer(action, filename string, currentPct int, totalText string, totalPct int, speedText string) {
}
func (r *DummyReporter) IsCancelled() bool { return false }

type QueueTask struct {
	Mu              sync.Mutex
	ID              int
	Type            string
	Desc            string
	compactDesc     string // Optional fixed-width description for the terminal table.
	State           string // Queued, Starting, Scanning, Running, Pausing, Paused, Cancelling, Done, Error, Cancelled
	Action          string
	CurrentProgress int
	Progress        int
	TotalText       string
	Elapsed         string
	ETA             string
	Speed           string
	CurrentFile     string
	ErrorMsg        error

	Preconditions []OpPrecondition
	ResKeys       []string
	// Paths are what the task reads or writes. A small task whose paths do
	// not meet those of the running tasks starts without waiting for its
	// resource keys (f4#1894); a task with no paths is taken to touch all.
	Paths []string

	Run         func(ctx context.Context, reporter TaskReporter, anchor vtui.Frame) error
	OpenDetails func(anchor vtui.Frame)
	Finalize    func()
	OnComplete  func()

	ctx    context.Context
	cancel context.CancelFunc
	// queuedFinalizing distinguishes a queued task whose asynchronous teardown
	// is already scheduled from a running task in the ordinary Cancelling state.
	queuedFinalizing bool

	pauseWait   chan struct{}
	resumeState string

	completionOnce sync.Once
	finalizeOnce   sync.Once
	frameManager   *vtui.FrameManagerType

	// bypass is set, under the manager's Mu, on a small task started while
	// its resource keys were taken: it holds no keys and releases none.
	bypass bool
}

func (t *QueueTask) finalize() {
	if t == nil {
		return
	}
	t.finalizeOnce.Do(func() {
		if t.Finalize != nil {
			t.Finalize()
		}
	})
}

func (t *QueueTask) UpdateScan(currentPath string, files, dirs int64) {
	if t.IsCancelled() {
		return
	}
	t.Mu.Lock()
	if QueueTaskTerminal(t.State) || t.State == "Cancelling" {
		vtui.DebugLog("QUEUE_DEBUG: UpdateScan ignored for Task %d (State: %s)", t.ID, t.State)
		t.Mu.Unlock()
		return
	}
	vtui.DebugLog("QUEUE_DEBUG: Task %d Scanning -> %s", t.ID, currentPath)
	t.setProgressStateLocked("Scanning")
	t.Action = "Scanning"
	t.CurrentProgress = -1
	t.CurrentFile = currentPath
	t.TotalText = fmt.Sprintf("Files: %d, Dirs: %d", files, dirs)
	t.Mu.Unlock()

	GlobalQueueManager.RequestRefreshOn(t.frameManager)
}
func (t *QueueTask) UpdateTransfer(action string, filename string, currentPct int, totalText string, totalPct int, speedText string) {
	if t.IsCancelled() {
		return
	}
	t.Mu.Lock()
	if QueueTaskTerminal(t.State) || t.State == "Cancelling" {
		t.Mu.Unlock()
		return
	}
	t.setProgressStateLocked("Running")
	t.Action = action
	t.CurrentFile = filename
	t.CurrentProgress = currentPct
	t.Progress = totalPct
	t.TotalText = totalText

	// File operations encode elapsed time, ETA and speed in three fixed-width
	// fields.  The terminal queue historically kept only the last field.  Keep
	// that display behavior while retaining all three values for semantic UIs.
	t.Elapsed, t.ETA, t.Speed = splitQueueTimeSpeedText(speedText)

	t.Mu.Unlock()

	GlobalQueueManager.RequestRefreshOn(t.frameManager)
}

func splitQueueTimeSpeedText(value string) (elapsed, eta, speed string) {
	if fields := strings.Fields(value); len(fields) >= 4 && fields[0] == "Time:" && fields[2] == "Remaining:" {
		return strings.Join(fields[:2], " "), strings.Join(fields[2:4], " "), strings.Join(fields[4:], " ")
	}
	if len(value) < 37 {
		return "", "", strings.TrimSpace(value)
	}
	return strings.TrimSpace(value[:16]), strings.TrimSpace(value[16:37]), strings.TrimSpace(value[37:])
}

// Progress callbacks and cancellation checkpoints run on operation workers, never
// on the UI thread. Waiting retains resource reservations until resume/cancel.
func (t *QueueTask) IsCancelled() bool {
	for {
		t.Mu.Lock()
		ctx, wait := t.ctx, t.pauseWait
		if t.State == "Cancelling" || (ctx != nil && ctx.Err() != nil) {
			t.Mu.Unlock()
			return true
		}
		if wait == nil {
			t.Mu.Unlock()
			return false
		}
		changed := t.State == "Pausing"
		if changed {
			t.State = "Paused"
		}
		t.Mu.Unlock()
		if changed && GlobalQueueManager != nil {
			GlobalQueueManager.RequestRefresh()
		}
		var done <-chan struct{}
		if ctx != nil {
			done = ctx.Done()
		}
		select {
		case <-wait:
		case <-done:
			return true
		}
	}
}

func (t *QueueTask) setProgressStateLocked(state string) {
	if t.pauseWait != nil {
		t.resumeState = state
	} else {
		t.State = state
	}
}

// SetPaused is idempotent; stale repeated UI requests cannot toggle a task back.
func (qm *OpQueueManager) SetPaused(id int, paused bool) bool {
	qm.Mu.Lock()
	found := false
	for _, t := range qm.tasks {
		if t.ID != id {
			continue
		}
		t.Mu.Lock()
		if paused && QueueTaskCancellable(t.State) && t.pauseWait == nil {
			t.resumeState = t.State
			t.pauseWait = make(chan struct{})
			if t.State == "Queued" {
				t.State = "Paused"
			} else {
				t.State = "Pausing"
			}
			found = true
		} else if !paused && t.pauseWait != nil {
			t.State = t.resumeState
			close(t.pauseWait)
			t.pauseWait = nil
			found = true
		}
		t.Mu.Unlock()
		break
	}
	qm.Mu.Unlock()
	if found {
		qm.RequestRefresh()
		qm.wakeWorker()
	}
	return found
}

func QueueTaskTerminal(state string) bool {
	return state == "Done" || state == "Error" || state == "Cancelled"
}

func queueTaskActive(state string) bool {
	return state == "Paused" || state == "Pausing" || state == "Queued" || state == "Starting" || state == "Scanning" || state == "Running" || state == "Cancelling"
}

func QueueTaskCancellable(state string) bool {
	return state == "Paused" || state == "Pausing" || state == "Queued" || state == "Starting" || state == "Scanning" || state == "Running"
}

type OpQueueManager struct {
	// When both manager and task state are needed, lock Mu before QueueTask.Mu.
	Mu             sync.Mutex
	tasks          []*QueueTask
	nextID         int
	activeKeys     map[string]bool
	frame          *QueueFrame
	refreshPending bool
	workerWake     chan struct{}
}

var GlobalQueueManager *OpQueueManager

// QueueShowToast is how the queue tells the user an operation went to the
// background. The root supplies the real toast; a test silences it.
var QueueShowToast = func(message string, duration time.Duration) {
	toast.Show(message, duration)
}

func init() {
	GlobalQueueManager = &OpQueueManager{
		activeKeys: make(map[string]bool),
		workerWake: make(chan struct{}, 1),
	}
}

var queueWorkerOnce sync.Once

// StartQueueWorker starts the background scheduler. It is idempotent: the
// worker is started at most once per process, so every entry point may call it
// without checking whether another already did.
//
// Enqueueing before it runs is safe: workerWake is buffered, so the worker
// consumes the pending wake as soon as it starts.
func StartQueueWorker() {
	queueWorkerOnce.Do(func() {
		go GlobalQueueManager.workerLoop()
	})
}

func (qm *OpQueueManager) workerWakeChannel() chan struct{} {
	qm.Mu.Lock()
	defer qm.Mu.Unlock()
	if qm.workerWake == nil {
		qm.workerWake = make(chan struct{}, 1)
	}
	return qm.workerWake
}

func (qm *OpQueueManager) wakeWorker() {
	ch := qm.workerWakeChannel()
	select {
	case ch <- struct{}{}:
	default:
	}
}
func (qm *OpQueueManager) RequestRefresh() {
	qm.RequestRefreshOn(vtui.FrameManager)
}

func (qm *OpQueueManager) RequestRefreshOn(frames *vtui.FrameManagerType) {
	if frames == nil {
		return
	}
	qm.Mu.Lock()
	if qm.refreshPending {
		qm.Mu.Unlock()
		return
	}
	qm.refreshPending = true
	qm.Mu.Unlock()

	frames.PostTask(func() {
		qm.Mu.Lock()
		qm.refreshPending = false
		qm.Mu.Unlock()
		qm.RefreshUIOn(frames)
	})
}

func (qm *OpQueueManager) Enqueue(task *QueueTask) {
	frames := vtui.FrameManager
	qm.Mu.Lock()
	qm.nextID++
	task.ID = qm.nextID
	task.Mu.Lock()
	task.State = "Queued"
	task.Mu.Unlock()
	task.ctx, task.cancel = context.WithCancel(context.Background())
	task.frameManager = frames
	// One queued operation asks for the sudo password at most once (f4#1998).
	task.ctx = vfs.WithElevationScope(task.ctx)
	qm.tasks = append(qm.tasks, task)
	qm.Mu.Unlock()
	qm.wakeWorker()

	if frames != nil {
		frames.PostTask(func() {
			qm.EnsureQueueWorkspaceOn(frames)
			qm.RefreshUIOn(frames)
		})
	}

	go func(id int) {
		time.Sleep(500 * time.Millisecond)
		qm.Mu.Lock()
		active := false
		for _, t := range qm.tasks {
			if t.ID != id {
				continue
			}
			t.Mu.Lock()
			active = queueTaskActive(t.State)
			t.Mu.Unlock()
			break
		}
		qm.Mu.Unlock()
		if active {
			QueueShowToast("Background operation started. Press Ctrl+Tab for Queue.", 4*time.Second)
		}
	}(task.ID)
}

func (qm *OpQueueManager) EnsureQueueWorkspace() {
	qm.EnsureQueueWorkspaceOn(vtui.FrameManager)
}

func (qm *OpQueueManager) EnsureQueueWorkspaceOn(frames *vtui.FrameManagerType) {
	if frames == nil || frames.Screens == nil {
		return
	}
	for _, s := range frames.Screens {
		for _, f := range s.Frames {
			if qf, ok := f.(*QueueFrame); ok {
				qm.Mu.Lock()
				qm.frame = qf
				qm.Mu.Unlock()
				return
			}
		}
	}

	frame := newQueueFrameOn(frames)
	frames.AddScreenBackground(frame)
	qm.Mu.Lock()
	qm.frame = frame
	qm.Mu.Unlock()
}

func (qm *OpQueueManager) ActiveTasksCount() int {
	qm.Mu.Lock()
	defer qm.Mu.Unlock()
	count := 0
	for _, t := range qm.tasks {
		t.Mu.Lock()
		isActive := queueTaskActive(t.State)
		t.Mu.Unlock()
		if isActive {
			count++
		}
	}
	return count
}

// Cancel requests cancellation without pretending that work or teardown has
// already stopped. Both queued and executing tasks remain active as Cancelling
// until Finalize or executeTask has unwound off the UI thread.
func (qm *OpQueueManager) Cancel(id int) bool {
	qm.Mu.Lock()
	var cancel context.CancelFunc
	var complete *QueueTask
	found := false
	for _, t := range qm.tasks {
		if t.ID != id {
			continue
		}
		t.Mu.Lock()
		if t.pauseWait != nil {
			t.State = t.resumeState
			close(t.pauseWait)
			t.pauseWait = nil
		}
		switch t.State {
		case "Queued":
			// Stay active while asynchronous Finalize releases resources captured
			// at enqueue time; it publishes the terminal state when finished.
			t.State = "Cancelling"
			t.queuedFinalizing = true
			cancel = t.cancel
			complete = t
			found = true
		case "Starting", "Scanning", "Running":
			t.State = "Cancelling"
			cancel = t.cancel
			found = true
		case "Cancelling":
			if !t.queuedFinalizing {
				cancel = t.cancel
				found = true
			}
		}
		t.Mu.Unlock()
		break
	}
	qm.Mu.Unlock()

	if cancel != nil {
		cancel()
	}
	if complete != nil {
		qm.RequestRefresh()
		// Read here, on the goroutine that starts the finalizer rather than
		// inside it. The finalizer outlives this call, and a task cancelled
		// during shutdown is regularly still in flight when whatever comes
		// next reassigns vtui.FrameManager -- in the tests, the next test.
		frames := vtui.FrameManager
		// Plugin/VFS teardown can block. Keep the task active as Cancelling and
		// finish it off-thread so CancelAll can signal every task promptly and
		// the UI never waits inside a button or quit callback.
		go func() {
			complete.finalize()
			complete.Mu.Lock()
			complete.queuedFinalizing = false
			complete.State = "Cancelled"
			complete.ErrorMsg = nil
			complete.Mu.Unlock()
			qm.postTaskCompletionOn(complete, frames)
		}()
	} else if found {
		qm.RequestRefresh()
	}
	return found
}

// CancelAll requests cancellation for every task that has not reached a
// terminal state. It intentionally does not wait: shutdown paths must be able
// to signal all operations before tearing down the UI.
func (qm *OpQueueManager) CancelAll() {
	qm.Mu.Lock()
	ids := make([]int, 0, len(qm.tasks))
	for _, t := range qm.tasks {
		t.Mu.Lock()
		if queueTaskActive(t.State) {
			ids = append(ids, t.ID)
		}
		t.Mu.Unlock()
	}
	qm.Mu.Unlock()

	for _, id := range ids {
		qm.Cancel(id)
	}
}

// ClearCompleted removes the same terminal states as the TUI's Clear button.
// Active work is never removed from the manager or its workspace.
func (qm *OpQueueManager) ClearCompleted() int {
	if qm == nil {
		return 0
	}
	qm.Mu.Lock()
	active := make([]*QueueTask, 0, len(qm.tasks))
	removed := 0
	for _, t := range qm.tasks {
		t.Mu.Lock()
		terminal := QueueTaskTerminal(t.State)
		t.Mu.Unlock()
		if terminal {
			removed++
			continue
		}
		active = append(active, t)
	}
	qm.tasks = active
	qm.Mu.Unlock()
	qm.RefreshUI()
	return removed
}

func (qm *OpQueueManager) RefreshUI() {
	qm.RefreshUIOn(vtui.FrameManager)
}

func (qm *OpQueueManager) RefreshUIOn(frames *vtui.FrameManagerType) {
	qm.Mu.Lock()
	frame := qm.frame
	tasks := append([]*QueueTask(nil), qm.tasks...)
	qm.Mu.Unlock()
	if frame != nil {
		frame.UpdateTasksOn(tasks, frames)
	}
}

// postTaskCompletion serializes all terminal paths through one UI callback.
// In particular, Cancel and workerLoop race while a task is Queued: whichever
// path claims it is responsible for completion, and completionOnce protects
// against any future path accidentally posting the callback a second time.
//
// Callers that are about to hand the task to a goroutine of their own use
// postTaskCompletionOn instead, so the callback lands on the frame manager
// their work was started against rather than on whichever one is current by
// the time they finish.
func (qm *OpQueueManager) postTaskCompletion(t *QueueTask) {
	frames := t.frameManager
	if frames == nil {
		frames = vtui.FrameManager
	}
	qm.postTaskCompletionOn(t, frames)
}

func (qm *OpQueueManager) postTaskCompletionOn(t *QueueTask, frames *vtui.FrameManagerType) {
	if frames == nil {
		return
	}
	t.finalize()
	t.completionOnce.Do(func() {
		frames.PostTask(func() {
			if t.OnComplete != nil {
				t.OnComplete()
			}
			qm.RefreshUIOn(frames)
		})
	})
}

func (qm *OpQueueManager) workerLoop() {
	qm.workerLoopUntil(nil)
}

// workerLoopUntil runs the queue dispatcher until stop is closed. A nil stop
// channel gives the process-lifetime behavior used by the application. Keeping
// the wait interruptible lets focused tests stop their private dispatchers
// without leaving goroutines behind.
func (qm *OpQueueManager) workerLoopUntil(stop <-chan struct{}) {
	wake := qm.workerWakeChannel()
	qm.workerLoopOn(wake, stop)
}

func (qm *OpQueueManager) workerLoopOn(wake <-chan struct{}, stop <-chan struct{}) {
	for {
		select {
		case <-wake:
		case <-stop:
			return
		}

		for {
			qm.Mu.Lock()
			toRun := qm.nextRunnable()
			qm.Mu.Unlock()

			if toRun != nil {
				go qm.executeTask(toRun)
				// Start every task whose resource set is currently independent
				// before blocking again.
				continue
			}

			// Either the queue is empty or every queued task is waiting on an
			// active resource. Enqueue and resource release are the only events
			// that can make progress possible, and both signal workerWake.
			break
		}
	}
}

// A queued task is small enough to start beside a long one on the same
// device when it copies, moves or deletes at most this many files, and no
// folders, of at most this many bytes in all (f4#1894).
const (
	queueSmallMaxFiles = 100
	queueSmallMaxBytes = 16 << 20
)

// nextRunnable claims the first queued task that may start now and marks it
// Starting. A task starts when its resource keys are free; a small one also
// starts while they are taken, unless that is turned off or its paths meet
// those of a running task. A task that takes its keys still waits for the
// small tasks started that way whose paths it meets. qm.Mu must be held.
func (qm *OpQueueManager) nextRunnable() *QueueTask {
	for _, t := range qm.tasks {
		t.Mu.Lock()
		isQueued := t.State == "Queued"
		t.Mu.Unlock()
		if !isQueued {
			continue
		}
		keysFree := true
		for _, rk := range t.ResKeys {
			if qm.activeKeys[rk] {
				keysFree = false
				break
			}
		}
		bypass := false
		switch {
		case keysFree:
			if qm.meetsRunning(t, true) {
				continue
			}
		case config.App.QueueSmallOpsBypass && smallQueueTask(t) && !qm.meetsRunning(t, false):
			bypass = true
		default:
			continue
		}
		if !bypass {
			for _, rk := range t.ResKeys {
				qm.activeKeys[rk] = true
			}
		}
		t.bypass = bypass
		t.Mu.Lock()
		t.State = "Starting"
		t.Mu.Unlock()
		return t
	}
	return nil
}

// meetsRunning reports whether the paths of t meet those of a task already
// started, or only of those started as small ones. qm.Mu must be held.
func (qm *OpQueueManager) meetsRunning(t *QueueTask, onlyBypass bool) bool {
	for _, r := range qm.tasks {
		if r == t || (onlyBypass && !r.bypass) {
			continue
		}
		r.Mu.Lock()
		running := queueTaskActive(r.State) && r.State != "Queued"
		r.Mu.Unlock()
		if running && queuePathsMeet(t.Paths, r.Paths) {
			return true
		}
	}
	return false
}

// smallQueueTask reports whether t is a few files and no folders: the
// Preconditions are what was selected, as it was when the task was queued.
func smallQueueTask(t *QueueTask) bool {
	if len(t.Paths) == 0 || len(t.Preconditions) == 0 || len(t.Preconditions) > queueSmallMaxFiles {
		return false
	}
	var total int64
	for _, pc := range t.Preconditions {
		if pc.IsDir {
			return false
		}
		total += pc.Size
		if total > queueSmallMaxBytes {
			return false
		}
	}
	return true
}

// queuePathsMeet reports whether a path of one list is a path of the other
// or lies under it. An empty list meets everything.
func queuePathsMeet(a, b []string) bool {
	if len(a) == 0 || len(b) == 0 {
		return true
	}
	for _, p := range a {
		for _, q := range b {
			if queuePathWithin(p, q) || queuePathWithin(q, p) {
				return true
			}
		}
	}
	return false
}

// queuePathWithin reports whether p is dir or lies under it. Case and the
// kind of separator are ignored: a false match only makes a task wait.
func queuePathWithin(p, dir string) bool {
	norm := func(s string) string {
		return strings.TrimRight(strings.ToLower(strings.ReplaceAll(s, "\\", "/")), "/")
	}
	p, dir = norm(p), norm(dir)
	return p == dir || strings.HasPrefix(p, dir+"/")
}

func (qm *OpQueueManager) executeTask(t *QueueTask) {
	frames := t.frameManager
	if frames == nil {
		frames = vtui.FrameManager
		t.frameManager = frames
	}
	vtui.DebugLog("QUEUE_DEBUG: Executing Task %d (%s)", t.ID, t.Type)
	var taskErr error
	if t.IsCancelled() {
		taskErr = context.Canceled
	}
	if t.Run == nil {
		taskErr = fmt.Errorf("internal error: task run function is nil")
	}
	if taskErr == nil && t.ctx != nil {
		taskErr = t.ctx.Err()
	}
	for _, pc := range t.Preconditions {
		if taskErr != nil {
			break
		}
		ctx := t.ctx
		if ctx == nil {
			ctx = context.Background()
		}
		st, err := pc.Vfs.Stat(ctx, pc.Path)
		if err != nil {
			if errors.Is(err, context.Canceled) || errors.Is(ctx.Err(), context.Canceled) {
				taskErr = context.Canceled
			} else {
				taskErr = fmt.Errorf("conflict: missing %s", pc.Path)
			}
			break
		}
		if st.MTime != pc.MTime || st.Size != pc.Size || st.IsDir != pc.IsDir {
			taskErr = fmt.Errorf("conflict: modified %s", pc.Path)
			break
		}
	}

	if taskErr == nil && t.ctx != nil {
		taskErr = t.ctx.Err()
	}
	if taskErr == nil {
		runCtx := t.ctx
		if runCtx == nil {
			runCtx = context.Background()
		}
		qm.Mu.Lock()
		anchor := qm.frame
		qm.Mu.Unlock()
		taskErr = t.Run(runCtx, t, anchor)
	}

	// A final progress checkpoint also honors a late pause request.
	if taskErr == nil && t.IsCancelled() {
		taskErr = context.Canceled
	}

	// Finalize before publishing a terminal state. Shutdown waits by counting
	// active states, so this ordering guarantees captured VFS sessions and
	// other task-owned resources are gone when the count reaches zero.
	t.finalize()

	t.Mu.Lock()
	ctxCancelled := t.ctx != nil && errors.Is(t.ctx.Err(), context.Canceled)
	switch {
	case errors.Is(taskErr, context.Canceled) || ctxCancelled:
		t.State = "Cancelled"
		t.ErrorMsg = nil
	case taskErr != nil:
		t.State = "Error"
		t.ErrorMsg = taskErr
	default:
		t.State = "Done"
		t.Progress = 100
		t.ErrorMsg = nil
	}
	if t.pauseWait != nil {
		close(t.pauseWait)
		t.pauseWait = nil
	}
	finalState := t.State
	finalError := t.ErrorMsg
	t.Mu.Unlock()

	qm.Mu.Lock()
	if !t.bypass {
		for _, rk := range t.ResKeys {
			qm.activeKeys[rk] = false
		}
	}
	qm.Mu.Unlock()
	qm.wakeWorker()

	vtui.DebugLog("QUEUE_DEBUG: Task %d finalized with state %s (Error: %v). Posting OnComplete.", t.ID, finalState, finalError)

	qm.postTaskCompletionOn(t, frames)
}

type QueueFrame struct {
	vtui.BaseWindow
	Table *vtui.Table
	Tasks []*QueueTask
}

// queueStateLabel is the display text. The state machine and semantic state
// classes keep their established values.
func queueStateLabel(state string) string {
	switch state {
	case "Cancelled":
		return "Canceled"
	case "Cancelling":
		return "Canceling"
	default:
		return state
	}
}

type queueRow struct {
	task *QueueTask
}

func (t *QueueTask) setTransferDescription(names []string, destination string) {
	t.compactDesc = fmt.Sprintf("%d item(s) -> %s", len(names), vtui.TruncateMiddle(destination, 15))
	source := fmt.Sprintf(i18n.Msg("Queue.Items"), len(names))
	if len(names) == 1 {
		source = names[0]
	}
	t.Desc = source + " → " + destination
}

func (r queueRow) GetCellText(col int) string {
	t := r.task
	t.Mu.Lock()
	defer t.Mu.Unlock()
	switch col {
	case 0:
		return fmt.Sprintf("%d", t.ID)
	case 1:
		return queueStateLabel(t.State)
	case 2:
		return t.Type
	case 3:
		if t.State == "Running" || t.State == "Scanning" || t.State == "Cancelling" {
			return t.CurrentFile
		}
		if t.compactDesc != "" {
			return t.compactDesc
		}
		return t.Desc
	case 4:
		pct := t.Progress
		bars := (pct * 10) / 100
		s := ""
		for i := 0; i < 10; i++ {
			if i < bars {
				s += "█"
			} else {
				s += "░"
			}
		}
		return fmt.Sprintf("%3d%% %s", pct, s)
	case 5:
		return t.Speed
	case 6:
		return strings.TrimSpace(strings.TrimPrefix(t.ETA, "Remaining:"))
	}
	return ""
}
func (r queueRow) GetCellAttr(col int, def uint64) uint64 {
	t := r.task
	t.Mu.Lock()
	defer t.Mu.Unlock()
	if t.State == "Error" {
		return theme.ThemedForeground(def, vtui.ColWarnHighlightBoxTitle)
	}
	if t.State == "Done" {
		return theme.ThemedForeground(def, vtui.ColDialogText)
	}
	if t.State == "Running" || t.State == "Scanning" {
		return theme.ThemedForeground(def, vtui.ColDialogHighlightText)
	}
	if t.State == "Cancelled" || t.State == "Cancelling" {
		return vtui.DimColor(def)
	}
	return def
}

func NewQueueFrame() *QueueFrame {
	return newQueueFrameOn(vtui.FrameManager)
}

func newQueueFrameOn(frames *vtui.FrameManagerType) *QueueFrame {
	scrW, scrH := 80, 25
	if frames != nil && frames.GetScreenSize() > 0 {
		scrW = frames.GetScreenSize()
		scrH = frames.GetScreenHeight()
	}

	qf := &QueueFrame{
		BaseWindow: *vtui.NewBaseWindow(0, 2, scrW-1, scrH-1, " "+i18n.Msg("Queue.Title")+" "),
	}
	qf.ShowClose = true
	qf.ShowZoom = true
	qf.SetGrowMode(vtui.GrowHiX | vtui.GrowHiY)

	btnCancel := vtui.NewButton(0, 0, i18n.Msg("Queue.BtnCancel"))
	btnClear := vtui.NewButton(0, 0, i18n.Msg("Queue.BtnClear"))

	qf.Table = vtui.NewTableWithButtons(&qf.BaseWindow, []vtui.TableColumn{
		{Title: i18n.Msg("Queue.ColID"), Width: 4},
		{Title: i18n.Msg("Queue.ColState"), Width: 10},
		{Title: i18n.Msg("Queue.ColType"), Width: 8},
		{Title: i18n.Msg("Queue.ColDescription"), MinWidth: 10},
		{Title: i18n.Msg("Queue.ColProgress"), Width: 24},
		{Title: i18n.Msg("Queue.ColSpeed"), Width: 12},
		{Title: i18n.Msg("Queue.ColRemaining"), Width: 21},
	}, btnCancel, btnClear)
	theme.UseTableColors(qf.Table)
	qf.Table.Sortable = true
	qf.Table.QuickSearch = true
	qf.Table.ShowScrollBar = true
	qf.Table.OnAction = func(idx int) { qf.OpenTaskDetails(idx) }

	btnCancel.OnClick = func() {
		idx := qf.Table.SelectPos
		qf.requestCancelTask(idx)
	}

	btnClear.OnClick = func() {
		GlobalQueueManager.ClearCompleted()
	}

	return qf
}

func (qf *QueueFrame) dialogAnchor() vtui.Frame {
	if vtui.FrameManager != nil {
		if active := vtui.FrameManager.GetTopFrame(); active != nil {
			return active
		}
	}
	return qf
}

func (qf *QueueFrame) requestCancelTask(idx int) bool {
	if idx < 0 || idx >= len(qf.Tasks) {
		return false
	}
	t := qf.Tasks[idx]
	t.Mu.Lock()
	id := t.ID
	cancellable := QueueTaskCancellable(t.State)
	t.Mu.Unlock()
	if !cancellable {
		return false
	}
	vtui.ShowMessageOn(qf.dialogAnchor(), " Confirm ", "Cancel task ID "+fmt.Sprintf("%d", id)+"?", []string{"&Yes", "&No"}).OnResult = func(c int) {
		if c == 0 && GlobalQueueManager != nil {
			GlobalQueueManager.Cancel(id)
		}
	}
	return true
}

func (qf *QueueFrame) UpdateTasks(tasks []*QueueTask) {
	qf.UpdateTasksOn(tasks, vtui.FrameManager)
}

func (qf *QueueFrame) UpdateTasksOn(tasks []*QueueTask, frames *vtui.FrameManagerType) {
	qf.Tasks = append([]*QueueTask(nil), tasks...)
	rows := make([]vtui.TableRow, len(qf.Tasks))
	for i, t := range qf.Tasks {
		rows[i] = queueRow{task: t}
	}
	qf.Table.SetRows(rows)
	if frames != nil {
		frames.Redraw()
	}
}

func (qf *QueueFrame) HandleCommand(cmd int, args any) bool {
	if HandleWorkspaceFork(cmd, args) {
		return true
	}
	return qf.BaseWindow.HandleCommand(cmd, args)
}

func (qf *QueueFrame) GetType() vtui.FrameType { return vtui.TypeUser }

func (qf *QueueFrame) GetWorkspaceTabSurfaceKind() string { return "operationsQueue" }

func (qf *QueueFrame) OpenTaskDetails(idx int) {
	if idx < 0 || idx >= len(qf.Tasks) {
		return
	}
	t := qf.Tasks[idx]
	t.Mu.Lock()
	openDetails := t.OpenDetails
	isErr := t.State == "Error"
	errMsg := t.ErrorMsg
	t.Mu.Unlock()

	if openDetails != nil {
		openDetails(qf.dialogAnchor())
	} else if isErr && errMsg != nil {
		dlg := vtui.ShowMessageOn(qf.dialogAnchor(), " Error Details ", errMsg.Error(), []string{"&Ok"})
		dlg.IsWarning = true
	}
}

func QueueHasActiveTasks() bool {
	manager := GlobalQueueManager
	if manager == nil {
		return false
	}
	manager.Mu.Lock()
	defer manager.Mu.Unlock()
	for _, task := range manager.tasks {
		if task == nil {
			continue
		}
		task.Mu.Lock()
		active := queueTaskActive(task.State)
		task.Mu.Unlock()
		if active {
			return true
		}
	}
	return false
}

func (qf *QueueFrame) VetoCloseWhileActive() bool {
	if !QueueHasActiveTasks() {
		return false
	}
	QueueShowToast("Cannot close queue while operations are active. Use Ctrl+Tab to switch.", 3*time.Second)
	return true
}

func (qf *QueueFrame) ProcessKey(e *vtinput.InputEvent) bool {
	ctrlW := e.KeyDown && e.VirtualKeyCode == vtinput.VK_W &&
		(e.ControlKeyState&(vtinput.LeftCtrlPressed|vtinput.RightCtrlPressed)) != 0
	if e.KeyDown && (e.VirtualKeyCode == vtinput.VK_ESCAPE || e.VirtualKeyCode == vtinput.VK_F10 || ctrlW) {
		if qf.VetoCloseWhileActive() {
			return true // Swallow ESC/F10
		}
	}

	// Let BaseWindow process focus cycling and button clicks
	if qf.BaseWindow.ProcessKey(e) {
		return true
	}

	// A task may expose live progress or a retained final result. Errors that do
	// not provide richer details keep the existing message fallback.
	if e.KeyDown && e.VirtualKeyCode == vtinput.VK_RETURN {
		idx := qf.Table.SelectPos
		if idx >= 0 && idx < len(qf.Tasks) {
			qf.OpenTaskDetails(idx)
			return true
		}
	}

	return false
}

// Status reads the fields a task changes as it runs. They are guarded by the
// task's own lock, so a caller outside this package cannot read them itself
// without the lock — and cannot take the lock without owning the invariant.
func (t *QueueTask) Status() (state string, id int, err error) {
	t.Mu.Lock()
	defer t.Mu.Unlock()
	return t.State, t.ID, t.ErrorMsg
}

// SelectedTask returns the task the cursor is on, or nil when the table is
// empty or the cursor sits outside it.
func (qf *QueueFrame) SelectedTask() *QueueTask {
	index := qf.Table.SelectPos
	if index < 0 || index >= len(qf.Tasks) {
		return nil
	}
	return qf.Tasks[index]
}

// SelectedIndex is the row the cursor is on, or -1 when there is no such row.
func (qf *QueueFrame) SelectedIndex() int {
	index := qf.Table.SelectPos
	if index < 0 || index >= len(qf.Tasks) {
		return -1
	}
	return index
}

// ClearFinished drops every task that has reached a terminal state and reports
// whether any went. The walk holds the manager's lock, which is why it lives
// here rather than at the caller that used to reach for that lock itself.
func (m *OpQueueManager) ClearFinished() bool {
	m.Mu.Lock()
	active := make([]*QueueTask, 0, len(m.tasks))
	removed := false
	for _, task := range m.tasks {
		task.Mu.Lock()
		terminal := QueueTaskTerminal(task.State)
		task.Mu.Unlock()
		if terminal {
			removed = true
			continue
		}
		active = append(active, task)
	}
	m.tasks = active
	m.Mu.Unlock()
	if removed {
		m.RefreshUI()
	}
	return removed
}

// NewQueueManagerWithTasks builds a manager already holding the given tasks,
// with no worker behind it. It exists for tests: the ordinary way in — Enqueue
// — starts the work as well as recording it, and the slice it records into is
// private, so a caller outside this package has no other way to set up a queue
// in a chosen state.
func NewQueueManagerWithTasks(tasks ...*QueueTask) *OpQueueManager {
	return &OpQueueManager{
		tasks:      append([]*QueueTask(nil), tasks...),
		activeKeys: make(map[string]bool),
		workerWake: make(chan struct{}, 1),
	}
}

// SetState records the task's state under the task's own lock. Callers outside
// this package have to go through here: the field is read by the scheduler on
// another goroutine, and a write without the lock races it.
func (t *QueueTask) SetState(state string) {
	t.Mu.Lock()
	defer t.Mu.Unlock()
	t.State = state
}

// NewQueueTaskWithCancel builds a task in a chosen state carrying a
// cancellation the caller owns. It exists for tests: the context and its
// cancel are private because the scheduler installs them when it starts the
// work, and a test that wants to observe a cancellation has to own it.
func NewQueueTaskWithCancel(id int, state string, ctx context.Context, cancel context.CancelFunc) *QueueTask {
	return &QueueTask{ID: id, State: state, ctx: ctx, cancel: cancel}
}

// Tasks copies the queue's task list. The slice itself is private and rewritten
// by the scheduler, so a caller reading it directly races that rewrite.
func (m *OpQueueManager) Tasks() []*QueueTask {
	m.Mu.Lock()
	defer m.Mu.Unlock()
	return append([]*QueueTask(nil), m.tasks...)
}

// SetTasks replaces the queue's task list and returns what it held. It exists
// for tests: the ordinary way in is Enqueue, which also starts the work, and a
// test that wants a queue in a chosen state has to put it back afterwards.
func (m *OpQueueManager) SetTasks(tasks []*QueueTask) []*QueueTask {
	m.Mu.Lock()
	defer m.Mu.Unlock()
	previous := m.tasks
	m.tasks = append([]*QueueTask(nil), tasks...)
	return previous
}

func (qf *QueueFrame) PopupKeys() []popupkeys.Action {
	a := []popupkeys.Action{popupkeys.Msg("CtrlTab", "Action.Workspace.Next", "panels-top-left")}
	if QueueHasActiveTasks() {
		a = append(a, popupkeys.Action{Key: "Esc", Disabled: true}, popupkeys.Action{Key: "F10", Disabled: true})
	}
	return a
}
