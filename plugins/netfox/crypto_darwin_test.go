package netfox

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"slices"
	"testing"
)

func TestDarwinPasswordKeyFormat(t *testing.T) {
	machine := [16]byte{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}
	key := darwinPasswordKeyFor(machine, 501)
	// Pin the storage format so a future build can read an existing password.
	const want = "4c2490cd6e1f29abd790114612e80670aba1b2ba148b9b849aa155cb11d0b249"
	if hex.EncodeToString(key[:]) != want {
		t.Fatal("Darwin password key encoding changed")
	}
	if darwinPasswordKeyFor(machine, 502) == key {
		t.Fatal("different users derived the same password key")
	}
	machine[0]++
	if darwinPasswordKeyFor(machine, 501) == key {
		t.Fatal("different machines derived the same password key")
	}
}

func TestDarwinPlatformPasswordKey(t *testing.T) {
	key, err := platformPasswordKey()
	if err != nil || len(key) != sha256.Size {
		t.Fatalf("could not obtain macOS password key: %v", err)
	}
	t.Setenv("USER", "synthetic-other-name")
	again, err := platformPasswordKey()
	if err != nil || !bytes.Equal(key, again) {
		t.Fatal("macOS password key changed with the launch environment")
	}
}

func TestDarwinLegacyHostnamesRetryAndCache(t *testing.T) {
	var cache bonjourHostnameCache
	calls := 0
	read := func() ([]byte, error) {
		calls++
		if calls == 1 {
			return nil, errors.New("temporarily unavailable")
		}
		return []byte("Example-Mac\n"), nil
	}
	if aliases := cache.aliases(read); len(aliases) != 0 {
		t.Fatal("unavailable Bonjour name produced a legacy key candidate")
	}
	want := []string{"Example-Mac", "Example-Mac.local"}
	for range 2 {
		got := cache.aliases(read)
		if !slices.Equal(got, want) {
			t.Fatal("missing bare or .local legacy hostname")
		}
	}
	if calls != 2 {
		t.Fatalf("Bonjour hostname lookup ran %d times", calls)
	}
}
