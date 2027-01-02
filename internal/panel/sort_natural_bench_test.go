package panel

import (
	"fmt"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/vfs"
)

// BenchmarkPanelNameSort measures only the ordering step. Reuse the same
// rows but restore the original enumeration order before every iteration.
func BenchmarkPanelNameSort(b *testing.B) {
	old := config.App.SortNumeric
	b.Cleanup(func() { config.App.SortNumeric = old })
	for _, workload := range []string{"small", "files", "ordered", "unicode", "branch", "manual"} {
		count := 30000
		if workload == "small" {
			count = 256
		}
		rows := make([]FileEntry, count)
		input := make([]*FileEntry, count)
		for i := range rows {
			n := i * 7919 % count
			name := fmt.Sprintf("IMG_%d.jpg", n)
			switch workload {
			case "ordered":
				name = fmt.Sprintf("image-%06d.jpg", i)
			case "unicode":
				name = fmt.Sprintf("Фотографии — été %d кадр %d.jpg", n/100, n%100)
			case "branch":
				name = fmt.Sprintf("folder%d/IMG_%d.jpg", n/1000, n%1000)
			case "manual":
				name = fmt.Sprintf("amd64_component_%d.0.%d.resources.dll", n/100, n%100)
			}
			rows[i].Name = name
			input[i] = &rows[i]
		}
		for _, numeric := range []bool{false, true} {
			b.Run(fmt.Sprintf("%s/numeric=%t", workload, numeric), func(b *testing.B) {
				config.App.SortNumeric = numeric
				fp := &FileSystemPanel{SortMode: SortName}
				if workload == "branch" {
					fp.Vfs = newBranchPanel(vfs.NewOSVFS(b.TempDir()))
				}
				fp.Entries = make([]*FileEntry, count)
				now := time.Now()
				b.ReportAllocs()
				for b.Loop() {
					copy(fp.Entries, input)
					if workload == "manual" {
						fp.sorter().orderPanelEntries(now)
					} else {
						fp.sortCatalogEntries(fp.Entries, now)
					}
				}
			})
		}
	}
}
