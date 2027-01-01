//go:build !lite

package packageicon

import (
	"io"

	"github.com/klauspost/compress/zstd"
	"github.com/mikelolasagasti/xz"
)

const ipkDictionaryLimit = 8 << 20

func ipkXZReader(input io.Reader) io.Reader {
	r, err := xz.NewReader(input, ipkDictionaryLimit)
	if err != nil {
		return nil
	}
	return r
}

func ipkZstdReader(input io.Reader) (io.Reader, func()) {
	r, err := zstd.NewReader(input, zstd.WithDecoderConcurrency(1), zstd.WithDecoderMaxMemory(ipkDictionaryLimit))
	if err != nil {
		return nil, func() {}
	}
	return r, r.Close
}
