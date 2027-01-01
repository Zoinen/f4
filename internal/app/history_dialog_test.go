package app

import (
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/history"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func historyKey(char rune) *vtinput.InputEvent {
	return &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, Char: char}
}

func TestHistorySemanticColumnsAndUnicodeMatches(t *testing.T) {
	record := history.HistoryRecord{Name: "echo <écho>", Dir: "/work/écho", Timestamp: time.Date(2026, 9, 13, 12, 34, 56, 0, time.UTC)}
	s := &historySearch{showDirPrefix: true, timeMode: config.HistoryShowDateTime, query: []rune("écho")}
	details := s.semanticDetails(record)
	if details["primary"] != record.Name || details["path"] != record.Dir || details["date"] != "2026-09-13 12:34:56" {
		t.Fatalf("wrong columns: %#v", details)
	}
	if details["primaryMatches"] != "00000011110" || details["pathMatches"] != "0000001111" {
		t.Fatalf("wrong Unicode masks: %#v", details)
	}
	s.showDirPrefix = false
	if details = s.semanticDetails(record); details["columns"] != "" || !strings.Contains(details["primaryMatches"], "1111") {
		t.Fatal("non-column history lost highlights")
	}
}

func TestHistorySearchFiltersAndTogglesPrefixMode(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "xGIT status"}, {Name: "Git commit"}, {Name: "dir"}}, commandHistory)
	defer search.cleanup()

	for _, r := range "git" {
		if !search.processKey(historyKey(r)) {
			t.Fatalf("character %q was not handled", r)
		}
	}
	if got := len(menu.Items); got != 2 {
		t.Fatalf("substring filter returned %d items, want 2", got)
	}

	search.processKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F2})
	if got := len(menu.Items); got != 1 || menu.Items[0].Text != "Git commit" {
		t.Fatalf("prefix filter returned %#v, want Git commit", menu.Items)
	}
	if search.displayTitle() != "History [git*]" {
		t.Fatalf("prefix marker title = %q, want %q", search.displayTitle(), "History [git*]")
	}

	search.processKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_BACK})
	if string(search.query) != "gi" {
		t.Fatalf("Backspace left query %q, want gi", string(search.query))
	}
}

// #263: vtui menus gained a Ctrl+Alt+F item filter that takes typed keys
// ahead of OnKeyDown. The history dialogs filter by themselves, so the keys
// must keep reaching processKey and the vtui filter must never engage.
func TestHistorySearchKeepsVtuiMenuFilterOff(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "git status"}, {Name: "git commit"}, {Name: "dir"}}, commandHistory)
	defer search.cleanup()
	menu.OnKeyDown = search.processKey

	if !menu.DisableFilter {
		t.Fatal("newHistorySearch must turn the vtui item filter off")
	}
	menu.ProcessKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		VirtualKeyCode:  vtinput.VK_F,
		ControlKeyState: vtinput.LeftCtrlPressed | vtinput.LeftAltPressed,
	})
	for _, r := range "git" {
		menu.ProcessKey(historyKey(r))
	}
	if menu.FilterText() != "" {
		t.Fatalf("the vtui filter engaged with %q", menu.FilterText())
	}
	if string(search.query) != "git" || len(menu.Items) != 2 {
		t.Fatalf("typed keys did not reach the history search: query %q, %d items", string(search.query), len(menu.Items))
	}
}

// #1155: typing on past the last match piled every key into the title over
// an empty list. far2l's menu filter, and vtui's, take the character that
// leaves nothing shown and refuse the ones after it; so do these dialogs.
func TestHistorySearchRefusesCharactersOnceNothingMatches(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "git status"}, {Name: "dir"}}, commandHistory)
	defer search.cleanup()

	for _, r := range "gix" {
		search.processKey(historyKey(r))
	}
	if string(search.query) != "gix" || len(menu.Items) != 0 {
		t.Fatalf("the character that empties the list should still be taken: query %q, %d items", string(search.query), len(menu.Items))
	}

	for _, r := range "why type here?" {
		if !search.processKey(historyKey(r)) {
			t.Fatalf("character %q was passed on instead of being refused", r)
		}
	}
	if string(search.query) != "gix" {
		t.Fatalf("characters typed after nothing matched reached the filter: %q, want gix", string(search.query))
	}
	if got, want := search.displayTitle(), "History [gix]"; got != want {
		t.Fatalf("title = %q, want %q", got, want)
	}

	search.processKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_BACK})
	if string(search.query) != "gi" || len(menu.Items) != 1 {
		t.Fatalf("Backspace should bring the match back: query %q, %d items", string(search.query), len(menu.Items))
	}
	search.processKey(historyKey('t'))
	if string(search.query) != "git" || len(menu.Items) != 1 {
		t.Fatalf("typing should resume once an entry is shown again: query %q, %d items", string(search.query), len(menu.Items))
	}
}

func TestHistorySearchTimeAndDirectoryModes(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	stamp := time.Date(2026, time.August, 24, 12, 34, 56, 0, time.UTC)
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "echo hi", Dir: "/very/long/work/tree", Timestamp: stamp}}, commandHistory)
	defer search.cleanup()
	search.showTimes = true
	search.timeMode = config.HistoryShowDateTime
	search.showDirPrefix = true
	search.dirPrefixLen = 12
	search.applyFilter()

	text := menu.Items[0].Text
	if !strings.Contains(text, "2026-08-24 12:34:56") || !strings.Contains(text, "...") || !strings.Contains(text, "/tree/") || !strings.HasSuffix(text, "echo hi") {
		t.Fatalf("date/time history row = %q", text)
	}

	if !search.processKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		VirtualKeyCode:  vtinput.VK_T,
		ControlKeyState: vtinput.LeftCtrlPressed,
	}) {
		t.Fatal("Ctrl+T was not handled")
	}
	if search.timeMode != config.HistoryShowDate || !strings.Contains(menu.Items[0].Text, "2026-08-24") || strings.Contains(menu.Items[0].Text, "12:34:56") {
		t.Fatalf("date-only history row = %q, mode=%d", menu.Items[0].Text, search.timeMode)
	}

	if !search.processKey(&vtinput.InputEvent{
		Type:            vtinput.KeyEventType,
		KeyDown:         true,
		VirtualKeyCode:  vtinput.VK_T,
		ControlKeyState: vtinput.LeftCtrlPressed,
	}) {
		t.Fatal("second Ctrl+T was not handled")
	}
	if search.timeMode != config.HistoryShowNone || strings.Contains(menu.Items[0].Text, "2026-08-24") {
		t.Fatalf("hidden-time history row = %q, mode=%d", menu.Items[0].Text, search.timeMode)
	}
}

func TestHistorySearchCtrlDirectoryWidth(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "cmd", Dir: "/work"}}, commandHistory)
	defer search.cleanup()
	search.showDirPrefix = true
	search.timeMode = config.HistoryShowDateTime
	search.dirPrefixLen = 8
	search.applyFilter()

	if !search.processKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_LEFT, ControlKeyState: vtinput.LeftCtrlPressed}) {
		t.Fatal("Ctrl+Left was not handled")
	}
	if search.dirPrefixLen != 7 {
		t.Fatalf("directory width after Ctrl+Left = %d, want 7", search.dirPrefixLen)
	}
	if !search.processKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RIGHT, ControlKeyState: vtinput.LeftCtrlPressed}) {
		t.Fatal("Ctrl+Right was not handled")
	}
	if search.dirPrefixLen != 8 {
		t.Fatalf("directory width after Ctrl+Right = %d, want 8", search.dirPrefixLen)
	}
}

func TestHistorySearchUsesOriginalIndexWhenFiltered(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "first"}, {Name: "keep"}, {Name: "second match"}}, commandHistory)
	defer search.cleanup()

	for _, r := range "match" {
		search.processKey(historyKey(r))
	}
	if len(menu.Items) != 1 || !search.deleteSelected() {
		t.Fatal("failed to select and delete the filtered entry")
	}
	if len(search.all) != 2 || search.all[0].Name != "first" || search.all[1].Name != "keep" {
		t.Fatalf("wrong original entry deleted: %#v", search.all)
	}
}

func TestHistorySearchDeleteKeepsCursorNearDeletedEntry(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "first"}, {Name: "second"}, {Name: "third"}}, commandHistory)
	defer search.cleanup()

	// applyFilter displays the history chronologically: third, second, first.
	menu.SetSelectPos(1) // second
	if !search.deleteSelected() {
		t.Fatal("failed to delete the selected history entry")
	}
	_, selected, ok := search.selected()
	if !ok || selected.Name != "first" {
		t.Fatalf("cursor after deleting middle entry = %#v, want the following entry", selected)
	}

	menu.SetSelectPos(1) // first, now the last visible entry
	if !search.deleteSelected() {
		t.Fatal("failed to delete the last history entry")
	}
	_, selected, ok = search.selected()
	if !ok || selected.Name != "third" {
		t.Fatalf("cursor after deleting last entry = %#v, want the previous entry", selected)
	}
}

func TestHistorySearchMatchIsCaseInsensitiveAndHighlightsAllMatches(t *testing.T) {
	matched, highlights := historySearchMatch("АбАба", []rune("аБ"), false)
	if !matched {
		t.Fatal("case-insensitive Unicode substring did not match")
	}
	want := []bool{true, true, true, true, false}
	if len(highlights) != len(want) {
		t.Fatalf("highlight mask length = %d, want %d", len(highlights), len(want))
	}
	for i := range want {
		if highlights[i] != want[i] {
			t.Fatalf("highlight mask = %#v, want %#v", highlights, want)
		}
	}

	if matched, _ := historySearchMatch("xAbc", []rune("abc"), true); matched {
		t.Fatal("prefix mode accepted a match that does not start at position zero")
	}
}

func TestHistorySearchDrawHighlightsMatchAndSearchTitle(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(40, 10)
	vtui.FrameManager.Init(scr)
	menu := vtui.NewVMenu("History")
	menu.SetPosition(2, 2, 30, 7)
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "before MATCH after"}}, commandHistory)
	defer search.cleanup()
	for _, r := range "match" {
		search.processKey(historyKey(r))
	}
	menu.Show(scr)
	search.draw(scr)

	// Histories without locking start directly at the menu's inner edge.
	matchX := menu.X1 + 1 + len("before ")
	if got := scr.GetCell(matchX, menu.Y1+1).Attributes; got != vtui.Palette[vtui.ColDialogHighlightSelectedButton] {
		t.Fatalf("match color = %#x, want %#x", got, vtui.Palette[vtui.ColDialogHighlightSelectedButton])
	}
	if got := scr.GetCell(matchX-1, menu.Y1+1).Attributes; got != vtui.Palette[vtui.ColDialogSelectedButton] {
		t.Fatalf("non-match color = %#x, want %#x", got, vtui.Palette[vtui.ColDialogSelectedButton])
	}

	search.processKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F2})
	menu.Show(scr)
	search.draw(scr)
	foundBracket := false
	foundStar := false
	for x := menu.X1 + 1; x < menu.X2; x++ {
		char := testutil.Rune(scr.GetCell(x, menu.Y1).Char)
		if char == '[' {
			foundBracket = true
		}
		if char == '*' {
			foundStar = true
		}
	}
	if !foundBracket || !foundStar {
		t.Fatal("search text and F2 marker were not drawn in the dialog title")
	}
	foundHighlightedQuery := false
	for x := menu.X1 + 1; x < menu.X2; x++ {
		cell := scr.GetCell(x, menu.Y1)
		if testutil.Rune(cell.Char) == 'm' && cell.Attributes == vtui.Palette[vtui.ColDialogHighlightText] {
			foundHighlightedQuery = true
			break
		}
	}
	if !foundHighlightedQuery {
		t.Fatal("search query in the title does not use the match highlight color")
	}
	foundF2Hint := false
	for x := menu.X1 + 1; x < menu.X2-1; x++ {
		if testutil.Rune(scr.GetCell(x, menu.Y2).Char) == 'F' && testutil.Rune(scr.GetCell(x+1, menu.Y2).Char) == '2' {
			foundF2Hint = true
			break
		}
	}
	if foundF2Hint {
		t.Fatal("F2 search-mode hint was duplicated on the bottom border")
	}
}

func TestHistorySearchLockColumnAndDetailsAreCapabilityGated(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(40, 10)
	vtui.FrameManager.Init(scr)
	menu := vtui.NewVMenu("History")
	menu.SetPosition(2, 2, 30, 7)
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "entry"}}, commandHistory)
	defer search.cleanup()

	insert := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_INSERT}
	if search.processKey(insert) || search.all[0].Lock {
		t.Fatal("unsupported history accepted Insert locking")
	}
	f3 := &vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_F3}
	if search.processKey(f3) {
		t.Fatal("unsupported history intercepted F3 details")
	}

	search.supportsLocks = true
	if !search.processKey(insert) || !search.all[0].Lock {
		t.Fatal("lock-capable history did not toggle Insert locking")
	}
	menu.Show(scr)
	search.draw(scr)
	if got := testutil.Rune(scr.GetCell(menu.X1+1, menu.Y1+1).Char); got != '*' {
		t.Fatalf("lock marker = %q, want *", got)
	}
	if got := testutil.Rune(scr.GetCell(menu.X1+2, menu.Y1+1).Char); got != ' ' {
		t.Fatalf("separator after lock marker = %q, want space", got)
	}
	if got := testutil.Rune(scr.GetCell(menu.X1+3, menu.Y1+1).Char); got != 'e' {
		t.Fatalf("text after lock marker = %q, want e after separator", got)
	}
	search.showDetails = true
	if !search.processKey(f3) {
		t.Fatal("details-capable history did not consume F3")
	}
}

func TestHistorySearchResolvesDialogThemeAtRenderTime(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(50, 12)
	vtui.FrameManager.Init(scr)
	indices := []int{
		vtui.ColDialogText, vtui.ColDialogSelectedButton, vtui.ColDialogHighlightText,
		vtui.ColDialogHighlightSelectedButton, vtui.ColDialogBox, vtui.ColDialogBoxTitle,
		vtui.ColDialogHighlightBoxTitle,
	}
	old := make(map[int]uint64, len(indices))
	for _, idx := range indices {
		old[idx] = vtui.Palette[idx]
	}
	t.Cleanup(func() {
		for idx, value := range old {
			vtui.Palette[idx] = value
		}
	})

	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{
		{Name: "newest", Lock: true}, {Name: "middle"}, {Name: "older"}, {Name: "oldest"},
	}, commandHistory)
	defer search.cleanup()
	search.supportsLocks = true
	menu.SetPosition(2, 2, 30, 5)
	menu.SetSelectPos(len(menu.Items) - 1)

	assertTheme := func(selected, box uint64) {
		t.Helper()
		menu.Show(scr)
		search.draw(scr)
		y := menu.Y1 + 1 + (menu.SelectPos - menu.TopPos)
		if got := testutil.Rune(scr.GetCell(menu.X1+1, y).Char); got != '*' {
			t.Fatalf("selected lock marker = %q, want * at the first inner cell", got)
		}
		if got := testutil.Rune(scr.GetCell(menu.X1+2, y).Char); got != ' ' {
			t.Fatalf("separator after lock marker = %q, want space", got)
		}
		if got := scr.GetCell(menu.X1+2, y).Attributes; got != selected {
			t.Fatalf("separator attr = %#x, want selected-row attr %#x", got, selected)
		}
		if got := scr.GetCell(menu.X1+3, y).Attributes; got != selected {
			t.Fatalf("selected row attr = %#x, want %#x", got, selected)
		}
		if got := scr.GetCell(menu.X1+1, y).Attributes; got != selected {
			t.Fatalf("lock attr = %#x, want selected-row attr %#x", got, selected)
		}
		if got := scr.GetCell(menu.X1, menu.Y1).Attributes; got != box {
			t.Fatalf("border attr = %#x, want %#x", got, box)
		}
		if got := scr.GetCell(menu.X2, menu.Y1+1).Attributes; got != box {
			t.Fatalf("scrollbar attr = %#x, want %#x", got, box)
		}
	}

	vtui.Palette[vtui.ColDialogSelectedButton] = 0x101
	vtui.Palette[vtui.ColDialogHighlightText] = 0x102
	vtui.Palette[vtui.ColDialogBox] = 0x103
	assertTheme(0x101, 0x103)

	// Change the palette after constructing both controls. No color may have
	// been cached in historySearch or VMenu state.
	vtui.Palette[vtui.ColDialogSelectedButton] = 0x201
	vtui.Palette[vtui.ColDialogHighlightText] = 0x202
	vtui.Palette[vtui.ColDialogBox] = 0x203
	assertTheme(0x201, 0x203)
}

func TestHistorySearchResizesWithFilteredItemCount(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	vtui.FrameManager.Init(scr)
	menu := vtui.NewVMenu("History")
	search := newHistorySearch(menu, []history.HistoryRecord{{Name: "alpha"}, {Name: "beta"}, {Name: "alphabet"}, {Name: "gamma"}}, commandHistory)
	defer search.cleanup()

	_, initialY1, _, initialY2 := menu.GetPosition()
	if got := initialY2 - initialY1 + 1; got != 6 {
		t.Fatalf("initial height = %d, want 6", got)
	}
	for _, r := range "alpha" {
		search.processKey(historyKey(r))
	}
	_, filteredY1, _, filteredY2 := menu.GetPosition()
	if got := filteredY2 - filteredY1 + 1; got != 4 {
		t.Fatalf("filtered height = %d, want 4", got)
	}

	for range "alpha" {
		search.processKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_BACK})
	}
	_, restoredY1, _, restoredY2 := menu.GetPosition()
	if got := restoredY2 - restoredY1 + 1; got != 6 {
		t.Fatalf("restored height = %d, want 6", got)
	}
}

func TestHistorySearchShowsNewestAtBottomAndScrollsToIt(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 12)
	vtui.FrameManager.Init(scr)
	menu := vtui.NewVMenu("History")
	stored := []history.HistoryRecord{
		{Name: "newest"}, {Name: "item-09"}, {Name: "item-08"}, {Name: "item-07"}, {Name: "item-06"}, {Name: "item-05"},
		{Name: "item-04"}, {Name: "item-03"}, {Name: "item-02"}, {Name: "item-01"}, {Name: "oldest"},
	}
	search := newHistorySearch(menu, stored, commandHistory)
	defer search.cleanup()

	if menu.Items[0].Text != "oldest" {
		t.Fatalf("first displayed item = %q, want oldest", menu.Items[0].Text)
	}
	last := len(menu.Items) - 1
	if menu.Items[last].Text != "newest" {
		t.Fatalf("last displayed item = %q, want newest", menu.Items[last].Text)
	}
	if menu.SelectPos != last {
		t.Fatalf("selected item = %d, want last item %d", menu.SelectPos, last)
	}
	wantTop := menu.ItemCount - menu.ViewHeight
	if menu.TopPos != wantTop || menu.TopPos <= 0 {
		t.Fatalf("TopPos = %d, want bottom scroll position %d", menu.TopPos, wantTop)
	}
	if !menu.ShowScrollBar || menu.ItemCount <= menu.ViewHeight {
		t.Fatal("overflowing history is not configured to show a scrollbar")
	}

	menu.Show(scr)
	search.draw(scr)
	if got := scr.GetCell(menu.X2, menu.Y1+1).Char; got != vtui.ScrollUpArrow {
		t.Fatalf("scrollbar top cell = %#x, want up arrow %#x", got, vtui.ScrollUpArrow)
	}
}

// TestHistorySearchPadsRowsWithoutTimestamp guards the alignment of a history
// that mixes stamped and unstamped records — everything saved before the
// timestamp column existed still has to line up with the rows around it.
func TestHistorySemanticViewerEditorDateColumn(t *testing.T) {
	record := history.HistoryRecord{
		Name:      "/work/report.txt",
		Timestamp: time.Date(2026, time.September, 13, 12, 34, 56, 0, time.UTC),
	}
	search := historySearch{showTimes: true, dateColumn: true, query: []rune("2026")}
	for _, test := range []struct {
		mode int
		date string
	}{
		{mode: config.HistoryShowDateTime, date: "2026-09-13 12:34:56"},
		{mode: config.HistoryShowDate, date: "2026-09-13"},
		{mode: config.HistoryShowNone, date: ""},
	} {
		search.timeMode = test.mode
		details := search.semanticDetails(record)
		if details["columns"] != "dated" || details["primary"] != record.Name || details["path"] != "" {
			t.Fatalf("incorrect viewer/editor columns: %v", details)
		}
		if details["date"] != test.date {
			t.Fatalf("date = %q, want %q", details["date"], test.date)
		}
		if test.date != "" && !strings.HasPrefix(details["dateMatches"], "1111") {
			t.Fatalf("date match missing: %v", details)
		}
	}
}

func TestHistorySearchPadsRowsWithoutTimestamp(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	menu := vtui.NewVMenu("History")
	stamp := time.Date(2026, time.August, 24, 12, 34, 56, 0, time.UTC)
	search := newHistorySearch(menu, []history.HistoryRecord{
		{Name: "legacy.txt"},
		{Name: "stamped.txt", Timestamp: stamp},
	}, commandHistory)
	defer search.cleanup()
	search.showTimes = true
	search.timeMode = config.HistoryShowDateTime
	search.applyFilter()

	dated := search.displayText(search.all[1])
	undated := search.displayText(search.all[0])
	if strings.Index(dated, "stamped.txt") != strings.Index(undated, "legacy.txt") {
		t.Fatalf("undated row %q is not aligned with dated row %q", undated, dated)
	}

	search.timeMode = config.HistoryShowNone
	if got := search.displayText(search.all[0]); got != "legacy.txt" {
		t.Fatalf("hidden time column still padded the row: %q", got)
	}
	search.dateColumn = true
	search.timeMode = config.HistoryShowDateTime
	if details := search.semanticDetails(search.all[0]); details["primary"] != "legacy.txt" || details["date"] != "" {
		t.Fatalf("undated native history must not contain leading timestamp padding: %v", details)
	}
}
