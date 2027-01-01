# Customizable F4 context menus

Approved conversation plan, baseline commit db9a9e883. No customization of native UI.

## Decisions
- Editor lives inside Settings Center's file-context-menu category, not a separate window.
- Rules start Common, Folders, Files. Lower matching rules override upper rules. All selected objects must match type/name mask. Mixed selection uses Common plus matching both-kind rules.
- Preview shows the selected rule plus matching predecessors, excluding later rules (corrected per user feedback). It enumerates real samples through desktop helpers, never executes them. Default samples belong to F4; user samples are read-only inputs. PNG/GIF samples have valid contents.
- Edits normally update the property owner; explicit local overrides and reset are available. Per-property provenance is visible. Full tree editing: hide/rename/reorder/reparent/custom submenus/separators.
- First Apply approves currently discovered commands; later unknown commands require approval. No filtering before first Apply.
- Commands reference registry action IDs, concrete F2 source/record IDs, association IDs and slots, or contain inline scripts. References resolve live; missing/ambiguous sources remain disabled. Far-compatible formats stay unchanged; persistent IDs use profile sidecar metadata.
- Keep snapshots, existing VFS/mount restrictions, Apps/hold/position behavior. F4 remains default; native mode bypasses policies.
- All changes are drafts until Apply; atomic versioned settings/file_context_menu.json; command identity index separate. No push/commit of new feature without request.

## Tasks
- [x] Stable OS identity metadata and session-independent matching.
- [x] Policy model, validation, persistence, cascade, provenance and tree normalization with tests.
- [x] Stable command reference index and F2/association save integration with tests.
- [x] Live command resolution/execution and policy application in file panels.
- [x] Settings draft provider, async real-sample preview, integrated editor and command pickers.
- [x] Translations/help/docs, architecture checks, focused tests, native smoke checks, CGO-disabled platform builds.
- [x] Rebuild/restart ANSI checkout and verify no orphan ConPTY processes.

## Validation
Cover inheritance/overrides/rule order, mixed selections/masks/VFS, tree cycles/separators, weak and ambiguous OS keys, new/removed extensions, reference edits/reorders/deletions, Apply/Cancel, async stale preview results, live palette/disabled states/scrollbars, and snapshot dispatch. Native tests on unavailable platforms must be reported.

## Results
- Passed full tests for internal/commandref, internal/filemenu, internal/settings, internal/panel and cmd/f4, including architecture/command-surface audits.
- Windows opt-in native discovery, text-menu lease and Properties smoke tests passed. Caption identities are scoped by object kind even inside canonical submenus.
- Added regression checks for stale preview results, internal Tab navigation, and selected/disabled/scrollbar colors changed after construction.
- CGO_ENABLED=0 builds passed: Windows amd64, macOS arm64, Linux amd64. Native macOS, GNOME and KDE desktop behavior could not be exercised on this Windows host.
- Rebuilt and restarted D:/Code/f4/f4.exe --tty=ansi; no orphan headless console hosts remained. New feature changes remain uncommitted.
