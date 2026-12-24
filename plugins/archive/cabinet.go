package archive

import (
	"context"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"path/filepath"
	"strings"

	cabinet "github.com/abemedia/go-cabinet"
	"github.com/unxed/archives"
)

// cabinetFormat adapts go-cabinet's filesystem to the tagged archives API.
// The upstream adapter can take its place when archives publishes a CAB tag.
type cabinetFormat struct{}

func init()                             { archives.RegisterFormat(cabinetFormat{}) }
func (cabinetFormat) Extension() string { return ".cab" }
func (cabinetFormat) MediaType() string { return "application/vnd.ms-cab-compressed" }
func (cabinetFormat) Match(_ context.Context, name string, stream io.Reader) (archives.MatchResult, error) {
	match := archives.MatchResult{ByName: strings.EqualFold(filepath.Ext(name), ".cab")}
	if stream == nil {
		return match, nil
	}
	var magic [4]byte
	_, err := io.ReadFull(stream, magic[:])
	if errors.Is(err, io.EOF) || errors.Is(err, io.ErrUnexpectedEOF) {
		return match, nil
	}
	match.ByStream = string(magic[:]) == "MSCF"
	return match, err
}

func (cabinetFormat) Extract(ctx context.Context, source io.Reader, visit archives.FileHandler) error {
	ra, ok := source.(io.ReaderAt)
	if !ok {
		return fmt.Errorf("cabinet requires a random access reader")
	}
	reader, err := cabinet.NewReader(ra)
	if err != nil {
		return err
	}
	return fs.WalkDir(reader, ".", func(name string, entry fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if err := ctx.Err(); err != nil {
			return err
		}
		if entry.IsDir() {
			return nil
		}
		info, err := entry.Info()
		if err != nil {
			return err
		}
		return visit(ctx, archives.FileInfo{FileInfo: info, Header: info.Sys(), NameInArchive: name,
			Open: func() (fs.File, error) { return reader.Open(name) }})
	})
}
