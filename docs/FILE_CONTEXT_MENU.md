# File context menus

## Rules editor

The **File context menu** settings page contains a rules list and a two-column
tree of the final menu: action and originating rule. Select a real sample through
**Sample…** or use F4's private temporary file/folder. Simple extension rules
receive a matching sample; PNG/GIF samples contain valid image data. More complex
masks require a matching real sample. Samples are only read, never executed or
modified. Preview includes the selected rule and its matching predecessors only.
Common shows only Common actions; Files includes Common and Files, while a custom
PNG rule also includes matching file rules above it. Later rules never affect an
earlier rule's preview.

The first three rules are Common, Folders and Files. Common stays first. Add
custom rules with a file/folder/both condition and F4's include/exclude filename
masks. Rules run top to bottom; later matches override earlier properties. Every
selected object must match. A mixed file/folder selection therefore uses Common
and applicable custom both-kind rules.

**Item…** offers visibility, renaming, local overrides, reset, movement into
submenus, and addition of separators, submenus and commands. Space changes
visibility, F2 renames, Ctrl+Up/Down changes order, and Insert adds an item.
Ordinary edits update the property-owning rule shown in the description. Choose
**Override in selected rule** to make an exception; choose **Edit inherited
source** to leave that mode. **Details…** explains per-property ownership.
The rules list also supports Insert, F2 and Ctrl+Up/Down.

On first Apply, currently discovered actions are approved. Later unknown actions
are hidden from the working menu and marked `[?]` in the editor until approved.
`[ ]` marks a hidden item, `[x]` a visible one, and `[!]` an ambiguous identity.
Unavailable actions remain in the editor for repair. Windows commands use
canonical verbs when provided; caption-based matches are identified in Details.
Ambiguous commands cannot receive persistent edits. **Match system action…**
rebinds a missing system item. Native UI bypasses all customization rules.

Added commands can reference registered F4/plugin actions, a concrete F2 menu
source, or an association's Execute/View/Edit slot; they can also contain an
independent multiline command or script. Source commands and labels are reloaded
on each opening. A local rename changes only the displayed label. Editing,
reordering or renaming a referenced record through Settings preserves its ID.
An external edit is reconciled only when unique; missing/ambiguous links are
disabled rather than redirected. Select **Edit / change linked command…** to
repair a reference or edit an inline script. Inline/F2/association commands reuse
the existing substitution and execution engine, with captured panel inputs.

Rules are drafts until Apply; Cancel discards unapplied changes. They are saved
atomically in `settings/file_context_menu.json` (version 1). Reference identities
live separately in `settings/command_ids.json`; Far-compatible source formats are
unchanged. Profile/executable sources use relocatable locators, while local menu
references remain bound to their concrete source. Before the first Apply, menus
keep their original unfiltered composition. The VFS/mount restrictions below
continue to apply, and F4's fallback actions are included in initial discovery so
virtual files retain a configurable menu even on Windows.

Settings → **File context menu** → **Menu appearance** selects **F4 menu**
(the default) or **Native UI**. The preference takes effect on the next opening
and is saved as `[FileContextMenu] UI = native` or `f4` in settings.ini.
On Windows, F4 mode reads the actual classic shell menu, including text-bearing
extension submenus, checked entries and disabled actions, and invokes the
selected command through its original shell object. Qt displays ready Windows
bitmaps in their original colours on the first frame, including in submenus.
The helper copies these alongside the labels, with a limit of 64 × 64 pixels
per bitmap and 256 KiB of encoded icons per menu tree. It skips callback
bitmaps and never asks extensions to draw or look up missing icons. Common
commands without a bitmap use F4 icons matched by command ID. Other entries
can remain text-only. Native UI preserves extension-specific drawing, including
owner-drawn entries without readable text.

macOS and Linux use F4 actions with OS application discovery when F4 mode is
selected. Virtual files retain the same mount checks.

Use **Files → File Context Menu…**, the command palette, or **Apps** in a
file panel. The shortcut is configurable and is not claimed in editors,
dialogs or embedded terminal applications. On macOS, **Control-click** also
opens the menu.

Hold the right mouse button on a file or folder for **700 ms** to open the
menu at the pointer. After **150 ms**, Qt shows a ring with a transparent
centre. Its outline fills clockwise. The terminal uses a Braille progress indicator.
Short right-clicks and right-drag selection keep their existing behavior.
Releasing early, dragging, scrolling, typing or leaving the panels cancels the
hold. Parent entries, empty space, scrollbars, titles and headers do not start
a hold. Shift+F10 is unchanged.

In Qt, a completed hold restores the row's original mark before opening the
menu. As with [drag and drop](QT_DRAGDROP.md), holding on a marked item targets
all marked items. Holding on an unmarked item targets only that item, leaving
other marks in place. Hold **Alt** on Windows or Linux when pressing the right
button to target just one marked item. The macOS modifier follows drag and drop.
Qt checks the item under the pointer again before opening. Go rejects stale panel,
folder, catalog, cursor and selection state. The F4 popup uses window coordinates
and stays inside the available area, including at fractional display scales.

Keyboard invocation anchors the popup below the focused panel row, accounting
for scrolling and multi-column views. The anchor is captured before background
work starts. Native popups receive desktop coordinates from the host window;
when the host cannot reliably expose them (for example, a terminal emulator),
F4 shows its own menu at the same cell position. Menus fit within the screen.
Mouse invocation uses the desktop pointer position for native menus and the
pointer's cell for terminal menus.
Windows maps the cell anchor through the rendered client area, so zoom and
display scaling do not reuse nominal font dimensions. Pending native requests
draw no loading dialog; Escape still cancels them.

Windows uses the classic shell context menu, including shell extensions.
The helper initializes Common Controls v6 visual styles and follows the Windows
application light/dark preference. High-contrast mode keeps its system colors.
Dark popup support uses optional, version-checked Windows theme exports; when
unavailable, the menu keeps the normal system visual style. This is Explorer's
classic **Show more options** menu, not the compact Windows 11 presentation.
macOS recreates common Finder actions in a native Cocoa menu; Finder
extensions, Tags and Share are not included. Linux uses a themed F4 menu,
with Open With discovery through GIO when a desktop session provides it.
F4's menu is also the fallback when native presentation is unavailable.

Selections are captured before opening the menu. If the source VFS,
directory or selection changes, a pending F4 action is discarded. Marked
items take precedence; the parent entry is never targeted. Unsupported
actions are disabled in Cocoa and omitted from F4's menu.

Remote and archive panels can use mounts owned by this F4 process when the
mount has the same provider session. Cross-process mount records are not
trusted as proof of identity; browse such mounts by their local path.
Without a matching mount, F4 actions operate directly on the VFS originals.
The command creates neither temporary file copies nor mounts. Read-only
mounts use only nonmutating actions. Trash never falls back to permanent
deletion.

Native menus run in a private mode of the same executable, communicating
over pipes. They do not initialize panels or embedded shells. Windows reuses
one helper and its OLE thread, owner window and loaded shell extensions.
After a local selection settles for 150 ms, F4 prepares its shell menu in
the background. Pressing Apps reuses that menu after checking file identity,
size, modification time and attributes; invocation checks the targets again.
Changing the selection or the files rebuilds the menu, and invoking an action
discards it. Rapid navigation coalesces pending preparation requests. Virtual
paths are resolved only on an explicit menu request, using the mount checks
described above.

Prepared menus avoid process startup and shell-menu construction on the input
path. The Windows popup also skips its opening animation. A newly selected
item can still need construction if Apps is pressed
before preparation finishes. Shell extensions control that construction cost.
The helper continues processing native messages while idle, so Properties
and other asynchronous shell UI remain usable. Application exit closes the
helper; cancelling a blocked request terminates it. A crashed helper is
replaced on the next request. A native command with an uncertain outcome is
never automatically replayed through the fallback. macOS uses a helper per
menu request.

Native popups follow OS appearance; F4 popups use the active F4 palette.
On a headless system, use the built-in View/Edit/file-operation actions;
desktop opening is only available when the relevant desktop service exists.
