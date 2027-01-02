package vfs

import (
	"bytes"
	"strings"
)

// FoldNameKey prepares the case-insensitive key once for bulk sorting. ASCII
// lowercase names reuse their original string storage.
func FoldNameKey(value string) string {
	needsASCII := false
	for index := 0; index < len(value); index++ {
		character := value[index]
		if character >= 0x80 {
			return strings.ToLower(value)
		}
		if character >= 'A' && character <= 'Z' {
			needsASCII = true
		}
	}
	if !needsASCII {
		return value
	}
	folded := []byte(value)
	for index, character := range folded {
		if character >= 'A' && character <= 'Z' {
			folded[index] = character + ('a' - 'A')
		}
	}
	return string(folded)
}

// CompareFoldedNames compares names case-insensitively without allocating for
// the overwhelmingly common ASCII path.  Keeping this ordering in the VFS
// package lets a bounded local-directory window prove that it has exactly the
// same order as the panel which will later consume the complete catalog.
func CompareFoldedNames(left, right string) int {
	limit := len(left)
	if len(right) < limit {
		limit = len(right)
	}
	for index := 0; index < limit; index++ {
		leftByte, rightByte := left[index], right[index]
		if leftByte >= 0x80 || rightByte >= 0x80 {
			leftFolded, rightFolded := strings.ToLower(left), strings.ToLower(right)
			return strings.Compare(leftFolded, rightFolded)
		}
		if leftByte >= 'A' && leftByte <= 'Z' {
			leftByte += 'a' - 'A'
		}
		if rightByte >= 'A' && rightByte <= 'Z' {
			rightByte += 'a' - 'A'
		}
		if leftByte < rightByte {
			return -1
		}
		if leftByte > rightByte {
			return 1
		}
	}
	if len(left) < len(right) {
		return -1
	}
	if len(left) > len(right) {
		return 1
	}
	return 0
}

// CompareNames adds a deterministic case-sensitive tie-breaker to the folded
// ordering used by file panels.
func CompareNames(left, right string) int {
	if folded := CompareFoldedNames(left, right); folded != 0 {
		return folded
	}
	return strings.Compare(left, right)
}

// AppendNumericNameKey prepares a case-insensitive, sortable spelling.
// Ordinary printable ASCII keys can be compared bytewise. For other names
// the caller applies its normal Unicode collation to both keys.
func AppendNumericNameKey(dst []byte, name string) (key []byte, ascii bool) {
	ascii = true
	for i := 0; i < len(name); {
		c := name[i]
		i++
		switch {
		case c >= '0' && c <= '9':
			start := i - 1
			for i < len(name) && name[i] >= '0' && name[i] <= '9' {
				i++
			}
			for start < i && name[start] == '0' {
				start++
			}
			// Compare magnitude before digits, without integer overflow.
			// A 9 continues the length prefix: 8 => "8", 9 => "90",
			// 10 => "91". The prefix and value stay in the digit range.
			length := i - start
			for length >= 9 {
				dst = append(dst, '9')
				length -= 9
			}
			dst = append(dst, "012345678"[length])
			dst = append(dst, name[start:i]...)
		case c >= 'A' && c <= 'Z':
			dst = append(dst, c+('a'-'A'))
		case c >= 'a' && c <= 'z' || c == ' ':
			dst = append(dst, c)
		case c > ' ' && c <= '~':
			// F4 orders ASCII punctuation by code point before numbers.
			// A common prefix keeps that order in Unicode collation too.
			rank := c - '!'
			dst = append(dst, '!', '0'+rank/10, '0'+rank%10)
		default:
			ascii = false
			dst = append(dst, c)
		}
	}
	return dst, ascii
}

// CompareNumericNames compares unprepared names. Equal numbers (including
// leading zeroes) and case variants are ties for the caller to resolve.
func CompareNumericNames(a, b string, compareText func(string, string) int) int {
	if a == b {
		return 0
	}
	var left, right [128]byte
	x, asciiX := AppendNumericNameKey(left[:0], a)
	y, asciiY := AppendNumericNameKey(right[:0], b)
	if asciiX && asciiY {
		return bytes.Compare(x, y)
	}
	return compareText(string(x), string(y))
}
