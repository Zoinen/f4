package vfs

import (
	"strings"
	"testing"
)

func TestNumericNames(t *testing.T) {
	for _, tc := range []struct {
		name, a, b string
		want       int
	}{
		{"number", "9", "10", -1},
		{"all zeros", "00", "0", 0},
		{"padding", "007", "7", 0},
		{"zero before one", "0", "1", -1},
		{"multiple runs", "a1b02", "a01b10", -1},
		{"first length boundary", "99999999", "100000000", -1},
		{"second length boundary", strings.Repeat("9", 17), "1" + strings.Repeat("0", 17), -1},
		{"huge", strings.Repeat("9", 1024), "1" + strings.Repeat("0", 1024), -1},
		{"later run wins", "a002.9", "A2.11", -1},
		{"case", "A2B0", "a02b000", 0},
		{"punctuation", "file!2", "file_1", -1},
		{"punctuation before digits", "file~2", "file1", -1},
	} {
		t.Run(tc.name, func(t *testing.T) {
			if got := CompareNumericNames(tc.a, tc.b, strings.Compare); got != tc.want {
				t.Errorf("compare = %d, want %d", got, tc.want)
			}
			if got := CompareNumericNames(tc.b, tc.a, strings.Compare); got != -tc.want {
				t.Errorf("reverse compare = %d, want %d", got, -tc.want)
			}
		})
	}
}

func TestNumericNameComparisonAllocations(t *testing.T) {
	allocs := testing.AllocsPerRun(1000, func() {
		if CompareNumericNames("image_2-7.png", "image_02-10.png", strings.Compare) >= 0 {
			t.Fatal("wrong order")
		}
	})
	if allocs != 0 {
		t.Fatalf("ordinary ASCII comparison allocated %g objects", allocs)
	}
}
