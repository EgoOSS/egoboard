# Task Flows and Interaction Contracts

Status: source-grounded draft; participant validation is pending P9-19 sessions.

This document records the behavior currently implemented in Egoboard and the
recovery paths that later P9 work must preserve or deliberately revise. It is
not evidence that users find these flows clear. Update it after reviewing
de-identified P9-19 findings.

## Evidence labels

- **Current behavior** describes what the source and existing tests establish.
- **Open validation** identifies behavior that still needs a Wayland task
  session, accessibility check, or manual acceptance.
- A flow is not research-validated until its observation is linked to a
  de-identified P9-19 finding or the research report records no issue.

## Flow inventory

1. Capture → find/filter → preview → paste
2. Quick-paste popup
3. `Ctrl+K` command palette and `>` commands
4. Pin/group/delete/undo
5. Settings search
6. Backup/import/restore

Each flow records its entry point, keyboard and focus path, success state,
empty/loading/error behavior, stale-selection handling, permission fallback,
and destructive-action recovery. It also links the existing tests that cover
the contract; uncovered interaction rules stay explicit open validation items.

## 1. Capture → find/filter → preview → paste

**Entry and success:** A copy in another application enters through the
clipboard capture path. The main window search accepts full-text queries and
field filters (`src/app/ui/MainWindow.cpp:179`). Selecting a row fetches the
full record into `PreviewPane`; activating a row calls `pasteEntry`
(`src/app/ui/MainWindow.cpp:994`, `src/app/ui/MainWindow.cpp:1025`). The
preview's copy request is routed through `AutoPaster::copyToClipboard`
(`src/app/ui/MainWindow.cpp:384`).

**Keyboard and focus:** `Ctrl+F` and `/` focus and select the search text.
`Escape` clears search text, then filters, then hides the window. `Delete`
removes the current selection only when the list has focus. `Alt+1…5` moves
focus among search, list, preview, groups, and timeline. `Enter` activates a
list row; `Ctrl+1…9` paste the first nine visible rows
(`src/app/ui/MainWindow.cpp:1961`, `src/app/ui/MainWindow.cpp:2020`).

**Empty, loading, and stale selection:** The list shows skeleton rows while
its first page loads and distinguishes empty history from no matches
(`src/app/ui/MainWindow.cpp:362`). Clearing selection clears the preview.
If fetching the selected row fails, the selection handler does not explicitly
clear the previous preview; `pasteEntry` also returns silently if the record
cannot be fetched (`src/app/ui/MainWindow.cpp:994`, `src/app/ui/MainWindow.cpp:1031`).
The user-visible stale-record recovery is not established by existing tests.

**Permission and recovery:** Paste dispatch goes through
`ApplicationContext::pasteEntry`; Wayland uses the existing notification or
opt-in portal path, while X11 uses its configured paste path. Row activation
alone does not prove the receiving application accepted the paste.

**Existing coverage:** `tst_listmodel` covers filtering and incremental model
updates; `tst_ui` covers preview rendering. These suites do not establish a
complete capture-to-paste interaction from the main window.

**Open validation:** Observe search-to-preview selection, empty/no-match
recovery, stale records, paste success, and permission fallback on Wayland.
Complete the matching X11 session at P9-31.

## 2. Quick-paste popup

**Entry and success:** `Meta+V` and the tray's Quick Paste action open the
popup. If the main window is visible, the application hides it before opening
the popup (`src/app/ApplicationContext.cpp:660`). A row activation hides the
popup and emits `pasteRequested`; the application routes that id into the
normal paste path (`src/app/ui/QuickPasteMenu.cpp:393`). The popup starts with
focus in its search field and selects its text.

**Keyboard and selection:** Up/Down move the selected row, Enter activates it,
and Escape hides the popup. The hint advertises number keys 1–9, but those
shortcuts are handled by the popup widget while the search field receives
focus by default; the event filter does not intercept digits. This path needs
an interaction test. List refresh also resets the selected row to the first
result (`src/app/ui/QuickPasteMenu.cpp:306`, `src/app/ui/QuickPasteMenu.cpp:326`,
`src/app/ui/QuickPasteMenu.cpp:225`).

**Empty, filter, and focus behavior:** The popup scans a bounded window of 200
recent entries. Text, content-type, and source-app filters are applied in
memory; tag filters skip every candidate. The “No matching entries” hint is
shown only when a non-empty query has no result. Focus leaving the popup or a
20-second timer hides it. Mouse click and item activation are both connected
to the same paste function, so exactly-once activation needs verification
(`src/app/ui/QuickPasteMenu.cpp:78`, `src/app/ui/QuickPasteMenu.cpp:83`,
`src/app/ui/QuickPasteMenu.cpp:165`, `src/app/ui/QuickPasteMenu.cpp:386`).

**Existing coverage:** `tst_settings::quickPasteOptionsPersist` covers stored
popup options, not its interactive list, filtering, or paste behavior. No
quick-paste popup interaction test was found in the inspected test inventory.

**Open validation:** Verify numeric keys with the default search focus, empty
history versus no-match feedback, tag-filter behavior, mouse single/double
activation, selection after filtering, focus-out, timeout, and Wayland paste
fallback. The exact-once mouse/keyboard check is also listed in P9-28.

## 3. `Ctrl+K` command palette and `>` commands

**Entry and success:** The toolbar's Palette action is bound to `Ctrl+K` and
calls `MainWindow::openPalette` (`src/app/ui/MainWindow.cpp:517`). Opening the
palette clears input, refreshes results, focuses the input, and shows it
(`src/app/ui/CommandPalette.cpp:312`). Plain text searches history; `>` starts
command mode. Enter in the input executes the current result or command.

**Keyboard and focus:** Tab completes command names or arguments and is
consumed instead of moving focus. Activating a result uses `activated` only;
click is deliberately not connected as a second execution path. Other keys,
including Escape, go to `QDialog`. Focus return after Escape is not covered by
the inspected tests (`src/app/ui/CommandPalette.cpp:299`,
`src/app/ui/CommandPalette.cpp:771`).

**Empty and error state:** Empty input shows recent searches and commands;
unknown input can show suggestions. `tst_paletteui` covers these states,
completion, and execution. Commands that act on the main-window selection
can no-op when there is no valid selection; output-specific failure feedback
varies by command.

**Destructive recovery:** The `>clean` command reaches the main window's
history-clear confirmation. Other commands use their own request handlers.
The palette itself does not provide a shared undo path.

**Existing coverage:** `tst_paletteui` covers interactive filtering,
completion, suggestions, recent searches, and execution. `tst_palette` covers
parsing, aliases, ambiguity, and plain-text search.

**Open validation:** Observe `Ctrl+K` and `>` discovery, focus return, empty
and invalid commands, stale selection, and the confirmation/recovery path for
destructive commands on Wayland. Complete the matching X11 session at P9-31.

## 4. Pin, group, delete, and undo

**Entry and success:** The history toolbar and row context menu toggle pin
state. Single-row pinning requires exactly one selected row; group assignment
is available by dragging selected history rows onto the groups tree. Selecting
a group filters history; keyboard tree navigation changes the active group
filter. The `>group` command assigns the main-window selection and creates a
group when no matching group exists (`src/app/ui/MainWindow.cpp:1145`,
`src/app/ui/MainWindow.cpp:585`, `src/app/ui/MainWindow.cpp:1721`).

**Delete and recovery:** `Delete` acts only while the history list owns focus.
Selected entries are soft-deleted and an Undo toast restores the exact ids.
The toast is short-lived (five seconds). Deleting all entries in the current
filter asks for confirmation, with Cancel as the default
(`src/app/ui/MainWindow.cpp:1963`, `src/app/ui/MainWindow.cpp:1105`,
`src/app/ui/MainWindow.cpp:1121`, `src/app/ui/MainWindow.cpp:1558`).

**Group state:** Group tree selection filters the history; entry assignment is
also exposed by drag-and-drop. The `>group` command assigns the current
history selection. No keyboard assignment path from the group tree itself was
found. Deleting a group asks for confirmation; the entries remain in history
and child groups move up one level (`src/app/ui/GroupsDock.cpp:351`).

**Empty and stale selection:** With no selected row, single-row pin/delete
actions have no target. The group dock offers a New group action when empty.
No explicit UI recovery was found for a selection made stale by a concurrent
delete.

**Existing coverage:** `tst_bookmarks` covers group membership and deletion;
`tst_grouptreemodel` covers tree/model behavior; `tst_storage` covers storage
operations. `tst_uidesign::groupsOverlayDrawerFloats` covers keyboard group
selection and nested count updates. These do not cover the full
pin→group→delete→undo UI sequence.

**Open validation:** Observe keyboard pinning, group assignment and filtering,
selected and bulk delete, Undo timing, and group-delete consequences. Confirm
the selected entry and focus after restore. Complete the matching X11 session
at P9-31.

## 5. Settings search

**Entry and success:** Settings search is the first field in the modal dialog.
Typing filters sidebar pages by their translated labels and harvested control
text, bolds matching controls on the visible page, and reports the number of
matching pages (`src/app/ui/SettingsDialog.cpp:195`,
`src/app/ui/SettingsDialog.cpp:1844`).

**Empty and recovery:** Clearing the query restores all sidebar rows and
returns to the page selected before searching. A non-matching query reports
“No matching settings.” If the current page becomes hidden while matches
remain, the first matching content page is selected
(`src/app/ui/SettingsDialog.cpp:1850`, `src/app/ui/SettingsDialog.cpp:1880`,
`src/app/ui/SettingsDialog.cpp:1917`).

**Keyboard and focus:** The search input has an accessible name and accepts
normal line-edit keyboard input. The dialog has no settings-search-specific
Escape handler; focus return and Escape behavior need UI verification.

**Existing coverage:** `tst_uidesign` covers token matching, text harvesting,
first matching page selection, and sidebar filter structure. It does not
exercise the full dialog's keyboard/focus recovery.

**Open validation:** Observe finding a setting, switching to its page,
clearing search, no matches, focus restoration, and Escape on Wayland. Complete
the matching X11 session at P9-31.

## 6. Backup, import, and restore

**Entry and success:** Settings ▸ Storage starts a backup. The service runs
asynchronously, reports progress and completion, and reports failures in the
status label (`src/app/ui/SettingsDialog.cpp:1440`,
`src/app/ui/SettingsDialog.cpp:1453`). Restore lists available backups newest
first; no backups produces an information message. Restore supports overwrite
or merge. Overwrite requires a separate confirmation whose default is Cancel;
settings restore is available only for suitable backup packages in overwrite
mode (`src/app/ui/SettingsDialog.cpp:1239`,
`src/app/ui/SettingsDialog.cpp:1253`,
`src/app/ui/ExportImportDialogs.cpp:350`).

**Import choices:** JSON history import offers Merge (default), Overwrite, or
Skip duplicates. CopyQ import previews tabs before the user chooses a mode;
Klipper import begins after file selection. These long operations show progress
and allow cancellation. Settings JSON import validates the selected file,
reloads the settings pages after success, and reports read/parse/import errors
(`src/app/ui/ExportImportDialogs.cpp:222`,
`src/app/ui/SettingsDialog.cpp:1595`,
`src/app/ui/SettingsDialog.cpp:1622`,
`src/app/ui/SettingsDialog.cpp:1703`,
`src/app/ui/SettingsDialog.cpp:1305`).

**Destructive recovery and errors:** Canceling a file picker or a dialog
returns without starting the operation. Restore overwrite warns that the
replacement cannot be undone. A busy restore reports that another operation
is running. Backup and restore failures remain visible in the status label;
history JSON and CopyQ import errors use warning dialogs. An overwrite choice
in the JSON import dialog does not have the extra confirmation used by backup
restore.

**Stale selection and keyboard:** The backup list initially selects its newest
item. The source does not define a distinct recovery if a selected backup file
is removed before restore. Native file dialogs and modal button keyboard
behavior are not covered by the identified tests.

**Existing coverage:** `tst_backupservice` covers backup/restore operations,
cancellation, corrupt and encrypted package refusal, and overwrite behavior.
`tst_settings` covers settings JSON round trips and validation. These tests do
not exercise the Settings ▸ Storage dialogs end to end.

**Open validation:** Observe the full Wayland backup, merge, overwrite,
cancel, invalid-file, and restore flows using an isolated synthetic profile.
Verify focus and keyboard paths through each modal and progress dialog.
Complete the matching X11 session at P9-31.
