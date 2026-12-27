//go:build windows

package vfs

import (
	"context"
	"errors"
	"os"
	"sync"
	"sync/atomic"

	"github.com/unxed/f4/vfs/hostmode"
	"golang.org/x/sys/windows"
)

// OpenPreview allows moves and deletes during a read. Replacing the existing
// destination can still fail, so the broker closes idle preview readers.
// Editor and transfer handles retain their existing sharing contract.
func (v *OSVFS) OpenPreview(ctx context.Context, path string) (ReadAtCloser, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if hostmode.Posix() {
		return v.Open(ctx, path)
	}
	prepared := prepareOSPath(path)
	info, err := os.Stat(prepared)
	if err != nil {
		return nil, err
	}
	if !info.Mode().IsRegular() {
		return nil, os.ErrInvalid
	}
	file, err := openPreviewFile(prepared)
	if err != nil {
		return nil, err
	}
	info, err = file.Stat()
	if err != nil {
		_ = file.Close()
		return nil, err
	}
	return &osFileWrapper{File: file, size: info.Size(), localPath: prepared}, nil
}

func openPreviewFile(prepared string) (*os.File, error) {
	name, err := windows.UTF16PtrFromString(prepared)
	if err != nil {
		return nil, err
	}
	handle, err := windows.CreateFile(name, windows.GENERIC_READ,
		windows.FILE_SHARE_READ|windows.FILE_SHARE_WRITE|windows.FILE_SHARE_DELETE,
		nil, windows.OPEN_EXISTING, windows.FILE_ATTRIBUTE_NORMAL, 0)
	if err != nil {
		return nil, displayPathError(&os.PathError{Op: "open preview", Path: prepared, Err: err})
	}
	return os.NewFile(uintptr(handle), prepared), nil
}

// DetachPreview transfers a sampled regular file to a reader that only opens
// the source for a page miss. Windows cannot replace an open destination even
// when the handle allows FILE_SHARE_DELETE.
func (f *osFileWrapper) DetachPreview() (ReadAtCloser, error) {
	if hostmode.Posix() || f.localPath == "" {
		return f, nil
	}
	info, err := f.File.Stat()
	if err != nil {
		return nil, err
	}
	if !info.Mode().IsRegular() {
		return f, nil
	}
	if err := f.Close(); err != nil {
		return nil, err
	}
	return &pagedPreviewFile{path: f.localPath, original: info}, nil
}

type pagedPreviewFile struct {
	path     string
	original os.FileInfo
	closed   atomic.Bool
	mu       sync.Mutex
	offset   int64
}

func (p *pagedPreviewFile) Size() int64 { return p.original.Size() }

func (p *pagedPreviewFile) Close() error {
	p.closed.Store(true)
	return nil
}

func (p *pagedPreviewFile) Read(ctx context.Context, dst []byte) (int, error) {
	p.mu.Lock()
	defer p.mu.Unlock()
	n, err := p.ReadAt(ctx, dst, p.offset)
	p.offset += int64(n)
	return n, err
}

func (p *pagedPreviewFile) ReadAt(ctx context.Context, dst []byte, off int64) (int, error) {
	if err := ctx.Err(); err != nil {
		return 0, err
	}
	if p.closed.Load() {
		return 0, os.ErrClosed
	}
	file, err := openPreviewFile(p.path)
	if err != nil {
		return 0, err
	}
	defer func() { _ = file.Close() }()
	// Compare the opened object, not just its path. A replacement can have
	// the same size and timestamp as the bytes cached by the viewer.
	info, err := file.Stat()
	if err != nil {
		return 0, err
	}
	if !os.SameFile(info, p.original) || info.Size() != p.original.Size() || !info.ModTime().Equal(p.original.ModTime()) {
		return 0, errors.New("preview source changed")
	}
	if err := ctx.Err(); err != nil {
		return 0, err
	}
	return file.ReadAt(dst, off)
}
