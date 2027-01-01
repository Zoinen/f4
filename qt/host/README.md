# f4 Qt Host

Before changing or running build, packaging, deployment, release, or CI logic,
read [`docs/PORTABLE_BUILD_POLICY.md`](../../docs/PORTABLE_BUILD_POLICY.md).
It defines the required single-file Linux/Windows and signed-bundle macOS
contracts and their verification gates.

This directory contains the Qt/QML sidecar renderer for `f4 --gui=qt`.
Portable Linux and Windows release binaries request this backend by default;
the Go core does not link Qt and starts `f4-qt-host` as a separate process.

The [Office viewer](../../docs/OFFICE_VIEWER.md) uses a separate Go workspace
for the Qt launcher. Follow its build instructions to enable Word and Excel
viewing in a local development build.

GUI monospace text uses the detected base interface font size by default,
while retaining its separate fixed-pitch family. Its Reset button restores that
same default size; saved explicit sizes remain independent. A saved Reset keeps
following the platform default rather than freezing its current numeric value.

Native menus and dialogs carry optional `stackOrder`, a shared one-based,
bottom-to-top position in Go's frame stack. Complete, incremental, and menu-only
publications preserve it so dialogs opened by menus and menus opened by dialogs
stack correctly. Older peers without this field retain the previous fallback.

File panels show a bottom-right status overlay without reducing the content
viewport. Lucide metrics display file/folder counts and total bytes; selection
replaces those metrics and tints both icons and text with the panel selection color
at 95% opacity. Disk free bytes remain visible,
with a bar showing the occupied fraction when capacity is known. The occupied
portion uses the muted control-border color, with a darker track for free space. `totalFiles`,
`totalDirectories` and `diskTotalSpace` accompany the existing panel status fields
through snapshots and incremental state patches. The Go aggregate cache excludes
`..`; disk information uses the existing background query and source-bound cache.
The overlay remains visible independently of the console file-info setting;
that setting still controls its optional symlink target. Unknown capacity never
produces a fabricated percentage. `F4PanelStatusOverlayTest` covers content
geometry, selection/default states, capacity bounds and physical leaves at 175%.
Quick search stays at the panel's bottom edge, centered when it fits beside the
status overlay. Otherwise it moves to the left of the overlay with a gap and
shrinks to the available width on narrow panels.

Build after initializing the repository's pinned submodules:

```sh
git submodule update --init --recursive
conan export ci/recipes/f4-psd
cd qt/host
conan install . --build=missing -s build_type=RelWithDebInfo -s compiler.cppstd=20 --output-folder=build
cd ../..
bash ci/build-qwindowkit.sh "$PWD/qt/host/build" RelWithDebInfo
cd qt/host
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=build/conan_toolchain.cmake \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DUSE_QWK=ON \
  -DQWindowKit_DIR=../../build/qwindowkit-install/lib/cmake/QWindowKit \
  -DCMAKE_PREFIX_PATH=../../build/qwindowkit-install
cmake --build build --config RelWithDebInfo
```

Video thumbnails and FFmpeg playback are enabled by default. The CMake options are:

Video contact sheets keep the decoded video's display aspect ratio, including
its visible viewport and rotation. The initial 16:9 geometry is only a temporary
placeholder until a frame is decoded; catalog updates retain the discovered
dimensions. The display-v4 thumbnail cache regenerates older padded sheets.

- `F4_ENABLE_VIDEO_THUMBNAILS=OFF` removes Qt Multimedia, the video runner and
  the FFmpeg dependency from the host graph. Video entries then use ordinary
  file-icon geometry, even when an external catalog supplies video thumbnail
  hints; the host does not assign a 16:9 thumbnail placeholder.
- `F4_ENABLE_FFMPEG_BACKEND=OFF` keeps Qt Multimedia but selects a native Qt
  backend when the target provides one (for example, Media Foundation on
  Windows). Static targets without a native backend must keep the FFmpeg
  backend enabled or disable video thumbnails entirely.

When both options are enabled and the built host actually selects Qt's FFmpeg
backend, the embedded ZoinGallery viewer also plays video in the full viewer
and Ctrl+Q Quick View. The Gallery & cache page has separate start modes for
each presentation: auto without sound (the default), auto with sound, and
manual. Qt Multimedia builds that select only a native backend keep video
thumbnails but do not advertise video playback. The host forces
`QT_MEDIA_BACKEND=ffmpeg` in FFmpeg-enabled builds so a missing FFmpeg runtime
cannot silently turn the viewer into a Media Foundation player.

Linux release playback requires the Qt FFmpeg and PulseAudio features together.
The portable Linux Conan build selects them explicitly with
`qt/*:with_ffmpeg=True`, `qt/*:with_pulseaudio=True`,
`qt/*:with_libalsa=False`, and `pulseaudio/*:shared=False`; the patched Qt
recipe passes `FEATURE_pulseaudio=ON` and `FEATURE_alsa=OFF` to Qt's configure.
The host checks the installed feature headers at configure time, and the ELF
audit rejects dynamic FFmpeg/PulseAudio libraries so the release remains a
single-file executable. At runtime, Linux still needs a sound service;
PulseAudio-enabled Qt also works with PipeWire's `pipewire-pulse` compatibility
service. An absent sound server is not a configure failure. Use audited
prebuilt packages and `conan install --build=never` when consuming the
Artifactory graph. A package with FFmpeg alone can decode video but cannot
produce sound. `F4_ALLOW_AUDIOLESS_VIDEO=ON` is an explicit diagnostic escape
hatch for testing video rendering, not a complete playback/release build.

`ViewerResampleGpuTests` exercises the actual video material on an RHI backend,
including frame replacement, direct rendering and pyramid reduction at DPR 1
and 1.75. It also verifies the compiled image/video vertex and fragment uniform
interfaces. On Linux it requires hardware OpenGL, not a software scene graph:

```sh
build/ZoinGallery/ViewerResampleGpuTests videoFramesRenderAndUpdate shaderStageInterfacesMatch
ZOIN_VIDEO_GPU_FILE=/absolute/path/video.mp4 \
  ZOIN_VIDEO_GPU_CAPTURE=/absolute/path/capture-prefix \
  build/ZoinGallery/ViewerResampleGpuTests decodedVideoFileRenders audioDeviceDiagnostics
```

The optional capture prefix saves the rendered 175% video frames. The file
probe checks FFmpeg-decoded YUV presentation; it does not prove audible audio.
The `audioDeviceDiagnostics` case likewise logs device enumeration; it is not
an audio-output loopback test.
`F4_MEDIA_TIMING_TRACE=1` includes material creation and video texture-upload
failure/recovery events without emitting a new diagnostic for every frame.

The Conan graph must use matching options so it does not build unused native
dependencies. For a host without video support:

```sh
conan install . --build=missing \
  -o '&:with_video_thumbnails=False' \
  -o '&:with_ffmpeg_backend=False' \
  -s build_type=RelWithDebInfo -s compiler.cppstd=20 \
  --output-folder=build-no-video
cmake -S . -B build-no-video \
  -DCMAKE_TOOLCHAIN_FILE=build-no-video/conan_toolchain.cmake \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DF4_ENABLE_VIDEO_THUMBNAILS=OFF \
  -DF4_ENABLE_FFMPEG_BACKEND=OFF
```

On macOS, add `-s:h os.version=13.0` to the Conan command. The recipe enforces
that target so Qt and every native dependency match the host's deployment
minimum.

The patched Qt 6.11.1 recipe retains the CoreGraphics color space returned by
its image-format helper until each image, drawing-context, or CoreText caller
has created its native object. Unpatched Qt releases the space too early;
CoreGraphics' ICC cache can mask the dangling pointer until cache eviction,
including while Cocoa creates a cursor when Settings opens. Run
`bash ci/patch-qt-recipe.sh` before resolving fresh Qt packages. Stale binary
recipes without this ownership fix must not be reused for macOS builds.
`MacImageColorSpaceTest` verifies cache eviction with GuardMalloc enabled;
the existing icon suite also checks ordinary native-image conversion.

QWindowKit is enabled by default, matching the standalone ZoinGallery build.
The helper clones QWindowKit with submodules from its `main` branch and uses
the same Quick-only settings: widgets, examples, and documentation are off.
The documented commands also pass `-DUSE_QWK=ON` explicitly so an existing
CMake build directory cannot silently retain an old `OFF` cache value.
Pass `-DUSE_QWK=OFF` to CMake only when deliberately building the dummy
window-agent fallback.

## Icon sets

The QML frontend offers **Zoin** (the default), **Lucide** and **Native** in the GUI
settings category. The choice is stored as `iconSet = zoin|lucide|system` in
`gui_theme.ini` and is applied live. Legacy Go icon preferences do not override
the GUI-owned default or saved selection. Shift+F12 retains that theme's active
file groups even in console presentation; other standalone frontends use their
own context (or the neutral `generic` set).

The host loads the saved preference **before** its initial ExtUI hello. The
optional `fileGroupIconTheme` field and `fileGroupIconThemeV1` capability identify
the active Go-owned group set. Later switches send only a two-field
`file_group_icon_theme` message with `iconTheme`; catalogs/defaults are sent once.
Go evaluates universal groups before the selected theme and never evaluates
another theme's rules as a resource fallback. See
[File groups](../../docs/FILE_GROUPS.md) for Version 3, migration and preview rules.

File groups Settings uses a Go-owned overview (`fileGroupsOverview`) rather than
an inline property form. Optional table-row `appearance` uses the panel colour
and icon resolver, with a separate `previewCatalog` so browsing a rule set cannot
change the application theme. Stable semantic row models preserve local pixel
scrolling across scene updates. Optional `headerControl` renders accessible
checkboxes inside section titles; older clients retain the ordinary child.

System file icons come from Qt Gui's platform file-icon provider. Qt delegates
that lookup to Finder/NSWorkspace on macOS, the Shell image lists on Windows,
and the current MIME/XDG icon theme on Linux. The host preserves the largest
available bitmap until after cropping transparent margins, then fits it once
to the delegate's physical pixel size. Icons with no advertised bitmap sizes
are requested at the delegate's logical size and device-pixel ratio. Missing
theme or remote-file icons fall back to the theme's declarative generic artwork,
without activating Lucide's file-classification rules.
An unreadable thumbnail falls back to the selected full-color file icon rather
than leaving a highlight-tinted generic placeholder. The failed thumbnail stays
settled so loading its replacement icon does not retry the same failed decode.
`F4NativeIconFallbackPixelGridTest` covers this transition and delegate reuse in
all five panel layouts at 175% scale.
`nativeArtworkPreservesSourceResolution` checks fine bitmap detail at 100% and
175% scale. Set `F4_NATIVE_ICON_DEBUG=1` to log source, cropped, and target sizes.

### Bundled icon assets

The separate **Zoin** icon theme uses bundled colored file and folder SVGs in
`icons/zoin`. The shared `icons/filegroups.default.ini` matches exact filenames
before extension patterns, with generic-file fallbacks. Folder artwork includes a transparent
parent-arrow cutout. Menus and buttons retain Lucide icons; thumbnails stay
unchanged. Select the theme in GUI settings; the choice is persisted alongside
Lucide and Native. No external directory or environment override is needed.
See `icons/zoin/ICON_LICENSES.txt` for source provenance and licensing notices;
these notices are bundled with the icons. The declarative catalog references only
current assets. Removed specialized types use remaining extension matches or
the generic file icon. Existing saved `codex` selections migrate to `zoin`.

Zoin SVGs use tight rectangular viewports and matching intrinsic dimensions.
Fully transparent outer margins are removed offline; all panel modes fit
the native artwork aspect without stretching. Colors, translucent paths, and transparent cutouts
are unchanged. To prepare updated assets offline, build `F4PrepareZoinIcons`
and run it with `qt/host/icons/zoin` as its argument. Commit the resulting SVGs;
the application never scans or crops these assets at runtime.

All other Qt menu and chrome icons use the vendored Lucide set in
`icons/lucide`. The Android, iOS, and Windows locations entries in the disk
menu use the Android Logo, Apple Logo, and Microsoft Windows Logo 2 SVGs in
`icons/streamline`, respectively. These icons were sourced from [Streamline's
OS systems icon collection](https://www.streamlinehq.com/icons/logos-line/os-systems?icon=ico_UvfZHgqO6RKUzd9d).

## ZoinGallery panel

ZoinGallery is the Qt frontend's single in-process panel renderer. The console
UI keeps its Brief, Medium, Detailed, and Wide implementations, but the QML
frontend has no parallel legacy list delegate tree.

ZoinGallery is pinned as `third_party/ZoinGallery`. Initialize it once after
cloning or changing branches:

```sh
git submodule update --init --recursive
conan export ci/recipes/f4-psd

cd /path/to/f4/qt/host
conan install . --build=missing \
  -s build_type=RelWithDebInfo -s compiler.cppstd=20 \
  --output-folder=build-gallery
cmake -S . -B build-gallery \
  -DCMAKE_TOOLCHAIN_FILE=build-gallery/conan_toolchain.cmake \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DUSE_QWK=ON \
  -DQWindowKit_DIR=../../build/qwindowkit-install/lib/cmake/QWindowKit \
  -DCMAKE_PREFIX_PATH=../../build/qwindowkit-install
cmake --build build-gallery --config RelWithDebInfo
```

`run-f4-gallery.sh` reconfigures the host with `USE_QWK=ON` and builds the
submodule in the same CMake graph. Set `QWINDOWKIT_PREFIX` only when its install
prefix is not `/path/to/f4/build/qwindowkit-install`. Conan supplies Qt and the
codec libraries for both projects; it does not package or locate ZoinGallery.
Every Conan install on macOS must use `-s:h os.version=13.0` so the host,
submodule, and Qt runtime share one deployment ABI.

### CI source contract

The native Qt-host CI checkout initializes submodules recursively. The f4
commit therefore pins the exact ZoinGallery revision without separate
repository variables, SHA inputs, or a private Conan package. CI builds/tests
the combined graph, installs and smoke-tests the relocatable sidecar tree, and
uploads an `f4-qt-<platform>-<arch>` artifact.

The PSD decoder uses a pinned Conan source package so it is compiled with the
host's Qt and deployment settings. The native dependency bootstrap publishes
that package to the Conan remote before trusted Linux release jobs consume it
with the rest of the prebuilt graph.

`F4GalleryBridge` owns one external-catalog session for each panel. It applies
catalog snapshots only when `catalogRevision` changes and applies cursor and
selection state separately. Local and virtual panels share the same component;
local and VFS images use Go's media broker over an independent connection,
with shared Gallery decode workers and versioned thumbnail caches.

Masonry, Grid and Icon modes automatically preview visible directories when both peers negotiate
`directoryPreviewsV1` together with `panelCatalogRowsV1`. Folder rows carry
`directorySource` enumeration authority, separate from image byte authority.
Full scene projections and catalog replacements preserve the same descriptor
as paged rows. Sorting or grouping alone must retain existing folder-preview
models and must not start another directory enumeration.
`enumerateDirectoryPreview` retains the first 200 non-directory files in VFS
delivery order, including unsupported and hidden files. Gallery filters supported
images, naturally sorts them, and evenly samples at most 16 names.
`resolveDirectoryPreview` validates those names and their captured metadata before
granting ordinary image descriptors under an independent preview lease. Neither
operation recurses. Providers may internally buffer more than 200 entries.

Directory work has a separate lane (two calls globally, one per non-local VFS
session), a 30-second deadline, and keeps its worker and VFS lease until the
underlying call returns. Listing and preview leases use the media connection's
existing acknowledgement, release and reconnect protocol. Main-catalog commits
do not release preview-owned image references.

The GUI category includes an off-by-default "Show cell layout debug zones"
option for translucent image/text bounds in every panel view. Physical
Ctrl+Alt+Shift+P toggles it live for both panels and saves the preference.

The GUI, Gallery & cache and Terminal colors categories reuse the settings
body's semantic category heading and Apply / OK / Cancel footer. Native page
drafts survive switching categories; Apply and OK validate all visited native
pages before saving, while Cancel restores the GUI's live theme preview.
Terminal colors are paired in two columns (normal and bright), with the preview
using matching columns in two rows. These pages have no extra outer content
inset. The standalone theme editor keeps its own window controls.

Grid, Icons and Masonry share the Qt-owned `galleryCellHorizontalPadding`
and `galleryCellVerticalPadding` preferences (each default 4, range 0–32 logical
pixels). Temporary **Horizontal** and **Vertical** cell-padding sliders at the
right of the tab bar preview both panels immediately and save on release.
The shared `galleryCellCaptionSpacing` preference (default 3, range 0–32)
has a **Caption gap** slider. It separates previews from filenames in Grid and
Icons and standalone icons/folder previews from captions in Masonry. Masonry
image-overlay captions remain overlays; their top padding uses the caption gap,
with no bottom text padding. Gap changes reuse wrapped text metrics.
Files, folder previews and captions use the same per-edge insets.
Horizontal changes remeasure Icons' wrapped captions; vertical changes reuse
those line counts. Masonry includes both insets in its justified-row calculation
to keep each image's aspect ratio. Contained folder-collage cells keep their own
spacing rather than inheriting their parent's padding.
Details and Columns continue to use their independent `panelColumnPadding`.

The native Settings category **Gallery & cache** controls the image and folder
preview caches (Off / On / Cache only), layout resize animation and display-color
conversion. It shows the detected target color space and enumerates the compiled
decoder registry in priority order with each library and its supported formats.
The page uses the shared settings fields, drop-downs and checkboxes. Disk usage
is refreshed asynchronously while the page is open, without disabling actions
or changing their labels. Explicit maintenance queues behind an outstanding
usage poll on the cache worker. Clearing removes
cached images and retained folder collages; currently visible images can refill
the cache.

`Cache/diskLimitMiB` defaults to 512 and accepts 64–65536 MiB, including 4096 MiB
(4 GiB). It bounds the combined durable and session caches of derived images and
their metadata. `Cache/location` is an optional absolute directory; changes take
effect on restart and do not move or delete the previous location. An empty value
uses the existing namespaced cache root shown on the page. Preferences are stored
in the Qt host's QSettings, alongside its existing Gallery cache preferences.

### Text Quick View

Ctrl+Q shows the file name and size in one header above the embedded F3
document surface. Drag to copy a range on release. Alt+drag copies a
rectangle. A normal selection keeps source line breaks and joins fragments
that were wrapped only for display. F2 toggles wrapping with the panel focused.
Quick View samples up to 16 KiB on a worker to detect text and its encoding.
Larger files use F3's bounded read cache and byte-based scrolling. A seek
reads the requested region in the background. The previous page stays
visible until the new one is ready. Closing Quick View or changing files
cancels pending reads, including the initial sample.

The panel reports its own columns and complete rows through
`quickView.viewport`. The width calculation uses the viewer's measured
monospace advance, insets and scrollbar gutter. The core wraps on the same
grapheme boundaries and tab stops as F3. Scroll and selection requests
identify the preview and layout so a late gesture cannot affect another file.

Dragging the scrollbar sends the first request immediately and keeps the
latest destination while a page is in flight. Isolated text dock toggles
and page updates go through `SurfaceRegistry::quickViewWindowsChanged`.
Changing the file or panel still updates the full shell.

Each dock keeps one native row model and its measured viewport across
Ctrl+Q toggles. Closing cancels pending placement before the next render
and discards the document identity. Reopening commits fresh content into
the same slots, leaving identical rows untouched. The tests
`quickTextRepeatedToggleKeepsOneRowModel` and
`quickTextScrollbarDragReplacesEachRowOnce` exercise these paths.

### Image and video Quick View

Ctrl+Q uses the same `GalleryViewerHost` / `ZG.GalleryViewer` as Enter for images.
`ViewerCoordinator` keeps its source panel separate from its Quick View destination
and tracks closed, docked, expanding, full, and collapsing presentation states.
The Loader, session, decode requests and caches survive dock/full transitions.
Only full-view progress fades shell controls and substitutes the workspace title.
Docked geometry is clipped to the complete alternate-panel slot, with no opening
animation. Fit responds to the viewport; custom zoom retains its absolute scale
and center image point subject to viewport bounds and physical-pixel rounding.

On macOS, the gallery uses its Fit prefetch order to prepare HDR textures
for nearby photos at the viewer's physical resolution. Keyboard navigation
and swipes reuse those textures. If the requested photo is still loading,
the previous one stays visible until the new frame is ready. H toggles HDR
for photos. Photos use SDR when HDR is turned off or the file or display
cannot supply it.

The **Quick View** group in **Gallery & Cache** stores F4-owned Qt preferences
`QuickView/useBuiltinF4Viewer` (false), `QuickView/previewOnHover` (true), and
`QuickView/videoPlaybackMode` (`autoplay-muted` by default). The independent
full-view mode is stored at `Gallery/videoPlaybackMode`; both accept
`autoplay-muted`, `autoplay-sound`, and `manual`. Apply takes effect for each
new video source immediately. The built-in choice restores Go decoding,
provider previews, and the existing text fallback. Native image presentation
bypasses Go decoding and uses the source catalog's authenticated media
descriptors. Native video preview publishes only its stable source identity;
Go does not read, decode, or serialize video bytes. Text, hex, directories and
provider previews continue to use the existing F4 surfaces.

The embedded viewer keeps one playback controller as Quick View expands or
collapses, preserving its frame, play state, position, mute, and volume. Space
toggles playback, M toggles mute, Ctrl+Left/Right seeks by five seconds, and
Plus/Minus adjusts volume. With the video viewer focused, Command+Shift+Up/Down
on macOS or Ctrl+Shift+Up/Down elsewhere raises or lowers subtitles by 1% of
the viewer height. F4 remembers the offset for each file.
The controls overlay also provides seeking, elapsed
time, duration, and volume. Hiding or minimizing pauses active playback and
resumes it when the presentation returns; a docked Quick View keeps playing
while focus returns to its source panel. Playback is restricted to builds
using Qt Multimedia with Qt's FFmpeg backend; a native-only backend keeps video
thumbnails without enabling viewer playback.

On macOS the Metal viewer presents 10-bit HDR video with
`AVSampleBufferDisplayLayer` in the same window, including docked Quick View.
The bundled FFmpeg backend passes the stream color information, HDR10+ messages
and single-layer Dolby Vision Profile 8.1 or 8.4 configuration and picture data
to VideoToolbox. The viewer preserves the display metadata that VideoToolbox
attaches to each decoded frame. AVFoundation uses it to map that frame to the
current display. Qt draws panels, subtitles and controls in the window’s ordinary
color space. [Apple’s AVFoundation playback guidance](https://developer.apple.com/av-foundation/Incorporating-HDR-video-with-Dolby-Vision-into-your-apps.pdf)

During hardware HDR playback the bundled Qt media plugin can supply the next
decoded frame and its deadline on the playback clock. The viewer queues that
surface on AVFoundation’s host clock, independently of Qt Quick repaints.
Pause, seek and visibility changes cancel queued presentation. A missing
preview falls back to the current frame delivered by Qt.

macOS 27 adds system playback of Dolby Vision Profile 8.1. On earlier macOS
releases a compatible PQ file can still carry HDR10+. Software decoding and
systems that only support the base layer play HDR10 for PQ or HLG for Profile
8.4. The viewer forwards available mastering, content light and ambient viewing
metadata with those frames. [Apple’s HDR support update](https://developer.apple.com/streaming/Whats-new-HLS.pdf#page=4)
[Apple’s HDR metadata guidance](https://developer.apple.com/documentation/technotes/tn3145-hdr-video-metadata)

`QuickViewController` configures each shell with `quickView.configure` before
new alternate panels load. `quickView.preview` carries Quick View and source
panel identities, catalog revision, stable entry ID and increasing generation.
The panel highlights each hovered row immediately. After pointer delivery,
Quick View uses the live row with no dwell timer. For native videos the Qt
bridge keeps a temporary entry ID in the existing gallery session. The video
worker opens the source and restores playback settings without a Go shell
update. Other previews continue to use `quickView.preview`.

Hover preserves the source cursor, selection and focus. Leaving the list or
using the keyboard clears the override. Dragging, blocking overlays and full
presentation suppress hover. Catalog changes discard pending previews.
Obsolete results are ignored.

Click or Tab focuses the docked viewer. Its navigation commits the source cursor
without activating the source panel. Enter expands, Escape focuses the source
list, and Ctrl+Q closes Quick View. Enter on the source list always opens its real
cursor item, even when another image is hovered. Full-view close gestures return
to Quick View while its gallery destination exists; changing the renderer or
removing that destination restores the ordinary full-view lifecycle.

GalleryRuntime shares an 8 MiB RAM cache of compact folder snapshots across
panels. Each snapshot stores Unknown / Empty / HasImages, up to 16 selected
children, dimensions and thumbnail-cache keys; it contains no read authority or
leases. Incoming folder states are restored in one RAM pass before catalog
publication. The lightweight original folder frame and filename paint from the
row snapshot in the first frame, independently of deferred ImageFile creation.
The image grid is created separately after geometry is committed.
The small frame is retained with a recycled viewport delegate; its grid is
destroyed while the delegate displays a file or a mode without folder previews.
Photo-to-folder reassignment commits the new identity and square geometry before
activating the frame. Known previews also suppress hidden fallback icon/text work.

Each panel retains at most 32 inactive child models, including previous paths.
Eviction releases those models without discarding compact snapshots or shared
pixels. Recreated models restore geometry and use ready RAM pixels while reads
are suspended; fresh directory authority enables background revalidation.
Leaving the viewport cancels work and releases preview leases. Directory
admission resumes on completion of a worker, without polling. Disk image and
metadata formats remain unchanged; folder snapshots last for the application
session and are cleared by the existing cache maintenance action.

Image dimensions, orientation and EXIF also have a shared 16 MiB memory cache.
It uses the same source revision, byte size and weak-authority keys as disk
metadata. Warm catalog rows receive these values before model publication,
including deferred and sparse rows. A supplied image-source byte size is usable
even while display metadata is deferred. Later path/timestamp enrichment of
the same resource preserves its geometry and pixels. Cold disk lookups run on
the bounded Gallery cache worker; they do not block the Qt event loop. Missing
or invalid EXIF orientation is normalized to unrotated before caching.

Incremental catalog insertion preserves thumbnails attached synchronously by
row observers. Row facades never delete provider pixels: the shared thumbnail
cache and the viewer cache own their lifetimes, including when another panel
or a folder preview still uses the same image. Regression coverage lives in
`thumbnailAttachedDuringRowInsertionRetainsCacheOwnership`. Native shader pixel
checks can run with `ZG_NATIVE_RENDER=1`; `ZG_PNG_PROBE` optionally supplies a
specific PNG to the decode and rendering tests.

Folder appearance does not wait for new QML image-ready notifications. Clearing image
caches also clears the memory metadata tier. The opt-in media trace reports
`qt.gallery.metadata.restored`, `qt.gallery.metadata_cache_batch` (memory), and
`qt.gallery.metadata_cache_disk` alongside thumbnail hit/admission events.

Repeated metadata notifications with identical cell geometry preserve the
Masonry row index and its revision. They must not cancel a PageUp/PageDown
animation or discard its reversible page history. Actual geometry changes
still invalidate that history. `F4_NAV_BENCHMARK_TRACE=1` also enables passive
QML navigation diagnostics without configuring an automatic benchmark target:
`navigation.page.planned`, `navigation.page.geometry-invalidated`, and
`navigation.scroll.running-changed` include the cursor, viewport and destination.

The outer folder tile keeps its mode's geometry (square in Masonry). Its decorative, aspect-fit grid uses 1, 4,
9 or 16 cells at widths below 80, 150, 300 or at least 300 logical pixels.
Only displayed cells request thumbnail pixels. Folder selection, activation,
dragging and context menus remain owned by the outer panel. Empty results clear
previews; failed refreshes keep the last successful display. Refresh, re-entry,
navigation and existing file-operation refreshes drive freshness. Decoded image
caches remain shared across panels.
The existing opt-in media timing trace includes `directory.*` lease/admission
events and `qt.directory.*` completion events.
`qt.directory.snapshots.restored` records the batch RAM time and each folder's
state. Requests, enumerate/resolve replies and state publications carry folder
identity and navigation/catalog correlation. QML `directory.appearance.changed`
events can be matched to the next `qt.frame.sync.begin` / `qt.frame.end` pair.
Use separate `F4_MEDIA_TIMING_QT_OUTPUT` and `F4_NAV_BENCHMARK_QT_OUTPUT` paths to
avoid mixing independently buffered writers. The automatic navigation runner
accepts `F4_NAV_BENCHMARK_LAYOUT=masonry` and `F4_NAV_BENCHMARK_SETTLE_MS=1500`
alongside its existing target, cycles and warmup options.

Panel thumbnail/row sizing uses **Command+Option+Plus** (also Equal),
**Command+Option+Minus**, and **Command+Option+0** to reset the current layout's
density on macOS (**Ctrl+Alt** on other platforms). Shift is accepted when
typing Plus, and keypad operators work too. Option/Alt-only selection shortcuts,
including Alt+Equal for inversion, and other operator combinations are forwarded
to F4 with their matching key releases. Image-viewer
shortcuts are unchanged. Opt-in navigation tracing records handled panel zoom
shortcuts as `gallery.zoom.shortcut`.

The renderer button selects ZoinGallery strategies: Masonry, two- or
three-column column-major layout, Details, uniform Grid, and large Icons.
Layout choice, column count and each strategy's density are saved independently
per panel. Switching strategies preserves the authoritative f4 cursor and
selection without reapplying the catalog.

Same-entry resizes retain the currently displayed icon or compact thumbnail
while Qt asynchronously prepares its replacement raster. Reassigning a pooled
delegate to another stable entry ID resets its shared preview before snapshot
notifications, including when the replacement has the same icon URL. The icon
leaf is recreated only for that identity change because Qt's `IconImage` does
not clear its previous raster reliably for an empty source. Same-entry retention
uses Qt's existing image storage, not another application cache or image copy.
`F4GalleryPreviewResizeDpr175Test` captures the intermediate loading frame
and checks replacement safety and physical-pixel alignment at 175% scale.

**View → Thumbnails** is an independent per-panel preference, on by default
and saved across restarts. Turning it off hides image, video, and folder
previews and stops panel-owned thumbnail, metadata, probe, and folder-preview
work; ordinary icons and the selected layout remain. Existing bounded caches
are retained, and full-image viewing and Quick View are unaffected. Startup
applies the saved preference before publishing each panel catalog.

On Windows and Linux, installation uses Qt's QML/runtime deployment helper.
On macOS, the build additionally creates
`bin/<config>/f4-qt-host.app/Contents/MacOS/f4-qt-host`. The app bundle is what
the Go launcher prefers and contains the prebuilt `assets/icon/AppIcon.icns`.
The icon is generated on a macOS development machine and checked into the
repository so CI only copies it and does not depend on the runner's Xcode
version. Do not override it with `QGuiApplication::setWindowIcon`; the bundle
metadata owns the Dock and Finder icon.

The Conan generate step still stages the relocatable `lib`, `qml`, and
`plugins` tree on macOS. This includes ZoinGallery, Qt QML and platform
plugins, module shaders/assets, codec libraries, and the shared Qt runtime.

The macOS CI job also publishes `f4-qt-darwin-<arch>.app.zip`. It contains a
self-contained `F4.app` with the Go core, Qt host, dylibs, QML imports and
plugins below `Contents/Resources`; it is the bundle to open in Finder. The
tarball remains the relocatable sidecar tree for development and diagnostics.

Run the host-side bridge test with:

```sh
ctest --test-dir build --output-on-failure
```

Runtime lookup order from Go:

1. `F4_EXT_UI_PATH`
2. on macOS, `f4-qt-host.app/Contents/MacOS/f4-qt-host` next to `f4`
3. a bare host executable next to the `f4` binary as a compatibility fallback
4. the equivalent app-bundle or bare paths below
   `qt/host/build/bin/<config>` for local development

For visual debugging of the panel-to-image-viewer transition, start f4 with
`F4_QT_SLOW_VIEWER_TRANSITION=1`. This makes opening and closing 20 times slower
(3 seconds instead of the normal 150 ms). The setting is opt-in and is read
when the Qt host starts; restart without it to restore normal timing.

While dragging the panel divider, a chip over its top edge shows the left
panel width as a percentage to two decimal places. It follows the actual
snapped panel boundary; expand buttons return when dragging ends.

Shell refreshes preserve focus in visible native path and title-bar controls.
This lets the first click after window activation finish without a later panel
update dismissing the path editor or taking focus from a pressed button.
Blocking menus, dialogs, and document surfaces still receive their normal
keyboard focus hand-off.

Resized Qt dialogs remember their normal size across reopening and host restarts.
Sizes use the window-geometry settings file and a dialog's semantic `sizeKey`,
falling back to its title. MediaInfo uses `mediainfo.report` across all files.
Restoration fits the available viewport without overwriting the saved preference;
moving or maximizing a dialog does not replace its remembered normal size.

Semantic dialog edits keep text mutation in Go's `vtui.Edit`. QML forwards
modified keys even while the native text input owns focus, and publishes pointer
selection as `control.select` with rune-based `anchor` and `cursor` offsets.
Go handles selection deletion and Ctrl+Backspace/Delete word deletion. Semantic
tables send relative `control.scroll` row deltas, preserving wheel magnitude and
fractional remainders without waiting for a scene acknowledgement between events.

Dialogs may publish `keyHints` (`key`, localized `text`, optional `action`, Lucide
`icon` and `disabled`). The shared dialog chrome renders them with the panel F-bar button
component in a persistent bottom strip and reserves its height
outside the scrolling body. Environment Manager supplies its current console
actions here, including the inline editor's Save and Cancel shortcuts. Clicks
dispatch the owner's semantic action; Go routes it through the keyboard handler.
An optional `paneSplit` supplies the divider's semantic column, both pane titles
and the active side. The Qt dialog reserves a header strip for those titles and
keeps the divider outside the controls.
The `environmentProfiles` layout uses control `layoutRole` values (`profiles`,
`name-label`, `name`, `enabled`, `variables-label`, `variables`, `add`, `save`,
`cancel`) to fit the body to the live native viewport. The list and variables
editor share a bottom edge above their action row; only their contents scroll.
This layout reuses the standard semantic controls and their Go-owned actions.
Semantic lists can supply `itemStates` (`checkable`, `checked`, `dimmed`) in row
order. Checkbox taps emit `control.toggle` with the row index; Go owns the state.
Plain list selection and drag scrolling retain their existing behavior.

The protocol is a 4-byte big-endian length prefix followed by a MessagePack map.
The host accepts the upstream ExtUI `--f4-ext-*` startup arguments and keeps the older `--f4-qt-*` names as a compatibility fallback. It renders vtui cells in a custom `VtuiGridItem` while using semantic `sdk/extui` scenes for QML-native panels, menus, dialogs, document surfaces, and future sibling modules such as a possible editable-package integration with `ZoinGallery`.

In console presentation (Shift+F12), the grid forwards Qt hover-enter and
hover-move events as buttonless console mouse moves. This keeps Settings hover
help and console controls responsive without a click or keyboard-focus change.
Native QML presentation disables this forwarding, and mouse drags retain their
existing mouse-event path. Set `F4_TRACE_GRID_INPUT=1` before starting the host
for opt-in `[FIX:qt-grid-hover]` cell-coordinate diagnostics.

Protocol 3 installs one app-schema scene at semantic version 4 and then advances
its monotonic `revision` with atomic `scene_patch` messages. Root and shell map
patches are bounded; panel `state_update` operations never contain catalog rows,
`selection_delta` carries only changed stable IDs and source indexes, and the
rare `selection_replace` is reserved for journal overflow or recovery.
`catalog_replace` is the only operation allowed to carry every row, and is sent
only when that panel's `catalogRevision` changes.

The Qt host validates the complete patch and every base revision before
committing any part of it. It then emits targeted menu, command-line, panel-state,
or catalog signals. In particular, opening or closing a menu does not emit
`sceneChanged` and does not copy either panel catalog. A complete scene is the
bootstrap and conservative recovery path for unsupported structural changes;
ordinary redraws, cursor movement, selection, menus, and bounded shell state use
the incremental path.

Menu items may carry an optional semantic `icon` name. Empty icons are omitted
from MessagePack; opening a drive menu therefore adds only its bounded menu rows
and icon names to the `menus` root patch, never either file-panel catalog.

### Live selection status

F4 opts into Gallery's live selection transactions. Held Shift/Insert and drag
selection coalesce changed rows for 16 ms without ending the local gesture.
Workspace activation retains up to eight native gallery sessions and eight
renderer views per panel side. Catalogs are keyed by panel identity, with
revision/path checks preserved for updates. Hidden sessions retain materialized
rows but release in-flight metadata/page leases; hidden renderer views keep their
layout and delegates. The adapter resolves the displayed panel's exact session,
so catalogs arriving ahead of the shell cannot rebind the previous workspace.
Shell snapshots capture the new descriptor before clearing compact overrides.
Application menu delegates are instantiated while the menu is visible; changing
only the menu-bar object ID does not invalidate equivalent presentation.

Right-button drag selection can start in empty panel space. The first item
reached anchors the range and determines whether to select or deselect it;
releasing without reaching an item leaves selection unchanged.
Each transaction carries stable IDs and source-index hints; Go validates the
identities and updates warm status totals in O(changed rows). Its response uses
panel-only `state_update` and `selection_delta` patches, without catalog rows or
a full scene. The gesture retains its original baseline across acknowledgements,
so shrinking a selection range restores the original selection correctly.
### Panel splitter synchronization

Qt applies splitter movement locally and sends `panel.setSplit` at most once
per 16 ms, flushing the final position on release. Double-click centering uses
the same path. Each update names its shell frame, so delayed requests cannot
change another workspace. Go records the corresponding console split and
schedules the existing debounced settings save without replying with a semantic
scene or catalog update. File-table geometry is applied on the next ordinary
console layout, outside the drag update path. The debounced save itself also
declares that it needs no redraw.

The video controls include a Lucide repeat toggle to the right of the volume
slider. Loop changes apply during playback, including clips already fully
buffered by the decoder. The native loop queue keeps frame delivery continuous
at each boundary. Disabling loop finishes the current iteration; enabling it
on an ended clip resumes playback, while paused clips stay paused.

### Semantic dialog layout

Dialogs export `isWarning` independently of their translated title. Each
`GenericDialog` owns one `DialogPalette` controlled by its `accentColor`.
Ordinary dialogs return the saved theme colors exactly. A changed accent
rebases the hue/chroma of backgrounds, borders and selections while retaining
their individual brightness and alpha; warning dialogs use a muted red accent.
Shared controls inherit this scope through `DialogColorContext`. Detached
dropdowns and completion popups use their registered field as the scope anchor.
Mnemonic letters in controls and owned menus use the same scoped accent;
unscoped chrome retains the global mnemonic color.
An optional symbolic `bodyIcon` places a Lucide icon at the content's left
margin, followed by a left-aligned introductory message block; action rows
retain their independent centering.
No global theme state is changed, and controls outside a dialog use the host
palette directly. Centered VBox items and individual
AutoLayout horizontal-centering constraints export `horizontalAlignment`.
The Qt renderer centers those controls in its pixel-based content area and
measures single-line labels using the GUI font instead of terminal columns.

Semantic dialog tables fill their allocated row span rather than centering a
shorter terminal-height surface within it. This keeps the command palette's
results close to the query field. Adjacent `>` edit prompts are presented as
the bundled Lucide `chevron-right` glyph, with icon-aware label spacing;
the original console text and semantic input data are unchanged.

### macOS scroll diagnostics

macOS panel trackpad pixel deltas (including native momentum) are applied
directly in all five presentation modes, without restarting an easing animation
for every packet. Angle-only mouse-wheel input retains easing. A trackpad
gesture interrupts any pending wheel animation at the current visible offset.
Phase-bearing trackpad gestures can rubber-band up to 120 logical pixels past
either edge, with 0.25 initial edge response and increasing resistance. The
280 ms return starts immediately on release, not after momentum dies out.
Old momentum packets cannot interrupt or restart that return; a new direct
finger update takes ownership again. Begin freezes an active return immediately,
including zero-delta contact. A direct Update stops it at that visible pose;
an inertial continuation resumes the existing spring without restarting it.
Columns uses its horizontal axis. Gesture-end/idle recovery and explicit
placement, mode/session changes or hiding the panel clear the transient stretch;
only the clamped offset is persisted. Mouse-wheel and keyboard movement retain
hard bounds.

Set `F4_SCROLL_TRACE` to an absolute JSONL output path when launching the Qt
host (or its parent f4 process). Unset by default, this installs no recorder.
The app-local AppKit monitor and Qt event filter observe wheel deltas and
phases without consuming events. The trace also records Low Power Mode,
viewport positions, frame-swap timestamps and UI heartbeats during gestures
and a two-second tail. No paths, filenames, commands or keystrokes are recorded.
Frame timestamps are captured on the emitting thread; records are buffered and
written after idle or at exit. Recording is bounded to 200,000 records per
launch, with explicit dropped-record markers. It never requests extra frames;
the diagnostic heartbeat itself does add a temporary 16 ms UI timer.

For comparison, use the same populated panel, layout and zoom, away from scroll
boundaries. With Low Power Mode off, perform five flicks separated by three
seconds, then one slow continuous gesture. Enable Low Power Mode and repeat;
the trace records the power state automatically. Keep the app open and allow
at least three seconds after the last gesture for flushing. AppKit events
represent application delivery, not raw device samples.
