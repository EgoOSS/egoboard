# Release checklist

Repeatable verification for an Egoboard release, on both supported sessions.
Check each box on real hardware/VMs; compositor-dependent behavior cannot be
proven headless (see the last section).

## 1. Clean build + gates

- [ ] The pinned Debian 13 Qt 6.8 compatibility workflow passes; its base image
  digest and package snapshot are recorded in `docs/build.md`.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000  # budgets + baseline p95 must hold
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=500000  # keyset + VACUUM scale proof (long run)
```

Automated gate re-run 2026-12-24: `--bench=100000` OK (14 stages against
`bench/baseline-100000.json`; FTS query p95 44 ms vs 98 ms limit, page during
VACUUM p95 2 ms); ASan/UBSan build CTest `100% tests passed out of 46`,
`Total Test time (real) = 71.06 sec`; SQLCipher-off build `--smoke` OK. Manual
X11 + Plasma Wayland smoke and the release-mode signed AppImage remain.

Search locale matrix (P10-34): `ctest -R '^tst_searchlocales$'` runs inside the
command above and prints the SQLite version, the live `entries_fts` DDL and one
line per tr-TR/de-DE/ja-JP cell. An `XPASS` there means a tracked gap closed, so
update `docs/p10-34-lexical-search.md` and the ROADMAP row with the same change.
No manual step.

Manual row the bench cannot cover: scroll FPS. With 50k+ entries loaded, hold
`Down`/`Page Down` and flick the wheel through the list; scrolling stays smooth
(no visible stutter) and the timeline strip keeps up. Frame rate needs a real
compositor, so it is checked here, not in `--bench`.

Checked 2026-12-23 (KWin 6.8.4 nested Wayland `--virtual --no-lockscreen`, Qt
6.12 Wayland backend, 1280x800, 50,000 synthetic text entries): a scripted 5 s
wheel flick (62 notches/s) presented 50–54 fps and 5 s `PageDown` (62 presses/s)
53–55 fps, with p50 16.7 ms / p95 33 ms / max 34–37 ms frame intervals. A
trivial repainting widget on the same virtual output measured 52 fps (p95
33 ms), so the list matches compositor pacing. The filtered-scroll phase
(`entry`, 50k matches) exposed a 284 ms stall from sorting every FTS match per
keyset page; the broad-FTS sort-index walk cut page fetch from 115 ms to 20 ms
at 50k, and filtered scroll held 51–52 fps with one page-boundary gap ≤96 ms.
This is compositor frame timing on a virtual output, not an eye review on a
physical display. The initial filtered reload now paints the list first page
before the 14-day histogram recount; day bins use the same FTS membership as
the list (P9-25a, 2026-12-29).

### UI scale, touch & accessibility (P7-16; Wayland-first)

For P9-19–P9-30, prioritize Wayland UX acceptance. Matching X11-specific
manual checks are deferred to P9-31; the general X11 release gate below remains
in force.

- Run `QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.25 ctest --test-dir build -R '^tst_uidesign$'`
  and repeat with `QT_SCALE_FACTOR=1.5`. These exercise Qt's scaled logical
  geometry; they do not replace the compositor checks below.
- On Plasma Wayland at 125% and 150% fractional scale, open the history window,
  preview, group drawer, settings, tour, and shortcut cheatsheet. Check that
  controls remain reachable, text/icons do not clip, and the group-count pill
  remains visible in a narrow drawer. Defer the matching X11 checks to P9-31.

  Checked 2026-12-24 (KWin 6.8.4 nested Wayland `--virtual --no-lockscreen`,
  1280x800 logical, Qt 6.12 Wayland backend, 1,420 synthetic entries in three
  nested groups, scales 1.25 and 1.5): history shell, tour, selected preview,
  settings and the narrow group drawer rendered with no clipped controls or
  unreachable buttons. Both passes are compositor output on a virtual display,
  not a physical-display eye review; the shortcut cheatsheet capture was not
  repeated in the nested pass.
- On touch hardware, swipe-scroll the history list and group drawer; verify taps
  still activate rows and mouse drag-and-drop still assigns entries to groups.
- At the narrowest supported window width, assign/remove entries in nested
  groups and confirm the full count pill remains visible at each depth, updates
  promptly, and does not collapse the tree.

  Checked 2026-12-24 in the nested KWin Wayland pass at 1.25× and 1.5×: three
  nested levels showed count pills `12`, `128` and `1280` fully inside the
  narrow drawer; the long grandchild name elided (`Egobo…`) while all digits
  stayed visible. Assignment/removal updates remain covered by the offscreen
  `tst_uidesign`/`tst_bookmarks` checks.
- Command bar (flat native tool buttons): at 100%, 125% and 150%, confirm every
  action shows a hover tint and a checked fill drawn by the widget style, the
  keyboard focus ring is visible on each button, More stays labeled, and no
  control clips or overflows at wide, medium and narrow window widths. Also walk
  Settings ▸ Appearance through its three densities, 0 and 12 px corner radius,
  a custom accent color and each item preview style, and confirm open windows
  follow each change at once.
- Settings ▸ Diagnostics (P7-17): refresh the report and confirm capture,
  privacy, OCR, automatic-backup and portal values match Settings; optional
  subsystem availability agrees with the fallback shown by its UI. PipeWire
  reports build support only, not proof that a session is or is not being shared.
- With a high-contrast scheme, navigate the tour, cheatsheet, palette, settings,
  and group drawer using only the keyboard. Check focus visibility,
  selected-row text, and pseudo-long German labels for clipping; in the group
  drawer, confirm the tree's accessible name and keyboard guidance are exposed
  and both idle and selected count text remain readable. Confirm `Reduce motion`
  is respected.

  Checked 2026-12-24 (synthetic `HighContrastTest` scheme in temporary
  `XDG_DATA_HOME/color-schemes`, KWin 6.8.4 nested Wayland at 1.25×): the
  history shell, command palette opened with `Ctrl+K`, selected rows and the
  three-level group drawer rendered white-on-black with yellow focus/selection
  accents; the `12`/`128`/`1280` count pills stayed readable. This was a visual
  palette pass only; Orca, keyboard-only traversal of every surface, pseudo-long
  German labels and `Reduce motion` remain manual.

## 2. Plasma X11 session

- Log in, copy text/HTML/image/files — all four land in history with the
  right source app.
- `Meta+V` popup pastes via XTest (uninstall `xdotool` first to prove the
  primary path); with neither XTest nor `xdotool`, the manual-paste
  notification appears instead.
- Global shortcuts (`Meta+V`, `Meta+Shift+V`, `Meta+Shift+D`,
  `Meta+Shift+P`) fire while the window is hidden.
- Autostart: enable it, log out/in, the app returns (entry points at the
  installed binary, never a bare command name).
- Dashboard (P2-A): open Settings ▸ Usage and via `>dashboard` — activity/type/top-apps/size sections render, charts take
  keyboard focus (arrows/Home/End), and an empty profile shows the empty state.
- Backups (P2-B): create a ZIP in Settings ▸ Storage, restore it after the
  separate replace confirmation, and verify history/settings return. Cancel a
  large backup and confirm no partial package remains; a damaged archive must
  be rejected before current history changes.
- CopyQ import (P2-C): Settings ▸ Storage ▸ Import CopyQ… opens a `*.cpq`
  picker, shows the tab/item-count preview, then merges. An encrypted (v5)
  export is refused with the re-export hint; a damaged file changes nothing.

### X11 evidence that runs headless (P9-31)

`scripts/check-x11.sh` starts a throwaway Xvfb server plus xfwm4 and runs the
smoke check and the X11-sensitive tests with `QT_QPA_PLATFORM=xcb`. It covers:
`tst_x11` (active-window title and source process, clipboard capture with that
source metadata, paste focus guard falling back to the manual notification,
XTest availability), `tst_autopaster`, `tst_clipboardwatcher`,
`tst_datacontrol`, `tst_preview`, `tst_settings`, `tst_uidesign`,
`tst_storage`, `tst_backupservice`. Last run 2026-12-13 (Xvfb 1280x800x24,
xfwm4, Qt 6.12.1 xcb): smoke OK, 7/7 + 2/2. The run also found and fixed a
stale settings horizontal scrollbar that appeared only on xcb, because wrapped
labels shrink the page only on the next layout turn. `kwin_x11` does not start
under Xvfb on this host (undefined `ScreenLocker::KSldApp::lock` symbol), so
xfwm4 supplies the EWMH window manager.

This does not replace a Plasma X11 session. Still manual here: P2-B backup UI
flow and encrypted restore, P7-16
fractional-scale/touch/high-contrast rows, P9-19–P9-30 visual and AT rows,
global shortcuts, tray, autostart, and an XTest paste into another app. Record
the session and each result when a Plasma X11 desktop is available.

## 3. Plasma Wayland session

- Copy via keyboard and via middle-click (if primary-selection monitoring is
  on); `wlr-data-control` status in Settings ▸ Diagnostics when KWin exposes
  it, QClipboard polling otherwise.
- Paste shows the “press Ctrl+V” notification; with portal paste opted in,
  Plasma prompts once and pasting goes through the portal afterwards.
- Start a screen share (e.g. a video call): the status-bar Sharing indicator
  appears and previews blur until hovered; stopping clears both. Detection is
  best-effort and lags up to 5 s (poll interval). Limits from the KDE 6
  probe: a PipeWire node is flagged only when `node.name` contains
  `screencast` or it is owned by `xdg-desktop-portal`; a plain webcam node
  (`Video/Source`, no such marker) is never flagged. A sharing path that
  creates no matching node stays undetected, so absence means "not sharing
  as far as we can tell", never a guarantee. A portal-owned camera request
  was not observed on this host and is the open false-positive risk.
- App theme propagation: select an Egoboard color scheme that differs from the
  Plasma scheme. Confirm the history preview and `Meta+V` popup use Egoboard
  colors. Confirm tray right-click opens its action menu; on Wayland it uses
  Plasma's shell palette. Change the Egoboard scheme while the Egoboard-themed
  surfaces are open and confirm they repaint without restarting.
- `eb query` in KRunner lists grouped matches with working actions.
- Dashboard (P2-A): same as on X11 — Settings ▸ Usage and `>dashboard` open the
  local aggregates; charts are keyboard-focusable; no entry text is shown.
- Backups (P2-B): repeat ZIP creation, cancel, validation, and restore in the
  Plasma Wayland session; confirm KWallet remains the only place holding the
  SQLCipher key.
- CopyQ import (P2-C): repeat the `*.cpq` picker → preview → merge flow;
  encrypted/corrupt files are refused without touching history.
- Paste focus check (X11 semantics on both sessions where injection runs):
  paste an entry and immediately click another window during the ~180 ms
  close delay — keystrokes must never land in egoboard itself or a lost-focus
  desktop; when focus cannot be verified, the manual-paste notification
  appears instead of an injection.

## 4. Optional-feature matrix

| Build / runtime piece | Absent behavior (must hold) |
|---|---|
| KRunner dev files | Plugin skipped; app + tests unaffected |
| `layer-shell-qt` | Popup falls back to a normal window |
| Compositor without `zwlr_layer_shell_v1` (e.g. GNOME/Mutter) | `isAvailable()` is false; Diagnostics says "not advertised"; popup is a normal window, not an overlay |
| XTest / `xdotool` | Manual-paste notification on X11 |
| SQLCipher/KWallet | Encryption checkbox explains the missing build; history stays plaintext |
| `libpipewire-0.3` | Sharing never reported; no indicator, no blur change |
| `tesseract` | Images carry no OCR text; preview names the install hint |
| Portal service | Portal paste degrades to the notification; status line says so |
| QtCharts | Not required: the dashboard paints with the built-in QPainter fallback; no behavior change |
| `libzip` | ZIP is unavailable; Settings writes an atomic multi-file `.backup` folder with the SQLite snapshot and settings |
| SQLite development library | ZIP is disabled; fallback uses history/settings JSON files and reports that format in Settings ▸ Diagnostics |
| CopyQ v5 (QCA) encryption | Import refuses the file with a re-export hint; the built-in parser needs no extra package and never modifies the source |

## 5. Security hardening spot-checks

- D-Bus split: `qdbus org.egoboard.Egoboard /org/egoboard/Egoboard org.egoboard.Egoboard.Search hello 5` works for any same-UID caller, while
  `… org.egoboard.Egoboard.Control.Paste 1` from a terminal is refused
  (`AccessDenied`) — only KRunner/KWin/egoboard drive the control interface.
- KRunner actions (`eb …` → paste/copy/pin/delete) still work end to end,
  and the tray/dash `Meta+V` flow is unaffected.
- Script actions: drop a new `.js` into
  `~/.local/share/egoboard/actions/` → listed and runs after Reload; edit the
  file → it stops with the `.approved-hashes` warning in Settings ▸
  Automation; delete `.approved-hashes` + Reload → it runs again. The folder
  is `0700` and `.approved-hashes` is `0600`.
- Single instance: a second launch brings the first to the front (socket
  path under `$XDG_RUNTIME_DIR`, nonce handshake); after `kill -9` of the
  first instance, the next launch recovers the stale lock.

## 6. Packaging

- `data/org.egoboard.Egoboard.desktop`: valid desktop entry (covered by
  `tst_packaging`), installed with icon + autostart handling intact.
- AppImage: `./scripts/build-appimage.sh`, then
  `./scripts/validate-appimage.sh` (or `packaging/appimage/validate-appimage.sh`).
  When built with libzip, validation also checks that libzip is bundled; without
  it the AppImage uses the multi-file backup fallback.
- AppImage provenance (security): build with
  `EGOBOARD_RELEASE_BUILD=1 EGOBOARD_SIGN_KEY=YOUR_GPG_KEY_ID ./scripts/build-appimage.sh`.
  Missing scanner/signing prerequisites, scan skips, and HIGH/CRITICAL findings
  fail before image assembly. The script pins appimagetool 1.9.1 and Type-2 runtime
  20251108 by architecture-specific SHA-256; do not bypass those pins. If using
  custom offline files, provide their SHA-256 values via
  `EGOBOARD_APPIMAGETOOL_SHA256` and `EGOBOARD_APPIMAGE_RUNTIME_SHA256`.
  Publish the `.AppImage.sha256` and detached `.sig` with the image. On a clean
  verification host, substitute the produced image filename in
  `sha256sum -c Egoboard-0.3.0-x86_64.AppImage.sha256` and
  `gpg --verify Egoboard-0.3.0-x86_64.AppImage.sig Egoboard-0.3.0-x86_64.AppImage`;
  confirm the signing-key fingerprint via a separately trusted channel before
  accepting it. Record the host
  distribution/image digest and package snapshot because Qt/KF6 build packages
  remain distribution-managed rather than locked by this repository.
- Wayland protocol XML: `configure` verifies the pinned SHA-256 of every
  vendored `third_party/protocols/*.xml` (see its README for upstreams); a
  re-vendor updates the hash and the README together.
- Settings ▸ Diagnostics report on the release build shows sane versions,
  pragmas, and subsystem states.

## 7. P9 UX/design milestones (planned acceptance)

Keep these rows unchecked until their stated evidence exists. Offscreen tests do
not substitute for research sessions, screen-reader, compositor, or touch
acceptance; record exact environment blockers rather than inferring success.

- [ ] **P9-19 — Usability research:** follow
  [`docs/usability-research.md`](usability-research.md) for consent, synthetic
  fixtures, tasks and note handling; record sample limits, reproducible task
  evidence, and de-identified findings without retaining clipboard content.
- [ ] **P9-20 — Task flows:** use
  [`docs/task-flows.md`](task-flows.md) as the source-grounded baseline, then
  validate capture/find/preview/paste, quick-paste, command palette,
  pin/group/delete/undo, settings search, and backup/import/restore on Wayland.
  Verify keyboard path, focus recovery, empty/error states, and destructive
  recovery. Automated coverage is in `tst_taskflows` and `tst_quickpaste`;
  those offscreen tests do not close the Wayland manual row. Complete matching
  X11 manual checks at P9-31.
- [ ] **P9-21 — Accessibility:** complete keyboard-only and Orca passes across
  the inventory; check focus order/restoration, names/roles, selected/disabled
  state, contrast, pseudo-long text, touch targets, and `Reduce motion`.
- [ ] **P9-22 — Visual consistency:** review all inventory states in
  [`docs/visual-consistency-inventory.md`](visual-consistency-inventory.md)
  with installed light, dark, and high-contrast schemes; confirm contrast
  floors and graceful fallback when an optional theme resource is missing.
  Automated coverage is in `tst_uidesign`, `tst_preview` and `tst_ui`; those
  offscreen tests do not close the Wayland manual row.
- [ ] **P9-23 — Responsive layouts:** inspect 600/800/1366 px windows and
  125%/150% scaling on Wayland; verify no clipped/unreachable controls, narrow
  drawers, preview, touch scrolling, and count visibility. Complete matching
  X11 manual checks at P9-31.
- [ ] **P9-24 — Onboarding:** use an isolated fresh Wayland profile to complete
  first capture → find → paste; verify skip/replay, truthful platform guidance,
  keyboard access, and no sample or personal content capture. Complete the X11
  session at P9-31.
- [ ] **P9-25 — Performance perception:** exercise search, preview, quick-paste,
  and scrolling with a synthetic 50k+ history; record p50/p95 and compositor
  scroll evidence separately, plus loading, stale-result, error, and cancel
  states with reduced motion enabled.
- [ ] **P9-26 — Feedback loop:** complete one explicit opt-in/export pilot;
  inspect the artifact for clipboard payloads, source-app/window names, local
  paths, and unreviewed diagnostics; verify no automatic transmission.
- [ ] **P9-27 — Privacy and bounded results:** test long and multibyte clipboard
  payloads through both capture paths, malformed `keepPinned` rules,
  regex scan-cap disclosure, live privacy-blur changes, and the screen-sharing
  reveal policy using synthetic secrets only. Record Wayland manual evidence
  here and the X11 manual result at P9-31.
- [ ] **P9-28 — Keyboard and contrast closure:** navigate the cheatsheet and
  transform chain without a pointer; verify quick-paste single activation and
  rendered hint/preview contrast with installed themes on Wayland. Complete
  matching X11 manual checks at P9-31.
- [ ] **P9-29 — Responsive settings and Appearance:** check every settings page
  at the minimum, 600/800/1366 px widths and 125%/150% scale; no page may show a
  horizontal scrollbar. Confirm Appearance is a separate sidebar section and
  moved settings still search, save, reset and apply. (Automated:
  `tst_uidesign` page-fit probe at those widths/100–150% text and
  `tst_settings` page-scoped Appearance reset; the Wayland visual pass is the
  open row.)
- [ ] **P9-30 — Plain-text-only previews:** on a fresh profile, confirm the
  default-on mode shows text/HTML as plain text, images as the bitmap with
  recognized OCR text as secondary footer metadata when available, and files
  as a text list. Toggle it off and confirm existing
  previews return; verify sensitive blur and stored/pasted content are intact.
  (Automated: `tst_preview` text/HTML/image/files/missing payloads, live toggle
  and blur; `tst_settings` default-on + persistence + page-scoped reset; the
  Wayland visual pass is the open row.)
- [ ] **P9-31 — Deferred X11 review:** on Plasma X11, complete the deferred
  P2-B, P7-16 and P9-19–P9-30 manual rows. Record the session and each
  result; retain current X11 behavior and do not infer parity from shared tests.
