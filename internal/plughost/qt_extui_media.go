package plughost

import (
	"context"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/binary"
	"errors"
	"fmt"
	"github.com/unxed/f4/internal/mediatiming"
	"github.com/unxed/f4/internal/navtrace"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/vfs"
	msgpack "github.com/vmihailenco/msgpack/v5"
	"io"
	"net"
	"os"
	"path/filepath"
	"reflect"
	"sort"
	"strings"
	"sync"
	"time"
)

const (
	extUiMediaProtocolVersion    = 1
	extUiMediaMaxMessageSize     = 2 * 1024 * 1024
	extUiMediaMaxRangeSize       = 1024 * 1024
	extUiMediaMaxMaterializeSize = int64(2 * 1024 * 1024 * 1024)
	extUiMediaRangeCacheSize     = 8 * 1024 * 1024
	extUiMediaTotalRangeCache    = 64 * 1024 * 1024
	extUiMediaMaxIdleHandles     = 64
	extUiMediaLeaseAckTimeout    = 30 * time.Second
)

var (
	errMediaUnknownResource = errors.New("media resource is unknown or stale")
	errMediaSourceChanged   = errors.New("media source version changed")
	errMediaTooLarge        = errors.New("media request exceeds the configured limit")
)

// ImageSourceDescriptor is serialized as FileEntryModel.source. The
// resource id is deliberately scoped to one authenticated media server; the
// source key and opaque content version are the identities used by Gallery's
// derived caches.
type ImageSourceDescriptor struct {
	ResourceID      string
	SourceKey       string
	Version         string
	VersionStrength string
	Size            int64
	SizeKnown       bool
	AccessProfile   string
	StorageClass    string
}

type MediaSourceRegistration struct {
	PanelID        string
	CatalogVersion int64
	SourceEpoch    int64
	FS             vfs.VFS
	Path           string
	Item           vfs.VFSItem
	LocalPath      string
	// Directory previews use the panel's snapshot of the file link setting.
	ResolveFileSymlinks bool
}

// A filesystem can opt into short-lived preview readers. On Windows even a
// delete-shared reader can prevent replacing the file with a staged save.
type mediaPreviewOpener interface {
	OpenPreview(context.Context, string) (vfs.ReadAtCloser, error)
}

type mediaRangeKey struct {
	offset int64
	length int
}

type mediaRangeFlight struct {
	done    chan struct{}
	cancel  context.CancelFunc
	waiters int
	data    []byte
	err     error
}

type mediaMaterializeFlight struct {
	done    chan struct{}
	cancel  context.CancelFunc
	waiters int
	path    string
	size    int64
	err     error
}

type mediaOpenFlight struct {
	done    chan struct{}
	cancel  context.CancelFunc
	waiters int
	handle  vfs.ReadAtCloser
	err     error
}

type ExtUiMediaResource struct {
	broker          *ExtUiMediaBroker
	Id              string
	SourceKey       string
	version         string
	versionStrength string
	Size            int64
	SizeKnown       bool
	AccessProfile   vfs.ReadAccessProfile
	StorageClass    vfs.StorageClass
	fs              vfs.VFS
	Path            string
	expected        vfs.VFSItem

	mu              sync.Mutex
	validRefs       int
	active          int
	handle          vfs.ReadAtCloser
	openFlight      *mediaOpenFlight
	validated       bool
	ioMu            sync.Mutex
	ranges          map[mediaRangeKey][]byte
	rangeBytes      int
	rangeFlights    map[mediaRangeKey]*mediaRangeFlight
	materialized    string
	materializedOwn bool
	materializedLen int64
	materializing   *mediaMaterializeFlight
	leaseIDs        map[string]struct{}
	vfsLeaseKey     string
	releasePending  bool
	lastUsed        time.Time

	// Broker accounting is mirrored per resource so a concurrent cache mutation
	// can reconcile the global counters and candidate sets from current state,
	// rather than applying a stale delta after another eviction.
	accountedHandle          bool
	accountedRangeBytes      int
	accountedMaterializedLen int64
}

type extUiMediaPanelState struct {
	revision int64
	ids      map[string]struct{}
}

type extUiMediaVFSLease struct {
	original vfs.VFS
	fs       vfs.VFS
	owned    bool
	refs     int
}

type ExtUiMediaBroker struct {
	mu        sync.Mutex
	secret    [32]byte
	tempDir   string
	closed    bool
	resources map[string]*ExtUiMediaResource
	panels    map[string]extUiMediaPanelState
	vfsLeases map[string]*extUiMediaVFSLease
	leases    map[string]string // lease id -> resource id

	openHandles             int
	rangeCacheBytes         int
	ownMaterializationBytes int64
	openHandleCandidates    map[*ExtUiMediaResource]struct{}
	rangeCacheCandidates    map[*ExtUiMediaResource]struct{}
	materializeCandidates   map[*ExtUiMediaResource]struct{}
	globalSweepVisits       uint64 // diagnostics/tests: resources visited by threshold sweeps
	operationWG             sync.WaitGroup
	flightWG                sync.WaitGroup
	directoryPreviews       *directoryPreviewRegistry
	officeDocuments         map[string]*officeResource
	officeThumbnailSlots    chan struct{}
}

// NewExtUiMediaBroker creates an isolated resource and lease registry for a Qt session.
func NewExtUiMediaBroker() (*ExtUiMediaBroker, error) {
	tempDir, err := os.MkdirTemp("", "f4-gallery-media-*")
	if err != nil {
		return nil, err
	}
	b := &ExtUiMediaBroker{
		directoryPreviews:     newDirectoryPreviewRegistry(),
		officeThumbnailSlots:  make(chan struct{}, 2),
		tempDir:               tempDir,
		resources:             make(map[string]*ExtUiMediaResource),
		panels:                make(map[string]extUiMediaPanelState),
		vfsLeases:             make(map[string]*extUiMediaVFSLease),
		leases:                make(map[string]string),
		openHandleCandidates:  make(map[*ExtUiMediaResource]struct{}),
		rangeCacheCandidates:  make(map[*ExtUiMediaResource]struct{}),
		materializeCandidates: make(map[*ExtUiMediaResource]struct{}),
	}
	if _, err := rand.Read(b.secret[:]); err != nil {
		_ = os.RemoveAll(tempDir)
		return nil, err
	}
	return b, nil
}

func mediaComparableIdentity(value any) string {
	if value == nil {
		return "nil"
	}
	rv := reflect.ValueOf(value)
	switch rv.Kind() {
	case reflect.Pointer, reflect.Chan, reflect.Func, reflect.Map, reflect.Slice, reflect.UnsafePointer:
		if rv.IsNil() {
			return fmt.Sprintf("%T:nil", value)
		}
		return fmt.Sprintf("%T:%x", value, rv.Pointer())
	default:
		return fmt.Sprintf("%T:%v", value, value)
	}
}

func mediaVFSInstanceKey(filesystem vfs.VFS) string {
	return mediaComparableIdentity(filesystem)
}

func mediaAccessEpoch(filesystem vfs.VFS) string {
	if filesystem == nil {
		return "nil"
	}
	caps := filesystem.GetCapabilities()
	if caps.StorageClass == vfs.StorageClassLocal || (caps.StorageClass == "" && caps.ReadAccess == vfs.ReadAccessDirectLocal) {
		return "local"
	}
	if session, ok := filesystem.(vfs.SessionIdentity); ok {
		if key := session.SessionKey(); key != nil {
			return mediaComparableIdentity(key)
		}
	}
	return mediaVFSInstanceKey(filesystem)
}

func mediaSourceNamespace(filesystem vfs.VFS) string {
	if filesystem != nil {
		caps := filesystem.GetCapabilities()
		if caps.StorageClass == vfs.StorageClassLocal || (caps.StorageClass == "" && caps.ReadAccess == vfs.ReadAccessDirectLocal) {
			return "local"
		}
	}
	if stable, ok := filesystem.(vfs.StableDirectoryIdentity); ok {
		if key := stable.StableDirectoryKey(); key != nil {
			return "stable:" + mediaComparableIdentity(key)
		}
	}
	if session, ok := filesystem.(vfs.SessionIdentity); ok {
		if key := session.SessionKey(); key != nil {
			return "session:" + mediaComparableIdentity(key)
		}
	}
	return "instance:" + mediaVFSInstanceKey(filesystem)
}

func mediaCanonicalPath(filesystem vfs.VFS, path string) string {
	if filesystem == nil {
		return path
	}
	// Standalone RPC catalogs already use the provider's public paths. Asking
	// the plugin to normalize one could block the UI during registration.
	switch filesystem.(type) {
	case *rpcURIVFS, *rpcURIMediaVFS:
		return path
	}
	if absolute, err := filesystem.Abs(path); err == nil && absolute != "" {
		return absolute
	}
	return path
}

func MediaSourceKey(filesystem vfs.VFS, path string) string {
	h := sha256.New()
	_, _ = io.WriteString(h, fmt.Sprintf("%T", filesystem))
	_, _ = h.Write([]byte{0})
	_, _ = io.WriteString(h, mediaSourceNamespace(filesystem))
	_, _ = h.Write([]byte{0})
	_, _ = io.WriteString(h, mediaCanonicalPath(filesystem, path))
	return fmt.Sprintf("source-%x", h.Sum(nil)[:20])
}

// HasMediaVersion reports whether a listing can identify the same content
// across observations, without allocating a formatted version for each row.
func HasMediaVersion(item vfs.VFSItem) bool {
	return item.Revision != "" || semantic.SemanticMTimeNanos(item.MTime) != 0 || item.SizeKnown || item.Size != 0
}

func MediaVersion(item vfs.VFSItem, local bool, catalogVersion int64) (string, string) {
	if item.Revision != "" {
		return item.Revision, "strong"
	}
	mtime := semantic.SemanticMTimeNanos(item.MTime)
	if HasMediaVersion(item) {
		if local {
			return fmt.Sprintf("%d:%d", mtime, item.Size), "localStat"
		}
		return fmt.Sprintf("%d:%d", mtime, item.Size), "weakRemote"
	}
	return fmt.Sprintf("session:%d", catalogVersion), "session"
}

func MediaSourceVersion(filesystem vfs.VFS, item vfs.VFSItem, local bool, catalogVersion, sourceEpoch int64) (string, string) {
	version, strength := MediaVersion(item, local, catalogVersion)
	if strength != "session" {
		return version, strength
	}
	// With no provider revision or useful stat tuple, a completed directory
	// read is the only observation that bounds the bytes. Sort, filter, and
	// grouping revisions are projections of that listing, so only the source
	// epoch (advanced by a new observation) may invalidate this identity.
	identity := fmt.Sprintf("%s\x00session\x00%d", mediaAccessEpoch(filesystem), sourceEpoch)
	sum := sha256.Sum256([]byte(identity))
	return fmt.Sprintf("session-%x", sum[:16]), strength
}

func MediaStorageClass(caps vfs.VFSCapabilities, localPath string) vfs.StorageClass {
	if localPath != "" {
		return vfs.StorageClassLocal
	}
	if caps.StorageClass != "" {
		return caps.StorageClass
	}
	if caps.ReadAccess == vfs.ReadAccessDirectLocal {
		return vfs.StorageClassLocal
	}
	return vfs.StorageClassUnknown
}

func (b *ExtUiMediaBroker) resourceID(sourceKey, version, accessEpoch string) string {
	mac := hmac.New(sha256.New, b.secret[:])
	_, _ = io.WriteString(mac, sourceKey)
	_, _ = mac.Write([]byte{0})
	_, _ = io.WriteString(mac, version)
	_, _ = mac.Write([]byte{0})
	_, _ = io.WriteString(mac, accessEpoch)
	return fmt.Sprintf("resource-%x", mac.Sum(nil)[:20])
}

func mediaVFSLeaseKey(filesystem vfs.VFS) string {
	return mediaVFSInstanceKey(filesystem) + "\x00" + mediaAccessEpoch(filesystem)
}

func (b *ExtUiMediaBroker) vfsLeaseLocked(filesystem vfs.VFS) (string, *extUiMediaVFSLease, error) {
	key := mediaVFSLeaseKey(filesystem)
	if lease := b.vfsLeases[key]; lease != nil {
		lease.refs++
		return key, lease, nil
	}
	var clone vfs.VFS
	if remote, ok := filesystem.(*rpcURIVFS); ok {
		clone = &rpcURIMediaVFS{rpcURIVFS: remote}
	} else {
		clone = filesystem.Clone()
	}
	if clone == nil {
		return "", nil, errors.New("VFS clone returned nil")
	}
	owned := mediaVFSInstanceKey(clone) != mediaVFSInstanceKey(filesystem)
	lease := &extUiMediaVFSLease{original: filesystem, fs: clone, owned: owned, refs: 1}
	b.vfsLeases[key] = lease
	return key, lease, nil
}

func (b *ExtUiMediaBroker) Register(reg MediaSourceRegistration) ImageSourceDescriptor {
	return b.registerMediaSource(reg, false)
}

func (b *ExtUiMediaBroker) registerMediaSource(reg MediaSourceRegistration, previewReference bool) ImageSourceDescriptor {
	if reg.FS == nil || reg.Item.IsDir {
		return ImageSourceDescriptor{}
	}
	path := mediaCanonicalPath(reg.FS, reg.Path)
	caps := reg.FS.GetCapabilities()
	profile := caps.ReadAccess
	storage := MediaStorageClass(caps, reg.LocalPath)
	version, strength := MediaSourceVersion(reg.FS, reg.Item, storage == vfs.StorageClassLocal, reg.CatalogVersion, reg.SourceEpoch)
	sourceKey := MediaSourceKey(reg.FS, path)
	id := b.resourceID(sourceKey, version, mediaAccessEpoch(reg.FS))

	b.mu.Lock()
	defer b.mu.Unlock()
	if b.closed {
		return ImageSourceDescriptor{}
	}
	resource := b.resources[id]
	if resource == nil {
		leaseKey, lease, err := b.vfsLeaseLocked(reg.FS)
		if err != nil {
			return ImageSourceDescriptor{
				SourceKey: sourceKey, Version: version, VersionStrength: strength,
				Size: reg.Item.Size, SizeKnown: reg.Item.SizeKnown || reg.Item.Size != 0,
				AccessProfile: profile.String(), StorageClass: storage.String(),
			}
		}
		resource = &ExtUiMediaResource{
			broker: b,
			Id:     id, SourceKey: sourceKey, version: version, versionStrength: strength,
			Size: reg.Item.Size, SizeKnown: reg.Item.SizeKnown || reg.Item.Size != 0,
			AccessProfile: profile, StorageClass: storage, fs: lease.fs, Path: path,
			expected: reg.Item, ranges: make(map[mediaRangeKey][]byte),
			rangeFlights: make(map[mediaRangeKey]*mediaRangeFlight),
			leaseIDs:     make(map[string]struct{}), vfsLeaseKey: leaseKey, lastUsed: time.Now(),
		}
		b.resources[id] = resource
	}
	if previewReference {
		resource.mu.Lock()
		resource.validRefs++
		resource.mu.Unlock()
	}
	return ImageSourceDescriptor{
		ResourceID: id, SourceKey: sourceKey, Version: version, VersionStrength: strength,
		Size: resource.Size, SizeKnown: resource.SizeKnown,
		AccessProfile: profile.String(), StorageClass: storage.String(),
	}
}

// CommitPanel atomically advances a panel's catalog binding. Resource ids from
// an older catalog stop authorizing reads immediately, while sources shared by
// another panel stay valid.
func (b *ExtUiMediaBroker) CommitPanel(panelID string, revision int64, ids []string) {
	if panelID == "" {
		return
	}
	next := make(map[string]struct{}, len(ids))
	for _, id := range ids {
		if id != "" {
			next[id] = struct{}{}
		}
	}

	b.mu.Lock()
	if b.closed {
		b.mu.Unlock()
		return
	}
	previous := b.panels[panelID]
	// Catalog revisions are monotonic only for one FileSystemPanel lifetime.
	// Semantic ids are pointer-derived, so a panel created after a workspace is
	// closed may legitimately reuse the same id with a lower revision. Scene
	// export is synchronous and authoritative; treating that commit as a new
	// binding also prevents a stale panel record from denying every resource in
	// the replacement panel.
	toRetire := make([]*ExtUiMediaResource, 0)
	for id := range previous.ids {
		if _, retained := next[id]; retained {
			continue
		}
		if resource := b.resources[id]; resource != nil {
			resource.mu.Lock()
			resource.validRefs--
			if resource.validRefs <= 0 {
				resource.validRefs = 0
				resource.releasePending = true
				if resource.active == 0 && len(resource.leaseIDs) == 0 {
					toRetire = append(toRetire, resource)
				}
			}
			resource.mu.Unlock()
		}
	}
	for id := range next {
		if _, retained := previous.ids[id]; retained {
			continue
		}
		if resource := b.resources[id]; resource != nil {
			resource.mu.Lock()
			resource.validRefs++
			resource.mu.Unlock()
		}
	}
	b.panels[panelID] = extUiMediaPanelState{revision: revision, ids: next}
	b.mu.Unlock()
	for _, resource := range toRetire {
		b.retireResource(resource)
	}
}

// CommitScenePanels retires bindings for panels which no longer exist in the
// complete semantic scene. ExportSemanticScene visits every workspace before
// the application adapter calls this method, so an inactive workspace remains
// observed while a closed workspace releases its resource registry and VFS
// clone/session leases promptly.
func (b *ExtUiMediaBroker) CommitScenePanels(panelIDs []string) {
	b.retainDirectoryPanels(panelIDs)
	observed := make(map[string]struct{}, len(panelIDs))
	for _, panelID := range panelIDs {
		if panelID != "" {
			observed[panelID] = struct{}{}
		}
	}

	b.mu.Lock()
	if b.closed {
		b.mu.Unlock()
		return
	}
	toRetire := make([]*ExtUiMediaResource, 0)
	for panelID, panel := range b.panels {
		if _, retained := observed[panelID]; retained {
			continue
		}
		delete(b.panels, panelID)
		for id := range panel.ids {
			resource := b.resources[id]
			if resource == nil {
				continue
			}
			resource.mu.Lock()
			resource.validRefs--
			if resource.validRefs <= 0 {
				resource.validRefs = 0
				resource.releasePending = true
				if resource.active == 0 && len(resource.leaseIDs) == 0 {
					toRetire = append(toRetire, resource)
				}
			}
			resource.mu.Unlock()
		}
	}
	b.mu.Unlock()
	for _, resource := range toRetire {
		b.retireResource(resource)
	}
}

func (b *ExtUiMediaBroker) acquire(id string) (*ExtUiMediaResource, error) {
	b.mu.Lock()
	if b.closed {
		b.mu.Unlock()
		return nil, errMediaUnknownResource
	}
	resource := b.resources[id]
	if resource != nil {
		b.operationWG.Add(1)
	}
	b.mu.Unlock()
	if resource == nil {
		return nil, errMediaUnknownResource
	}
	resource.mu.Lock()
	defer resource.mu.Unlock()
	if resource.validRefs <= 0 {
		b.operationWG.Done()
		return nil, errMediaUnknownResource
	}
	resource.active++
	resource.lastUsed = time.Now()
	return resource, nil
}

func (r *ExtUiMediaResource) finish() {
	r.mu.Lock()
	r.active--
	r.unlockAfterUse()
}

// unlockAfterUse drops r.mu and handles the last user, whether it was a read,
// a shared flight or a lease on a materialized path.
func (r *ExtUiMediaResource) unlockAfterUse() {
	idleNow := r.active == 0
	retireNow := idleNow && r.validRefs == 0 && len(r.leaseIDs) == 0
	closeNow := !retireNow && idleNow && r.releasePending && len(r.leaseIDs) == 0
	if closeNow {
		r.releasePending = false
	}
	r.mu.Unlock()
	if retireNow {
		r.broker.retireResource(r)
	} else if closeNow {
		r.closeCached()
	} else if idleNow {
		if _, preview := r.fs.(mediaPreviewOpener); preview {
			// Keep versioned range bytes without pinning the underlying file.
			r.closeIdleHandle()
			return
		}
		// Both a broker caller and its shared flight hold activity references.
		// Whichever one releases the final reference must also release a remote
		// transport handle; doing this only from the flight leaves a scheduling
		// race that can permanently consume every slot in a small AFC pool.
		if !r.closeMaterializedTransportHandle() {
			r.closeTransientRangeHandle()
		}
	}
}

func (r *ExtUiMediaResource) profileAndValid() (string, bool) {
	r.mu.Lock()
	defer r.mu.Unlock()
	return r.AccessProfile.String(), r.validRefs > 0
}

func (r *ExtUiMediaResource) validate(ctx context.Context) error {
	r.mu.Lock()
	if r.validated {
		r.mu.Unlock()
		MediaTimingResourceEmit(ctx, "broker.validate.cached", "go.media", r)
		return nil
	}
	r.mu.Unlock()
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.stat.begin", "go.media", startedNs, r)
	item, err := r.fs.Stat(ctx, r.Path)
	if err != nil {
		finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.stat.end", "go.media", finishedNs, r,
			"durationNs", finishedNs-startedNs, "ok", false, "error", err.Error())
		return err
	}
	valid := false
	switch r.versionStrength {
	case "strong":
		valid = item.Revision != "" && item.Revision == r.expected.Revision
	case "localStat", "weakRemote":
		valid = item.Size == r.expected.Size && semantic.SemanticMTimeNanos(item.MTime) == semantic.SemanticMTimeNanos(r.expected.MTime)
	case "session":
		valid = true
	}
	if !valid {
		finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.stat.end", "go.media", finishedNs, r,
			"durationNs", finishedNs-startedNs, "ok", false,
			"error", errMediaSourceChanged.Error())
		return errMediaSourceChanged
	}
	r.mu.Lock()
	r.validated = true
	r.mu.Unlock()
	finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.stat.end", "go.media", finishedNs, r,
		"durationNs", finishedNs-startedNs, "ok", true)
	return nil
}

func (r *ExtUiMediaResource) ensureHandle(ctx context.Context) (vfs.ReadAtCloser, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	r.mu.Lock()
	if r.handle != nil {
		handle := r.handle
		r.mu.Unlock()
		MediaTimingResourceEmit(ctx, "broker.open.cached", "go.media", r)
		return handle, nil
	}
	if flight := r.openFlight; flight != nil {
		flight.waiters++
		waiters := flight.waiters
		r.mu.Unlock()
		MediaTimingResourceEmit(ctx, "broker.open.join", "go.media", r,
			"waiters", waiters)
		return waitMediaOpen(ctx, r, flight)
	}
	flightCtx, cancel := context.WithCancel(mediatiming.MediaTimingDetachedContext(ctx))
	flight := &mediaOpenFlight{done: make(chan struct{}), cancel: cancel, waiters: 1}
	r.openFlight = flight
	r.mu.Unlock()
	MediaTimingResourceEmit(ctx, "broker.open.owner", "go.media", r)
	r.broker.flightWG.Add(1)
	go func() {
		defer r.broker.flightWG.Done()
		r.performOpen(flightCtx, flight)
	}()
	return waitMediaOpen(ctx, r, flight)
}

func waitMediaOpen(ctx context.Context, resource *ExtUiMediaResource, flight *mediaOpenFlight) (vfs.ReadAtCloser, error) {
	select {
	case <-flight.done:
		return flight.handle, flight.err
	case <-ctx.Done():
		resource.mu.Lock()
		if resource.openFlight == flight {
			flight.waiters--
			if flight.waiters == 0 {
				flight.cancel()
			}
		}
		resource.mu.Unlock()
		return nil, ctx.Err()
	}
}

func (r *ExtUiMediaResource) performOpen(ctx context.Context, flight *mediaOpenFlight) {
	defer flight.cancel()
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.open.begin", "go.media", startedNs, r)
	err := r.validate(ctx)
	var handle vfs.ReadAtCloser
	if err == nil {
		openStartedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.vfs_open.begin", "go.media", openStartedNs, r)
		if preview, ok := r.fs.(mediaPreviewOpener); ok {
			handle, err = preview.OpenPreview(ctx, r.Path)
		} else {
			handle, err = r.fs.Open(ctx, r.Path)
		}
		openFinishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.vfs_open.end", "go.media", openFinishedNs, r,
			"durationNs", openFinishedNs-openStartedNs, "ok", err == nil,
			"error", mediatiming.MediaTimingError(err))
	}
	if err == nil && ctx.Err() != nil {
		err = ctx.Err()
	}
	r.broker.mu.Lock()
	r.mu.Lock()
	if err == nil {
		if flight.waiters <= 0 {
			err = context.Canceled
		} else if r.broker.closed || r.broker.resources[r.Id] != r || r.validRefs <= 0 {
			err = errMediaUnknownResource
		} else {
			r.handle = handle
			if !r.accountedHandle {
				r.broker.openHandles++
			}
			r.accountedHandle = true
			r.broker.openHandleCandidates[r] = struct{}{}
			if profiler, ok := handle.(vfs.ReadAccessProfiler); ok {
				r.AccessProfile = profiler.ReadAccessProfile()
			}
		}
	}
	var rejectedHandle vfs.ReadAtCloser
	if err != nil && handle != nil {
		rejectedHandle = handle
		handle = nil
	}
	flight.handle = handle
	flight.err = err
	if r.openFlight == flight {
		r.openFlight = nil
	}
	close(flight.done)
	r.mu.Unlock()
	r.broker.mu.Unlock()
	if rejectedHandle != nil {
		_ = rejectedHandle.Close()
	}
	finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.open.end", "go.media", finishedNs, r,
		"durationNs", finishedNs-startedNs, "ok", err == nil,
		"error", mediatiming.MediaTimingError(err))
}

func (r *ExtUiMediaResource) readAt(ctx context.Context, data []byte, offset int64) (n int, err error) {
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.read_at.begin", "go.media", startedNs, r,
		"offset", offset, "requestedBytes", len(data))
	defer func() {
		finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.read_at.end", "go.media", finishedNs, r,
			"offset", offset, "requestedBytes", len(data), "bytes", n,
			"durationNs", finishedNs-startedNs, "ok", err == nil || errors.Is(err, io.EOF),
			"eof", errors.Is(err, io.EOF), "error", mediatiming.MediaTimingError(err))
	}()
	for {
		handle, handleErr := r.ensureHandle(ctx)
		if handleErr != nil {
			return 0, handleErr
		}

		// A caller can obtain a shared handle just before another operation is
		// canceled. Serialize the current-handle check, I/O, detach and Close so
		// the canceled operation cannot close a handle underneath the next one.
		lockStartedNs := navtrace.NavigationBenchmarkMonotonicNs()
		r.ioMu.Lock()
		lockFinishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.read_at.locked", "go.media", lockFinishedNs, r,
			"offset", offset, "waitNs", lockFinishedNs-lockStartedNs)
		r.mu.Lock()
		if r.handle != handle {
			r.mu.Unlock()
			r.ioMu.Unlock()
			continue
		}
		r.mu.Unlock()

		n, readErr := handle.ReadAt(ctx, data, offset)
		if ctx.Err() != nil {
			r.mu.Lock()
			detached := r.handle == handle
			if detached {
				r.handle = nil
				r.validated = false
			}
			r.mu.Unlock()
			if detached {
				_ = handle.Close()
				r.broker.syncResourceAccounting(r)
			}
			r.ioMu.Unlock()
			return n, ctx.Err()
		}
		if readErr != nil && !errors.Is(readErr, io.EOF) {
			// A remote read can fail without canceling the caller's context (for
			// example when AFC reports a lost transfer). Do not leave that
			// poisoned handle installed: subsequent retries would reuse it and
			// fail forever instead of reopening the source.
			r.mu.Lock()
			detached := r.handle == handle
			if detached {
				r.handle = nil
				r.validated = false
			}
			r.mu.Unlock()
			if detached {
				_ = handle.Close()
				r.broker.syncResourceAccounting(r)
			}
		}
		r.ioMu.Unlock()
		return n, readErr
	}
}

func (b *ExtUiMediaBroker) ReadRange(ctx context.Context, id string, offset int64, length int) (data []byte, profile string, err error) {
	if offset < 0 || length <= 0 || length > extUiMediaMaxRangeSize || offset > int64(^uint64(0)>>1)-int64(length) {
		return nil, "", errMediaTooLarge
	}
	resource, acquireErr := b.acquire(id)
	if acquireErr != nil {
		return nil, "", acquireErr
	}
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	cacheOutcome := "miss"
	MediaTimingResourceEmitAt(ctx, "broker.range.begin", "go.media", startedNs, resource,
		"offset", offset, "requestedBytes", length)
	defer func() {
		finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.range.end", "go.media", finishedNs, resource,
			"offset", offset, "requestedBytes", length, "bytes", len(data),
			"durationNs", finishedNs-startedNs, "cache", cacheOutcome,
			"ok", err == nil, "error", mediatiming.MediaTimingError(err))
		resource.finish()
		b.operationWG.Done()
		b.evictIdleHandles(nil)
	}()
	if resource.SizeKnown && offset >= resource.Size {
		profile, valid := resource.profileAndValid()
		if !valid {
			return nil, profile, errMediaUnknownResource
		}
		cacheOutcome = "eof"
		return []byte{}, profile, nil
	}
	if resource.SizeKnown && offset+int64(length) > resource.Size {
		length = int(resource.Size - offset)
	}
	key := mediaRangeKey{offset: offset, length: length}
	resource.mu.Lock()
	if cached, ok := resource.ranges[key]; ok {
		data := append([]byte(nil), cached...)
		profile := resource.AccessProfile.String()
		valid := resource.validRefs > 0
		resource.mu.Unlock()
		if !valid {
			return nil, profile, errMediaUnknownResource
		}
		cacheOutcome = "exact"
		return data, profile, nil
	}
	for cachedKey, cached := range resource.ranges {
		start := key.offset - cachedKey.offset
		if start < 0 || start+int64(key.length) > int64(len(cached)) {
			continue
		}
		data := append([]byte(nil), cached[start:start+int64(key.length)]...)
		profile := resource.AccessProfile.String()
		valid := resource.validRefs > 0
		resource.mu.Unlock()
		if !valid {
			return nil, profile, errMediaUnknownResource
		}
		cacheOutcome = "covering"
		return data, profile, nil
	}
	if flight := resource.rangeFlights[key]; flight != nil {
		flight.waiters++
		waiters := flight.waiters
		resource.mu.Unlock()
		cacheOutcome = "joined"
		MediaTimingResourceEmit(ctx, "broker.range.join", "go.media", resource,
			"offset", offset, "requestedBytes", length, "waiters", waiters)
		return waitMediaRange(ctx, resource, key, flight)
	}
	flightCtx, cancel := context.WithCancel(mediatiming.MediaTimingDetachedContext(ctx))
	flight := &mediaRangeFlight{done: make(chan struct{}), cancel: cancel, waiters: 1}
	resource.rangeFlights[key] = flight
	// The shared operation owns an activity reference independently of its
	// callers, so canceling one waiter cannot let release close its handle.
	resource.active++
	resource.mu.Unlock()
	cacheOutcome = "owner"
	MediaTimingResourceEmit(ctx, "broker.range.owner", "go.media", resource,
		"offset", offset, "requestedBytes", length)
	resource.broker.flightWG.Add(1)
	go func() {
		defer resource.broker.flightWG.Done()
		resource.performRange(flightCtx, key, flight)
	}()
	return waitMediaRange(ctx, resource, key, flight)
}

func waitMediaRange(ctx context.Context, resource *ExtUiMediaResource, key mediaRangeKey, flight *mediaRangeFlight) ([]byte, string, error) {
	select {
	case <-flight.done:
		profile, valid := resource.profileAndValid()
		if !valid {
			return nil, profile, errMediaUnknownResource
		}
		return append([]byte(nil), flight.data...), profile, flight.err
	case <-ctx.Done():
		resource.mu.Lock()
		if resource.rangeFlights[key] == flight {
			flight.waiters--
			if flight.waiters == 0 {
				flight.cancel()
			}
		}
		profile := resource.AccessProfile.String()
		resource.mu.Unlock()
		return nil, profile, ctx.Err()
	}
}

func (resource *ExtUiMediaResource) performRange(ctx context.Context, key mediaRangeKey, flight *mediaRangeFlight) {
	defer flight.cancel()
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.range_flight.begin", "go.media", startedNs, resource,
		"offset", key.offset, "requestedBytes", key.length)
	defer resource.broker.evictIdleHandles(nil)
	var err error
	var data []byte
	if err == nil && key.length > 0 {
		buf := make([]byte, key.length)
		n, readErr := resource.readAt(ctx, buf, key.offset)
		if readErr != nil && !errors.Is(readErr, io.EOF) {
			err = readErr
		} else {
			data = buf[:n]
		}
	}
	resource.mu.Lock()
	if err == nil {
		if resource.rangeBytes+len(data) > extUiMediaRangeCacheSize {
			resource.ranges = make(map[mediaRangeKey][]byte)
			resource.rangeBytes = 0
		}
		resource.ranges[key] = append([]byte(nil), data...)
		resource.rangeBytes += len(data)
	}
	flight.data = append([]byte(nil), data...)
	flight.err = err
	delete(resource.rangeFlights, key)
	resource.mu.Unlock()
	// Drop the flight's reference before waking callers. The last ReadRange
	// must be able to release the file before returning to its caller.
	resource.finish()
	close(flight.done)
	resource.broker.syncResourceAccounting(resource)
	resource.broker.evictRangeCaches(resource)
	finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.range_flight.end", "go.media", finishedNs, resource,
		"offset", key.offset, "requestedBytes", key.length, "bytes", len(data),
		"durationNs", finishedNs-startedNs, "ok", err == nil,
		"error", mediatiming.MediaTimingError(err))
}

// syncResourceAccounting updates counters and eviction membership from one
// coherent resource snapshot. Calls are made after mutating the resource and
// use the broker -> resource lock order shared by registration/retirement.
// Per-resource mirrors prevent a delayed sync from replaying a stale delta if
// another goroutine evicted the same cache in the meantime.
func (b *ExtUiMediaBroker) syncResourceAccounting(resource *ExtUiMediaResource) {
	if resource == nil {
		return
	}
	b.mu.Lock()
	resource.mu.Lock()
	registered := !b.closed && b.resources[resource.Id] == resource

	hasHandle := registered && resource.handle != nil
	if hasHandle != resource.accountedHandle {
		if hasHandle {
			b.openHandles++
		} else {
			b.openHandles--
		}
		resource.accountedHandle = hasHandle
	}
	if hasHandle {
		b.openHandleCandidates[resource] = struct{}{}
	} else {
		delete(b.openHandleCandidates, resource)
	}

	rangeBytes := 0
	if registered {
		rangeBytes = resource.rangeBytes
	}
	b.rangeCacheBytes += rangeBytes - resource.accountedRangeBytes
	resource.accountedRangeBytes = rangeBytes
	if rangeBytes > 0 {
		b.rangeCacheCandidates[resource] = struct{}{}
	} else {
		delete(b.rangeCacheCandidates, resource)
	}

	materializedLen := int64(0)
	if registered && resource.materializedOwn && resource.materializedLen > 0 {
		materializedLen = resource.materializedLen
	}
	b.ownMaterializationBytes += materializedLen - resource.accountedMaterializedLen
	resource.accountedMaterializedLen = materializedLen
	if materializedLen > 0 {
		b.materializeCandidates[resource] = struct{}{}
	} else {
		delete(b.materializeCandidates, resource)
	}

	if b.openHandles < 0 {
		b.openHandles = 0
	}
	if b.rangeCacheBytes < 0 {
		b.rangeCacheBytes = 0
	}
	if b.ownMaterializationBytes < 0 {
		b.ownMaterializationBytes = 0
	}
	resource.mu.Unlock()
	b.mu.Unlock()
}

func (b *ExtUiMediaBroker) evictRangeCaches(except *ExtUiMediaResource) {
	b.mu.Lock()
	if b.closed || b.rangeCacheBytes <= extUiMediaTotalRangeCache {
		b.mu.Unlock()
		return
	}
	total := b.rangeCacheBytes
	resources := make([]*ExtUiMediaResource, 0, len(b.rangeCacheCandidates))
	for resource := range b.rangeCacheCandidates {
		resources = append(resources, resource)
	}
	b.globalSweepVisits += uint64(len(resources))
	b.mu.Unlock()
	type candidate struct {
		resource *ExtUiMediaResource
		bytes    int
		lastUsed time.Time
	}
	candidates := make([]candidate, 0, len(resources))
	for _, resource := range resources {
		resource.mu.Lock()
		if resource.rangeBytes > 0 {
			if resource != except {
				candidates = append(candidates, candidate{resource: resource, bytes: resource.rangeBytes, lastUsed: resource.lastUsed})
			}
		}
		resource.mu.Unlock()
	}
	if total <= extUiMediaTotalRangeCache {
		return
	}
	sort.Slice(candidates, func(i, j int) bool { return candidates[i].lastUsed.Before(candidates[j].lastUsed) })
	for _, current := range candidates {
		if total <= extUiMediaTotalRangeCache {
			break
		}
		current.resource.mu.Lock()
		removed := current.resource.rangeBytes
		current.resource.ranges = make(map[mediaRangeKey][]byte)
		current.resource.rangeBytes = 0
		current.resource.mu.Unlock()
		total -= removed
		b.syncResourceAccounting(current.resource)
	}
}

func localBackingPath(handle vfs.ReadAtCloser) (string, bool) {
	backing, ok := handle.(vfs.LocalBackingReader)
	if !ok {
		return "", false
	}
	path, ok := backing.LocalPath()
	if !ok || path == "" || !filepath.IsAbs(path) {
		return "", false
	}
	return filepath.Clean(path), true
}

func mediaHandleSize(handle vfs.ReadAtCloser, fallback int64) int64 {
	if size := handle.Size(); size >= 0 {
		return size
	}
	return fallback
}

// materializationLimitApplies reports whether a source would require an owned
// full-file copy before Qt can open it. Direct-local resources are expected to
// expose their native path through LocalBackingReader, but keep the policy
// unbounded for that profile as a fallback for local VFS implementations that
// only provide a readable handle.
func (r *ExtUiMediaResource) materializationLimitApplies() bool {
	r.mu.Lock()
	storage, profile := r.StorageClass, r.AccessProfile
	r.mu.Unlock()
	return storage != vfs.StorageClassLocal && profile != vfs.ReadAccessDirectLocal
}

func (r *ExtUiMediaResource) cachedContiguousPrefix() []byte {
	type segment struct {
		offset int64
		data   []byte
	}
	r.mu.Lock()
	segments := make([]segment, 0, len(r.ranges))
	for key, data := range r.ranges {
		if len(data) > 0 {
			segments = append(segments, segment{offset: key.offset, data: append([]byte(nil), data...)})
		}
	}
	r.mu.Unlock()
	sort.Slice(segments, func(i, j int) bool {
		if segments[i].offset == segments[j].offset {
			return len(segments[i].data) > len(segments[j].data)
		}
		return segments[i].offset < segments[j].offset
	})
	var prefix []byte
	for _, current := range segments {
		next := int64(len(prefix))
		if current.offset > next {
			break
		}
		end := current.offset + int64(len(current.data))
		if end <= next {
			continue
		}
		prefix = append(prefix, current.data[next-current.offset:]...)
	}
	return prefix
}

func (r *ExtUiMediaResource) materialize(ctx context.Context, tempDir string) (string, int64, error) {
	r.mu.Lock()
	if r.materialized != "" {
		path, size := r.materialized, r.materializedLen
		r.mu.Unlock()
		MediaTimingResourceEmit(ctx, "broker.materialize.cached", "go.media", r,
			"bytes", size)
		return path, size, nil
	}
	if flight := r.materializing; flight != nil {
		flight.waiters++
		waiters := flight.waiters
		r.mu.Unlock()
		MediaTimingResourceEmit(ctx, "broker.materialize.join", "go.media", r,
			"waiters", waiters)
		return waitMediaMaterialization(ctx, r, flight)
	}
	flightCtx, cancel := context.WithCancel(mediatiming.MediaTimingDetachedContext(ctx))
	flight := &mediaMaterializeFlight{done: make(chan struct{}), cancel: cancel, waiters: 1}
	r.materializing = flight
	r.active++
	r.mu.Unlock()
	MediaTimingResourceEmit(ctx, "broker.materialize.owner", "go.media", r)
	r.broker.flightWG.Add(1)
	go func() {
		defer r.broker.flightWG.Done()
		r.performMaterialization(flightCtx, tempDir, flight)
	}()
	return waitMediaMaterialization(ctx, r, flight)
}

func waitMediaMaterialization(ctx context.Context, resource *ExtUiMediaResource, flight *mediaMaterializeFlight) (string, int64, error) {
	select {
	case <-flight.done:
		_, valid := resource.profileAndValid()
		if !valid {
			return "", 0, errMediaUnknownResource
		}
		return flight.path, flight.size, flight.err
	case <-ctx.Done():
		resource.mu.Lock()
		if resource.materializing == flight {
			flight.waiters--
			if flight.waiters == 0 {
				flight.cancel()
			}
		}
		resource.mu.Unlock()
		return "", 0, ctx.Err()
	}
}

func (r *ExtUiMediaResource) performMaterialization(ctx context.Context, tempDir string, flight *mediaMaterializeFlight) {
	defer flight.cancel()
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.materialize_flight.begin", "go.media", startedNs, r)
	defer r.broker.evictIdleHandles(nil)
	path, size, own, err := r.materializeOnce(ctx, tempDir)
	r.mu.Lock()
	if err == nil {
		r.materialized = path
		r.materializedLen = size
		r.materializedOwn = own
	}
	flight.path, flight.size, flight.err = path, size, err
	r.materializing = nil
	r.mu.Unlock()
	r.finish()
	close(flight.done)
	r.broker.syncResourceAccounting(r)
	finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.materialize_flight.end", "go.media", finishedNs, r,
		"durationNs", finishedNs-startedNs, "bytes", size, "ownedCopy", own,
		"ok", err == nil, "error", mediatiming.MediaTimingError(err))
}

func (r *ExtUiMediaResource) materializeOnce(ctx context.Context, tempDir string) (string, int64, bool, error) {
	handle, err := r.ensureHandle(ctx)
	if err != nil {
		return "", 0, false, err
	}
	if path, ok := localBackingPath(handle); ok {
		return path, mediaHandleSize(handle, r.Size), false, nil
	}
	// A non-local source must be copied into a seekable file for the current
	// materialization path. Keep the guard after opening the handle so a local
	// provider can advertise a direct path through LocalBackingReader even when
	// its catalog entry is large.
	if r.materializationLimitApplies() &&
		((r.SizeKnown && r.Size > extUiMediaMaxMaterializeSize) ||
			mediaHandleSize(handle, r.Size) > extUiMediaMaxMaterializeSize) {
		return "", 0, false, errMediaTooLarge
	}
	tmp, err := os.CreateTemp(tempDir, "source-*")
	if err != nil {
		return "", 0, false, err
	}
	tmpPath := tmp.Name()
	keep := false
	defer func() {
		_ = tmp.Close()
		if !keep {
			_ = os.Remove(tmpPath)
		}
	}()

	prefix := r.cachedContiguousPrefix()
	if len(prefix) > 0 {
		if _, err := tmp.Write(prefix); err != nil {
			return "", 0, false, err
		}
	}
	buffer := make([]byte, extUiMediaMaxRangeSize)
	offset := int64(len(prefix))
	checkedBackingAfterRead := false
	for {
		if err := ctx.Err(); err != nil {
			return "", 0, false, err
		}
		want := len(buffer)
		if r.SizeKnown {
			remaining := r.Size - offset
			if remaining <= 0 {
				break
			}
			if remaining < int64(want) {
				want = int(remaining)
			}
		}
		n, readErr := r.readAt(ctx, buffer[:want], offset)
		if !checkedBackingAfterRead {
			checkedBackingAfterRead = true
			currentHandle, currentErr := r.ensureHandle(ctx)
			if currentErr != nil {
				return "", 0, false, currentErr
			}
			if path, ok := localBackingPath(currentHandle); ok {
				return path, mediaHandleSize(currentHandle, r.Size), false, nil
			}
		}
		if n > 0 {
			if r.materializationLimitApplies() &&
				offset+int64(n) > extUiMediaMaxMaterializeSize {
				return "", 0, false, errMediaTooLarge
			}
			if _, err := tmp.Write(buffer[:n]); err != nil {
				return "", 0, false, err
			}
			offset += int64(n)
		}
		if errors.Is(readErr, io.EOF) {
			break
		}
		if readErr != nil {
			return "", 0, false, readErr
		}
		if n == 0 {
			return "", 0, false, io.ErrNoProgress
		}
	}
	if err := tmp.Sync(); err != nil {
		return "", 0, false, err
	}
	if err := tmp.Close(); err != nil {
		return "", 0, false, err
	}
	keep = true
	return tmpPath, offset, true, nil
}

func (b *ExtUiMediaBroker) newLease(resource *ExtUiMediaResource) (string, error) {
	var random [16]byte
	if _, err := rand.Read(random[:]); err != nil {
		return "", err
	}
	id := fmt.Sprintf("lease-%x", random[:])
	b.mu.Lock()
	if b.closed {
		b.mu.Unlock()
		return "", errMediaUnknownResource
	}
	resource.mu.Lock()
	if resource.validRefs <= 0 {
		resource.mu.Unlock()
		b.mu.Unlock()
		return "", errMediaUnknownResource
	}
	b.leases[id] = resource.Id
	resource.leaseIDs[id] = struct{}{}
	resource.mu.Unlock()
	b.mu.Unlock()
	return id, nil
}

func (b *ExtUiMediaBroker) hasLease(resourceID, leaseID string) bool {
	b.mu.Lock()
	defer b.mu.Unlock()
	if strings.HasPrefix(leaseID, "directory-lease-") {
		lease := b.directoryPreviews.leases[leaseID]
		return !b.closed && lease != nil && lease.source.valid && lease.source.id == resourceID
	}
	return leaseID != "" && b.leases[leaseID] == resourceID
}

func (b *ExtUiMediaBroker) Materialize(ctx context.Context, id string) (path string, leaseID string, size int64, profile string, err error) {
	resource, acquireErr := b.acquire(id)
	if acquireErr != nil {
		return "", "", 0, "", acquireErr
	}
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	MediaTimingResourceEmitAt(ctx, "broker.materialize.begin", "go.media", startedNs, resource)
	defer func() {
		finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		MediaTimingResourceEmitAt(ctx, "broker.materialize.end", "go.media", finishedNs, resource,
			"durationNs", finishedNs-startedNs, "bytes", size,
			"ok", err == nil, "error", mediatiming.MediaTimingError(err))
		resource.finish()
		b.operationWG.Done()
		b.evictIdleHandles(nil)
	}()
	path, size, err = resource.materialize(ctx, b.tempDir)
	profile, valid := resource.profileAndValid()
	if !valid {
		return "", "", 0, profile, errMediaUnknownResource
	}
	if err != nil {
		return "", "", 0, profile, err
	}
	b.evictOwnMaterializations(resource)
	leaseID, err = b.newLease(resource)
	if err != nil {
		return "", "", 0, profile, err
	}
	return path, leaseID, size, profile, nil
}

func (b *ExtUiMediaBroker) Release(resourceID, leaseID string) {
	if b.releaseDirectoryPreview(resourceID, leaseID) {
		return
	}
	b.mu.Lock()
	resource := b.resources[resourceID]
	if leaseID != "" {
		if owner := b.leases[leaseID]; owner != resourceID {
			b.mu.Unlock()
			return
		}
		delete(b.leases, leaseID)
	}
	b.mu.Unlock()
	if resource == nil {
		return
	}
	resource.mu.Lock()
	if leaseID != "" {
		delete(resource.leaseIDs, leaseID)
	}
	if leaseID == "" {
		resource.releasePending = true
	}
	resource.unlockAfterUse()
	b.evictOwnMaterializations(nil)
	b.evictIdleHandles(nil)
}

// retireResource removes a terminally unreferenced descriptor from the
// session registry as well as its cached bytes. The pointer check prevents an
// old resource from deleting a newly registered resource with the same id.
// Lock ordering is broker -> resource, matching registration and lease paths.
func (b *ExtUiMediaBroker) retireResource(resource *ExtUiMediaResource) bool {
	if resource == nil {
		return false
	}
	b.mu.Lock()
	if b.closed || b.resources[resource.Id] != resource {
		b.mu.Unlock()
		return false
	}
	resource.mu.Lock()
	if resource.validRefs != 0 || resource.active != 0 || len(resource.leaseIDs) != 0 {
		resource.mu.Unlock()
		b.mu.Unlock()
		return false
	}
	delete(b.resources, resource.Id)
	var vfsToClose vfs.VFS
	if lease := b.vfsLeases[resource.vfsLeaseKey]; lease != nil {
		lease.refs--
		if lease.refs <= 0 {
			delete(b.vfsLeases, resource.vfsLeaseKey)
			if lease.owned {
				vfsToClose = lease.fs
			}
		}
	}
	resource.releasePending = false
	handle := resource.handle
	resource.handle = nil
	path, own := resource.materialized, resource.materializedOwn
	if resource.accountedHandle && b.openHandles > 0 {
		b.openHandles--
	}
	delete(b.openHandleCandidates, resource)
	resource.accountedHandle = false
	if resource.accountedRangeBytes > 0 {
		b.rangeCacheBytes -= resource.accountedRangeBytes
		if b.rangeCacheBytes < 0 {
			b.rangeCacheBytes = 0
		}
	}
	delete(b.rangeCacheCandidates, resource)
	resource.accountedRangeBytes = 0
	if resource.accountedMaterializedLen > 0 {
		b.ownMaterializationBytes -= resource.accountedMaterializedLen
		if b.ownMaterializationBytes < 0 {
			b.ownMaterializationBytes = 0
		}
	}
	delete(b.materializeCandidates, resource)
	resource.accountedMaterializedLen = 0
	resource.materialized = ""
	resource.materializedOwn = false
	resource.materializedLen = 0
	resource.validated = false
	resource.ranges = make(map[mediaRangeKey][]byte)
	resource.rangeBytes = 0
	resource.mu.Unlock()
	b.mu.Unlock()
	if handle != nil {
		_ = handle.Close()
	}
	if own && path != "" {
		_ = os.Remove(path)
	}
	if vfsToClose != nil {
		_ = vfsToClose.Close()
	}
	return true
}

func (b *ExtUiMediaBroker) evictIdleHandles(except *ExtUiMediaResource) {
	b.mu.Lock()
	if b.closed || b.openHandles <= extUiMediaMaxIdleHandles {
		b.mu.Unlock()
		return
	}
	openCount := b.openHandles
	resources := make([]*ExtUiMediaResource, 0, len(b.openHandleCandidates))
	for resource := range b.openHandleCandidates {
		resources = append(resources, resource)
	}
	b.globalSweepVisits += uint64(len(resources))
	b.mu.Unlock()
	type candidate struct {
		resource *ExtUiMediaResource
		lastUsed time.Time
	}
	candidates := make([]candidate, 0, len(resources))
	for _, resource := range resources {
		resource.mu.Lock()
		if resource != except && resource.canCloseIdleHandleLocked() {
			candidates = append(candidates, candidate{resource: resource, lastUsed: resource.lastUsed})
		}
		resource.mu.Unlock()
	}
	if openCount <= extUiMediaMaxIdleHandles {
		return
	}
	sort.Slice(candidates, func(i, j int) bool { return candidates[i].lastUsed.Before(candidates[j].lastUsed) })
	for _, current := range candidates {
		if openCount <= extUiMediaMaxIdleHandles {
			break
		}
		if current.resource.closeIdleHandle() {
			openCount--
		}
	}
}

func (r *ExtUiMediaResource) canCloseIdleHandleLocked() bool {
	if r.handle == nil || r.active != 0 {
		return false
	}
	if len(r.leaseIDs) == 0 || (r.materializedOwn && r.materialized != "") {
		return true
	}
	// Gallery caches leases after decoding. A native OS path survives Close,
	// unlike a provider's temporary LocalBackingReader file.
	_, native := r.fs.(*vfs.OSVFS)
	return native && r.AccessProfile == vfs.ReadAccessDirectLocal
}

func (r *ExtUiMediaResource) closeIdleHandle() bool {
	r.mu.Lock()
	if !r.canCloseIdleHandleLocked() {
		r.mu.Unlock()
		return false
	}
	handle := r.handle
	r.handle = nil
	r.validated = false
	if !r.materializedOwn {
		r.materialized = ""
		r.materializedLen = 0
	}
	r.mu.Unlock()
	_ = handle.Close()
	r.broker.syncResourceAccounting(r)
	return true
}

// closeTransientRangeHandle releases a native-range transport handle after a
// completed range flight when the resource has no materialized/local backing
// path and no active users.  The range bytes remain cached, so a future miss
// can reopen the source without consuming a scarce handle indefinitely.
func (r *ExtUiMediaResource) closeTransientRangeHandle() bool {
	r.ioMu.Lock()
	defer r.ioMu.Unlock()
	r.mu.Lock()
	if r.handle == nil || r.active != 0 || r.materialized != "" ||
		len(r.leaseIDs) != 0 || r.AccessProfile != vfs.ReadAccessNativeRange ||
		r.StorageClass == vfs.StorageClassLocal {
		r.mu.Unlock()
		return false
	}
	handle := r.handle
	r.handle = nil
	r.validated = false
	r.mu.Unlock()
	_ = handle.Close()
	r.broker.syncResourceAccounting(r)
	return true
}

// closeMaterializedTransportHandle is the materialize analogue of
// closeTransientRangeHandle.  It only closes a broker-owned materialization's
// transport handle; LocalBackingReader handles own the returned path and must
// stay open because closing them removes their temporary backing file.
func (r *ExtUiMediaResource) closeMaterializedTransportHandle() bool {
	r.ioMu.Lock()
	defer r.ioMu.Unlock()
	r.mu.Lock()
	if r.handle == nil || r.active != 0 || !r.materializedOwn || r.materialized == "" {
		r.mu.Unlock()
		return false
	}
	handle := r.handle
	r.handle = nil
	r.validated = false
	r.mu.Unlock()
	_ = handle.Close()
	r.broker.syncResourceAccounting(r)
	return true
}

func (b *ExtUiMediaBroker) evictOwnMaterializations(except *ExtUiMediaResource) {
	b.mu.Lock()
	if b.closed || b.ownMaterializationBytes <= extUiMediaMaxMaterializeSize {
		b.mu.Unlock()
		return
	}
	total := b.ownMaterializationBytes
	resources := make([]*ExtUiMediaResource, 0, len(b.materializeCandidates))
	for resource := range b.materializeCandidates {
		resources = append(resources, resource)
	}
	b.globalSweepVisits += uint64(len(resources))
	b.mu.Unlock()
	type candidate struct {
		resource  *ExtUiMediaResource
		path      string
		size      int64
		lastUsed  time.Time
		evictable bool
	}
	candidates := make([]candidate, 0, len(resources))
	for _, resource := range resources {
		resource.mu.Lock()
		if resource.materializedOwn && resource.materialized != "" {
			current := candidate{
				resource: resource, path: resource.materialized, size: resource.materializedLen,
				lastUsed:  resource.lastUsed,
				evictable: resource != except && resource.active == 0 && len(resource.leaseIDs) == 0,
			}
			candidates = append(candidates, current)
		}
		resource.mu.Unlock()
	}
	if total <= extUiMediaMaxMaterializeSize {
		return
	}
	sort.Slice(candidates, func(i, j int) bool { return candidates[i].lastUsed.Before(candidates[j].lastUsed) })
	for _, current := range candidates {
		if total <= extUiMediaMaxMaterializeSize {
			break
		}
		if !current.evictable {
			continue
		}
		current.resource.mu.Lock()
		if !current.resource.materializedOwn || current.resource.materialized != current.path ||
			current.resource.active != 0 || len(current.resource.leaseIDs) != 0 {
			current.resource.mu.Unlock()
			continue
		}
		current.resource.materialized = ""
		current.resource.materializedOwn = false
		current.resource.materializedLen = 0
		current.resource.mu.Unlock()
		_ = os.Remove(current.path)
		total -= current.size
		b.syncResourceAccounting(current.resource)
	}
}

func (r *ExtUiMediaResource) closeCached() {
	r.ioMu.Lock()
	r.mu.Lock()
	handle := r.handle
	r.handle = nil
	path, own := r.materialized, r.materializedOwn
	r.materialized = ""
	r.materializedOwn = false
	r.materializedLen = 0
	r.validated = false
	r.ranges = make(map[mediaRangeKey][]byte)
	r.rangeBytes = 0
	r.mu.Unlock()
	if handle != nil {
		_ = handle.Close()
	}
	if own {
		if path != "" {
			_ = os.Remove(path)
		}
	}
	r.ioMu.Unlock()
	r.broker.syncResourceAccounting(r)
}

func (b *ExtUiMediaBroker) Close() error {
	b.mu.Lock()
	if b.closed {
		b.mu.Unlock()
		return nil
	}
	b.closed = true
	b.directoryPreviews.cancelAll()
	for _, doc := range b.officeDocuments {
		doc.cancel()
	}
	b.officeDocuments = nil
	resources := make([]*ExtUiMediaResource, 0, len(b.resources))
	for _, resource := range b.resources {
		resources = append(resources, resource)
	}
	vfsLeases := make([]*extUiMediaVFSLease, 0, len(b.vfsLeases))
	for _, lease := range b.vfsLeases {
		vfsLeases = append(vfsLeases, lease)
	}
	b.resources = nil
	b.panels = nil
	b.leases = nil
	b.mu.Unlock()
	b.operationWG.Wait()
	b.flightWG.Wait()
	for _, resource := range resources {
		resource.closeCached()
	}
	for _, lease := range vfsLeases {
		if lease.owned {
			_ = lease.fs.Close()
		}
	}
	return os.RemoveAll(b.tempDir)
}

var activeExtUiMedia struct {
	sync.RWMutex
	broker *ExtUiMediaBroker
}

func setActiveExtUiMediaBroker(broker *ExtUiMediaBroker) func() {
	activeExtUiMedia.Lock()
	previous := activeExtUiMedia.broker
	activeExtUiMedia.broker = broker
	activeExtUiMedia.Unlock()
	return func() {
		activeExtUiMedia.Lock()
		if activeExtUiMedia.broker == broker {
			activeExtUiMedia.broker = previous
		}
		activeExtUiMedia.Unlock()
	}
}

func CurrentExtUiMediaBroker() *ExtUiMediaBroker {
	activeExtUiMedia.RLock()
	defer activeExtUiMedia.RUnlock()
	return activeExtUiMedia.broker
}

type extUiMediaServer struct {
	listener net.Listener
	nonce    string
	broker   *ExtUiMediaBroker
	done     chan struct{}
	once     sync.Once
	mu       sync.Mutex
	conn     net.Conn
	pending  map[net.Conn]struct{}
	clients  map[net.Conn]*extUiMediaConn
	closed   bool
	closeErr error
	acceptWG sync.WaitGroup
	serveWG  sync.WaitGroup
}

func newExtUiMediaServer() (*extUiMediaServer, error) {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return nil, err
	}
	nonce, err := extUiNewNonce()
	if err != nil {
		_ = listener.Close()
		return nil, err
	}
	broker, err := NewExtUiMediaBroker()
	if err != nil {
		_ = listener.Close()
		return nil, err
	}
	server := &extUiMediaServer{
		listener: listener, nonce: nonce, broker: broker, done: make(chan struct{}),
		pending: make(map[net.Conn]struct{}), clients: make(map[net.Conn]*extUiMediaConn),
	}
	server.acceptWG.Add(1)
	go server.accept()
	return server, nil
}

func (s *extUiMediaServer) Endpoint() string { return s.listener.Addr().String() }

func extUiMediaSendMessage(w io.Writer, msg map[string]any) error {
	payload, err := msgpack.Marshal(msg)
	if err != nil {
		return err
	}
	if len(payload) == 0 || len(payload) > extUiMediaMaxMessageSize {
		return fmt.Errorf("media message too large: %d bytes", len(payload))
	}
	var header [4]byte
	binary.BigEndian.PutUint32(header[:], uint32(len(payload)))
	if _, err := w.Write(header[:]); err != nil {
		return err
	}
	_, err = w.Write(payload)
	return err
}

func extUiMediaReadMessage(r io.Reader) (map[string]any, error) {
	var header [4]byte
	if _, err := io.ReadFull(r, header[:]); err != nil {
		return nil, err
	}
	size := binary.BigEndian.Uint32(header[:])
	if size == 0 || size > extUiMediaMaxMessageSize {
		return nil, fmt.Errorf("invalid media message size: %d", size)
	}
	payload := make([]byte, size)
	if _, err := io.ReadFull(r, payload); err != nil {
		return nil, err
	}
	var message map[string]any
	if err := msgpack.Unmarshal(payload, &message); err != nil {
		return nil, err
	}
	return message, nil
}

func extUiMediaInt64(value any) int64 {
	switch number := value.(type) {
	case int:
		return int64(number)
	case int8:
		return int64(number)
	case int16:
		return int64(number)
	case int32:
		return int64(number)
	case int64:
		return number
	case uint:
		if uint64(number) <= uint64(^uint64(0)>>1) {
			return int64(number)
		}
	case uint8:
		return int64(number)
	case uint16:
		return int64(number)
	case uint32:
		return int64(number)
	case uint64:
		if number <= uint64(^uint64(0)>>1) {
			return int64(number)
		}
	}
	return -1
}

func (s *extUiMediaServer) accept() {
	defer s.acceptWG.Done()
	for {
		conn, err := s.listener.Accept()
		if err != nil {
			return
		}
		s.mu.Lock()
		if s.closed {
			s.mu.Unlock()
			_ = conn.Close()
			return
		}
		s.pending[conn] = struct{}{}
		s.mu.Unlock()

		if !s.authenticate(conn) {
			s.mu.Lock()
			delete(s.pending, conn)
			s.mu.Unlock()
			_ = conn.Close()
			continue
		}

		client := &extUiMediaConn{
			conn: conn, broker: s.broker, cancels: make(map[string]*extUiMediaRequestState),
			provisional: make(map[string]*extUiMediaProvisionalLease),
		}
		s.mu.Lock()
		delete(s.pending, conn)
		if s.closed {
			s.mu.Unlock()
			_ = conn.Close()
			return
		}
		previous := s.conn
		s.conn = conn
		s.clients[conn] = client
		s.serveWG.Add(1)
		s.mu.Unlock()
		go s.serve(conn, client)
		if previous != nil && previous != conn {
			_ = previous.Close()
		}
	}
}

func (s *extUiMediaServer) authenticate(conn net.Conn) bool {
	_ = conn.SetDeadline(time.Now().Add(10 * time.Second))
	message, err := extUiMediaReadMessage(conn)
	if err != nil || extUiString(message, "type") != "hello" || extUiString(message, "nonce") != s.nonce || ExtUiInt(message, "protocol") != extUiMediaProtocolVersion {
		return false
	}
	if err := extUiMediaSendMessage(conn, map[string]any{
		"type": "hello", "protocol": extUiMediaProtocolVersion, "maxChunkSize": extUiMediaMaxRangeSize,
	}); err != nil {
		return false
	}
	_ = conn.SetDeadline(time.Time{})
	return true
}

type extUiMediaConn struct {
	conn        net.Conn
	broker      *ExtUiMediaBroker
	sendMu      sync.Mutex
	mu          sync.Mutex
	cancels     map[string]*extUiMediaRequestState
	provisional map[string]*extUiMediaProvisionalLease // request id -> unacknowledged lease
	admission   extUiMediaAdmission
	closed      bool
	requestWG   sync.WaitGroup
	shutdown    sync.Once
}

type extUiMediaRequestState struct {
	cancel context.CancelFunc
}

type extUiMediaProvisionalLease struct {
	requestID  string
	resourceID string
	leaseID    string
	timer      *time.Timer
}

func (s *extUiMediaServer) serve(conn net.Conn, client *extUiMediaConn) {
	defer func() {
		client.cancelAll()
		_ = conn.Close()
		s.mu.Lock()
		if s.conn == conn {
			s.conn = nil
		}
		delete(s.clients, conn)
		s.mu.Unlock()
		s.serveWG.Done()
	}()
	for {
		message, err := extUiMediaReadMessage(conn)
		if err != nil {
			return
		}
		switch extUiString(message, "type") {
		case "request":
			client.start(message)
		case "cancel":
			client.cancel(extUiString(message, "requestId"))
		case "focus":
			client.admission.setFocus(extUiString(message, "resourceId"))
		case "ack":
			client.ack(message)
		case "release":
			resourceID := extUiString(message, "resourceId")
			leaseID := extUiString(message, "leaseId")
			client.broker.Release(resourceID, leaseID)
			if requestID := extUiString(message, "requestId"); requestID != "" {
				_ = client.send(map[string]any{
					"type": "releaseAck", "requestId": requestID,
					"leaseId": leaseID, "ok": true,
				})
			}
		}
	}
}

func (c *extUiMediaConn) send(message map[string]any) error {
	c.sendMu.Lock()
	defer c.sendMu.Unlock()
	return extUiMediaSendMessage(c.conn, message)
}

func (c *extUiMediaConn) start(message map[string]any) {
	requestID := extUiString(message, "requestId")
	if requestID == "" {
		return
	}
	ctx := mediatiming.MediaTimingWithCorrelation(
		context.Background(), requestID, extUiString(message, "traceId"))
	queuedNs := navtrace.NavigationBenchmarkMonotonicNs()
	op := extUiString(message, "op")
	mediatiming.MediaTimingEmitAt(ctx, "server.request.queued", "go.media", queuedNs,
		"operation", op, "resourceId", extUiString(message, "resourceId"),
		"offset", extUiMediaInt64(message["offset"]),
		"requestedBytes", ExtUiInt(message, "length"))
	ctx, cancel := context.WithCancel(ctx)
	state := &extUiMediaRequestState{cancel: cancel}
	c.mu.Lock()
	if c.closed {
		c.mu.Unlock()
		cancel()
		return
	}
	old := c.cancels[requestID]
	orphan := c.provisional[requestID]
	delete(c.provisional, requestID)
	c.cancels[requestID] = state
	c.requestWG.Add(1)
	c.mu.Unlock()
	if old != nil {
		old.cancel()
	}
	if orphan != nil {
		orphan.timer.Stop()
		c.broker.Release(orphan.resourceID, orphan.leaseID)
	}
	go func() {
		defer c.requestWG.Done()
		if op == "enumerateDirectoryPreview" || op == "resolveDirectoryPreview" {
			defer c.finishRequest(requestID, state)
			c.handleDirectoryPreview(ctx, requestID, message)
			return
		}
		release, err := c.admission.acquire(ctx, extUiString(message, "resourceId"))
		if err == nil {
			startedNs := navtrace.NavigationBenchmarkMonotonicNs()
			mediatiming.MediaTimingEmitAt(ctx, "server.request.admitted", "go.media", startedNs,
				"operation", op, "resourceId", extUiString(message, "resourceId"),
				"queueNs", startedNs-queuedNs)
		} else {
			mediatiming.MediaTimingEmit(ctx, "server.request.cancelled_in_queue", "go.media",
				"operation", op, "resourceId", extUiString(message, "resourceId"),
				"queueNs", navtrace.NavigationBenchmarkMonotonicNs()-queuedNs)
			c.respondError(requestID, ctx.Err())
			c.finishRequest(requestID, state)
			return
		}
		defer release()
		defer c.finishRequest(requestID, state)
		c.handle(ctx, requestID, message)
	}()
}

func (c *extUiMediaConn) handle(ctx context.Context, requestID string, message map[string]any) {
	resourceID := extUiString(message, "resourceId")
	op := extUiString(message, "op")
	startedNs := navtrace.NavigationBenchmarkMonotonicNs()
	mediatiming.MediaTimingEmitAt(ctx, "server.handle.begin", "go.media", startedNs,
		"operation", op, "resourceId", resourceID,
		"offset", extUiMediaInt64(message["offset"]),
		"requestedBytes", ExtUiInt(message, "length"))
	defer func() {
		finishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		mediatiming.MediaTimingEmitAt(ctx, "server.handle.end", "go.media", finishedNs,
			"operation", op, "resourceId", resourceID,
			"durationNs", finishedNs-startedNs)
	}()
	switch op {
	case "officeThumbnail":
		data, err := c.broker.officeThumbnail(ctx, resourceID)
		if err != nil {
			c.respondError(requestID, err)
			return
		}
		_ = c.send(map[string]any{"type": "response", "requestId": requestID, "ok": true, "data": data})
	case "office":
		c.handleOffice(ctx, requestID, resourceID, message)
	case "packageIcon", "apkIcon":
		layers, err := c.broker.packageIcon(ctx, resourceID)
		if err != nil {
			c.respondError(requestID, err)
			return
		}
		_ = c.send(map[string]any{"type": "response", "requestId": requestID, "ok": true, "entries": layers})
	case "readRange":
		data, profile, err := c.broker.ReadRange(ctx, resourceID, extUiMediaInt64(message["offset"]), ExtUiInt(message, "length"))
		if err != nil {
			mediatiming.MediaTimingEmit(ctx, "server.response.error", "go.media",
				"operation", op, "resourceId", resourceID,
				"errorCode", mediaErrorCode(err), "error", err.Error())
			c.respondError(requestID, err)
			return
		}
		sendStartedNs := navtrace.NavigationBenchmarkMonotonicNs()
		sendErr := c.send(map[string]any{"type": "response", "requestId": requestID, "ok": true, "data": data, "accessProfile": profile})
		sendFinishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		mediatiming.MediaTimingEmitAt(ctx, "server.response.sent", "go.media", sendFinishedNs,
			"operation", op, "resourceId", resourceID, "bytes", len(data),
			"sendNs", sendFinishedNs-sendStartedNs, "ok", sendErr == nil,
			"error", mediatiming.MediaTimingError(sendErr))
	case "materialize":
		path, leaseID, size, profile, err := c.broker.Materialize(ctx, resourceID)
		if err != nil {
			mediatiming.MediaTimingEmit(ctx, "server.response.error", "go.media",
				"operation", op, "resourceId", resourceID,
				"errorCode", mediaErrorCode(err), "error", err.Error())
			c.respondError(requestID, err)
			return
		}
		if err := ctx.Err(); err != nil {
			c.broker.Release(resourceID, leaseID)
			c.respondError(requestID, err)
			return
		}
		provisional := c.provision(requestID, resourceID, leaseID)
		if provisional == nil {
			return
		}
		sendStartedNs := navtrace.NavigationBenchmarkMonotonicNs()
		sendErr := c.send(map[string]any{"type": "response", "requestId": requestID, "ok": true, "path": path, "leaseId": leaseID, "size": size, "accessProfile": profile})
		sendFinishedNs := navtrace.NavigationBenchmarkMonotonicNs()
		mediatiming.MediaTimingEmitAt(ctx, "server.response.sent", "go.media", sendFinishedNs,
			"operation", op, "resourceId", resourceID, "bytes", size,
			"sendNs", sendFinishedNs-sendStartedNs, "ok", sendErr == nil,
			"error", mediatiming.MediaTimingError(sendErr))
		if sendErr != nil {
			c.dropProvisional(provisional)
		}
	default:
		err := errors.New("unsupported media operation")
		mediatiming.MediaTimingEmit(ctx, "server.response.error", "go.media",
			"operation", op, "resourceId", resourceID,
			"errorCode", mediaErrorCode(err), "error", err.Error())
		c.respondError(requestID, err)
	}
}

func mediaErrorCode(err error) string {
	switch {
	case errors.Is(err, context.Canceled), errors.Is(err, context.DeadlineExceeded):
		return "cancelled"
	case errors.Is(err, errMediaUnknownResource):
		return "staleResource"
	case errors.Is(err, errMediaSourceChanged):
		return "sourceChanged"
	case errors.Is(err, errMediaTooLarge):
		return "tooLarge"
	default:
		return "ioError"
	}
}

func (c *extUiMediaConn) respondError(requestID string, err error) {
	_ = c.send(map[string]any{
		"type": "response", "requestId": requestID, "ok": false,
		"errorCode": mediaErrorCode(err), "error": err.Error(),
	})
}

func (c *extUiMediaConn) provision(requestID, resourceID, leaseID string) *extUiMediaProvisionalLease {
	provisional := &extUiMediaProvisionalLease{requestID: requestID, resourceID: resourceID, leaseID: leaseID}
	provisional.timer = time.AfterFunc(extUiMediaLeaseAckTimeout, func() {
		c.dropProvisional(provisional)
	})
	c.mu.Lock()
	if c.closed {
		c.mu.Unlock()
		provisional.timer.Stop()
		c.broker.Release(resourceID, leaseID)
		return nil
	}
	previous := c.provisional[requestID]
	c.provisional[requestID] = provisional
	c.mu.Unlock()
	if previous != nil {
		previous.timer.Stop()
		c.broker.Release(previous.resourceID, previous.leaseID)
	}
	return provisional
}

func (c *extUiMediaConn) dropProvisional(provisional *extUiMediaProvisionalLease) {
	if provisional == nil {
		return
	}
	c.mu.Lock()
	if c.provisional[provisional.requestID] != provisional {
		c.mu.Unlock()
		return
	}
	delete(c.provisional, provisional.requestID)
	c.mu.Unlock()
	provisional.timer.Stop()
	c.broker.Release(provisional.resourceID, provisional.leaseID)
}

func (c *extUiMediaConn) ack(message map[string]any) {
	requestID := extUiString(message, "requestId")
	resourceID := extUiString(message, "resourceId")
	leaseID := extUiString(message, "leaseId")
	c.mu.Lock()
	provisional := c.provisional[requestID]
	if provisional != nil && (provisional.resourceID != resourceID || provisional.leaseID != leaseID) {
		provisional = nil
	}
	if provisional != nil {
		delete(c.provisional, requestID)
		provisional.timer.Stop()
	}
	c.mu.Unlock()

	ok := c.broker.hasLease(resourceID, leaseID)
	response := map[string]any{"type": "ack", "requestId": requestID, "leaseId": leaseID, "ok": ok}
	if !ok {
		response["errorCode"] = "staleResource"
		response["error"] = "materialized lease is unknown or expired"
	}
	if err := c.send(response); err != nil && provisional != nil {
		// The client only exposes the path after receiving this confirmation.
		// If confirmation itself cannot be delivered, no one owns the lease.
		c.broker.Release(resourceID, leaseID)
	}
}

func (c *extUiMediaConn) finishRequest(requestID string, state *extUiMediaRequestState) {
	c.mu.Lock()
	if current := c.cancels[requestID]; current == state {
		delete(c.cancels, requestID)
	}
	c.mu.Unlock()
	state.cancel()
}

func (c *extUiMediaConn) cancel(requestID string) {
	c.mu.Lock()
	state := c.cancels[requestID]
	provisional := c.provisional[requestID]
	delete(c.provisional, requestID)
	c.mu.Unlock()
	if state != nil {
		state.cancel()
	}
	if provisional != nil {
		provisional.timer.Stop()
		c.broker.Release(provisional.resourceID, provisional.leaseID)
	}
}

func (c *extUiMediaConn) cancelAll() {
	c.shutdown.Do(func() {
		c.mu.Lock()
		c.closed = true
		cancels := make([]context.CancelFunc, 0, len(c.cancels))
		for _, state := range c.cancels {
			cancels = append(cancels, state.cancel)
		}
		provisional := make([]*extUiMediaProvisionalLease, 0, len(c.provisional))
		for _, lease := range c.provisional {
			provisional = append(provisional, lease)
		}
		c.cancels = make(map[string]*extUiMediaRequestState)
		c.provisional = make(map[string]*extUiMediaProvisionalLease)
		c.mu.Unlock()
		for _, cancel := range cancels {
			cancel()
		}
		for _, lease := range provisional {
			lease.timer.Stop()
			c.broker.Release(lease.resourceID, lease.leaseID)
		}
		c.requestWG.Wait()
	})
}

func (s *extUiMediaServer) Close() error {
	s.once.Do(func() {
		close(s.done)
		s.mu.Lock()
		s.closed = true
		s.conn = nil
		connections := make([]net.Conn, 0, len(s.pending)+len(s.clients))
		for conn := range s.pending {
			connections = append(connections, conn)
		}
		clients := make([]*extUiMediaConn, 0, len(s.clients))
		for conn, client := range s.clients {
			connections = append(connections, conn)
			clients = append(clients, client)
		}
		s.mu.Unlock()

		listenerErr := s.listener.Close()
		if errors.Is(listenerErr, net.ErrClosed) {
			listenerErr = nil
		}
		for _, conn := range connections {
			_ = conn.Close()
		}
		for _, client := range clients {
			client.cancelAll()
		}
		s.acceptWG.Wait()
		s.serveWG.Wait()
		brokerErr := s.broker.Close()
		s.mu.Lock()
		s.closeErr = errors.Join(listenerErr, brokerErr)
		s.mu.Unlock()
	})
	s.mu.Lock()
	err := s.closeErr
	s.mu.Unlock()
	return err
}

// Stable ordering is useful in tests and diagnostics without exposing paths.
func (b *ExtUiMediaBroker) resourceIDs() []string {
	b.mu.Lock()
	defer b.mu.Unlock()
	ids := make([]string, 0, len(b.resources))
	for id := range b.resources {
		ids = append(ids, id)
	}
	sort.Strings(ids)
	return ids
}
