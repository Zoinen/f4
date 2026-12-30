package netfox

import (
	"crypto/aes"
	"crypto/cipher"
	"crypto/sha256"
	"encoding/base64"
	"errors"
	"os"
	"os/user"
	"strings"
)

const cryptoPrefix = "~ENC~"
const stablePasswordPrefix = cryptoPrefix + "2:"

var errPasswordLocked = errors.New("netfox: the saved password cannot be unlocked on this computer and account")

// Old versions used the network hostname and the account name. Keep the exact
// derivation so an existing password can be recovered after a network change.
func legacyPasswordKey(host string) []byte {
	var username string
	if u, err := user.Current(); err == nil {
		username = u.Username
	}
	key := sha256.Sum256([]byte(host + ":" + username + ":f4-netfox"))
	return key[:]
}

var legacyHostname = os.Hostname
var legacyHostAliases = platformLegacyHostnames

func passwordCipher(key []byte) (cipher.AEAD, error) {
	block, err := aes.NewCipher(key)
	if err != nil {
		return nil, err
	}
	// The nonce is prepended to the ciphertext, as in the original wire format.
	return cipher.NewGCMWithRandomNonce(block)
}

func encodeStoredPassword(plain string) (string, error) {
	if plain == "" {
		return "", nil
	}
	key, err := platformPasswordKey()
	if err != nil {
		return "", err
	}
	gcm, err := passwordCipher(key)
	if err != nil {
		return "", err
	}
	prefix := cryptoPrefix
	if stablePasswordKeySupported {
		prefix = stablePasswordPrefix
	}
	return prefix + base64.StdEncoding.EncodeToString(gcm.Seal(nil, nil, []byte(plain), nil)), nil
}

func openPassword(key, ciphertext []byte) (string, error) {
	gcm, err := passwordCipher(key)
	if err != nil {
		return "", err
	}
	plain, err := gcm.Open(nil, nil, ciphertext, nil)
	if err != nil {
		return "", errPasswordLocked
	}
	return string(plain), nil
}

// needsMigration distinguishes an authenticated legacy value from a missing
// password. A failed authentication is always an error, including on save.
func decodeStoredPassword(stored string) (plain string, needsMigration bool, err error) {
	encoded, encrypted := strings.CutPrefix(stored, cryptoPrefix)
	if !encrypted {
		return stored, stored != "" && stablePasswordKeySupported, nil
	}
	encoded, stable := strings.CutPrefix(encoded, "2:")
	data, err := base64.StdEncoding.DecodeString(encoded)
	if err != nil {
		return "", false, errPasswordLocked
	}
	if stable {
		if !stablePasswordKeySupported {
			return "", false, errPasswordLocked
		}
		key, err := platformPasswordKey()
		if err != nil {
			return "", false, err
		}
		plain, err := openPassword(key, data)
		return plain, false, err
	}
	host, _ := legacyHostname()
	if plain, err := openPassword(legacyPasswordKey(host), data); err == nil {
		return plain, stablePasswordKeySupported, nil
	}
	for _, alias := range legacyHostAliases() {
		if alias != "" && alias != host {
			if plain, err := openPassword(legacyPasswordKey(alias), data); err == nil {
				return plain, stablePasswordKeySupported, nil
			}
		}
	}
	return "", false, errPasswordLocked
}
