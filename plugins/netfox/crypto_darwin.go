package netfox

import (
	"context"
	"crypto/sha256"
	"encoding/binary"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"strings"
	"sync"
	"time"

	"github.com/ebitengine/purego"
	"golang.org/x/sys/unix"
)

const stablePasswordKeySupported = true

type getHostUUIDFunc func(*[16]byte, *unix.Timespec) int32

// libSystem is loaded in every macOS process, including a cgo-free Go binary.
var loadGetHostUUID = sync.OnceValues(func() (getHostUUIDFunc, error) {
	addr, err := purego.Dlsym(purego.RTLD_DEFAULT, "gethostuuid")
	if err != nil {
		return nil, fmt.Errorf("netfox: locate macOS gethostuuid: %w", err)
	}
	var getHostUUID getHostUUIDFunc
	purego.RegisterFunc(&getHostUUID, addr)
	return getHostUUID, nil
})

func platformPasswordKey() ([]byte, error) {
	getHostUUID, err := loadGetHostUUID()
	if err != nil {
		return nil, err
	}
	var machine [16]byte
	// A zero timeout would wait indefinitely for hardware identification.
	wait := unix.Timespec{Sec: 1}
	if getHostUUID(&machine, &wait) != 0 || machine == ([16]byte{}) {
		return nil, errors.New("netfox: macOS hardware UUID unavailable")
	}
	key := darwinPasswordKeyFor(machine, uint32(os.Getuid())) // #nosec G115 -- Darwin uid_t is unsigned 32-bit.
	return key[:], nil
}

// This byte layout is part of the on-disk credential format.
func darwinPasswordKeyFor(machine [16]byte, uid uint32) [sha256.Size]byte {
	material := append([]byte("f4-netfox:password-key:v2:darwin\x00"), machine[:]...)
	material = binary.BigEndian.AppendUint32(material, uid)
	return sha256.Sum256(material)
}

type bonjourHostnameCache struct {
	mu   sync.Mutex
	name string
}

var legacyBonjourHostname bonjourHostnameCache

func platformLegacyHostnames() []string {
	return legacyBonjourHostname.aliases(func() ([]byte, error) {
		ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
		defer cancel()
		return exec.CommandContext(ctx, "/usr/sbin/scutil", "--get", "LocalHostName").Output()
	})
}

// The configured Bonjour name can still recover an older password when DNS or
// DHCP changes the active hostname. Retry if SystemConfiguration was unavailable.
func (c *bonjourHostnameCache) aliases(read func() ([]byte, error)) []string {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.name == "" {
		value, err := read()
		if err != nil {
			return nil
		}
		c.name = strings.TrimSpace(string(value))
		if c.name == "" {
			return nil
		}
	}
	return []string{c.name, c.name + ".local"}
}
