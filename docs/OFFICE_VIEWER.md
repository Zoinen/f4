# Office viewer for Qt

Press **F3** on a DOC, DOCX, XLS, XLSX, CSV, TSV or TAB file. In Viewer settings, keep
**Use dedicated viewers for supported file types** enabled. **Alt+F3**
requests the alternate association or hex viewer. In Office, **F4** switches
to hex mode and **Esc**, **F3** or **F10** closes the viewer.

To return to Office, right-click **F4** on the function bar and choose
**Office**. The menu lists the available viewers and marks the current one.
You can choose a viewer even when automatic file type selection is off.
The current tab stays open while the new viewer loads the same local or
virtual file.

## Reading documents

Word files open with the entire page fitted to the window. The toolbar
shows the resulting scale. Click the percentage or press Ctrl+0 to
restore automatic fitting after manual zoom. Ctrl+plus, Ctrl+minus,
Ctrl+wheel and pinch set the zoom for subsequent pages.

The wheel and middle button use the same scrolling controls as Markdown.
At a page boundary continue scrolling to turn the page. Use Page Up and
Page Down to turn pages, or Ctrl+Home and Ctrl+End to go to the first and
last pages. The previous page stays visible until its replacement arrives.

With Qt PDF enabled, drag to select text and press Ctrl+C to copy. Without
a selection this copies the page text. Ctrl+F or F7 searches the current
page. Enter and Shift+Enter move between matches. Esc dismisses search.
Text availability depends on the document. Hosts built without Qt PDF
use raster pages and have no page text search or selection.

## Reading workbooks

Excel files open in a scrollable grid. Use the sheet tabs or Ctrl+Page Up
and Ctrl+Page Down to change sheets. Drag a column header boundary to resize.
The line below the toolbar shows the address and the cell value or formula.
Arrow keys move the current cell, Shift extends the selection, and Ctrl+C
copies a range as tab-separated text. Find searches the current sheet.
Choose the **document** icon to inspect print layout, embedded pictures and charts
supported by the renderer. The pages cover the workbook in print order.
The **grid** icon returns to the selected sheet.

The grid follows the active F4 theme, including the row and column headers,
grid lines, selection and active cell border. Changing the theme repaints
the current sheet in place. Excel cell fills and readable font colors are
preserved. When a font blends into the background, the viewer uses a
contrasting text color. Print layout keeps white paper.

The viewer is read-only. It uses saved results and does not run macros,
recalculate formulas or update external data. An XLSX formula with no
saved value can appear as formula text. Grid formatting is approximate.
The BIFF8 XLS grid reads scalar cells, shared strings, cached results,
number formats, column widths and merges. Try print layout for earlier
Excel formats or for formatting the grid omits. Password entry is not
supported. Pagination, fonts and drawings may differ from Microsoft Office.

## Reading CSV and tab-separated files

F3 opens a single read-only grid with the same navigation, search, zoom,
selection and column resizing as Excel workbooks. The toolbar shows the
detected separator. Choose **Comma**, **Semicolon**, **Tab** or **Pipe** to
reinterpret the current file, or **Auto** to restore detection. The choice
applies only to this view. TSV and TAB default to tabs. An Excel `sep=`
line takes precedence in Auto mode and is omitted from the data.

The viewer uses the plain viewer's encoding settings and any saved code page
for this file. Quoted delimiters, doubled quotes, embedded line breaks,
empty fields and rows with different field counts are supported. Values
stay literal, including leading zeros and text beginning with `=`.
Copying a single cell preserves its contents. When copying a range, fields
with tabs, line breaks or quotes are quoted so that they paste as one cell.
For editing and export, see [Spreadsheet](SPREADSHEET.md).

## Local development

Read [the portable build policy](PORTABLE_BUILD_POLICY.md) before building.
Build the [Qt host](../qt/host/README.md) for the same checkout. The Go
launcher uses [Ivy](https://github.com/xo/ivy) with the bundled font set,
[Excelize](https://github.com/qax-os/excelize) and the CFB reader from
[magic](https://github.com/xo/magic). No Office installation or web service
is needed.

The Office module requires Go 1.27.4 or newer. The Qt workspace selects
Go 1.27.5. The overlay supplies the Office factory only to the Qt build.
The ordinary root module keeps its earlier Go toolchain and the text/hex
fallback. The portable Qt build jobs select the workspace and overlay.

Run these commands from the checkout root. Adjust executable names for the
current worktree and set `F4_EXT_UI_PATH` to its freshly built host.

```powershell
$env:GOWORK = (Resolve-Path qt/go.work).Path
$env:CGO_ENABLED = "0"
go test ./qt/office
go build '-overlay=qt/office/overlay.json' -o f4-zoin-office.exe ./cmd/f4
```

On macOS in the main zoin checkout, build the matching host in
`qt/host/build-dev` and use the normal launcher.

```sh
GOWORK="$PWD/qt/go.work" CGO_ENABLED=0 go test ./qt/office
GOWORK="$PWD/qt/go.work" CGO_ENABLED=0 go build -overlay=qt/office/overlay.json -o f4-zoin ./cmd/f4
./run-f4.command
```

## Loading and limits

The Qt host advertises `officeViewerV1`. The core reads a snapshot of up to
64 MiB from the VFS, registers it under an opaque ID and sends that ID in
the viewer surface. The authenticated media connection carries one query
at a time per document, with bounded chunks. Closing the document cancels
the current request and releases the renderer. Files outside the input
limit fall back to the ordinary viewer.

Ivy encodes one requested page at a time. Page counting is a separate
request because pagination can be expensive. The C++ canvas rasterizes
the current page at the window's device pixel ratio. It retains up to
12 MiB of page responses per open canvas. Selection uses a separate layer
and updates at most once per frame during a drag. The sheet painter
draws only the visible rows, columns and headers.

Delimited files and XLSX worksheets with more than 8 MiB of XML stream
values in blocks. Plain worksheets larger than 256 KiB can also stream
when they have no formulas, custom styles, column widths, frozen panes
or merged cells. The viewer checks the selected worksheet so a small
summary sheet can retain its formatting beside a large data sheet.
The first block targets 512 populated
cells. Later blocks target 16,384 cells or 512 KiB of text and end on row
boundaries. Qt appends blocks without moving the selection. Search covers
the rows already loaded. The streaming path skips individual styles,
formula metadata, custom widths, frozen panes and merges. Delimited files
size their columns from the first block. The grid retains
up to 500,000 cell records and 24 MiB of text. XLSX grid expansion is
limited to 256 MiB. A partial streamed result shows a warning.

## File panel previews

In Qt, **Ctrl+Q** embeds the F3 reader beside the file list. DOC and DOCX
open on the first page. XLS, XLSX, CSV, TSV and TAB open as grids. Markdown
opens in the formatted reader with its headings, links and code blocks.
Click the preview or press Tab to navigate it with the keyboard. Tab switches
back to the file list. F3 opens the selected file in the full viewer and F4
shows the Office file in hex or the Markdown source as text.

Quick View honors the dedicated viewer setting and the F3 input limits.
The host advertises `quickViewDocumentsV1`. File snapshots and Markdown
text travel through the authenticated document channel. Switching files
cancels the previous request and invalidates its key. The Qt host decodes
pages, worksheet blocks and Markdown on workers. Long Markdown documents
populate the selectable text area in batches.

CSV, TSV and TAB thumbnails in the file list still use a bounded text sample.

Hosts advertising `officeThumbnailsV1` use the gallery's document thumbnail
cache. A cache miss renders the first printable page on a worker at
512 × 640 pixels. Both panels and all zoom levels share the result.
A strong source revision or a local stat version allows disk reuse when
the gallery cache is enabled. A changed version requests a new page.

The broker allows two concurrent previews, each limited to 15 seconds
and 16 MiB of source data. DOCX and XLSX previews also have a 32 MiB
uncompressed input limit. Only local files and sources with native range
reads are eligible. Larger documents can still be opened with F3.

## Verification

The Go module tests exercise real binary and XML fixtures from the pinned
Ivy dependency, malformed documents, saved formula values and progressive
reads. The broker tests exercise chunking, cancellation and closed IDs.
Run `F4DocumentSurfaceTest`, `F4DocumentSurfacePixelGridTest` and
`QtMediaClientTest` in the Qt host build. The Office case checks sheet
navigation, selection, search, successive commands, paper color and the
positions and transforms of visible text, icons and canvas items at 175% scaling.
The `quickViewDocuments` case switches between readers, delivers a stale reply,
checks focused and unfocused keys, and verifies the embedded views at 175%.
The `officeSelectionProfile` test measures a drag and checks that the page
texture is retained. Set `F4_OFFICE_PROFILE_PDF` to a single rendered page
to profile it in place of the generated test page. The gallery test
`textThumbnailsReadOnePrefixPerRevision:office` checks coalescing, disk
reuse and invalidation on a changed revision.
