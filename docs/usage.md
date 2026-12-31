# Usage

## Shortcuts

| Keys | Action |
|------|--------|
| `Meta+V` | Quick-paste popup (`1–9` choose entries with an empty filter; `Ctrl+1–9` choose while filtering) |
| `Meta+Shift+V` | Show/hide the history window |
| `Meta+Shift+D` | Delete the newest entry |
| `Meta+Shift+P` | Pause/resume capture |
| `Ctrl+K` | Command palette (`>tag`, `>export`, `>transform`, `>dashboard`, `>profile`, …, or plain text to search) |
| `Ctrl+F` or `/` | Focus the search field |
| `Alt+1…5` | Focus search / list / preview / groups / timeline |
| `Enter` | Paste the selected entry · in the search field, paste the first match · on a focused filter chip, remove that one filter (also `Space`) · `Esc` clears search, then filters, then closes |
| `Shift+Enter` | Paste and keep the history window open |
| `Ctrl+C` | Copy the selected entry without pasting (history list and quick paste) |
| `?` | Shortcut cheatsheet |

Global shortcuts are registered with KGlobalAccel and work while Egoboard is hidden; the Shortcuts settings page resets them to defaults.

Quick Paste opens with its filter focused. Up/Down changes the selected row, PageUp/PageDown jump to the first/last row, Enter pastes it, `Ctrl+C` copies the highlighted entry without pasting, and Escape closes the popup. When the filter is empty, `1–9` pastes the matching row; after typing a filter, digits remain part of the query and `Ctrl+1–9` pastes a filtered result.

In Settings, `Ctrl+F` focuses the settings search. Escape clears a non-empty search and returns to the page selected before searching; press Escape again to close Settings. Appearance options apply the moment they change. Other pages save on Apply/OK; global shortcuts and automation toggles apply immediately (the settings header says which).

## Search syntax

Type plain words (every word must match; prefix matching with diacritics folded), plus field filters: `app:`, `type:`, `tag:`, `pinned:`, `sensitive:`, `has:ocr`, `before:`, `after:`. Quote phrases (`"exact words"`); `-word` excludes; `OR`/`AND`/`NOT` combine. Queries also match the bounded spelling variants `ı`/`i`, `ß`/`ss` and full-width/half-width letters, including when FTS5 is unavailable and search falls back to substring matching. The search box explains each typed filter live, and committed queries are remembered as recent searches.

## Snippets, transforms & scripts

- **Snippets** (`>snippet` or Settings ▸ Automation): templates expanded with the selected entry or clipboard text — `{{clipboard}}`/`{{text}}`/`{{selection}}`, `{{date}}`, `{{time}}`, `{{datetime}}`, `{{timestamp}}` — optionally bound to a global shortcut. A global shortcut cannot reuse the bare chords focused apps and the desktop rely on (`Ctrl+C/X/V/Z/Y/A/S/F/W/N/O/P`, `Alt+Tab/F4/Space/Esc`): resolution refuses them, including for imported or restored snippets, so a shared snippet file cannot hijack paste or window switching. `Meta+…` and `Ctrl+Alt+…` chords remain available.
- **Transforms** (`>transform`): 17 built-in operations (case, Base64/URL/HTML encode/decode, JSON formatting, line sorting/uniquing, …) plus chained transforms and user JavaScript actions run in a sandbox with a 2 s timeout. Apply them to the selected entry or the current clipboard. The chain editor is keyboard-only: `Enter` adds the highlighted transform, `Delete` removes the selected one, and `Alt+Up`/`Alt+Down` reorder it; focus stays in the chain list. The `?` cheatsheet is navigable with the arrow keys and skips section headings.
- **Script actions trust** (Settings ▸ Automation): the `actions` folder is owner-only (`0700`) and scripts must be writable only by you. Each script's content is pinned in an `.approved-hashes` allowlist when it is first loaded; if a script's file changes afterwards it stops running until you delete `.approved-hashes` and press Reload (shown as a warning in Settings ▸ Automation). Inputs, outputs (1 MB) and `match` patterns (≤ 200 chars, must compile) are bounded.

## Privacy & encryption

- **Sensitive data** (Settings ▸ Privacy): scans text from both plain-text and HTML-only clipboard offers; `Exclude` never stores matches (default on shared machines), `Mark` stores but flags, `Redact` stores with secrets replaced by `••••` (per-kind toggles + custom regex + live tester). Built-in rules inspect the first 5 MiB (a longer subject is reported incomplete and treated as sensitive), while each custom regex inspects the first 20,000 characters. With no custom pattern configured, long ordinary text (code, articles, logs) is captured normally; once custom patterns exist, text past their 20k scan head fails closed — excluded in `Exclude` mode, flagged in `Mark` mode — instead of being assumed clean.
- **Per-app ignore** with `*`/`?` wildcards (password managers belong here) plus a live tester.
- **Encryption at rest** (opt-in SQLCipher build, key in KWallet): tick the checkbox and Apply; the database is rekeyed in place.
- **Previews**: sensitive entries blur until hovered/focused; everything blurs automatically while the screen is shared (status-bar indicator). **Plain-text-only previews** are on by default (`Settings ▸ Search and Preview`): text and HTML entries show as plain text (no syntax colours, links or swatches), images always show the image with recognized OCR text as secondary metadata when available, and files show a text list. When a clipboard source repeats its HTML markup in the plain-text flavor, Egoboard uses the visible text if both formats render identically; the formatted payload is preserved. When restoring a rich-text entry, Egoboard advertises the plain-text flavor before HTML so apps that select the first text format receive the visible text, while rich-text-aware apps can still use the formatting. “Show formatted” on an HTML entry reveals it; the setting never changes stored entries or paste output.
- **Theme readability**: selected-row text and group counts keep the scheme colors when they meet a 4.5:1 contrast floor; Egoboard adjusts low-contrast colors automatically. Text size and primary/secondary text colors are available in Settings ▸ Appearance.
- **Appearance page** (Settings ▸ Appearance): every option applies the moment you change it and is stored at once — there is nothing on this page for Apply or OK to save, and Cancel keeps what you picked. A live preview at the top shows the rows, hint and placeholder as the app draws them. The page is grouped by the question it answers:
  - **Theme** — color theme and icon theme (the KDE schemes installed on this system; *System* follows Plasma), and an **accent color** that moves every selection, focus ring, icon tile and timeline bar at once. *Theme* keeps the color scheme's own accent; *Custom…* takes any color, and text on the accent stays readable.
  - **Text** — text size (−2…+6 pt) and the primary/secondary text colors.
  - **Layout** — **density** (Compact, Comfortable, Spacious: margins, control heights and history rows throughout the interface), **corner radius** (0 px = square … 12 px) and the **item preview style** (*Two lines* — preview, then details; *Single line* — details inline on the right; *Extended* — a word-wrapped two-line preview before the details).
  - **Windows** — **window opacity** (60…100 %, applied to the history window, quick paste and dialogs as they open; on Wayland the result depends on the compositor), toolbar buttons as icons only, and *Reduce motion*.
  - **History list** — timestamps (relative/absolute, 24-hour clock), group by day, entry index, use count, source application, payload size, alternate row colors, the timeline strip and two-line quick-paste rows.
  - **Preview** — monospace preview text and the privacy blur.
  Its *Reset Appearance page to defaults* restores only these options; General keeps your appearance choices.
- **Keyboard hints**: the history window's status bar names the keys it handles — `Enter` paste, `Ctrl+C` copy, `Ctrl+K` commands, `/` search, `?` shortcuts — and shows how many entries the current filter lists (and how many are selected). Opening the window, or changing the search or a filter, selects the first listed entry so the preview is ready immediately.
- **Responsive settings**: every settings page fits the window without a horizontal scroll bar. Narrow windows stack the sidebar above the page, form rows put the field under the label, and long option labels wrap to the next line.
- **Main window layout**: search, filters, timeline, history list and preview share one compact 8 px outer margin and spacing (12 px at the Spacious density, 4 px at Compact), so the content sits near the window edge the way KDE applications place it. A status bar closes the window. The command bar sits flush under the search row and Tab walks the header in painted order (search row, command bar, chips, timeline, bulk-action bar when more than one row is selected, list). The bulk-action bar sits above the list so Pin, Tag, Group, Export and Delete stay next to the selection. The bar's labels give way to icons once they would stop fitting (More keeps its label), so the window resizes smoothly down through the medium and narrow layouts — a narrow window can shrink to about 460 px and saved narrow geometry restores exactly. The command-bar actions (Paste, Copy, Pin, Delete, Pinned only, Groups, More and Settings) each have a distinct, palette-aware button frame; More stays labeled at every width. The selected history row carries a left accent bar and its type icon sits in a quiet tile; filter chips take one keyboard stop each; `Enter` or `Space` on a focused chip removes that one filter; the bulk-action bar and preview header read as separate cards/bars. The command palette and quick-paste popup use the same tiled type icons and selected-row accent as the history list, and the shortcut cheatsheet shares the dialog spacing and table colours. Quick Paste uses larger text and tighter row spacing. The corners across cards, controls and selected rows use a subtle shared radius. Other widget colours follow Egoboard's selected color scheme and the text-size/contrast settings; on Wayland, the tray right-click menu uses Plasma's shell palette so the shell can render it reliably. `Reduce motion` still stops the fade/slide effects.
- **Shared spacing**: settings pages use consistent 12 px margins and section gaps; cards and popups share a framed surface whose corners follow the corner-radius setting, empty states use a larger title and readable text width, and pinned/sensitive badges no longer touch. Toolbar and command-bar buttons are flat, auto-raising buttons painted by the widget style (Breeze on Plasma), so hover, checked and keyboard-focus states look native.

## Backups, import/export, profiles

- **Backups** (`Settings ▸ Storage`): *Back up now (.zip)* writes one archive containing the database, settings, and an integrity manifest. Without libzip/SQLite snapshot support the same contents go into an atomic multi-file `.backup` folder instead. Restore validates the archive before touching anything and offers merge or overwrite (with a confirmation); cancel keeps the current history and writes no partial package. Settings ▸ Diagnostics shows which backup format the build uses.
- **Automatic backups**: optional daily backups with a retention count, in the same format as manual backups.
- **Export**: JSON (round-trip), Markdown, CSV, HTML, and image folders with a manifest. Sensitive entries are skipped unless you explicitly opt in.
- **Import**: JSON (merge, overwrite, or skip duplicates), Klipper (`history3.sqlite`), and CopyQ `*.cpq` exports. CopyQ imports show the tabs and item counts first; entries are deduplicated by content hash, and unencrypted v1–v4 exports are read while password-protected v5 exports are refused with a re-export hint. Every import rolls back on cancel.
- **Settings portability**: Export/Import settings as JSON next to the history backup (encryption keys stay in KWallet; backup-schedule state stays local). An imported or restored autostart command is applied only when it is an existing, user- or root-owned executable that is not group/other-writable; an untrusted path (for example another account's `/tmp` binary) leaves the current autostart setup unchanged rather than becoming an `Exec=` line.
- **Profiles** (`Work`, `Personal`, …): save whole setting sets in Settings ▸ Storage and switch from the palette with `>profile <name>`.

## Dashboard

Settings ▸ Usage (or `>dashboard`) shows read-only local aggregates over the existing database: activity per day, entries by content type, top source apps, a size histogram, and the current streak. Sensitive entries appear only as counts, never as text, and the charts are keyboard-focusable. Nothing leaves the machine and no extra dependency is needed — the charts are painted with Qt Widgets, not QtCharts.

## KRunner & D-Bus

The `eb ` KRunner trigger searches history with per-match actions (paste/copy/pin/delete) and content-type result categories. The same surface is scriptable over the session bus at `/org/egoboard/Egoboard`, split into two interfaces (the checked-in contract is `data/org.egoboard.Egoboard.xml`):

- **Read — `org.egoboard.Egoboard`**: `Search`/`SearchDetailed`/`Preview`/`Ping`. Same-UID callers only, rate limited; sensitive entries are never disclosed. Example: `qdbus org.egoboard.Egoboard /org/egoboard/Egoboard org.egoboard.Egoboard.Search hello 5`.
- **Control — `org.egoboard.Egoboard.Control`**: `Paste`/`Copy`/`Pin`/`Delete`/`ShowWindow`/`ShowQuickPaste`/`ReportCursorPos`. Same-UID *and* restricted to the known automation clients (KRunner, KWin scripting, a second egoboard instance), so a random same-UID process cannot drive pastes or deletions. Each client is scoped to what it actually uses: KWin is authorized for `ReportCursorPos` only and KRunner for `Paste`/`Copy`/`Pin`/`Delete` (their processes are scriptable by any same-UID code), while the window-raising methods stay reserved for a second egoboard instance. User automation should use the read interface; writes are reserved for the desktop components above.

## Platform notes

- **X11**: active-window tracking via `_NET_WM_PID`; paste via XTest key injection (`xdotool` fallback).
- **Wayland**: focus-free capture via `ext-data-control` (current KWin) / `wlr-data-control` (wlroots compositors) where the compositor exposes either (QClipboard fallback, focused-window only); paste shows a “press Ctrl+V” notification — or, opt-in, asks the compositor to press it through the desktop portal (Settings ▸ General ▸ Pasting; Plasma prompts for permission on first use; the notification fallback always stays).
- **Screencast**: best-effort PipeWire detection (optional build input) drives the status indicator + preview auto-blur; without it nothing changes.
- **OCR** needs `tesseract` (+ language data); without it images simply carry no recognized text.

## Diagnostics

Settings ▸ Diagnostics shows effective capture/privacy/OCR/backup/portal settings and availability for FTS, OCR, SQLCipher, ZIP/snapshot backups, layer-shell, data-control, the desktop portal, and the PipeWire screencast probe. The PipeWire line reports build support only; detection is best-effort. The page also shows database pragmas/size and a copy-pasteable report (config + counts, never clipboard contents). `--crash-report` / `--read-crash-report` collect and render structured, redacted crash bundles; Settings ▸ Storage ▸ Check integrity runs `PRAGMA quick_check` with a persistent, actionable error state.
