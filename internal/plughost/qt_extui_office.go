package plughost

import (
	"context"
	"crypto/rand"
	"errors"
	"io"
	"path"
	"strings"
	"sync"
	"time"

	"github.com/unxed/f4/vfs"
)

// MaxOfficeThumbnailBytes bounds speculative reads independently of F3.
const MaxOfficeThumbnailBytes = 16 << 20

func (b *ExtUiMediaBroker) officeThumbnail(ctx context.Context, id string) ([]byte, error) {
	if officeThumbnailRenderer == nil {
		return nil, errMediaUnknownResource
	}
	ctx, cancel := context.WithTimeout(ctx, 15*time.Second)
	defer cancel()
	select {
	case b.officeThumbnailSlots <- struct{}{}:
		defer func() { <-b.officeThumbnailSlots }()
	case <-ctx.Done():
		return nil, ctx.Err()
	}
	r, err := b.acquire(id)
	if err != nil {
		return nil, err
	}
	defer func() {
		r.finish()
		b.operationWG.Done()
		b.evictIdleHandles(nil)
	}()
	name := r.expected.Name
	switch strings.ToLower(path.Ext(name)) {
	case ".doc", ".docx", ".xls", ".xlsx":
	default:
		return nil, errMediaUnknownResource
	}
	canRead := func() bool {
		r.mu.Lock()
		defer r.mu.Unlock()
		return r.validRefs > 0 && (r.AccessProfile == vfs.ReadAccessDirectLocal || r.AccessProfile == vfs.ReadAccessNativeRange)
	}
	if !canRead() {
		return nil, errMediaUnknownResource
	}
	size := r.Size
	if !r.SizeKnown {
		handle, err := r.ensureHandle(ctx)
		if err != nil {
			return nil, err
		}
		r.ioMu.Lock()
		size = handle.Size()
		r.ioMu.Unlock()
	}
	if size < 1 || size > MaxOfficeThumbnailBytes {
		return nil, errMediaTooLarge
	}
	data := make([]byte, size)
	for pos := 0; pos < len(data); {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		if !canRead() {
			return nil, errMediaUnknownResource
		}
		n, err := r.readAt(ctx, data[pos:min(len(data), pos+extUiMediaMaxRangeSize)], int64(pos))
		pos += n
		if err != nil && !(errors.Is(err, io.EOF) && pos == len(data)) {
			return nil, err
		}
		if n == 0 {
			return nil, io.ErrNoProgress
		}
	}
	png, err := officeThumbnailRenderer(ctx, name, data)
	if !canRead() {
		return nil, errMediaUnknownResource
	}
	if ctx.Err() != nil {
		return nil, ctx.Err()
	}
	if err != nil {
		// A parse failure belongs to this revision. An empty successful
		// response restores the file icon without retrying a network read.
		return nil, nil
	}
	return png, nil
}

// A viewer owns a snapshot, separate from mutable panel catalog registrations.
// Only its opaque id crosses the wire. The client cannot request other paths.
type officeResource struct {
	ctx     context.Context
	cancel  context.CancelFunc
	request func(context.Context, string) ([]byte, error)

	mu      sync.Mutex
	query   string
	payload []byte
}

// RegisterDocument binds one document to the authenticated chunk channel until
// close. This keeps both rendered pages and Markdown sources out of panel updates.
func (b *ExtUiMediaBroker) RegisterDocument(request func(context.Context, string) ([]byte, error), closeDoc func()) (string, func()) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if b.closed || request == nil {
		closeDoc()
		return "", func() {}
	}
	if b.officeDocuments == nil {
		b.officeDocuments = make(map[string]*officeResource)
	}
	id := "office-" + rand.Text()
	ctx, cancel := context.WithCancel(context.Background())
	doc := &officeResource{ctx: ctx, cancel: cancel, request: request}
	b.officeDocuments[id] = doc
	context.AfterFunc(ctx, func() {
		doc.mu.Lock()
		defer doc.mu.Unlock()
		closeDoc()
	})
	return id, func() {
		cancel()
		b.mu.Lock()
		delete(b.officeDocuments, id)
		b.mu.Unlock()
	}
}

func (b *ExtUiMediaBroker) officeChunk(ctx context.Context, id, query string, off int) ([]byte, int, error) {
	b.mu.Lock()
	doc := b.officeDocuments[id]
	b.mu.Unlock()
	if doc == nil || len(query) == 0 || len(query) > 4096 || off < 0 {
		return nil, 0, errMediaUnknownResource
	}
	doc.mu.Lock()
	defer doc.mu.Unlock()
	if doc.ctx.Err() != nil {
		return nil, 0, errMediaUnknownResource
	}
	if err := ctx.Err(); err != nil {
		return nil, 0, err
	}
	if off == 0 {
		doc.payload = nil
		ctx, cancel := context.WithTimeout(ctx, 60*time.Second)
		defer cancel()
		stop := context.AfterFunc(doc.ctx, cancel)
		defer stop()
		data, err := doc.request(ctx, query)
		if err != nil {
			return nil, 0, err
		}
		if err := ctx.Err(); err != nil {
			return nil, 0, err
		}
		if len(data) > 64<<20 {
			return nil, 0, errMediaTooLarge
		}
		doc.query, doc.payload = query, data
	}
	total := len(doc.payload)
	if query != doc.query || off >= total {
		return nil, 0, errors.New("stale Office document response")
	}
	end := min(off+extUiMediaMaxRangeSize, total)
	chunk := doc.payload[off:end]
	if end == total {
		doc.payload = nil
	}
	return chunk, total, nil
}

func (c *extUiMediaConn) handleOffice(ctx context.Context, requestID, id string, message map[string]any) {
	data, size, err := c.broker.officeChunk(ctx, id, extUiString(message, "query"), ExtUiInt(message, "offset"))
	if err != nil {
		c.respondError(requestID, err)
		return
	}
	_ = c.send(map[string]any{"type": "response", "requestId": requestID, "ok": true, "size": size, "data": data})
}
