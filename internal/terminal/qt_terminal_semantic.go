package terminal

import (
	"github.com/mattn/go-runewidth"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/vtui"
	"slices"
	"sort"
	"strings"
	"unicode/utf8"
)

type terminalSemanticLayout struct {
	pieceRows        int
	historyRows      int
	activeOffset     int
	activeRows       int
	sourceActiveRows int
	totalRows        int
	contentStart     int
	buffer           [][]vtui.CharInfo
	wraps            []bool
	altScreen        bool
}

// Alternate-screen rows keep fixed coordinates. Remember the cells of the
// last published row so a cursor move or a two-row highlight change does not
// reshape every glyph while holding the PTY parser's lock.
type alternateScreenWindow struct {
	palette [256]uint32
	rows    []alternateScreenRow
}

type alternateScreenRow struct {
	cells []vtui.CharInfo
	model extui.TextRowModel
}

func (tv *TerminalView) semanticPieceRowsUnsafe() int {
	if tv.Pt == nil || tv.Li == nil || tv.Engine == nil || tv.Pt.Size() == 0 {
		return 0
	}
	tv.Engine.SetWidth(max(1, tv.Width))
	rows := tv.Engine.GetTotalVisualRows()

	// LineIndex intentionally exposes the empty logical line after a trailing
	// newline.  GridHistory begins at that exact byte boundary, so counting the
	// synthetic empty fragment would insert a blank row between the two stores.
	tv.semanticScratch = tv.semanticScratch[:0]
	last, err := tv.Pt.AppendRange(tv.semanticScratch, tv.Pt.Size()-1, 1)
	if err == nil && len(last) == 1 && last[0] == '\n' && rows > 0 {
		rows--
	}
	return max(0, rows)
}

func (tv *TerminalView) semanticActiveOffsetUnsafe(buffer [][]vtui.CharInfo,
	altScreen bool,
) int {
	height := min(tv.Height, len(buffer))
	if height <= 0 || altScreen {
		return 0
	}

	lowest := 0
	for row := height - 1; row >= 0; row-- {
		if tv.rowHasText(row) {
			lowest = row
			break
		}
	}
	if tv.CursorY > lowest {
		lowest = min(tv.CursorY, height-1)
	}
	return max(0, height-1-lowest)
}

func (tv *TerminalView) semanticLayoutUnsafe() terminalSemanticLayout {
	buffer := tv.Lines
	wraps := tv.WrapFlags
	if tv.UseAltScreen {
		buffer = tv.AltLines
		wraps = nil
	}
	sourceActiveRows := min(tv.Height, len(buffer))
	bottomOverlayRows := max(0, min(tv.semanticBottomOverlayRows, sourceActiveRows))
	activeOffset := tv.semanticActiveOffsetUnsafe(buffer, tv.UseAltScreen)
	markedPrompt := !tv.UseAltScreen && tv.semanticCommandLineOwnsPrompt &&
		tv.cmdPrompt != cmdPromptNone
	// ConPTY can position the cursor on an empty row in a different read
	// from the prompt marker. Treat that tail as provisional until it gets text.
	emptyCmdTail := !tv.UseAltScreen && tv.semanticCommandLineOwnsPrompt &&
		tv.OwnsCmdPrompt != nil && tv.hasCommandEcho && tv.CursorX == 0 &&
		tv.CursorY >= 0 && tv.CursorY == sourceActiveRows-1-activeOffset &&
		(tv.CursorY == 0 || !wraps[tv.CursorY-1]) && !tv.rowHasText(tv.CursorY)
	if markedPrompt || emptyCmdTail {
		bottomOverlayRows = min(1, sourceActiveRows)
	}
	layout := terminalSemanticLayout{
		activeOffset:     activeOffset,
		activeRows:       sourceActiveRows - bottomOverlayRows,
		sourceActiveRows: sourceActiveRows,
		buffer:           buffer,
		wraps:            wraps,
		altScreen:        tv.UseAltScreen,
	}
	if !tv.UseAltScreen {
		layout.pieceRows = tv.semanticPieceRowsUnsafe()
		layout.historyRows = len(tv.GridHistory)
		includedRows := sourceActiveRows - layout.activeOffset
		if bottomOverlayRows > 0 {
			// The idle prompt belongs to the command input, wherever the shell
			// places it. A stale grid tail must not keep it visible above the
			// row covered by the command input.
			promptRow := max(0, min(tv.CursorY, sourceActiveRows))
			if markedPrompt || emptyCmdTail {
				for promptRow > 0 && wraps[promptRow-1] {
					promptRow--
				}
				// Keep cmd's spacer in the grid so the next command echo can
				// reuse it as a separator. Omit it at the end of the Qt log.
				if tv.hasCommandEcho && promptRow > 0 && !tv.rowHasText(promptRow-1) {
					promptRow--
				}
			}
			includedRows = min(includedRows, promptRow)
		}
		if layout.pieceRows+layout.historyRows > 0 {
			// Padding the live grid would separate it from saved output. Keep
			// the combined history contiguous; the Qt viewport aligns its tail.
			layout.activeOffset = 0
			layout.activeRows = includedRows
		} else {
			layout.activeOffset = max(0, layout.activeRows-includedRows)
		}
	}
	layout.totalRows = layout.pieceRows + layout.historyRows + layout.activeRows
	if !layout.altScreen && layout.pieceRows == 0 && layout.historyRows == 0 {
		// Keep the grid's absolute row coordinates for cursor/selection, but
		// do not treat its leading empty space as scrollback. Once history
		// exists every stored row, including explicit blank lines, is content.
		layout.contentStart = layout.activeRows
		includedRows := max(0, layout.activeRows-layout.activeOffset)
		for row := 0; row < includedRows; row++ {
			if row == tv.CursorY || tv.rowHasText(row) {
				layout.contentStart = layout.activeOffset + row
				break
			}
		}
	}
	return layout
}

func terminalTrimmedCells(cells []vtui.CharInfo, width int) []vtui.CharInfo {
	end := min(len(cells), max(0, width))
	for end > 0 {
		cell := cells[end-1]
		if (cell.Char == 0 || cell.Char == ' ') && cell.Attributes == DefaultTermAttr {
			end--
			continue
		}
		break
	}
	return cells[:end]
}

func (tv *TerminalView) semanticPieceRunsUnsafe(start, end int) []extui.RunModel {
	if tv.Pt == nil || start < 0 || end <= start || start >= tv.Pt.Size() {
		return nil
	}
	end = min(end, tv.Pt.Size())
	styleIndex := sort.Search(len(tv.styles), func(index int) bool {
		return tv.styles[index].Offset > start
	})
	attr := DefaultTermAttr
	if styleIndex > 0 {
		attr = tv.styles[styleIndex-1].Attr
	}

	runs := make([]extui.RunModel, 0, 2)
	for position := start; position < end; {
		next := end
		if styleIndex < len(tv.styles) && tv.styles[styleIndex].Offset < next {
			next = tv.styles[styleIndex].Offset
		}
		if next > position {
			tv.semanticScratch = tv.semanticScratch[:0]
			data, err := tv.Pt.AppendRange(tv.semanticScratch, position, next-position)
			if err == nil && len(data) > 0 {
				runs = append(runs, semantic.RunModel(string(data), attr))
			}
			position = next
		}
		for styleIndex < len(tv.styles) && tv.styles[styleIndex].Offset <= position {
			attr = tv.styles[styleIndex].Attr
			styleIndex++
		}
	}
	return runs
}

func (tv *TerminalView) semanticPieceFragmentUnsafe(visualRow int) (int, int, int, bool) {
	if visualRow < 0 || tv.Engine == nil || tv.Li == nil {
		return 0, 0, 0, false
	}
	logicalLine, fragmentIndex := tv.Engine.GetLogLineAtVisualRow(visualRow)
	fragments := tv.Engine.GetFragments(logicalLine)
	if fragmentIndex < 0 || fragmentIndex >= len(fragments) {
		return 0, 0, 0, false
	}
	fragment := fragments[fragmentIndex]
	return logicalLine, fragmentIndex, fragment.ByteOffsetStart,
		fragment.ByteOffsetEnd >= fragment.ByteOffsetStart
}

func (tv *TerminalView) semanticLogicalRowSpanUnsafe(
	layout terminalSemanticLayout, absoluteRow int,
) (start, end, logicalLine int) {
	switch {
	case absoluteRow < 0 || absoluteRow >= layout.totalRows:
		return absoluteRow, absoluteRow + 1, absoluteRow
	case absoluteRow < layout.pieceRows:
		line, _ := tv.Engine.GetLogLineAtVisualRow(absoluteRow)
		fragments := tv.Engine.GetFragments(line)
		start = tv.Engine.GetRowOffset(line)
		return start, start + max(1, len(fragments)), line
	case absoluteRow < layout.pieceRows+layout.historyRows:
		index := absoluteRow - layout.pieceRows
		first, after := semantic.SemanticWrappedRowSpan(
			tv.GridHistoryWrap, index, layout.historyRows)
		start = layout.pieceRows + first
		end = layout.pieceRows + after
		return start, end, start
	default:
		base := layout.pieceRows + layout.historyRows
		screenRow := absoluteRow - base
		index := screenRow - layout.activeOffset
		includedSourceRows := max(0, layout.activeRows-layout.activeOffset)
		if index < 0 || index >= includedSourceRows {
			return absoluteRow, absoluteRow + 1, absoluteRow
		}
		first, after := semantic.SemanticWrappedRowSpan(
			layout.wraps, index, includedSourceRows)
		start = base + layout.activeOffset + first
		end = base + layout.activeOffset + after
		return start, end, start
	}
}

func (tv *TerminalView) semanticRowUnsafe(layout terminalSemanticLayout,
	absoluteRow, localIndex int,
) (extui.TextRowModel, bool) {
	row := extui.TextRowModel{
		Index:       localIndex,
		VisualRow:   absoluteRow,
		LogicalLine: absoluteRow,
		Offset:      int64(absoluteRow),
		EndOffset:   int64(absoluteRow + 1),
	}
	switch {
	case absoluteRow < 0 || absoluteRow >= layout.totalRows:
		return extui.TextRowModel{}, false
	case absoluteRow < layout.pieceRows:
		logicalLine, fragmentIndex := tv.Engine.GetLogLineAtVisualRow(absoluteRow)
		row.LogicalLine = logicalLine
		fragments := tv.Engine.GetFragments(logicalLine)
		if fragmentIndex < 0 || fragmentIndex >= len(fragments) {
			return extui.TextRowModel{}, false
		}
		fragment := fragments[fragmentIndex]
		row.Runs = tv.semanticPieceRunsUnsafe(fragment.ByteOffsetStart,
			fragment.ByteOffsetEnd)
		row.CommandSeparator = tv.pieceCommandSeparators[fragment.ByteOffsetStart]
		if row.CommandSeparator == commandSeparatorSpacer {
			row.CommandSeparator = "center"
		}
	case absoluteRow < layout.pieceRows+layout.historyRows:
		index := absoluteRow - layout.pieceRows
		row.Runs, row.CommandSeparator = terminalCellPresentation(tv.GridHistory[index], tv.Width)
	default:
		screenRow := absoluteRow - layout.pieceRows - layout.historyRows
		index := screenRow - layout.activeOffset
		if index < 0 || index >= len(layout.buffer) {
			break
		}
		row.Runs, row.CommandSeparator = terminalCellPresentation(layout.buffer[index], tv.Width)
		if layout.altScreen {
			row.CommandSeparator = ""
		}
	}
	row.LogicalRowStart, row.LogicalRowEnd, row.LogicalLine =
		tv.semanticLogicalRowSpanUnsafe(layout, absoluteRow)
	row.HasLogicalRowSpan = true
	row.ContentKey = extui.TextRowContentKey(row)
	return row, true
}

func (tv *TerminalView) semanticWindowRowsUnsafe(layout terminalSemanticLayout,
	start, end int,
) []extui.TextRowModel {
	start = max(0, min(start, layout.totalRows))
	end = max(start, min(end, layout.totalRows))
	rows := make([]extui.TextRowModel, 0, end-start)
	if layout.altScreen && (tv.semanticAltWindow == nil ||
		len(tv.semanticAltWindow.rows) != layout.totalRows ||
		tv.semanticAltWindow.palette != vtui.ThemePalette) {
		tv.semanticAltWindow = &alternateScreenWindow{
			palette: vtui.ThemePalette,
			rows:    make([]alternateScreenRow, layout.totalRows),
		}
	}
	for absoluteRow := start; absoluteRow < end; absoluteRow++ {
		if layout.altScreen {
			cached := &tv.semanticAltWindow.rows[absoluteRow]
			cells := layout.buffer[absoluteRow][:min(tv.Width, len(layout.buffer[absoluteRow]))]
			if cached.model.ContentKey == "" || !slices.Equal(cached.cells, cells) {
				cached.cells = append(cached.cells[:0], cells...)
				cached.model, _ = tv.semanticRowUnsafe(layout, absoluteRow, 0)
			}
			row := cached.model
			row.Index = len(rows)
			rows = append(rows, row)
			continue
		}
		if row, ok := tv.semanticRowUnsafe(layout, absoluteRow, len(rows)); ok {
			rows = append(rows, row)
		}
	}
	return rows
}

func (tv *TerminalView) semanticCursorAbsoluteRowUnsafe(layout terminalSemanticLayout) int {
	activeRow := tv.CursorY + layout.activeOffset
	activeRow = max(0, min(activeRow, max(0, layout.sourceActiveRows-1)))
	return layout.pieceRows + layout.historyRows + activeRow
}

func (tv *TerminalView) SemanticModel(ctx *vtui.SemanticContext) *extui.TerminalModel {
	return tv.SemanticModelWithBottomOverlay(ctx, 0)
}

func (tv *TerminalView) SemanticModelWithBottomOverlay(
	_ *vtui.SemanticContext, bottomOverlayRows int,
) *extui.TerminalModel {
	return tv.semanticModel(bottomOverlayRows, false)
}

// SemanticModelWithCommandLine excludes the native prompt as soon as cmd.exe
// marks it, including the interval while command completion is settling.
func (tv *TerminalView) SemanticModelWithCommandLine(visible, busy bool) *extui.TerminalModel {
	bottomOverlayRows := 0
	if visible && !busy {
		bottomOverlayRows = 1
	}
	return tv.semanticModel(bottomOverlayRows, visible)
}

func (tv *TerminalView) semanticModel(bottomOverlayRows int, commandLineOwnsPrompt bool) *extui.TerminalModel {
	tv.mu.Lock()
	defer tv.mu.Unlock()

	if tv.UseAltScreen {
		bottomOverlayRows = 0
	}
	tv.semanticBottomOverlayRows = max(0, bottomOverlayRows)
	tv.semanticCommandLineOwnsPrompt = commandLineOwnsPrompt
	layout := tv.semanticLayoutUnsafe()
	viewportRows := tv.semanticViewportRows
	if viewportRows <= 0 {
		viewportRows = max(1, tv.Height)
	}
	maxTop := max(0, layout.totalRows-viewportRows)
	minTop := min(layout.contentStart, maxTop)
	if layout.altScreen {
		tv.semanticFollowTail = true
		tv.semanticScrollTop = 0
	} else if tv.semanticFollowTail {
		tv.semanticScrollTop = maxTop
	} else {
		tv.semanticScrollTop = max(minTop, min(tv.semanticScrollTop, maxTop))
	}

	bufferRows := semantic.SemanticWindowBufferRows(viewportRows)
	windowStart := max(0, tv.semanticScrollTop-bufferRows)
	windowEnd := min(layout.totalRows,
		tv.semanticScrollTop+viewportRows+bufferRows)
	windowRows := tv.semanticWindowRowsUnsafe(layout, windowStart, windowEnd)
	viewportRow := tv.semanticScrollTop - windowStart
	viewportSpan := min(viewportRows,
		max(0, layout.totalRows-tv.semanticScrollTop))
	visibleRows := windowRows
	visibleEnd := min(viewportRow+viewportRows, len(windowRows))
	if viewportRow >= 0 && viewportRow <= visibleEnd {
		// This is a slice view used by in-process/legacy callers only. ToMap emits
		// WindowRows exclusively, so the wire payload still contains one copy.
		visibleRows = windowRows[viewportRow:visibleEnd]
	}
	cursorAbsoluteRow := tv.semanticCursorAbsoluteRowUnsafe(layout)
	cursorVisible := tv.isVisibleLocked() && tv.isFocusedLocked() && tv.CursorVisible &&
		cursorAbsoluteRow < layout.totalRows &&
		cursorAbsoluteRow >= tv.semanticScrollTop &&
		cursorAbsoluteRow < tv.semanticScrollTop+viewportRows
	id := vtui.SemanticID(tv)

	return &extui.TerminalModel{
		ID:                    id,
		Title:                 tv.Title,
		Columns:               tv.Width,
		DefaultBackground:     semantic.SemanticAttrColor(DefaultTermAttr, false),
		Visible:               tv.isVisibleLocked(),
		Focused:               tv.isFocusedLocked(),
		AltScreen:             tv.UseAltScreen,
		Busy:                  tv.Muted,
		FollowTail:            tv.semanticFollowTail,
		CursorX:               tv.CursorX,
		CursorY:               cursorAbsoluteRow - tv.semanticScrollTop,
		CursorAbsoluteRow:     int64(cursorAbsoluteRow),
		CursorVisible:         cursorVisible,
		CursorShape:           "block",
		MouseTrackingMode:     tv.MouseTrackingMode,
		SelectionEnabled:      !tv.UseAltScreen && tv.MouseTrackingMode == 0,
		SelectionActiveStart:  int64(layout.pieceRows + layout.historyRows),
		SelectionActiveOffset: layout.activeOffset,
		DocumentKey:           id,
		ScrollAction:          "terminal.scroll",
		ScrollUnit:            "rows",
		WindowStart:           int64(windowStart),
		WindowEnd:             int64(windowEnd),
		ViewportStart:         int64(tv.semanticScrollTop),
		ViewportSpan:          int64(viewportSpan),
		ContentStart:          int64(layout.contentStart),
		ContentExtent:         int64(layout.totalRows),
		ContentExtentKnown:    true,
		ViewportRow:           viewportRow,
		ViewportRows:          viewportRows,
		WindowGeneration:      tv.semanticWindowGeneration,
		SearchMatch:           tv.semanticSearch.visibleMatch(layout, tv.Width),
		Rows:                  visibleRows,
		WindowRows:            windowRows,
	}
}

func (tv *TerminalView) HandleSemanticAction(action map[string]any) bool {
	if tv == nil || semantic.String(action["target"]) != vtui.SemanticID(tv) {
		return false
	}
	switch semantic.String(action["action"]) {
	case "terminal.viewport":
		tv.mu.Lock()
		tv.semanticViewportRows = max(0, semantic.Int(action["rows"]))
		tv.mu.Unlock()
		return true
	case "terminal.followTail":
		tv.mu.Lock()
		tv.semanticFollowTail = semantic.Bool(action["followTail"])
		if tv.semanticFollowTail {
			layout := tv.semanticLayoutUnsafe()
			viewportRows := tv.semanticViewportRows
			if viewportRows <= 0 {
				viewportRows = max(1, tv.Height)
			}
			tv.semanticScrollTop = max(0, layout.totalRows-viewportRows)
		}
		tv.mu.Unlock()
		return true
	case "terminal.scroll":
		tv.mu.Lock()
		generation, accepted := semantic.SemanticAcceptWindowGeneration(action,
			tv.semanticWindowGeneration, &tv.semanticWindowRequestGeneration)
		if accepted {
			layout := tv.semanticLayoutUnsafe()
			viewportRows := tv.semanticViewportRows
			if viewportRows <= 0 {
				viewportRows = max(1, tv.Height)
			}
			maxTop := max(0, layout.totalRows-viewportRows)
			minTop := min(layout.contentStart, maxTop)
			target := max(minTop, min(semantic.Int(action["visualRow"]), maxTop))
			followTail := target >= maxTop
			if requested, present := action["followTail"]; present &&
				semantic.Bool(requested) {
				followTail = true
				target = maxTop
			}
			tv.semanticScrollTop = target
			tv.semanticFollowTail = followTail
			tv.semanticWindowGeneration = generation
		}
		tv.mu.Unlock()
		return true
	case "terminal.copySelection":
		if semantic.Bool(action["block"]) {
			vtui.DebugLog("[FIX:text-block-selection] terminal copy rows=%d:%d columns=%d:%d",
				semantic.Int(action["startRow"]), semantic.Int(action["endRow"]),
				semantic.Int(action["startColumn"]), semantic.Int(action["endColumn"]))
		}
		text := tv.semanticSelectionTextWithEndpoints(
			semantic.Int(action["startRow"]), semantic.Int(action["startColumn"]),
			semantic.Int(action["endRow"]), semantic.Int(action["endColumn"]),
			semantic.Bool(action["endExclusive"]), semantic.Bool(action["unshiftedRows"]),
			semantic.Bool(action["block"]))
		if text != "" {
			go tv.writeClipboard(text)
		}
		return true
	}
	return false
}

func terminalSelectionOrder(startRow, startColumn, endRow, endColumn int) (int, int, int, int) {
	if startRow > endRow || (startRow == endRow && startColumn > endColumn) {
		return endRow, endColumn, startRow, startColumn
	}
	return startRow, startColumn, endRow, endColumn
}

func terminalCellsTextRange(cells []vtui.CharInfo, width, left, rightExclusive int) string {
	left = max(0, left)
	rightExclusive = min(max(0, width), rightExclusive)
	if rightExclusive <= left {
		return ""
	}
	var out strings.Builder
	for column := left; column < rightExclusive && column < len(cells); column++ {
		cell := cells[column]
		if cell.Char == vtui.WideCharFiller {
			continue
		}
		out.WriteRune(semantic.CellRune(cell.Char))
	}
	return out.String()
}

func terminalCellsSelectionRange(cells []vtui.CharInfo, width, left, rightExclusive int) string {
	return strings.TrimRight(terminalCellsTextRange(cells, width, left, rightExclusive), " ")
}

func terminalCellsSelection(cells []vtui.CharInfo, width, left, right int) string {
	return terminalCellsSelectionRange(cells, width, left, right+1)
}

func terminalTextSelectionRange(text string, left, rightExclusive int) string {
	left = max(0, left)
	if rightExclusive <= left {
		return ""
	}
	column := 0
	var out strings.Builder
	for len(text) > 0 {
		r, size := utf8.DecodeRuneInString(text)
		width := runewidth.RuneWidth(r)
		if width <= 0 {
			width = 1
		}
		if column+width > left && column < rightExclusive {
			out.WriteRune(r)
		}
		column += width
		if column >= rightExclusive {
			break
		}
		text = text[size:]
	}
	return strings.TrimRight(out.String(), " ")
}

func terminalTextSelection(text string, left, right int) string {
	return terminalTextSelectionRange(text, left, right+1)
}

func (tv *TerminalView) semanticPieceLineBreakUnsafe(logicalLine int) bool {
	if tv.Pt == nil || tv.Li == nil || logicalLine < 0 {
		return false
	}
	end := tv.Pt.Size()
	if logicalLine+1 < tv.Li.LineCount() {
		end = tv.Li.GetLineOffset(logicalLine + 1)
	}
	if end <= 0 {
		return false
	}
	tv.semanticScratch = tv.semanticScratch[:0]
	last, err := tv.Pt.AppendRange(tv.semanticScratch, end-1, 1)
	return err == nil && len(last) == 1 && last[0] == '\n'
}

func (tv *TerminalView) semanticSelectionRowRangeUnsafe(layout terminalSemanticLayout,
	absoluteRow, left, rightExclusive int,
) (string, bool) {
	text, hardBreak := tv.semanticRowTextRangeUnsafe(layout, absoluteRow, left, max(0, rightExclusive))
	return strings.TrimRight(text, " "), hardBreak
}

// A negative right boundary reads the complete row, including spaces at soft wraps.
func (tv *TerminalView) semanticRowTextRangeUnsafe(layout terminalSemanticLayout,
	absoluteRow, left, rightExclusive int,
) (string, bool) {
	switch {
	case absoluteRow < 0 || absoluteRow >= layout.totalRows:
		return "", true
	case absoluteRow < layout.pieceRows:
		logicalLine, fragmentIndex := tv.Engine.GetLogLineAtVisualRow(absoluteRow)
		fragments := tv.Engine.GetFragments(logicalLine)
		if fragmentIndex < 0 || fragmentIndex >= len(fragments) {
			return "", true
		}
		fragment := fragments[fragmentIndex]
		if tv.pieceCommandSeparators[fragment.ByteOffsetStart] == commandSeparatorSpacer {
			return "", false
		}
		tv.semanticScratch = tv.semanticScratch[:0]
		data, err := tv.Pt.AppendRange(tv.semanticScratch,
			fragment.ByteOffsetStart,
			fragment.ByteOffsetEnd-fragment.ByteOffsetStart)
		if err != nil {
			return "", true
		}
		text := string(data)
		hardBreak := fragmentIndex == len(fragments)-1 &&
			tv.semanticPieceLineBreakUnsafe(logicalLine)
		if rightExclusive < 0 {
			return text, hardBreak
		}
		return terminalTextSelectionRange(text, left, rightExclusive), hardBreak
	case absoluteRow < layout.pieceRows+layout.historyRows:
		index := absoluteRow - layout.pieceRows
		if commandSeparatorInCells(tv.GridHistory[index]) == commandSeparatorSpacer {
			return "", false
		}
		if rightExclusive < 0 {
			rightExclusive = tv.Width
		}
		return terminalCellsTextRange(tv.GridHistory[index], tv.Width,
				left, rightExclusive),
			!tv.GridHistoryWrap[index]
	default:
		screenRow := absoluteRow - layout.pieceRows - layout.historyRows
		index := screenRow - layout.activeOffset
		if index < 0 || index >= len(layout.buffer) {
			return "", true
		}
		if !layout.altScreen && commandSeparatorInCells(layout.buffer[index]) == commandSeparatorSpacer {
			return "", false
		}
		hardBreak := true
		if !layout.altScreen && index < len(layout.wraps) {
			hardBreak = !layout.wraps[index]
		}
		if rightExclusive < 0 {
			rightExclusive = tv.Width
		}
		return terminalCellsTextRange(layout.buffer[index], tv.Width,
				left, rightExclusive),
			hardBreak
	}
}

func (tv *TerminalView) semanticSelectionText(startRow, startColumn,
	endRow, endColumn int,
) string {
	return tv.semanticSelectionTextWithEndpoints(startRow, startColumn,
		endRow, endColumn, false, false)
}

func (tv *TerminalView) semanticBoundarySelectionText(startRow, startColumn,
	endRow, endColumn int,
) string {
	return tv.semanticSelectionTextWithEndpoints(startRow, startColumn,
		endRow, endColumn, true, false)
}

func (tv *TerminalView) semanticSelectionTextWithEndpoints(
	startRow, startColumn, endRow, endColumn int, endExclusive, unshiftedRows bool,
	blockSelection ...bool,
) string {
	tv.mu.Lock()
	defer tv.mu.Unlock()

	layout := tv.semanticLayoutUnsafe()
	if unshiftedRows {
		layout.activeOffset = 0
	}
	if layout.totalRows <= 0 {
		return ""
	}
	startRow, startColumn, endRow, endColumn = terminalSelectionOrder(
		startRow, startColumn, endRow, endColumn)
	block := len(blockSelection) > 0 && blockSelection[0]
	blockLeft, blockRight := min(startColumn, endColumn), max(startColumn, endColumn)
	if !endExclusive {
		endColumn++
	}
	startRow = max(0, min(startRow, layout.totalRows-1))
	endRow = max(startRow, min(endRow, layout.totalRows-1))

	var out strings.Builder
	for row := startRow; row <= endRow; row++ {
		left, right := 0, max(0, tv.Width)
		if block {
			left, right = blockLeft, blockRight
		} else {
			if row == startRow {
				left = startColumn
			}
			if row == endRow {
				right = endColumn
			}
		}
		text, hardBreak := tv.semanticSelectionRowRangeUnsafe(
			layout, row, left, right)
		out.WriteString(text)
		if row < endRow && hardBreak {
			out.WriteByte('\n')
		}
	}
	return out.String()
}
