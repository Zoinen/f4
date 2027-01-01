# User menu scripts

## Filtering the menu

Open the user menu with **F2**, then press **Ctrl+Alt+F** or click **Filter**.
Type part of an entry to show matching rows. Matching ignores case.
Use **Backspace** to remove a character, the arrow keys to select a match,
and **Enter** to open it. Press **Ctrl+Alt+F** again to restore the full list.

**Ctrl+Alt+L** locks the current filter so letters can activate visible menu
shortcuts. Press it again to resume editing the filter.

## Writing scripts

F2 user-menu entries can contain a complete script instead of a list of
one-line commands. Put a standard shebang on the first line of the command
field; f4 removes that line, feeds the remaining script to the selected
interpreter through the normal command window, and keeps all existing panel
substitutions such as `!.!`:

```text
#!/usr/bin/env bash
printf 'current file: %s\\n' !.!
```

Every menu item may select a different interpreter. Examples include
`#!/usr/bin/env bash`, `#!/usr/bin/python3 -u`, `#!/usr/bin/perl -w`, and
`#!/usr/bin/env node`. On POSIX command windows the script is shell-quoted and
sent through stdin, so it also works when the active panel is a remote POSIX
PTY. On Windows f4 creates a temporary script file, runs the selected
interpreter, and removes the file afterward.

Items without a shebang retain the existing FarMenu-compatible behavior: each
non-comment command line is sent to the command window in sequence.

For example, to save a listing of the passive panel in a hidden file in that
same directory, create an F2 item with the label `Save passive-panel listing`
and this command:

```text
#!/usr/bin/env bash
ls -la !#!/ > !#!/.dir.txt
```

`!#` switches subsequent substitutions to the passive panel, and `!/` expands
to that panel's directory. The label is separate from the command, so it can
describe the action without exposing the substitution syntax in the menu.

## Importing Far Manager 3 menus

Open **Settings > User menus & macros > Import Far Manager 3 user menu** to
merge a menu into the global-menu draft. Review or edit the imported entries,
then choose **Apply** to save them; **Cancel** discards the draft.

**Commands > Import Far Manager 3 User Menu** opens the same path dialog and
saves directly to the global F4 user menu. The command palette and hotkey
configurator expose it as `UserMenu.ImportFar3` in the Shell area.

Enter a `FarMenu.ini` file, a Far profile directory, or an installation folder
(or `Far.exe`). Installation lookup checks its global `FarMenu.ini` first,
then the roaming profile selected by `Far.exe.ini`: `%APPDATA%/Far Manager`
for system profiles, or `UserProfileDir` / `%FARHOME%/Profile` for portable
profiles. An explicit file selects a local or custom menu unambiguously.

Import preserves order, nested and empty submenus, separator labels, hotkeys,
and multiline command strings, including Far substitutions. UTF-8 and
BOM-marked UTF-16/UTF-32 are accepted. Unsupported encodings produce an error;
resave such a file as UTF-8 in Far before importing. Existing entries remain,
identical complete entries are skipped, and repeated imports add no duplicates.
Conflicting hotkeys are retained for you to edit. Import does not execute
commands or rewrite platform-specific tools and paths.

The source format and menu locations follow
[Far Manager's user menu implementation](https://github.com/FarGroup/FarManager/blob/master/far/usermenu.cpp).

## Editing one menu entry

Press **F4** on an entry to open its own editor. This uses the same fields and
save validation as Settings, with no settings categories, search, or list of
other records. The complete owning menu stays in the transaction, preserving
siblings and nested separators. **Cancel** discards edits; **Apply** or **OK**
saves to the captured menu source. Insert uses this editor for a new item.

Repeated identical separators are structural boundaries and are retained by
Far3 import. Reimporting the same menu also restores separators omitted by the
older importer, without duplicating the unchanged commands.

The in-place item editor (F4 in the user menu) places the hotkey and item
label below their captions. The command field shows six lines, with a
separator above the command section and another above the Save/Cancel buttons.
Submenu entries omit the command section and keep the button separator.
The frame includes a close button. Save/Cancel remain centered in the visible
dialog width when the terminal is resized, including narrow viewports.
When the dialog is enlarged, Label and Commands stretch horizontally together
with the separators. Commands also expands vertically; the buttons and their
separator remain anchored to the bottom of the frame.
The minimum width is 40 columns. The command editor can shrink from its initial
16 rows to 11, leaving one editable command row with its caption above it.
The submenu editor retains an eight-row minimum.
