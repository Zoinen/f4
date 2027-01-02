# File fields in the Qt panel

File fields add typed metadata to a panel entry without changing `VFSItem` or
the file-list plugin API. Descriptors are shared by the semantic panel model,
Details columns, sorting, filtering, and grouping. The implementation
publishes EXIF and video fields in the Qt frontend; it does not read metadata in the TUI
or run a second scanner.

## EXIF fields

The descriptor registry currently contains:

| Key | Type | Display |
| --- | --- | --- |
| `exif.exposure_time` | number, seconds | `1/125 с` or `0.5 с` |
| `exif.iso` | integer | `800` |
| `exif.f_number` | number | `f/2.8` |
| `exif.focal_length_35mm` | number, millimetres | `75 мм` |
| `exif.lens_focal_range` | range, millimetres | `24–70 мм` (fixed lenses display one value) |
| `exif.camera_model` | text | camera make and model when supplied |
| `exif.lens_model` | text | lens make and model when supplied |

Values come from decoder metadata. Missing focal-equivalent and focal-range
tags remain absent; neither is inferred from a model string. Invalid,
non-finite, zero, or incomplete numeric values are omitted.

Each value has one of three states: unread, read with no value, or known. An
image dimension, thumbnail, or preview does not imply that the EXIF pass has
finished. A completed decoder pass marks every absent descriptor as missing.
Temporary source-access failures remain unread so that the existing metadata
retry policy can run.

## Video fields

| Key | Display |
| --- | --- |
| `media.duration` | `4.48 s` below one minute, otherwise `01:01:01.125` |
| `media.bitrate` | overall average bitrate, e.g. `1.6 Mb/s` |
| `media.format` | container format |
| `video.codec` | video codec |
| `video.bitrate` | video stream bitrate |
| `video.resolution` | `1920×1080` |
| `video.frame_rate` | `29.97 fps` |
| `audio.codec` | audio codec |
| `audio.bitrate` | audio stream bitrate |

The thumbnail worker reads these values from the same media player used to
capture video frames. Track fields describe the active video and audio tracks
(or the first track when none is selected). Overall bitrate is calculated from
file size and duration, including container overhead; stream bitrates come from
track metadata. Unsupported, missing, zero, or non-finite values stay blank.

Video metadata uses the `video-metadata-v2` cache schema. A cache hit restores
values and completion without opening the source. If cached thumbnail pixels
survive but metadata is absent, the same worker loads metadata and reuses those
pixels. Source-access failures remain unread. Completed fields are retained for
the same source version when a delayed thumbnail or placeholder carries an
incomplete read. Cached video pixels restore native dimensions and completed fields before
publication; their preview dimensions never replace completed native metadata.
Identical metadata does not invalidate settled thumbnail geometry.

Video presentation combines the stream's surface rotation and mirroring with
the frame's presentation transform. Posters crop the visible viewport after
mapping it through the surface transform already applied by Qt's image
conversion. Display dimensions retain the resulting orientation, including
metadata-only refreshes. The video thumbnail and poster cache revisions exclude
older artifacts that omitted stream rotation or cropped rotated frames into
squares.

HLG and PQ video are converted to the same 100-nit SDR presentation in the
viewer and cached previews, including BT.2020 to sRGB conversion. The video
shader applies tone mapping before filtering, also when reusing its linear
conversion texture. Opaque P010/P016 frames stay opaque in previews: Qt's GPU
image conversion can otherwise place tone-mapping luminance in their alpha
channel. CPU image-conversion fallback also applies HDR-to-SDR processing.

On Windows, HDR video also offers an explicit HDR button when the current
display supports HDR. It opens a separate fullscreen FP16 scRGB surface;
the main window and ordinary playback retain their SDR swapchain and shader.
The HDR shader decodes PQ to absolute luminance and HLG using the 1000-nit
reference OOTF, preserving BT.2020 gamut in linear scRGB (1.0 = 80 nits).
FFmpeg's original video planes remain on the GPU; no SDR image conversion or
eight-bit intermediate is used for that output. Windows HDR is enabled only
on request. Closing that surface, leaving fullscreen, or navigating to another
file restores the previous display setting if F4 changed it. An already
enabled system HDR setting is preserved. Cached posters remain SDR.

The video controls fade out after three seconds without mouse movement in the
viewer and fade back in on movement. Hovering the controls or dragging a slider
keeps them visible. Leaving or deactivating the window cancels hiding. This
behavior is shared by the ordinary viewer and the fullscreen HDR surface.
Seek and volume hit areas span the full control-panel height while their
visible tracks and handles stay centered.

The Qt panel's disk cache keeps one WebP thumbnail per source revision and
thumbnail transform. It replaces that entry when more pixels are available,
up to 1024 pixels on the long edge. A frame at that limit satisfies subsequent
panel requests of any size. Smaller requests reuse any stored frame that
covers their fitted bounds. Older exact-size entries remain readable until
ordinary eviction; resizing never creates another exact-size entry. The
viewer's Fit frames and first-frame video posters are separate artifacts.

## Markdown and plain text thumbnails

Qt hosts advertise `textThumbnailsV1` to receive `.md` and `.txt` entries
with `thumbnailKind=text`. They remain ordinary text files for opening,
editing and viewing. Only direct local and native range sources qualify,
so requesting a preview never requires materializing a whole file.

On a cache miss the gallery worker requests the first 4 KiB once and lays
out at most 1,536 UTF-16 code units. Markdown uses headings, lists and
inline formatting. Images contribute only their alt text. TXT preserves
literal text in a monospaced font. Empty or binary prefixes keep the file
icon. All panel layouts, zoom levels and display scales share the same
512 × 640 page for a source revision. Concurrent requests share one render,
and the normal thumbnail cache stores the page as lossless WebP on disk
when enabled. Changing the file revision invalidates the preview.

## Data path and identity

ZoinGallery extracts fields in the existing image-metadata pass used by the
gallery. LibRaw remains the primary RAW decoder and exposes the standard
`FocalLengthIn35mmFilm` tag on its lens-info structure. We read that parsed
value from the existing decoder pass; no second file open or metadata walk is
needed. It never derives an equivalent from actual focal length or a lens
name. Results are
stored alongside that pass in the versioned metadata cache
(`image-metadata-v3`). Cache hits, including batched hits, restore both typed
values and read completion. File-field values live beside panel entries;
they do not modify VFS records or attributes sent to plugins.

The Qt host advertises `panelFileFieldsV1`. When negotiated, ZoinGallery sends
`panel.fileFields.update` or groups cached thumbnail results in one
`panel.fileFields.updateBatch` action. Each result carries the source key,
content version, directory-reading generation, completion, and typed values;
the batch carries the panel ID once. Go applies a batch before rebuilding the
panel projection. It accepts results only when the panel and identity fields
still match the current entry. Presentation
changes such as sort, filter, and group do not change the content generation;
navigation and content changes invalidate delayed results. Identical results
do not trigger another panel projection. Existing Go-to-Qt file attributes
remain on their separate stream.

## Panel behavior

The **Left** and **Right** menus apply file panel modes to the named side.
Qt uses the definitions from **Options → File panel modes** for the
numbered presets, including custom columns, repeated column groups and
status lines. The default Brief, Medium and Details modes use the regular
Qt three-column, two-column and editable Details layouts. Switching to
another preset preserves that Details layout. The session remembers the
active preset in `GalleryPanelMode` and keeps each preset's manual widths
separate in `GalleryColumnWidths`.

On Windows the fast directory listing supplies creation and access times
and allocated bytes. Modes that need owner or group names request them
in background batches. If Windows cannot resolve an account name, the
column shows its security identifier. Fields unavailable from the file
system stay empty.

**View → Columns…** edits the Details layout for the current panel. Search
the checklist to show or hide Name, Size, Extension, Date modified, Attributes,
Path or any registered metadata field. At least one column must stay visible.
Drag visible fields or use the up and down buttons to change their order.
The file icon follows Name. Showing Extension in its own column removes the
suffix from Name. Attributes show Windows flags or Unix permissions.

**Path** shows the full path of the containing folder and is off by default.
In [Branch view](KEYMAP.md#branch-view), the info panel shows that folder
relative to the starting folder (`.`). Each batch includes the relative
paths so the info panel can follow the cursor immediately. Files with the
same name retain separate identities.

When Date modified or Attributes is visible, the first catalog for each
directory refresh includes the formatted `mtime` or `mode` already available
from the listing. Qt uses these labels immediately, including on paged rows.
For a retained row with the same source and version, fresh labels take
precedence over cached labels. Missing metadata, local paths and precise file
timestamps still arrive asynchronously.

The width controls adjust the selected column's share of the panel. **Auto fit**
restores automatic widths for the current selection of columns. **Restore
defaults** brings back Name and Size. **Apply** updates the panel and keeps
the editor open. **OK** applies the layout and closes the editor. **Cancel**,
Escape and the close button discard only edits made since the last Apply.
Dragging a Details header boundary resizes its two neighbours directly.
Right-click anywhere in the header to open the panel's **Sort** menu at
the pointer. Left-click a sortable column to sort by it or reverse its
direction. The active column, the **Sort** button and the checked sort
option share the same direction arrow. **Unsorted** has no arrow.
Opening **View**, **Sort** or their submenus keeps the active panel, file
cursor and function-key bar unchanged. A highlighted column header stays
highlighted while its menu is open. When you use a toolbar button instead,
an outline marks the expanded button. Use the arrow keys to navigate and
Escape to close one menu level at a time.

With panel settings autosave enabled, each side of each workspace stores
the ordered IDs in `DetailsColumns` and manual widths in
`GalleryColumnWidths`. Older sessions with only `FileFieldColumns`
keep Name and Size followed by their saved metadata fields. The
`panel.fileFields.columns` action sends `fullLayout: true` for the complete
list, with width zero for automatic sizing. Older clients can still send
just the additional metadata fields.

**Sort → Sort by tag** lists the same metadata sections as **View → Group by**.
The submenu marks the selected tag with its sort direction. Select it again
to reverse the order. The standard sort choices and **Filter…** remain in
the main **Sort** menu.

The sort menu and Details headers use the same descriptors. Numeric fields compare numerically,
text fields use panel text comparison, and focal ranges compare by minimum and
then maximum. Equal values use file name as a stable tie-breaker. Known values
sort before unread and missing values in both directions.

In the Qt panel, **View → Group by** combines built-in properties with
**Photo (EXIF)**, **Media**, **Video**, **Audio** and any **Other fields**
registered by providers. Empty sections are hidden. The View menu shows the
selected field, and its submenu opens at that field with an arrow indicating
the current direction. Select the same field again to reverse the groups or
choose **Off** to remove the headers. **Sort** controls the order within each
group. **Use file group priorities** under **Options** applies the ordering
rules described in [Highlighting](HIGHLIGHTING.md) independently of headers.

Open **Sort → Filter…** to edit file-field conditions. Pick a field, choose a
comparison, and enter a value when needed. Use **Add condition** to combine
rules with **Match all conditions** or **Match any condition**. **Apply** saves
the changes. **Clear all** followed by **Apply** removes the filter. **Cancel**,
**Esc**, and the title-bar close button discard edits.

Numeric fields support comparisons, text supports equality and substring
search, and ranges support equality and focal-length inclusion. Every field
supports **Has a value** and **Is missing**. Shutter speed accepts a fraction
or a number of seconds. A file with an unread field remains visible
unless another known condition proves the row does not match. The panel shows
the number of files still awaiting metadata, and the filter is reevaluated as
the existing gallery metadata pass completes. Name search continues to work
alongside field filters, and parent-directory navigation remains available.

File-field sort, filter, group, and Details-column choices are part of the
per-side gallery session state. Old sessions without these keys load with
default file-field settings.

Grouping publishes file-only ranges from Go through the shared paged group
transport (`panelGroupingV1`), including EXIF groups. Collapse state is keyed
by the selected field as well as the directory and grouping options. The gallery places one header
before each range in Details, Columns, Grid, Icons, and Masonry. Grid and icon
groups start on a new row; column groups occupy a separate horizontal block.
Headers are supplementary visuals, so they do not have model indexes or take
part in selection, keyboard navigation, drag hit testing, or thumbnail
requests. Only headers intersecting the viewport have QML visuals. The file
geometry includes the header space, so scrolling and page navigation continue
to use file indexes while skipping the header area.

## Calculated directory sizes

F3 records every completed directory total in a panel-owned in-memory hash map,
qualified by VFS/session identity and absolute path. Each value holds payload
and directory-entry bytes, so the `DirSizeCountsFolders` preference still applies.
Parent paths are stored once per VFS/session and directory; child totals are
indexed by their existing names. Restoring a listing normalizes its parent once
outside the cache lock, then performs name lookups without allocating full child
paths. A miss for the parent returns without walking the listing.
The cache retains no file rows or second directory listing. Cancelled,
inaccessible and unknown-size subtrees are not published. F3 uses one generic
walk; remote FastScanner backends cannot return these per-directory results.

Navigation restores these hints with `~`, including during bounded, phased and
cached directory loads. Phased filesystem metadata preserves the restored total.
A fresh F3, including a multi-folder scan, replaces the total and clears `~`.
Metadata revisions include the approximation flag, so an unchanged byte count
still updates the visible label. Both immutable snapshots and live paged metadata
preserve the flag; Qt displays the authoritative `sizeText` without reformatting.

GUI entry sizes use spaced groups of three digits and whole binary units. The
complete string, including `~` and the suffix, is at most 11 characters. For
example: `999 999 999`, `976 562 K`, `9 999 999 K`, then `9 765 M`.
Further units are G/T/P/E. Unit changes truncate fractional digits. Unknown file
sizes and unmeasured directory sizes retain their existing blank/type labels.

Qt retains the reported visible metadata range across metadata-only revisions
and cursor prioritization. The range is qualified by path and catalog revision;
a new directory uses its own viewport. Already-known sizes (including real zero-byte files and calculated folder hints)
travel with the minimal catalog, so they can paint on its first frame without a
second metadata request or a new filesystem read. Unknown sizes remain blank.
The Qt compact-catalog validator accepts these size fields, including the `-1`
unknown-size sentinel used by the parent-directory label. A catalog revision
explicitly requests the render frame needed to release its metadata gate, even
when replacing identical rows leaves the scene graph unchanged.
After the first frame, the first urgent asynchronous metadata request covers the
actual reported viewport, capped at 64 contiguous rows. This wide response
uses an optional `sizesOnly` request and applies only size labels. Go reads
those values from its existing revision-bound listing, skipping local-path
resolution and highlighting. Native icons and the remaining metadata stay on
the eight-row lane; the size response does not complete that deferred plan. Without a reported viewport, the cursor estimate keeps
the eight-row fallback. Remaining chunks
stay bounded to eight rows and pause during input. Offscreen rows stay dormant
until scrolling brings them into view; filesystem enumeration and navigation
never wait for a viewport metadata response.

Standalone VFS panels build catalog row paths from their published directory
and listing names. Registering a preview does not contact the plugin. A media
worker opens its own mount on demand, and the plugin serializes reads per
file handle so a stalled transfer does not hold up directory operations.

## Pixel geometry and scrolling

The semantic column schema marks default widths with `autoWidth`. Qt measures
those columns with the current panel font; name uses the remaining space and size
reserves three groups of three digits plus a unit. Measurements update on font
family/size, schema, padding or viewport changes, not per entry. Explicitly sized
columns keep their relative widths. Header and row boundaries share the result.

The GUI settings' **Column padding** slider sets a shared horizontal inset
(0–24 logical pixels, default 8) for Details and two/three-column views.
Names, separate extensions, sizes, metadata cells and Details headers use the
same per-edge padding. Column boundaries do not move when padding changes;
only their content area changes. Preview is immediate, Apply saves the GUI
preference, and Cancel restores the previous value.

`MasonryLayout` owns physical-pixel alignment. It observes the host ancestor
positions once per panel, snaps the scrolling viewport in scene coordinates,
and rounds each brick's shared edges using the window DPR. The analytical
density and content extent retain their precision: rounding a row pitch first
would accumulate an error over large catalogs. Hit testing uses the painted
edges and the actual viewport translation. The fixed Details header receives
its parent-origin correction from C++. Group overlays use the shared grouping
layout, including its sticky headers and collapse/navigation behavior.

Details text and compact previews only round local extents, insets, and
centering. They do not observe `contentY` or walk the host ancestor chain for
each cell. Scrolling therefore moves the common viewport without reevaluating
every EXIF label's pixel correction. DPR 1.75 tests cover fractional host
placement, scrolling, resizing, text and raster leaves, and unit transforms.
The opt-in `detailsScrollCpuProfile` test (`F4_DETAILS_SCROLL_PROFILE=1`)
measures the synchronous layout update for 96 entries and seven extra columns;
it deliberately excludes file reads and frame rendering.

For EXIF grouping, unread files and files whose completed read has no value
form separate groups. Grouping and filtering consume the values already
delivered by the thumbnail metadata pass; they do not start a second read.
