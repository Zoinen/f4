package viewer

import (
	"context"
	"errors"
	"io"
	"path/filepath"
	"strings"

	"github.com/unxed/f4/internal/mdmath"
	"github.com/unxed/f4/vfs"
)

// MarkdownViewMaxSize is the largest file the formatted view takes. The whole
// document is parsed and wrapped in memory; past this a Markdown file is a
// data dump more than a document, and the text viewer, which pages through a
// file of any size, is the better tool for it.
const MarkdownViewMaxSize = 4 << 20

var ErrMarkdownTooLarge = errors.New("too large for the formatted Markdown view")

// IsMarkdownFile says whether a name is one the formatted view is for.
func IsMarkdownFile(path string) bool {
	switch strings.ToLower(filepath.Ext(path)) {
	case ".md", ".markdown", ".mdown", ".mkd":
		return true
	}
	return false
}

// PrepareMarkdown normalizes text and expands the same math and diagram blocks
// for full-screen and embedded readers.
func PrepareMarkdown(source []byte) string {
	text := strings.TrimPrefix(strings.ReplaceAll(string(source), "\r\n", "\n"), "\uFEFF")
	return mdmath.Prepare(text)
}

// ReadMarkdownSource reads the whole file for the formatted view, or refuses
// one too large for it.
func ReadMarkdownSource(ctx context.Context, v vfs.VFS, path string) ([]byte, error) {
	f, err := v.Open(ctx, path)
	if err != nil {
		return nil, err
	}
	defer func() { _ = f.Close() }()
	size := f.Size()
	if size < 0 || size > MarkdownViewMaxSize {
		return nil, ErrMarkdownTooLarge
	}
	buf := make([]byte, size)
	n, err := f.ReadAt(ctx, buf, 0)
	if err != nil && (!errors.Is(err, io.EOF) || int64(n) != size) {
		return nil, err
	}
	return buf[:n], nil
}
