//go:build !darwin

package netfox

const stablePasswordKeySupported = false

func platformPasswordKey() ([]byte, error) {
	host, err := legacyHostname()
	if err != nil {
		return nil, err
	}
	return legacyPasswordKey(host), nil
}

func platformLegacyHostnames() []string { return nil }
