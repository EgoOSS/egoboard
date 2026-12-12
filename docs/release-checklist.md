# Release checklist

Repeatable verification for an Egoboard release, on both supported sessions.
Check each box on real hardware/VMs; compositor-dependent behavior cannot be
proven headless (see the last section).

## 1. Clean build + gates

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000  # budgets + baseline p95 must hold
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=500000  # keyset + VACUUM scale proof (long run)
```

Manual row the bench cannot cover: scroll FPS. With 50k+ entries loaded, hold
`Down`/`Page Down` and flick the wheel through the list; scrolling stays smooth
(no visible stutter) and the timeline strip keeps up. Frame rate needs a real
compositor, so it is checked here, not in `--bench`.

### UI scale, touch & accessibility (P7-16; both sessions)

- Run `QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.25 ctest --test-dir build -R '^tst_uidesign$'`
  and repeat with `QT_SCALE_FACTOR=1.5`. These exercise Qt's scaled logical
  geometry; they do not replace the compositor checks below.
- On Plasma X11 and Wayland at 125% and 150% fractional scale, open the history
  window, preview, group drawer, settings, tour, and shortcut cheatsheet. Check
  that controls remain reachable, text/icons do not clip, and the group-count
  pill remains visible in a narrow drawer.
- On touch hardware, swipe-scroll the history list and group drawer; verify taps
  still activate rows and mouse drag-and-drop still assigns entries to groups.
- At the narrowest supported window width, assign/remove entries in nested
  groups and confirm counts update promptly without collapsing the tree.
- Settings ▸ Diagnostics (P7-17): refresh the report and confirm capture,
  privacy, OCR, automatic-backup and portal values match Settings; optional
  subsystem availability agrees with the fallback shown by its UI. PipeWire
  reports build support only, not proof that a session is or is not being shared.
- With a high-contrast scheme, navigate the tour, cheatsheet, palette, and
  settings using only the keyboard. Check focus visibility, selected-row text,
  and pseudo-long German labels for clipping; confirm `Reduce motion` is
  respected.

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
- Layer-shell (P4-12): Settings ▸ Diagnostics reports the layer-shell global
  as advertised on KWin, and the quick-paste popup stays above other windows.
- Theme watcher (P4-12): change the colour scheme in System Settings; open
  windows repaint within ~1 s. Known limit: a theme key written past the first
  256 KB of `kdeglobals` is caught by the KConfig channel only.
- Data-control warning (P4-12): on a compositor without the data-control
  protocols (e.g. GNOME/Mutter), Settings ▸ Diagnostics names the missing
  `ext_data_control_manager_v1` / `zwlr_data_control_manager_v1`, says
  QClipboard is used, and the app does not crash.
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
  `sha256sum -c Egoboard-0.2.1-x86_64.AppImage.sha256` and
  `gpg --verify Egoboard-0.2.1-x86_64.AppImage.sig Egoboard-0.2.1-x86_64.AppImage`;
  confirm the signing-key fingerprint via a separately trusted channel before
  accepting it. Record the host
  distribution/image digest and package snapshot because Qt/KF6 build packages
  remain distribution-managed rather than locked by this repository.
- Wayland protocol XML: `configure` verifies the pinned SHA-256 of every
  vendored `third_party/protocols/*.xml` (see its README for upstreams); a
  re-vendor updates the hash and the README together.
- Settings ▸ Diagnostics report on the release build shows sane versions,
  pragmas, and subsystem states.
