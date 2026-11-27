package main

import (
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/hex"
	"math/big"
	"strings"
)

// An access key is what devices send to a server on the internet in place of
// the six-digit pairing code: 25 characters from an alphabet with no look-alike
// characters (no 0/o, 1/l/i), written in groups of five, about 124 bits. That
// is far too many to guess one request at a time, so it needs no slow hashing
// or rate limiting, yet it can still be typed on a phone.
const accessKeyAlphabet = "abcdefghjkmnpqrstuvwxyz23456789"

const accessKeyLength = 25

// newAccessKey makes a random access key, as "abcde-fghjk-mnpqr-stuvw-xyz23".
func newAccessKey() (string, error) {
	var key strings.Builder
	limit := big.NewInt(int64(len(accessKeyAlphabet)))
	for i := 0; i < accessKeyLength; i++ {
		if i > 0 && i%5 == 0 {
			key.WriteByte('-')
		}
		n, err := rand.Int(rand.Reader, limit)
		if err != nil {
			return "", err
		}
		key.WriteByte(accessKeyAlphabet[n.Int64()])
	}
	return key.String(), nil
}

// normalisedKey is a key as typed, without the dashes and spaces that group
// it and in lower case, so "ABCDE FGHJK" and "abcde-fghjk" are the same key.
func normalisedKey(typed string) string {
	return strings.Map(func(r rune) rune {
		if r == '-' || r == ' ' {
			return -1
		}
		return r
	}, strings.ToLower(strings.TrimSpace(typed)))
}

// accessKeyHash is what the server keeps of a key: the SHA-256 of its
// normalised form, in hex. The key itself is only ever shown once.
func accessKeyHash(key string) string {
	sum := sha256.Sum256([]byte(normalisedKey(key)))
	return hex.EncodeToString(sum[:])
}

// matchesAccessKey reports whether typed is the key whose hash is kept.
func matchesAccessKey(typed, keptHash string) bool {
	if keptHash == "" || normalisedKey(typed) == "" {
		return false
	}
	given := accessKeyHash(typed)
	return subtle.ConstantTimeCompare([]byte(given), []byte(strings.ToLower(keptHash))) == 1
}
