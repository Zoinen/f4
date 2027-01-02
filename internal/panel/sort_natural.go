package panel

import (
	"strings"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/vfs"
)

// A sort snapshots the preference once, including for background directory
// reads. All comparison paths use the same order and exact-name tie break.
type panelSorter struct {
	*FileSystemPanel
	numeric bool
	branch  bool
}

func (fp *FileSystemPanel) sorter() panelSorter {
	return panelSorter{FileSystemPanel: fp, numeric: config.App.SortNumeric, branch: fp.isBranchListing()}
}

// ApplyNumericSort reorders the rows already in memory. An unchanged
// directory read can legally keep every row in place, especially in archives.
func (pf *PanelsFrame) ApplyNumericSort() {
	for side, p := range pf.Panels {
		if fp, ok := p.(*FileSystemPanel); ok && fp.Vfs != nil {
			fp.sortEntriesKeepingCursor()
		}
		if tree, ok := pf.AltPanels[side].(*TreePanel); ok {
			tree.Rescan()
		}
	}
}

func (s panelSorter) compareName(a, b string) int {
	if a == b {
		return 0
	}
	if s.numeric {
		if n := vfs.CompareNumericNames(a, b, compareUnicodeText); n != 0 {
			return n
		}
		return strings.Compare(a, b)
	}
	return comparePanelNames(a, b)
}

func (s panelSorter) compareFileName(a, b *FileEntry) int {
	if s.branch {
		return compareBranchNames(a.Name, b.Name, s.compareName)
	}
	if n := s.compareName(a.visibleName(), b.visibleName()); n != 0 {
		return n
	}
	// A plugin may expose the same label for distinct opaque handles.
	return s.compareName(a.Name, b.Name)
}

func (s panelSorter) fileName(e *FileEntry) string {
	if s.branch {
		name, _ := branchNameParts(e.Name)
		return name
	}
	return e.visibleName()
}

// A numbered series often repeats a long Unicode label. Skip that label
// only at a shared boundary before the first digit run. Trimming a common
// digit prefix instead would change the magnitude of the remaining number.
func (s panelSorter) commonNumericPrefix(entries []*FileEntry) int {
	var prefix string
	for _, entry := range entries {
		if entry.Name == ".." {
			continue
		}
		name := s.fileName(entry)
		if prefix == "" {
			i := strings.IndexAny(name, "0123456789")
			if i <= 0 {
				return 0
			}
			prefix = name[:i]
		} else if len(name) <= len(prefix) || name[len(prefix)] < '0' || name[len(prefix)] > '9' || !strings.HasPrefix(name, prefix) {
			return 0
		}
	}
	return len(prefix)
}

func (s panelSorter) asciiNames(entries []*FileEntry) bool {
	for _, entry := range entries {
		name := s.fileName(entry)
		for i := 0; i < len(name); i++ {
			if name[i] < ' ' || name[i] > '~' {
				return false
			}
		}
	}
	return true
}

// Prepare the Windows first page using the same primary order as the full
// catalog. Window planners work independently and never share a collator.
func (s panelSorter) windowNameKey() func(string) string {
	builder := newNameKeyBuilder(s.numeric, false)
	return builder.key
}

func comparePanelNames(a, b string) int {
	if n := compareUnicodeText(a, b); n != 0 {
		return n
	}
	return strings.Compare(a, b)
}
