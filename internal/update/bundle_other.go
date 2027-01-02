//go:build !darwin

package update

import "errors"

func InAppBundle() bool { return false }

func installAppBundle([]byte) (*Installation, error) {
	return nil, errors.New("F4.app updates require macOS")
}
