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
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000  # budgets must hold
```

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
  appears and previews blur until hovered; stopping clears both.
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
- AppImage provenance (security): build with `APPIMAGETOOL_SHA256` pinned (the
  script refuses a mismatched appimagetool and warns when it is unset — publish
  the value with the release notes), keep `trivy`/`grype` installed so the
  bundled-library gate runs (or accept the loud warning), and ship
  `Egoboard-<version>-<arch>.AppImage.sha256` + the GPG `.sig` produced when
  `EGOBOARD_SIGN_KEY` is set.
- Wayland protocol XML: `configure` verifies the pinned SHA-256 of every
  vendored `third_party/protocols/*.xml` (see its README for upstreams); a
  re-vendor updates the hash and the README together.
- Settings ▸ Diagnostics report on the release build shows sane versions,
  pragmas, and subsystem states.
