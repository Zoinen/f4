package plughost

import (
	"context"
	"errors"
	"path"
	"strings"

	"github.com/unxed/f4/internal/packageicon"
	"github.com/unxed/f4/vfs"
)

type packageReader struct {
	ctx context.Context
	res *ExtUiMediaResource
}

func (r packageReader) ReadAt(p []byte, off int64) (int, error) {
	return r.res.readAt(r.ctx, p, off)
}

// Reuse the broker's authorization, cancellation and handle lifecycle. No
// materialization or bulk range cache entries for a short-lived icon probe.
func (b *ExtUiMediaBroker) packageIcon(ctx context.Context, id string) ([]packageicon.Layer, error) {
	r, err := b.acquire(id)
	if err != nil {
		return nil, err
	}
	defer func() {
		r.finish()
		b.operationWG.Done()
		b.evictIdleHandles(nil)
	}()
	ext := strings.ToLower(path.Ext(r.expected.Name))
	if ext != ".apk" && ext != ".ipk" {
		return nil, errors.New("launcher icon requires an APK or IPK package")
	}
	canRead := func() bool {
		r.mu.Lock()
		defer r.mu.Unlock()
		return r.validRefs > 0 && (r.AccessProfile == vfs.ReadAccessDirectLocal || r.AccessProfile == vfs.ReadAccessNativeRange)
	}
	if !canRead() {
		return nil, nil
	}
	handle, err := r.ensureHandle(ctx)
	if err != nil {
		return nil, err
	}
	if !canRead() {
		return nil, nil
	}
	size := r.Size
	if !r.SizeKnown {
		r.ioMu.Lock()
		size = handle.Size()
		r.ioMu.Unlock()
	}
	read := packageicon.ReadAPK
	if ext == ".ipk" {
		read = packageicon.ReadIPK
	}
	layers, err := read(ctx, packageReader{ctx, r}, size)
	if _, valid := r.profileAndValid(); !valid {
		return nil, errMediaUnknownResource
	}
	return layers, err
}
