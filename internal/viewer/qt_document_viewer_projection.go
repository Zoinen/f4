package viewer

import (
	"bytes"
	"fmt"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/textlayout"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/vtui"
	"golang.org/x/arch/x86/x86asm"
	"io"
	"slices"
	"strings"
	"time"
)

// A row is a projection of one ready source span, not a retained rendering.
// Both native export and the console painter consume this same operation.
type viewerRowProjection struct {
	end             int64
	text            string
	cells           []vtui.CharInfo
	cellByteOffsets []int
	nextColumn      int
	ansiAttr        uint64
	links           []UrlCellRange
}

// These are unfinished operations, not retained document windows. A completed
// window transfers ownership to its caller and releases the builder. In
// particular, an expensive source may replace its small read buffer while a
// long row is being scanned without making the next UI turn restart that row.
type viewerRowConstruction struct {
	row         viewerRowProjection
	initialized bool
}

type viewerWindowConstructionKey struct {
	backend                    *ViewerBackend
	contentRevision            uint64
	top, size                  int64
	width, height, overscan    int
	leftColumn                 int
	tabSize                    int
	layout, geometry, request  uint64
	hex, decode, wrap, ansi    bool
	disasmMode                 int
	textAttr, arrowAttr        uint64
	selectedAttr               uint64
	search                     string
	searchOffset, searchLength int64
	searchFound                bool
	hoveredURL                 string
}

type viewerConstructedRow struct {
	start      int64
	column     int
	projection viewerRowProjection
}

type viewerWindowConstruction struct {
	key                                     viewerWindowConstructionKey
	start, current                          int64
	column, preceding, viewportRow          int
	originReady, initialized, foundViewport bool
	rows                                    []viewerConstructedRow
	row                                     *viewerRowConstruction
	ansiAttr                                uint64
}

func (vv *ViewerView) projectRow(offset int64, width int) (viewerRowProjection, error) {
	column, err := vv.viewerRowOrigin(offset, width)
	if err != nil {
		return viewerRowProjection{end: offset}, err
	}
	return vv.projectRowAt(offset, width, column)
}

func (vv *ViewerView) projectRowAt(offset int64, width, column int) (viewerRowProjection, error) {
	var pending *viewerRowConstruction
	return vv.projectRowProgress(offset, width, column, &pending)
}

func (vv *ViewerView) projectRowProgress(offset int64, width, column int, pending **viewerRowConstruction, ansiState ...*uint64) (viewerRowProjection, error) {
	row := viewerRowProjection{end: offset}
	if width <= 0 || offset >= vv.Backend.Size() {
		return row, io.EOF
	}
	attr := vv.textAttr()
	if vv.HexMode {
		data, err := vv.Backend.ReadAt(offset, 16)
		if err != nil && (err != io.EOF || len(data) == 0) {
			return row, err
		}
		if len(data) < int(min(int64(16), vv.Backend.Size()-offset)) {
			return row, io.ErrUnexpectedEOF
		}
		row.end = offset + int64(len(data))
		row.text = semanticHexLine(offset, data)
		cells := make([]vtui.CharInfo, width)
		for i := range cells {
			cells[i] = vtui.CharInfo{Char: ' ', Attributes: attr}
		}
		put := func(at int, s string, color uint64) {
			for _, r := range s {
				if at >= width {
					break
				}
				cells[at] = vtui.CharInfo{Char: uint64(r), Attributes: color}
				at++
			}
		}
		put(0, fmt.Sprintf("%010X: ", offset), vtui.Palette[theme.ColViewerArrows])
		const hexDigits = "0123456789ABCDEF"
		for i := 0; i < 16; i++ {
			if i < len(data) {
				at := 12 + i*3 + i/8
				if at < width {
					cells[at].Char = uint64(hexDigits[data[i]>>4])
				}
				if at+1 < width {
					cells[at+1].Char = uint64(hexDigits[data[i]&15])
				}
			}
		}
		put(62, "│ ", attr)
		for i, value := range data {
			if value < 32 || value > 126 {
				value = '.'
			}
			if 64+i < width {
				cells[64+i].Char = uint64(value)
			}
		}
		row.cells = cells
		return row, nil
	}
	if vv.DecodeMode {
		maxLen := int(min(int64(15), vv.Backend.Size()-offset))
		if maxLen <= 0 {
			return row, io.EOF
		}
		data, err := vv.Backend.ReadAt(offset, maxLen)
		if err != nil && (err != io.EOF || len(data) == 0) {
			return row, err
		}
		if len(data) == 0 {
			return row, io.ErrUnexpectedEOF
		}
		mode := vv.effectiveDisasmMode()
		instLen := 1
		asmStr := fmt.Sprintf("db 0x%02X", data[0])
		inst, decErr := x86asm.Decode(data, mode)
		if decErr == nil {
			instLen = inst.Len
			asmStr = x86asm.IntelSyntax(inst, uint64(offset), nil)
		}
		row.end = offset + int64(instLen)
		hexStr := ""
		for i := 0; i < instLen; i++ {
			hexStr += fmt.Sprintf("%02X ", data[i])
		}
		row.text = fmt.Sprintf("%010X: %-24s%s", offset, hexStr, asmStr)
		cells := make([]vtui.CharInfo, width)
		for i := range cells {
			cells[i] = vtui.CharInfo{Char: ' ', Attributes: attr}
		}
		put := func(at int, s string, color uint64) {
			for _, r := range s {
				if at >= width {
					break
				}
				cells[at] = vtui.CharInfo{Char: uint64(r), Attributes: color}
				at++
			}
		}
		put(0, fmt.Sprintf("%010X: ", offset), vtui.Palette[theme.ColViewerArrows])
		put(12, fmt.Sprintf("%-24s", hexStr), attr)
		put(38, asmStr, attr)
		row.cells = cells
		return row, nil
	}
	if *pending == nil {
		*pending = &viewerRowConstruction{}
	}
	progress := *pending
	if !progress.initialized {
		left := 0
		if !vv.WrapMode {
			left = vv.LeftColumn
		}
		layoutWidth := width + left
		data, err := vv.Backend.ReadAt(offset, max(4, vv.rowReadSize(layoutWidth)))
		if err != nil && (err != io.EOF || len(data) == 0) {
			return row, err
		}
		if len(data) == 0 {
			return row, io.ErrUnexpectedEOF
		}
		scan := scanViewerTextMode(data, layoutWidth, vv.WrapMode, column, attr, true, vv.AnsiMode)
		row.end = offset + int64(scan.lineLen)
		row.text = string(data[:scan.textLen])
		row.cells = scan.cells
		row.cellByteOffsets = scan.cellByteOffsets
		row.ansiAttr = attr
		if vv.AnsiMode {
			if len(ansiState) > 0 {
				row.ansiAttr = *ansiState[0]
			}
			row.cells, row.cellByteOffsets = ansiRowCellsAt(data[:scan.textLen], attr, &row.ansiAttr, effectiveViewerTabSize(), layoutWidth, column)
		}
		row.cells = row.cells[min(left, len(row.cells)):]
		row.cellByteOffsets = row.cellByteOffsets[min(left, len(row.cellByteOffsets)):]
		row.links = urlCellRanges(row.text, row.cellByteOffsets)
		if vv.LastSearchFound && vv.LastSearch != "" {
			matchLength := vv.LastSearchMatchLen
			if matchLength <= 0 {
				matchLength = int64(len(vv.LastSearch))
			}
			applyViewerSearchAttr(row.cells, row.text, row.cellByteOffsets,
				int(vv.LastSearchOffset-offset), int(vv.LastSearchOffset+matchLength-offset), vtui.Palette[theme.ColViewerSelectedText])
		}
		ApplyURLHoverAttr(row.cells, row.links, vv.hoverURL)
		row.nextColumn = scan.nextColumn
		progress.row, progress.initialized = row, true
		if vv.WrapMode || scan.newline {
			if len(ansiState) > 0 {
				*ansiState[0] = row.ansiAttr
			}
			row.cells = padViewerCells(row.cells, width, attr)
			*pending = nil
			return row, nil
		}
	} else {
		row = progress.row
	}
	if !vv.WrapMode {
		started, processed, iterations := time.Now(), 0, 0
		for row.end < vv.Backend.Size() {
			chunk, readErr := vv.Backend.ReadAt(row.end, 1024)
			if readErr != nil && (readErr != io.EOF || len(chunk) == 0) {
				progress.row = row
				return row, readErr
			}
			if len(chunk) == 0 {
				return row, io.ErrUnexpectedEOF
			}
			if vv.AnsiMode {
				end := len(chunk)
				if newline := bytes.IndexByte(chunk, '\n'); newline >= 0 {
					end = newline + 1
				}
				_, _, sequences := stripANSI(chunk[:end])
				for _, sequence := range sequences {
					row.ansiAttr = applyANSISeq(row.ansiAttr, attr, sequence)
				}
			}
			if end := bytes.IndexByte(chunk, '\n'); end >= 0 {
				row.end += int64(end + 1)
				row.nextColumn = 0
				break
			}
			row.end += int64(len(chunk))
			processed += len(chunk)
			iterations++
			if row.end < vv.Backend.Size() && (processed >= viewerProjectionWorkBytes ||
				(iterations%32 == 0 && time.Since(started) >= 2*time.Millisecond)) {
				progress.row = row
				vv.scheduleProjectionContinuation()
				return row, piecetable.ErrLoading
			}
		}
	}
	row.cells = padViewerCells(row.cells, width, attr)
	*pending = nil
	if len(ansiState) > 0 {
		*ansiState[0] = row.ansiAttr
	}
	return row, nil
}

func padViewerCells(cells []vtui.CharInfo, width int, attr uint64) []vtui.CharInfo {
	if space := width - len(cells); space > 0 {
		cells = slices.Grow(cells, space)
		for len(cells) < width {
			cells = append(cells, vtui.CharInfo{Char: ' ', Attributes: attr})
		}
	}
	return cells
}

func (vv *ViewerView) constructionKey(top int64, width, height, overscan int) viewerWindowConstructionKey {
	return viewerWindowConstructionKey{backend: vv.Backend, top: top,
		contentRevision: vv.Backend.ContentRevision(),
		size:            vv.Backend.Size(), width: width, height: height, overscan: overscan,
		tabSize: effectiveViewerTabSize(), leftColumn: vv.LeftColumn,
		layout: vv.SemanticLayoutRevision, geometry: vv.NativeViewportRevision,
		request: vv.semanticWindowRequestGeneration,
		hex:     vv.HexMode, decode: vv.DecodeMode, wrap: vv.WrapMode, ansi: vv.AnsiMode,
		disasmMode: vv.effectiveDisasmMode(),
		textAttr:   vv.textAttr(), arrowAttr: vtui.Palette[theme.ColViewerArrows],
		selectedAttr: vtui.Palette[theme.ColViewerSelectedText], search: vv.LastSearch,
		searchOffset: vv.LastSearchOffset, searchLength: vv.LastSearchMatchLen, searchFound: vv.LastSearchFound, hoveredURL: vv.hoverURL}
}

func effectiveViewerTabSize() int {
	if config.App.EditorTabSize <= 0 {
		return 8
	}
	return config.App.EditorTabSize
}

// Settings can change while an expensive read is pending. Tab stops belong
// to the source-to-cell mapping just as much as width and wrap mode do.
func (vv *ViewerView) ensureTextLayoutSettings() {
	if s := vv.unitSelection; s != nil && (s.layout != vv.SemanticLayoutRevision || vv.HexMode || vv.DecodeMode) {
		vv.clearUnitSelection()
	}
	tabSize := effectiveViewerTabSize()
	if vv.SemanticLayoutRevision == 0 {
		vv.SemanticLayoutRevision = 1
	}
	if vv.layoutTabSize == tabSize && vv.layoutANSI == vv.AnsiMode {
		return
	}
	previous := vv.layoutTabSize
	vv.layoutTabSize = tabSize
	vv.layoutANSI = vv.AnsiMode
	if previous == 0 {
		return
	}
	vv.SemanticLayoutRevision++
	vv.clearUnitSelection()
	vv.SemanticNeedsReflow = true
	vv.SemanticWrapSeek = SemanticWrapSeekState{}
	vv.SemanticPendingScroll, vv.SemanticPendingGeneration = false, 0
	vv.SemanticProjection, vv.ConsoleProjection = nil, nil
	vv.projectionContinuationPending = false
	vv.LineOffsets = nil
}

const viewerProjectionWorkBytes = 64 * 1024

func (vv *ViewerView) currentProjectionIntentKey() viewerWindowConstructionKey {
	top := vv.TopOffset
	if vv.SemanticPendingScroll {
		top = vv.semanticPendingOffset
	}
	height := vv.viewportHeight()
	return vv.constructionKey(top, vv.semanticContentWidth(), height, semantic.SemanticWindowBufferRows(height))
}

// A work-bound yield is continued through the UI queue, with no timer or
// delay. A close, reflow or newer destination makes its redraw obsolete.
func (vv *ViewerView) scheduleProjectionContinuation() {
	if vtui.FrameManager == nil || vv.IsDone() {
		return
	}
	key := vv.currentProjectionIntentKey()
	if vv.projectionContinuationPending && vv.projectionContinuationKey == key {
		return
	}
	vv.projectionContinuationPending, vv.projectionContinuationKey = true, key
	vtui.FrameManager.PostTaskWithRedrawDecision(func() bool {
		if !vv.projectionContinuationPending || vv.projectionContinuationKey != key {
			return false
		}
		vv.projectionContinuationPending = false
		return !vv.IsDone() && vv.currentProjectionIntentKey() == key
	})
}

func (vv *ViewerView) pendingConstructionOffset() (int64, bool) {
	build := vv.SemanticProjection
	if build == nil || vv.SemanticPendingGeneration != build.key.request {
		return 0, false
	}
	height := vv.viewportHeight()
	key := vv.constructionKey(build.key.top, vv.semanticContentWidth(), height, semantic.SemanticWindowBufferRows(height))
	return build.key.top, build.key == key
}

func (vv *ViewerView) constructWindow(width, height, overscan int, pending **viewerWindowConstruction) (*viewerWindowConstruction, bool, error) {
	vv.ensureTextLayoutSettings()
	key := vv.constructionKey(vv.TopOffset, width, height, overscan)
	if *pending == nil || (*pending).key != key {
		*pending = &viewerWindowConstruction{key: key, start: key.top, ansiAttr: vv.textAttr()}
	}
	build := *pending
	if !build.originReady {
		if key.hex {
			build.start = max(int64(0), key.top-int64(overscan*16)) &^ int64(15)
		} else if key.decode {
			build.start = key.top
			var precedingOffsets []int64
			curr := key.top
			mode := vv.effectiveDisasmMode()
			for len(precedingOffsets) < overscan && curr > 0 {
				prev := vv.findPrecedingInstructionOffset(curr)
				if prev >= curr {
					break
				}
				data, err := vv.Backend.ReadAt(prev, 15)
				if err != nil && len(data) == 0 {
					break
				}
				inst, decErr := x86asm.Decode(data, mode)
				instLen := 1
				if decErr == nil {
					instLen = inst.Len
				}
				if prev+int64(instLen) != curr {
					break
				}
				precedingOffsets = append(precedingOffsets, prev)
				curr = prev
			}
			if len(precedingOffsets) > 0 {
				build.start = precedingOffsets[len(precedingOffsets)-1]
				build.preceding = len(precedingOffsets)
			}
		} else {
			column, err := vv.viewerRowOrigin(build.start, width)
			if err != nil {
				return build, false, err
			}
			build.column = column
		}
		build.originReady = true
	}
	if !build.initialized {
		for !key.hex && !key.decode && build.preceding < overscan && build.start > 0 {
			previous, ready := vv.semanticPreviousTextRowPosition(build.start, width)
			if !ready {
				if vv.semanticLoadError != "" {
					return build, false, fmt.Errorf("%s", vv.semanticLoadError)
				}
				return build, false, piecetable.ErrLoading
			}
			if previous.offset >= build.start {
				break
			}
			build.start, build.column = previous.offset, previous.column
			build.preceding++
		}
		if vv.AnsiMode && !key.hex && !key.decode && build.start > 0 {
			build.ansiAttr, _ = vv.ansiStateAt(build.start, vv.textAttr())
		}
		build.current, build.initialized = build.start, true
	}
	for len(build.rows) < height+2*overscan && build.current < key.size {
		row, err := vv.projectRowProgress(build.current, width, build.column, &build.row, &build.ansiAttr)
		if err != nil {
			// A native list can need a small amount of scrollable content
			// before it can move and ask for the next window. A real error
			// beyond the viewport must still leave the visible rows usable.
			required := height
			if viewerProjectionLoading(err) {
				required += min(overscan, vv.minimumTrailingRows)
			}
			if build.foundViewport && len(build.rows)-build.viewportRow >= required {
				vv.projectionContinuationPending = false
				vv.Backend.suppressOptionalReadNotification()
				*pending = nil
				return build, true, nil
			}
			return build, false, err
		}
		if row.end <= build.current {
			return build, false, io.ErrNoProgress
		}
		if !build.foundViewport && (build.current == key.top || (key.decode && build.current >= key.top)) {
			build.viewportRow, build.foundViewport = len(build.rows), true
		}
		build.rows = append(build.rows, viewerConstructedRow{
			start: build.current, column: build.column, projection: row,
		})
		build.current, build.column = row.end, row.nextColumn
	}
	ready := key.size == 0 || (build.foundViewport &&
		(len(build.rows)-build.viewportRow >= height || build.current >= key.size))
	if ready {
		*pending = nil
	}
	return build, ready, nil
}

type viewerTextScan struct {
	lineLen, textLen, nextColumn int
	newline                      bool
	cells                        []vtui.CharInfo
	cellByteOffsets              []int
}

// scanViewerText is the single source scan for byte boundaries, tab stops,
// navigation and painted cells. origin is carried across soft wraps and reset
// only by a real newline; emit=false resolves navigation without allocating.
// ANSI stripping uses the same scanner and restores source byte coordinates.
func scanViewerTextMode(data []byte, width int, wrap bool, origin int, attr uint64, emit, ansi bool) viewerTextScan {
	if !ansi {
		return scanViewerText(data, width, wrap, origin, attr, emit)
	}
	plain, original, _ := stripANSI(data)
	scan := scanViewerText(plain, width, wrap, origin, attr, false)
	scan.lineLen, scan.textLen = original[scan.lineLen], original[scan.textLen]
	if emit {
		state := attr
		scan.cells, scan.cellByteOffsets = ansiRowCellsAt(data[:scan.textLen], attr, &state, effectiveViewerTabSize(), width, origin)
	}
	return scan
}

func scanViewerText(data []byte, width int, wrap bool, origin int, attr uint64, emit bool) viewerTextScan {
	result := viewerTextScan{nextColumn: origin}
	if width <= 0 {
		return result
	}
	if plain, ok := scanViewerASCII(data, width, wrap, origin, attr, emit); ok {
		return plain
	}
	// Segment only enough source for this wrapped row, retaining a complete
	// lookahead cluster. Whole-suffix segmentation turns End on long lines
	// into quadratic work, and cutting without lookahead can split a grapheme.
	if wrap {
		for limit := min(len(data), max(64, width*8)); limit < len(data); limit = min(len(data), limit*2) {
			prefix := data[:limit]
			if newline := bytes.IndexByte(prefix, '\n'); newline >= 0 {
				data = prefix[:newline+1]
				break
			}
			clusters := textlayout.VisualClusters(string(prefix))
			if len(clusters) > width+1 {
				data = prefix[:clusters[len(clusters)-2].End]
				break
			}
		}
	}
	contentEnd := bytes.IndexByte(data, '\n')
	hasNewline := contentEnd >= 0
	if !hasNewline {
		contentEnd = len(data)
	}
	textEnd := contentEnd
	if textEnd > 0 && data[textEnd-1] == '\r' {
		textEnd--
	}
	text := string(data[:textEnd])
	clusters := textlayout.VisualClusters(text)
	count, next := viewerTextSpan(clusters, width, wrap, origin)
	if count > 0 {
		result.textLen = clusters[count-1].End
		result.lineLen, result.nextColumn = result.textLen, next
	}
	if result.textLen == textEnd {
		result.lineLen = contentEnd
		if hasNewline {
			result.lineLen++
			result.newline = true
			result.nextColumn = 0
		}
	}
	if result.lineLen == 0 && len(data) > 0 {
		result.lineLen = 1
	}
	if emit {
		// The span scan already found the cluster boundaries. Only a
		// bidirectional fragment needs to be reordered before painting.
		visible := clusters[:count]
		if vtui.DefaultBidiMode == vtui.BidiFull && vtui.HasRTL(text[:result.textLen]) {
			visible = textlayout.VisualClustersInVisualOrder(text[:result.textLen])
		}
		result.cells, result.cellByteOffsets = viewerClusterCells(visible, attr, effectiveViewerTabSize(), width, origin)
	}
	return result
}

// Printable ASCII maps bytes directly to cells, so both painting and seeking
// can skip the grapheme tables. Inspect the byte just beyond a soft break
// before accepting it: a combining mark there can extend the final grapheme.
func scanViewerASCII(data []byte, width int, wrap bool, origin int, attr uint64, emit bool) (viewerTextScan, bool) {
	n := 0
	for n < len(data) && data[n] >= ' ' && data[n] <= '~' && (!wrap || n < width) {
		n++
	}
	row := viewerTextScan{lineLen: n, textLen: n, nextColumn: origin + n}
	if n < len(data) && data[n] == '\r' {
		row.lineLen++
		if row.lineLen < len(data) && data[row.lineLen] != '\n' {
			return viewerTextScan{}, false
		}
	}
	if row.lineLen < len(data) {
		if c := data[row.lineLen]; c == '\n' {
			row.newline = true
			row.nextColumn = 0
			row.lineLen++
		} else if c < ' ' || c > '~' {
			return viewerTextScan{}, false
		}
	}
	if emit {
		visible := min(n, width)
		row.cells = make([]vtui.CharInfo, visible)
		row.cellByteOffsets = make([]int, visible)
		for i := 0; i < visible; i++ {
			row.cells[i] = vtui.CharInfo{Char: uint64(data[i]), Attributes: attr}
			row.cellByteOffsets[i] = i
		}
	}
	return row, true
}

// viewerTextSpan returns the number of whole clusters in one display row
// and the column at which the next fragment continues its tab stops.
func viewerTextSpan(clusters []textlayout.VisualCluster, width int, wrap bool, origin int) (int, int) {
	column := origin
	for i, cluster := range clusters {
		_, count := vtui.SanitizeCluster(cluster.Text)
		if cluster.Text == "\t" {
			count = effectiveViewerTabSize() - column%effectiveViewerTabSize()
		}
		count = max(1, count)
		if wrap && i > 0 && column-origin+count > width {
			return i, column
		}
		column += count
	}
	return len(clusters), column
}

// AppendPreviewRows uses the viewer's row boundaries, segmenting a bounded
// preview line once even when a minified document fills hundreds of rows.
func AppendPreviewRows(rows []string, line string, width int, wrap bool) []string {
	if line == "" || width <= 0 || (!wrap && !strings.ContainsRune(line, '\t')) {
		return append(rows, line)
	}
	// Small Quick View files reflow on the UI thread. A printable ASCII
	// line needs no grapheme table, even when it fills the entire probe.
	if textlayout.PrintableASCII([]byte(line)) {
		for len(line) > width {
			rows = append(rows, line[:width])
			line = line[width:]
		}
		return append(rows, line)
	}
	clusters := textlayout.VisualClusters(line)
	origin := 0
	for len(clusters) > 0 {
		count, next := viewerTextSpan(clusters, width, wrap, origin)
		text := line[clusters[0].Start:clusters[count-1].End]
		// Plain QML rows would otherwise use Qt's own tab spacing.
		if strings.ContainsRune(text, '\t') {
			rowWidth := next - origin
			if wrap {
				rowWidth = min(rowWidth, width)
			}
			cells, _ := viewerTextCellsAt(text, 0, effectiveViewerTabSize(), rowWidth, origin)
			var expanded strings.Builder
			for _, cell := range cells {
				expanded.WriteString(vtui.CellString(cell.Char))
			}
			text = expanded.String()
		}
		rows = append(rows, text)
		clusters = clusters[count:]
		origin = next
	}
	return rows
}

// viewerRowOrigin resolves the first displayed fragment once. Subsequent rows
// carry nextColumn directly, so their tab origin never requires prefix rereads.
func (vv *ViewerView) viewerRowOrigin(offset int64, width int) (int, error) {
	vv.ensureTextLayoutSettings()
	if !vv.WrapMode || vv.HexMode || vv.DecodeMode || offset <= 0 {
		return 0, nil
	}
	if column, ok := vv.SemanticWrapSeek.historyColumn(offset, width); ok {
		return column, nil
	}
	resolved, ready := vv.semanticWrappedRowStart(offset, width)
	if !ready {
		if vv.semanticLoadError != "" {
			return 0, fmt.Errorf("%s", vv.semanticLoadError)
		}
		return 0, piecetable.ErrLoading
	}
	if resolved == offset {
		return vv.SemanticWrapSeek.resolvedColumn, nil
	}
	// A legacy console cursor can point inside a fragment. Count only that
	// bounded prefix; never reinterpret it as a fresh logical line.
	data, err := vv.Backend.ReadAt(resolved, int(offset-resolved))
	if err != nil {
		return 0, err
	}
	scan := scanViewerTextMode(data, max(1, len(data)*8), false, vv.SemanticWrapSeek.resolvedColumn, 0, false, vv.AnsiMode)
	return scan.nextColumn, nil
}

func viewerProjectionLoading(err error) bool { return err == piecetable.ErrLoading }
