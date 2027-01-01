package terminal

import (
	"testing"

	"github.com/unxed/vtui"
)

func alternateScreenPaintFixture(t testing.TB) (*TerminalView, *vtui.ScreenBuf) {
	t.Helper()
	const columns, rows = 307, 57
	v := NewTerminalView(columns, rows)
	t.Cleanup(v.Close)
	v.SetPosition(0, 0, columns-1, rows-1)
	v.SetAltScreen(true)
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(columns, rows)
	for y, line := range v.AltLines {
		for x := range line {
			r := uint64(' ')
			switch {
			case x == 0 || x == columns/2 || x == columns-1:
				r = '│'
			case x%148 < 16:
				r = uint64('a' + y%20)
			}
			line[x] = vtui.CharInfo{Char: r, Attributes: vtui.SetIndexBack(DefaultTermAttr, 4)}
		}
	}
	return v, screen
}

func BenchmarkAlternateScreenCellPaint(b *testing.B) {
	view, screen := alternateScreenPaintFixture(b)
	b.ReportAllocs()
	for b.Loop() {
		view.Show(screen)
	}
}

func TestAlternateScreenCellPaintReusesRowStorage(t *testing.T) {
	view, screen := alternateScreenPaintFixture(t)
	line := view.AltLines[1]
	line[3].Char = kittyPlaceholderRune
	allocs := testing.AllocsPerRun(10, func() { view.Show(screen) })
	if allocs > 10 {
		t.Errorf("painting an unhovered terminal allocated %.0f times for %d rows", allocs, len(view.AltLines))
	}
	if got := screen.GetCell(3, 1); got.Char != ' ' || got.Attributes != line[3].Attributes || line[3].Char != kittyPlaceholderRune {
		t.Fatalf("placeholder paint changed grid or attributes: painted %+v, grid %+v", got, line[3])
	}
	url := "https://example.org/a"
	for i, r := range url {
		line[32+i].Char = uint64(r)
	}
	if !view.UpdateURLHover(35, 1) {
		t.Fatal("terminal URL did not become hovered")
	}
	view.Show(screen)
	if screen.GetCell(35, 1).Attributes&vtui.CommonLvbUnderscore == 0 ||
		line[35].Attributes&vtui.CommonLvbUnderscore != 0 ||
		screen.GetCell(35, 2).Attributes&vtui.CommonLvbUnderscore != 0 {
		t.Fatal("hover underline leaked out of the painted link")
	}
}
