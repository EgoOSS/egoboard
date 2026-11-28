# Security Next Steps

Leftover hardening items from the security audit (see `ROADMAP.md` for the
product queue). Ordered by risk. Items already delivered live in the git
history, not here:

- D-Bus same-UID auth + sensitive redaction (`EgoboardDbusAdaptor`)
- Owner-only DB/exports/backups (`0600` files, `0700` dirs, `NewOnly` backups)
- `PRAGMA key/rekey` hex blob literals, `secure_delete=ON`
- Wayland mime reads on a worker thread (generation-guarded, monotonic budget)
- SQLCipher capability ON + KWallet auto-provision + key rotation UI
- `includeSensitive=false` default on user exports (backups opt in)
- Icon/color-scheme traversal + symlink + display-name hardening
- Import/drag/regex/OCR/portal/token/pixel caps
- D-Bus exports are explicit `Q_SCRIPTABLE` slots (no signal export); bus read
  calls are token-bucket limited and search text is capped
- HTML preview uses `SafeHtmlView` (no local resources, links need confirmation);
  source app/window are HTML-escaped; `Files` paste entries must be absolute
- Encrypted history never falls back to plaintext backup JSON
- Suppress windows use `QDeadlineTimer` (monotonic)

## P0 — data disclosure

- [ ] **Split the D-Bus interface into read vs. write (remaining).** Still
  open: a checked-in XML interface file (`Search/Preview` vs.
  `Paste/Copy/Pin/Delete`) and a caller allowlist beyond same-UID (e.g. KRunner
  only for automation). Paste/copy/pin/delete still accept any same-UID caller.

## P1 — local robustness

- [ ] **Single dedup gate.** Suppress windows are monotonic now; still open:
  one hash-based dedup gate shared by the QClipboard and data-control capture
  paths.
- [ ] **Theme TOCTOU.** `exists()` → `openConfig()` and
  `isIconTheme()` → `themeGroup()` re-resolve the path; open by fd +
  `fstat` + canonical-prefix re-check instead.
- [ ] **`SystemThemeWatcher` fingerprint.** `mtime+size` collides and the
  config-change signal is unauthenticated: hash file contents, rate-limit
  `changed()` (~1/s token bucket), re-validate theme ids after every trigger.
- [ ] **Script actions trust boundary.** `actionsDir` `0700` + world-writable
  warning, per-script hash allowlist, 1 MB output cap, `matchPattern`
  validation (length ≤ 200, must compile) so a planted `.js` cannot persist
  a ReDoS pattern.
- [ ] **Snippet/transform caps.** `createSnippet` template ≤ 64 KB, `expand`
  output ≤ 1 MB, `TransformEngine::apply()` input ≤ 1 MB, entity-loop bound.

## P2 — platform / supply chain

- [ ] **X11 paste focus check.** Verify `XGetInputFocus()` before
  `XTestFakeKeyEvent`/`xdotool` injection so keystrokes cannot land in the
  wrong window after the 180 ms hide delay.
- [ ] **`SingleInstanceGuard` peer credentials.** `SO_PEERCRED`/`socketDescriptor`
  check on the local socket, nonce from the lockfile, socket under per-UID
  `RuntimeLocation` instead of a predictable `/tmp` name.
- [ ] **AppImage provenance.** Publish `APPIMAGETOOL_SHA256` with releases,
  build in a pinned container, gate vendored `.so` with `trivy`/`grype`,
  sign the AppImage (GPG) + `.sha256`.
- [ ] **Vendored Wayland XML provenance.** `third_party/protocols/README`
  with upstream URL + commit, `file(SHA256)` verify at configure time, prefer
  system `wayland-protocols` when available.
- [ ] **`CrashReport` invariant.** Keep `extraLogs` callers clipboard-free by
  construction (no payload strings in log lines that get bundled).
