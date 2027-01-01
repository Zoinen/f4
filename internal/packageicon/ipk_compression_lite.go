//go:build lite

package packageicon

import "io"

// Lite only uses standard-library decoders. A missing reader lets the panel
// show the archive icon without launching an external tool for a thumbnail.
func ipkXZReader(io.Reader) io.Reader { return nil }

func ipkZstdReader(io.Reader) (io.Reader, func()) { return nil, func() {} }
