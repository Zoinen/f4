package netfox

import (
	"crypto/aes"
	"crypto/cipher"
	"crypto/rand"
	"encoding/base64"
	"errors"
	"strings"
	"testing"
)

// Produce the original nonce || sealed password, independently of the writer.
func legacyPasswordFixture(t *testing.T, host, plain string) string {
	t.Helper()
	block, err := aes.NewCipher(legacyPasswordKey(host))
	if err != nil {
		t.Fatal(err)
	}
	gcm, err := cipher.NewGCM(block)
	if err != nil {
		t.Fatal(err)
	}
	nonce := make([]byte, gcm.NonceSize())
	if _, err := rand.Read(nonce); err != nil {
		t.Fatal(err)
	}
	raw := gcm.Seal(nonce, nonce, []byte(plain), nil)
	return cryptoPrefix + base64.StdEncoding.EncodeToString(raw)
}

func TestStoredPasswordsRoundTrip(t *testing.T) {
	const password = "test password"
	stored, err := encodeStoredPassword(password)
	if err != nil || !strings.HasPrefix(stored, cryptoPrefix) || strings.Contains(stored, password) {
		t.Fatal("password was not encrypted")
	}
	plain, migrate, err := decodeStoredPassword(stored)
	if err != nil || plain != password || migrate {
		t.Fatalf("current credential did not round-trip: %v", err)
	}
	empty, err := encodeStoredPassword("")
	if err != nil || empty != "" {
		t.Fatal("empty password changed")
	}
	for _, value := range []string{"", "legacy cleartext"} {
		plain, _, err := decodeStoredPassword(value)
		if err != nil || plain != value {
			t.Fatal("unprefixed password did not round-trip")
		}
	}
}

func TestUnreadablePasswordsReturnAnError(t *testing.T) {
	for _, value := range []string{cryptoPrefix + "!!!", cryptoPrefix + "aaaa", stablePasswordPrefix + "AAAA", legacyPasswordFixture(t, "absent-host.invalid", "test password")} {
		plain, migrate, err := decodeStoredPassword(value)
		if !errors.Is(err, errPasswordLocked) || migrate || plain != "" {
			t.Fatalf("unreadable credential produced a login or migration: %v", err)
		}
	}
}

func TestRecoveredPasswordSurvivesHostnameChanges(t *testing.T) {
	if !stablePasswordKeySupported {
		t.Skip("hardware-bound password format is used on macOS")
	}
	host, aliases := legacyHostname, legacyHostAliases
	t.Cleanup(func() { legacyHostname, legacyHostAliases = host, aliases })
	legacyHostname = func() (string, error) { return "new-network", nil }
	legacyHostAliases = func() []string { return []string{"example-mac", "example-mac.local"} }

	const password = "test password"
	old := legacyPasswordFixture(t, "example-mac.local", password)
	plain, migrate, err := decodeStoredPassword(old)
	if err != nil || plain != password || !migrate {
		t.Fatalf("did not recover legacy Bonjour password: %v", err)
	}
	stored, err := encodeStoredPassword(plain)
	if err != nil || !strings.HasPrefix(stored, stablePasswordPrefix) {
		t.Fatal("did not encode hardware-bound password")
	}
	legacyHostname = func() (string, error) { return "third-network", nil }
	legacyHostAliases = func() []string { return nil }
	plain, migrate, err = decodeStoredPassword(stored)
	if err != nil || plain != password || migrate {
		t.Fatalf("password no longer usable after another hostname change: %v", err)
	}
}
