# F4-Qt 2026.12.31

Changes since [2026.12.28](https://github.com/Zoinen/f4/releases/tag/v2026.12.28).

## Panels and navigation

- Unified Qt menus now show the active panel, keep keyboard focus and hover consistent, and align nested menus.
- Qt panels support numbered view presets, custom columns and status lines. Sort by metadata tags and reverse the sort from the column header or menu.
- Rename workspace tabs and choose icons from the tab context menu. Names and icons are restored with saved workspaces.
- Each panel keeps its own back and forward history. Wheel scrolling keeps the file cursor anchored, and the parent row can be hidden.
- The initial window is centered at 70% of the work area. Panel defaults and restored geometry are handled more consistently.
- Fixed focus and URI-root handling when pressing Enter in a panel. SMB navigation keeps the previous catalog visible until the next folder is ready.

## Network and devices

- Discover SMB servers and browse their shares through `network://`. Hidden shares can be shown on demand, and saved logins can be edited from the server list.
- Reuse authenticated SMB shares and restore remote paths from history, bookmarks, pins and sessions.
- Give Android and iOS devices local nicknames. On macOS, paired wireless iPads can be discovered and browsed.
- Avoid duplicate mounts in the drive menu and highlight shortcut letters.
- On macOS, virtual panel files can be dragged to external applications using file promises. Downloads are handled in the background.

## Viewing and editing

- Switch readers from the F4 menu without closing the current document session.
- Double-click to select a word and triple-click to select a line in the viewer. Fixed scrolling upward across soft wraps.
- HTML highlighting now tracks embedded CSS and JavaScript across lines.
- macOS can display HDR photos. The portable builds include the PSD decoder.
- Full-color icons are retained in document and Quick View headers, and video controls blend with the viewer background.
- Fixed attribute-dialog focus and timestamp editing, filtered menus, and the initial viewport when editing user menus.

## Downloads

The release contains six Qt desktop packages for macOS, Linux and Windows on x64 and ARM64. The macOS downloads contain a classic `F4.app` bundle. Linux and Windows downloads contain one launcher with the matching Qt host embedded.

[Compare commits](https://github.com/Zoinen/f4/compare/v2026.12.28...v2026.12.31)
