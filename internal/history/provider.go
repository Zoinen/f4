package history

import (
	"encoding/json"
	"github.com/unxed/f4/internal/navtrace"
	"github.com/unxed/vtui"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

const f4HistoryPersistenceDebounce = 100 * time.Millisecond

type HistoryRecord struct {
	Name    string `json:"name"`
	Restore string `json:"restore,omitempty"`
	Dir     string `json:"dir,omitempty"`
	// Extra is the pre-rich-history spelling of Dir. Keep reading and
	// writing it for imported/older records, but use Dir for new records.
	Extra     string    `json:"extra,omitempty"`
	Timestamp time.Time `json:"timestamp,omitempty"`
	Lock      bool      `json:"lock,omitempty"`

	// PluginType and PluginRef, when both set, mark this entry as owned by a
	// panel plugin's VFS (vfs.HistoryPathProvider) rather than a real
	// filesystem path (f4#262): Name is display text the plugin chose, not
	// something safe to open directly, and Dir/Extra are unused. Navigating
	// here means asking an already-open VFS of PluginType to accept
	// PluginRef — never opening a new connection. See
	// panel.NavigateOpenPluginHistoryEntry.
	PluginType string `json:"pluginType,omitempty"`
	PluginRef  string `json:"pluginRef,omitempty"`
}

// FolderTarget is the address to reopen. Name remains the user-facing path.
func (r HistoryRecord) FolderTarget() string {
	if r.Restore != "" {
		return r.Restore
	}
	return r.Name
}

func FolderTargets(records []HistoryRecord) []string {
	if len(records) == 0 {
		return nil
	}
	targets := make([]string, len(records))
	for i, r := range records {
		targets[i] = r.FolderTarget()
	}
	return targets
}

// IsPluginEntry reports whether this record is owned by a panel plugin's
// VFS, per PluginType/PluginRef, rather than being a real filesystem path.
func (r HistoryRecord) IsPluginEntry() bool {
	return r.PluginType != "" && r.PluginRef != ""
}

func (r HistoryRecord) Directory() string {
	if r.Dir != "" {
		return r.Dir
	}
	return r.Extra
}

func (r HistoryRecord) DisplayText() string {
	res := ""
	if !r.Timestamp.IsZero() {
		res += r.Timestamp.Format("15:04:05 ")
	}
	if extra := r.Directory(); extra != "" {
		if len(extra) > 15 {
			extra = "..." + extra[len(extra)-12:]
		}
		if !strings.HasSuffix(extra, "/") && !strings.HasSuffix(extra, "\\") {
			res += extra + "/ "
		} else {
			res += extra + " "
		}
	}
	res += r.Name
	return res
}

// SamePath reports whether two stored paths denote the same folder. The
// composition root installs the real comparison; the default is exact equality,
// which is right for a plain filesystem path and blind to two spellings of one
// URI. Same shape, and same reason, as action.Localize.
var SamePath = func(a, b string) bool { return a != "" && a == b }

type F4HistoryProvider struct {
	mu        sync.Mutex
	disabled  map[string]bool
	controlMu sync.Mutex
	path      string
	data      map[string][]string
	rich      map[string][]HistoryRecord

	revision          uint64
	persistedRevision uint64
	lastPersistErr    error
	pendingKind       string
	pendingID         string
	pendingTrace      *navtrace.NavigationBenchmarkTrace
	worker            *historyPersistenceWorker
	closing           bool
	closed            bool
	closeDone         chan struct{}
	closeErr          error

	// Tests can lengthen the debounce and intercept the actual write without
	// changing production timing or package-global state.
	saveDebounce time.Duration
	writeFile    func(string, []byte, os.FileMode) error
}

type historyPersistenceWorker struct {
	wake    chan struct{}
	control chan historyPersistenceRequest
}

type historyPersistenceRequest struct {
	revision uint64
	stop     bool
	done     chan error
}

type historyPersistenceSnapshot struct {
	revision uint64
	path     string
	data     map[string][]string
	rich     map[string][]HistoryRecord
	kind     string
	id       string
	trace    *navtrace.NavigationBenchmarkTrace
	write    func(string, []byte, os.FileMode) error
}

// Generation changes whenever any history bucket is saved.
func (hp *F4HistoryProvider) Generation() uint64 {
	hp.mu.Lock()
	defer hp.mu.Unlock()
	return hp.revision
}

// NewProviderAtPath opens the history stored in one named file, creating an
// empty one in memory when it does not exist yet. Tests use it to keep their
// history in a temporary directory.
func NewProviderAtPath(path string) *F4HistoryProvider {
	hp := &F4HistoryProvider{
		path: path,
		data: make(map[string][]string),
		rich: make(map[string][]HistoryRecord),
	}
	hp.load()
	return hp
}

func (hp *F4HistoryProvider) ensureMapsLocked() {
	if hp.data == nil {
		hp.data = make(map[string][]string)
	}
	if hp.rich == nil {
		hp.rich = make(map[string][]HistoryRecord)
	}
}

// lockForMutation serializes a rare save racing with Close. Close is terminal
// for the current worker, but a later caller may safely reuse the provider and
// starts a fresh worker rather than writing concurrently with the old one.
func (hp *F4HistoryProvider) lockForMutation() {
	for {
		hp.mu.Lock()
		if !hp.closing {
			if hp.closed {
				hp.closed = false
				hp.closeErr = nil
			}
			hp.ensureMapsLocked()
			return
		}
		done := hp.closeDone
		hp.mu.Unlock()
		if done != nil {
			<-done
		}
	}
}

func (hp *F4HistoryProvider) debounceLocked() time.Duration {
	if hp.saveDebounce > 0 {
		return hp.saveDebounce
	}
	return f4HistoryPersistenceDebounce
}

func (hp *F4HistoryProvider) ensureWorkerLocked() *historyPersistenceWorker {
	if hp.worker != nil {
		return hp.worker
	}
	worker := &historyPersistenceWorker{
		wake:    make(chan struct{}, 1),
		control: make(chan historyPersistenceRequest),
	}
	hp.worker = worker
	go hp.runPersistenceWorker(worker)
	return worker
}

func (hp *F4HistoryProvider) markDirtyLocked(kind, id string, trace *navtrace.NavigationBenchmarkTrace) uint64 {
	hp.revision++
	hp.pendingKind = kind
	hp.pendingID = id
	hp.pendingTrace = trace
	worker := hp.ensureWorkerLocked()
	select {
	case worker.wake <- struct{}{}:
	default:
	}
	return hp.revision
}

func clonePlainHistory(source map[string][]string) map[string][]string {
	if len(source) == 0 {
		return nil
	}
	result := make(map[string][]string, len(source))
	for id, history := range source {
		result[id] = append([]string(nil), history...)
	}
	return result
}

func cloneRichHistory(source map[string][]HistoryRecord) map[string][]HistoryRecord {
	if len(source) == 0 {
		return nil
	}
	result := make(map[string][]HistoryRecord, len(source))
	for id, history := range source {
		result[id] = append([]HistoryRecord(nil), history...)
	}
	return result
}

func (hp *F4HistoryProvider) pendingSnapshot(target uint64) (historyPersistenceSnapshot, bool) {
	hp.mu.Lock()
	defer hp.mu.Unlock()
	if hp.persistedRevision >= target || hp.persistedRevision >= hp.revision {
		return historyPersistenceSnapshot{}, false
	}
	write := hp.writeFile
	if write == nil {
		write = os.WriteFile
	}
	return historyPersistenceSnapshot{
		revision: hp.revision,
		path:     hp.path,
		data:     clonePlainHistory(hp.data),
		rich:     cloneRichHistory(hp.rich),
		kind:     hp.pendingKind,
		id:       hp.pendingID,
		trace:    hp.pendingTrace,
		write:    write,
	}, true
}

func persistHistorySnapshot(snapshot historyPersistenceSnapshot) error {
	benchmark := snapshot.trace
	if benchmark != nil {
		benchmark.Event("history.mkdir.begin", "go.history", "kind", snapshot.kind,
			"historyId", snapshot.id, "revision", snapshot.revision,
			"path", filepath.Dir(snapshot.path))
	}
	mkdirErr := os.MkdirAll(filepath.Dir(snapshot.path), 0755)
	if benchmark != nil {
		fields := []any{"kind", snapshot.kind, "historyId", snapshot.id,
			"revision", snapshot.revision, "path", filepath.Dir(snapshot.path), "ok", mkdirErr == nil}
		if mkdirErr != nil {
			fields = append(fields, "error", mkdirErr.Error())
		}
		benchmark.Event("history.mkdir.end", "go.history", fields...)
	}
	if mkdirErr != nil {
		return mkdirErr
	}

	wrapper := struct {
		Data map[string][]string        `json:"data,omitempty"`
		Rich map[string][]HistoryRecord `json:"rich,omitempty"`
	}{Data: snapshot.data, Rich: snapshot.rich}
	if benchmark != nil {
		benchmark.Event("history.marshal.begin", "go.history", "kind", snapshot.kind,
			"historyId", snapshot.id, "revision", snapshot.revision,
			"plainGroups", len(snapshot.data), "richGroups", len(snapshot.rich))
	}
	file, err := json.MarshalIndent(wrapper, "", "  ")
	if benchmark != nil {
		fields := []any{"kind", snapshot.kind, "historyId", snapshot.id,
			"revision", snapshot.revision, "ok", err == nil, "payloadBytes", len(file)}
		if err != nil {
			fields = append(fields, "error", err.Error())
		}
		benchmark.Event("history.marshal.end", "go.history", fields...)
	}
	if err != nil {
		return err
	}

	if benchmark != nil {
		benchmark.Event("history.write.begin", "go.history", "kind", snapshot.kind,
			"historyId", snapshot.id, "revision", snapshot.revision,
			"path", snapshot.path, "payloadBytes", len(file))
	}
	err = snapshot.write(snapshot.path, file, 0600)
	if benchmark != nil {
		fields := []any{"kind", snapshot.kind, "historyId", snapshot.id,
			"revision", snapshot.revision, "path", snapshot.path,
			"payloadBytes", len(file), "ok", err == nil}
		if err != nil {
			fields = append(fields, "error", err.Error())
		}
		benchmark.Event("history.write.end", "go.history", fields...)
	}
	return err
}

func (hp *F4HistoryProvider) persistThrough(target uint64) error {
	for {
		snapshot, pending := hp.pendingSnapshot(target)
		if !pending {
			hp.mu.Lock()
			err := hp.lastPersistErr
			if hp.persistedRevision >= target {
				err = nil
			}
			hp.mu.Unlock()
			return err
		}

		err := persistHistorySnapshot(snapshot)
		hp.mu.Lock()
		if err == nil {
			if snapshot.revision > hp.persistedRevision {
				hp.persistedRevision = snapshot.revision
			}
			hp.lastPersistErr = nil
		} else {
			hp.lastPersistErr = err
		}
		hp.mu.Unlock()
		if err != nil {
			return err
		}
	}
}

func stopAndDrainTimer(timer *time.Timer) {
	if timer == nil {
		return
	}
	if !timer.Stop() {
		select {
		case <-timer.C:
		default:
		}
	}
}

func (hp *F4HistoryProvider) runPersistenceWorker(worker *historyPersistenceWorker) {
	var timer *time.Timer
	var timerC <-chan time.Time
	for {
		select {
		case <-worker.wake:
			hp.mu.Lock()
			debounce := hp.debounceLocked()
			hp.mu.Unlock()
			if timer == nil {
				timer = time.NewTimer(debounce)
			} else {
				stopAndDrainTimer(timer)
				timer.Reset(debounce)
			}
			timerC = timer.C
		case <-timerC:
			timerC = nil
			hp.mu.Lock()
			target := hp.revision
			hp.mu.Unlock()
			_ = hp.persistThrough(target)
		case request := <-worker.control:
			stopAndDrainTimer(timer)
			timerC = nil
			err := hp.persistThrough(request.revision)
			request.done <- err
			if request.stop {
				return
			}
		}
	}
}

// Flush synchronously persists every in-memory revision accepted before the
// call. Newer mutations may be folded into the same snapshot, but an older
// snapshot can never overwrite them because one worker owns all disk writes.
func (hp *F4HistoryProvider) Flush() error {
	hp.controlMu.Lock()
	defer hp.controlMu.Unlock()

	for {
		hp.mu.Lock()
		if hp.closing {
			done := hp.closeDone
			hp.mu.Unlock()
			if done != nil {
				<-done
			}
			continue
		}
		target := hp.revision
		if hp.persistedRevision >= target {
			hp.mu.Unlock()
			return nil
		}
		worker := hp.ensureWorkerLocked()
		hp.mu.Unlock()

		done := make(chan error, 1)
		worker.control <- historyPersistenceRequest{revision: target, done: done}
		return <-done
	}
}

// Close is used by the application shutdown defer. It flushes the latest
// revision and stops the provider's worker; a later Save* call can safely
// reopen the provider, which keeps tests and embedded sessions reusable.
func (hp *F4HistoryProvider) Close() error {
	hp.controlMu.Lock()
	defer hp.controlMu.Unlock()

	hp.mu.Lock()
	if hp.closed {
		err := hp.closeErr
		hp.mu.Unlock()
		return err
	}
	hp.closing = true
	hp.closeDone = make(chan struct{})
	target := hp.revision
	worker := hp.worker
	if worker == nil && hp.persistedRevision < target {
		worker = hp.ensureWorkerLocked()
	}
	doneClosing := hp.closeDone
	hp.mu.Unlock()

	var err error
	if worker != nil {
		done := make(chan error, 1)
		worker.control <- historyPersistenceRequest{revision: target, stop: true, done: done}
		err = <-done
	}

	hp.mu.Lock()
	if hp.worker == worker {
		hp.worker = nil
	}
	hp.closing = false
	hp.closed = true
	hp.closeErr = err
	close(doneClosing)
	hp.mu.Unlock()
	return err
}

// NewF4HistoryProvider reads the history stored under configDir. The Directory
// is passed in rather than looked up: this package is a leaf and asking the
// configuration for it would be the one import that stops it being one.
func NewF4HistoryProvider(configDir string) *F4HistoryProvider {
	return NewProviderAtPath(filepath.Join(configDir, "history.json"))
}

func (hp *F4HistoryProvider) load() {
	hp.mu.Lock()
	defer hp.mu.Unlock()
	file, err := os.ReadFile(hp.path)
	if err == nil {
		var wrapper struct {
			Data map[string][]string        `json:"data,omitempty"`
			Rich map[string][]HistoryRecord `json:"rich,omitempty"`
		}
		if err := json.Unmarshal(file, &wrapper); err == nil && (wrapper.Data != nil || wrapper.Rich != nil) {
			if wrapper.Data != nil {
				hp.data = wrapper.Data
			}
			if wrapper.Rich != nil {
				hp.rich = wrapper.Rich
			}
		} else {
			var oldData map[string][]string
			if err := json.Unmarshal(file, &oldData); err == nil {
				hp.data = oldData
			}
		}
	}
	if hp.data == nil {
		hp.data = make(map[string][]string)
	}
	if hp.rich == nil {
		hp.rich = make(map[string][]HistoryRecord)
	}
	// A wrapper written before rich history was introduced still has the
	// command and folder buckets in Data. Promote those buckets lazily while
	// retaining Data as the string-compatible view used by vtui.Edit.
	for _, id := range []string{"cmdline", "folders"} {
		if _, ok := hp.rich[id]; ok {
			continue
		}
		if names, ok := hp.data[id]; ok {
			hp.rich[id] = RecordsFromNames(names)
		}
	}
	for id, records := range hp.rich {
		if _, ok := hp.data[id]; !ok && (id == "cmdline" || id == "folders") {
			if id == "folders" {
				hp.data[id] = FolderTargets(records)
			} else {
				hp.data[id] = ExtractHistoryNames(records)
			}
		}
	}
}

func (hp *F4HistoryProvider) LoadHistory(id string) []string {
	hp.mu.Lock()
	defer hp.mu.Unlock()
	if hp.disabled[id] {
		return nil
	}
	if items, ok := hp.data[id]; ok {
		// Return a copy to avoid concurrent slice modification issues
		res := make([]string, len(items))
		copy(res, items)
		for i := range res {
			res[i] = normalizeHistoryEntry(id, res[i])
		}
		return res
	}
	return nil
}

func (hp *F4HistoryProvider) SaveHistory(id string, history []string) {
	history = append([]string(nil), history...)
	for i := range history {
		history[i] = normalizeHistoryEntry(id, history[i])
	}
	benchmark := navtrace.NavigationBenchmarkCurrentUI()
	hp.lockForMutation()
	if hp.disabled[id] {
		hp.mu.Unlock()
		return
	}
	hp.data[id] = append([]string(nil), history...)
	if id == "folders" {
		hp.rich[id] = mergeFolderHistoryRecords(history, hp.rich[id])
	} else if id == "cmdline" {
		hp.rich[id] = MergeHistoryNames(hp.rich[id], history)
	}
	revision := hp.markDirtyLocked("plain", id, benchmark)
	hp.mu.Unlock()
	if benchmark != nil {
		benchmark.Event("history.persistence.scheduled", "go.ui", "kind", "plain",
			"historyId", id, "revision", revision, "items", len(history))
	}
}
func (hp *F4HistoryProvider) LoadRichHistory(id string) []HistoryRecord {
	hp.mu.Lock()
	defer hp.mu.Unlock()
	if hp.disabled[id] {
		return nil
	}
	if items, ok := hp.rich[id]; ok {
		res := make([]HistoryRecord, len(items))
		copy(res, items)
		for i := range res {
			res[i] = normalizeHistoryRecord(id, res[i])
		}
		return res
	}
	return nil
}

func (hp *F4HistoryProvider) SaveRichHistory(id string, history []HistoryRecord) {
	history = append([]HistoryRecord(nil), history...)
	for i := range history {
		history[i] = normalizeHistoryRecord(id, history[i])
	}
	benchmark := navtrace.NavigationBenchmarkCurrentUI()
	hp.lockForMutation()
	if hp.disabled[id] {
		hp.mu.Unlock()
		return
	}
	hp.rich[id] = append([]HistoryRecord(nil), history...)
	if id == "folders" {
		hp.data[id] = FolderTargets(history)
	} else if id == "cmdline" {
		hp.data[id] = ExtractHistoryNames(history)
	}
	revision := hp.markDirtyLocked("rich", id, benchmark)
	hp.mu.Unlock()
	if benchmark != nil {
		benchmark.Event("history.persistence.scheduled", "go.ui", "kind", "rich",
			"historyId", id, "revision", revision, "items", len(history))
	}
}

// HistoryEnabled reports whether a named history can be read and updated.
func (hp *F4HistoryProvider) HistoryEnabled(id string) bool {
	hp.mu.Lock()
	defer hp.mu.Unlock()
	return !hp.disabled[id]
}

// SetHistoryEnabled controls whether a named history bucket can be read or
// written. Disabled buckets remain on disk so temporarily turning history off
// does not destroy entries the user may later choose to restore.
func (hp *F4HistoryProvider) SetHistoryEnabled(id string, enabled bool) {
	if id == "" {
		return
	}
	hp.mu.Lock()
	defer hp.mu.Unlock()
	if enabled {
		delete(hp.disabled, id)
		return
	}
	if hp.disabled == nil {
		hp.disabled = make(map[string]bool)
	}
	hp.disabled[id] = true
}

func RecordsFromNames(names []string) []HistoryRecord {
	if len(names) == 0 {
		return nil
	}
	records := make([]HistoryRecord, 0, len(names))
	for _, name := range names {
		records = append(records, HistoryRecord{Name: name})
	}
	return records
}

func ExtractHistoryNames(records []HistoryRecord) []string {
	if len(records) == 0 {
		return nil
	}
	names := make([]string, 0, len(records))
	for _, record := range records {
		names = append(names, record.Name)
	}
	return names
}

// MergeHistoryNames updates the string-compatible view without throwing away
// metadata that belongs to an entry which is still present. This is needed
// because vtui.Edit can save a plain []string history after rich history has
// already been loaded.
func MergeHistoryNames(old []HistoryRecord, names []string) []HistoryRecord {
	if len(names) == 0 {
		return nil
	}
	byName := make(map[string]HistoryRecord, len(old))
	for _, record := range old {
		if _, exists := byName[record.Name]; !exists {
			byName[record.Name] = record
		}
	}
	merged := make([]HistoryRecord, 0, len(names))
	for _, name := range names {
		record := byName[name]
		record.Name = name
		merged = append(merged, record)
	}
	return merged
}

func LimitRichHistory(history []HistoryRecord, limit int) []HistoryRecord {
	if limit <= 0 || len(history) <= limit {
		return history
	}
	locked := 0
	for _, record := range history {
		if record.Lock {
			locked++
		}
	}
	unlockedBudget := limit - locked
	if unlockedBudget < 0 {
		unlockedBudget = 0
	}
	kept := make([]HistoryRecord, 0, limit)
	for _, record := range history {
		if record.Lock {
			kept = append(kept, record)
			continue
		}
		if unlockedBudget > 0 {
			kept = append(kept, record)
			unlockedBudget--
		}
	}
	return kept
}

func mergeFolderHistoryRecords(plain []string, rich []HistoryRecord) []HistoryRecord {
	richByIdentity := make(map[string]HistoryRecord, len(rich))
	for _, candidate := range rich {
		candidate = normalizeHistoryRecord("folders", candidate)
		identity, valid := PathIdentity(candidate.FolderTarget())
		if !valid {
			continue
		}
		if existing, present := richByIdentity[identity]; present {
			existing.Lock = existing.Lock || candidate.Lock
			richByIdentity[identity] = existing
		} else {
			richByIdentity[identity] = candidate
		}
	}

	records := make([]HistoryRecord, 0, len(plain))
	recordByIdentity := make(map[string]int, len(plain))
	for _, path := range plain {
		path = normalizeHistoryPath(path)
		identity, valid := PathIdentity(path)
		record := HistoryRecord{}
		if valid {
			record = richByIdentity[identity]
		}
		if record.Name == "" {
			record.Name = path
		}
		if duplicate, present := recordByIdentity[identity]; valid && present {
			records[duplicate].Lock = records[duplicate].Lock || record.Lock
			continue
		}
		if valid {
			recordByIdentity[identity] = len(records)
		}
		records = append(records, record)
	}
	return records
}

func (hp *F4HistoryProvider) SaveFolderHistory(records []HistoryRecord) {
	benchmark := navtrace.NavigationBenchmarkCurrentUI()
	records = append([]HistoryRecord(nil), records...)
	for i := range records {
		records[i] = normalizeHistoryRecord("folders", records[i])
	}
	names := FolderTargets(records)
	hp.lockForMutation()
	if hp.disabled["folders"] {
		hp.mu.Unlock()
		return
	}
	hp.rich["folders"] = records
	hp.data["folders"] = names
	revision := hp.markDirtyLocked("folder_combined", "folders", benchmark)
	hp.mu.Unlock()
	if benchmark != nil {
		benchmark.Event("history.persistence.scheduled", "go.ui", "kind", "folder_combined",
			"historyId", "folders", "revision", revision, "items", len(records))
	}
}

// addFolderHistory updates the rich records and the plain MRU projection in a
// single critical section. Concurrent callers are ordered by lock acquisition,
// so none can overwrite an entry inserted by an earlier accepted navigation.
func (hp *F4HistoryProvider) addFolderHistory(path, restore string, benchmark *navtrace.NavigationBenchmarkTrace) (before, after int, revision uint64) {
	hp.lockForMutation()
	if hp.disabled["folders"] {
		hp.mu.Unlock()
		return
	}
	records := mergeFolderHistoryRecords(hp.data["folders"], hp.rich["folders"])
	before = len(records)
	current := HistoryRecord{Name: path, Restore: restore, Timestamp: time.Now()}
	newHistory := []HistoryRecord{current}
	for _, record := range records {
		if SamePath(record.FolderTarget(), current.FolderTarget()) {
			newHistory[0].Lock = newHistory[0].Lock || record.Lock
			continue
		}
		newHistory = append(newHistory, record)
	}
	newHistory = LimitRichHistory(newHistory, max(100, len(records)))
	hp.rich["folders"] = append([]HistoryRecord(nil), newHistory...)
	hp.data["folders"] = FolderTargets(newHistory)
	revision = hp.markDirtyLocked("folder_combined", "folders", benchmark)
	after = len(newHistory)
	hp.mu.Unlock()
	return before, after, revision
}

func LoadFolderHistoryRecords(provider vtui.HistoryProvider) ([]HistoryRecord, *F4HistoryProvider) {
	benchmark := navtrace.NavigationBenchmarkCurrentUI()
	hp, _ := provider.(*F4HistoryProvider)
	if hp != nil {
		if benchmark != nil {
			benchmark.Event("history.load_plain.begin", "go.ui", "historyId", "folders")
			benchmark.Event("history.load_rich.begin", "go.ui", "historyId", "folders")
		}
		hp.mu.Lock()
		if hp.disabled["folders"] {
			hp.mu.Unlock()
			return nil, hp
		}
		plain := append([]string(nil), hp.data["folders"]...)
		rich := append([]HistoryRecord(nil), hp.rich["folders"]...)
		hp.mu.Unlock()
		if benchmark != nil {
			benchmark.Event("history.load_plain.end", "go.ui", "historyId", "folders", "items", len(plain))
			benchmark.Event("history.load_rich.end", "go.ui", "historyId", "folders", "items", len(rich))
		}
		return mergeFolderHistoryRecords(plain, rich), hp
	}
	if benchmark != nil {
		benchmark.Event("history.load_plain.begin", "go.ui", "historyId", "folders")
	}
	plain := provider.LoadHistory("folders")
	if benchmark != nil {
		benchmark.Event("history.load_plain.end", "go.ui", "historyId", "folders", "items", len(plain))
	}
	records := make([]HistoryRecord, 0, len(plain))
	for _, path := range plain {
		records = append(records, HistoryRecord{Name: path})
	}
	return records, nil
}

// MigrateFolderLocations updates recognized provider records in MRU order.
// The returned changes also identify bookmarks created from old display strings.
func (hp *F4HistoryProvider) MigrateFolderLocations(resolve func(string, string, string) (string, string)) map[string]string {
	hp.lockForMutation()
	defer hp.mu.Unlock()
	records := mergeFolderHistoryRecords(hp.data["folders"], hp.rich["folders"])
	var renamed map[string]string
	changed := false
	for i := range records {
		r := &records[i]
		old := r.FolderTarget()
		display, target := resolve(old, r.PluginType, r.PluginRef)
		if display == "" || target == "" {
			continue
		}
		if old != target {
			if renamed == nil {
				renamed = make(map[string]string)
			}
			renamed[old] = target
		}
		if display == target {
			target = ""
		}
		if r.Name != display || r.Restore != target || r.IsPluginEntry() {
			r.Name, r.Restore, r.PluginType, r.PluginRef = display, target, "", ""
			changed = true
		}
	}
	if changed {
		records = mergeFolderHistoryRecords(FolderTargets(records), records)
		hp.rich["folders"], hp.data["folders"] = records, FolderTargets(records)
		hp.markDirtyLocked("folder_locations", "folders", nil)
	}
	return renamed
}

func SaveFolderHistoryRecords(hp *F4HistoryProvider, records []HistoryRecord) {
	if hp == nil {
		return
	}
	benchmark := navtrace.NavigationBenchmarkCurrentUI()
	if benchmark != nil {
		benchmark.Event("history.save_rich.begin", "go.ui", "historyId", "folders", "items", len(records))
		benchmark.Event("history.save_plain.begin", "go.ui", "historyId", "folders", "items", len(records))
		benchmark.Event("history.save_combined.begin", "go.ui", "historyId", "folders", "items", len(records))
	}
	hp.SaveFolderHistory(records)
	if benchmark != nil {
		benchmark.Event("history.save_combined.end", "go.ui", "historyId", "folders", "items", len(records))
		benchmark.Event("history.save_rich.end", "go.ui", "historyId", "folders", "items", len(records))
		benchmark.Event("history.save_plain.end", "go.ui", "historyId", "folders", "items", len(records))
	}
}

func AddFolderHistory(path string) { AddFolderLocation(path, "") }

func AddFolderLocation(path, restore string) {
	if path == restore {
		restore = ""
	}
	path = normalizeHistoryPath(path)
	if path == "" || path == "." || vtui.GlobalHistoryProvider == nil {
		return
	}
	if hp, ok := vtui.GlobalHistoryProvider.(*F4HistoryProvider); ok {
		benchmark := navtrace.NavigationBenchmarkCurrentUI()
		if benchmark != nil {
			benchmark.Event("history.load_plain.begin", "go.ui", "historyId", "folders")
			benchmark.Event("history.load_rich.begin", "go.ui", "historyId", "folders")
			benchmark.Event("history.update.begin", "go.ui", "historyId", "folders",
				"path", path)
		}
		before, after, revision := hp.addFolderHistory(path, restore, benchmark)
		if benchmark != nil {
			benchmark.Event("history.load_plain.end", "go.ui", "historyId", "folders", "items", before)
			benchmark.Event("history.load_rich.end", "go.ui", "historyId", "folders", "items", before)
			benchmark.Event("history.update.end", "go.ui", "historyId", "folders",
				"path", path, "itemsBefore", before, "itemsAfter", after)
			benchmark.Event("history.save_rich.begin", "go.ui", "historyId", "folders", "items", after)
			benchmark.Event("history.save_plain.begin", "go.ui", "historyId", "folders", "items", after)
			benchmark.Event("history.save_combined.begin", "go.ui", "historyId", "folders", "items", after)
			benchmark.Event("history.persistence.scheduled", "go.ui", "kind", "folder_combined",
				"historyId", "folders", "revision", revision, "items", after)
			benchmark.Event("history.save_combined.end", "go.ui", "historyId", "folders", "items", after)
			benchmark.Event("history.save_rich.end", "go.ui", "historyId", "folders", "items", after)
			benchmark.Event("history.save_plain.end", "go.ui", "historyId", "folders", "items", after)
		}
		return
	}
	// String-only providers store the navigable target.
	if restore != "" {
		path = restore
	}
	benchmark := navtrace.NavigationBenchmarkCurrentUI()
	if benchmark != nil {
		benchmark.Event("history.update.begin", "go.ui", "historyId", "folders", "path", path)
	}
	h := vtui.GlobalHistoryProvider.LoadHistory("folders")
	// Deduplicate and move to top
	newHist := []string{path}
	for _, item := range h {
		if !SamePath(item, path) {
			newHist = append(newHist, item)
		}
	}
	// Limit to 100 items
	if len(newHist) > 100 {
		newHist = newHist[:100]
	}
	if benchmark != nil {
		benchmark.Event("history.update.end", "go.ui", "historyId", "folders",
			"path", path, "itemsBefore", len(h), "itemsAfter", len(newHist))
		benchmark.Event("history.save_plain.begin", "go.ui", "historyId", "folders", "items", len(newHist))
	}
	vtui.GlobalHistoryProvider.SaveHistory("folders", newHist)
	if benchmark != nil {
		benchmark.Event("history.save_plain.end", "go.ui", "historyId", "folders", "items", len(newHist))
	}
}

// PathIdentity supplies the same normalized key as the application path policy.
var PathIdentity = func(path string) (string, bool) { return path, path != "" }

// AddPluginFolderHistory records a folder-history entry owned by a panel
// plugin's VFS (vfs.HistoryPathProvider) rather than a real filesystem path
// (f4#262). display is the text the plugin chose to show; pluginType and
// pluginRef identify, together, which VFS kind and which opaque reference
// panel.NavigateOpenPluginHistoryEntry should try when the entry is picked.
// It requires the rich (*F4HistoryProvider) history store: a plain
// vtui.HistoryProvider has no room for PluginType/PluginRef, and recording
// the display text alone there would make it indistinguishable from a real
// path, which is exactly the bug this hook exists to avoid.
func AddPluginFolderHistory(display, pluginType, pluginRef string) {
	if display == "" || pluginType == "" || pluginRef == "" || vtui.GlobalHistoryProvider == nil {
		return
	}
	records, hp := LoadFolderHistoryRecords(vtui.GlobalHistoryProvider)
	if hp == nil {
		return
	}
	current := HistoryRecord{Name: display, PluginType: pluginType, PluginRef: pluginRef, Timestamp: time.Now()}
	newHistory := []HistoryRecord{current}
	for _, record := range records {
		if record.PluginType == pluginType && record.PluginRef == pluginRef {
			newHistory[0].Lock = record.Lock
			continue
		}
		newHistory = append(newHistory, record)
	}
	newHistory = LimitRichHistory(newHistory, 100)
	SaveFolderHistoryRecords(hp, newHistory)
}
