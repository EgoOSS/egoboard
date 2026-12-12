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
- **CopyQ decompression-bomb guard** (2026-12-11): both `qUncompress` sites in the `.cpq`
  importer validate the qCompress 4-byte expected-size header against a 32 MiB cap before
  expanding; a crafted small payload can no longer announce gigabytes. Negative-tested
  (`tst_exportimport::copyQRefusesDecompressionBomb`).
- **Hardened-by-default build** (2026-12-11): `CMAKE_BUILD_TYPE` defaults to Release when
  unset, so a bare configure no longer produces an `-O0` build where `_FORTIFY_SOURCE=3`
  is silently inert.
- **Scratch-dir TOCTOU** (2026-12-11): `--smoke`/`--bench` scratch-dir preparation re-verifies
  symlink/ownership after creation, closing the check-vs-create race.
- Probe hygiene (2026-12-11): timed-out `tesseract`/`kwin` version probes are killed instead
  of left running.
- **D-Bus read/control interface split** (2026-11-29): `data/org.egoboard.Egoboard.xml`
  is the checked-in contract (`org.egoboard.Egoboard` read vs.
  `org.egoboard.Egoboard.Control` write/automation, pinned against the
  exported adaptors by `tst_krunner`); control callers must be same-UID *and*
  a known automation client (krunner, kwin, egoboard — resolved from
  `/proc/<pid>/exe`), so paste/copy/pin/delete no longer accept any same-UID
  caller.
- **Single dedup gate** (2026-11-29): one hash-based `CaptureGate` shared by
  the QClipboard and data-control capture paths and fed by `AutoPaster`
  (predicted recapture hash per write); the per-path token/blanket-window
  suppressors are gone, so interleaved genuine copies are never swallowed and
  both paths see the same gate.
- **Theme TOCTOU** (2026-11-29): `ThemeFileAccess` opens theme files once by
  fd (`O_NOFOLLOW` + `fstat` + canonical-prefix re-check + size cap) and parses
  exactly the verified bytes (private temp snapshot for KConfig), replacing
  every `exists()`→`openConfig()` / `isIconTheme()`→`themeGroup()` pair.
- **`SystemThemeWatcher` fingerprint** (2026-11-29): content-hash fingerprint
  (bounded read, size seeded — mtime+size collisions no longer suppress real
  changes), `changed()` token-bucket rate limited (~1 s, trailing emit), and
  every trigger re-reads and re-validates the theme ids in kdeglobals (plain
  ids only) before waking the app.
- **Script actions trust boundary** (2026-11-29): `actionsDir` forced to `0700`
  and owned-by-us (untrusted folder loads nothing), every script file must be
  owner-only writable and is pinned by SHA-256 in the `.approved-hashes`
  allowlist (first sight approves a trusted file; changed content stops
  running until the manifest is removed — tamper-evidence, not a same-UID
  defense), `matchPattern` is length-bounded (≤ 200) and must compile, and
  script output is capped at 1 MB. Problems surface in Settings ▸ Automation.
- **Snippet/transform caps** (2026-11-29): `createSnippet`/`updateSnippet`
  refuse templates above 64 kB, `SnippetManager::expand` truncates at 1 MiB,
  `TransformEngine::apply` refuses input above 1 MiB, and the HTML entity
  decoder is pass-bounded (deep chains terminate instead of going quadratic).
- **X11 paste focus check** (2026-11-29): keystroke injection (XTest/xdotool)
  verifies the keyboard focus first (no egoboard window focused; `XGetInputFocus`
  not `None`/`PointerRoot` where Xlib is available) and falls back to the
  manual notification instead of pasting into the wrong window.
- **`SingleInstanceGuard` transport** (2026-11-29): per-UID
  `RuntimeLocation` socket (fallback: uid-derived name), server-side
  `SO_PEERCRED` same-UID check, and a random lock nonce required in every
  `show <nonce>` request (stray or squatted sockets cannot trigger show).
- **Vendored Wayland XML provenance** (2026-11-29):
  `third_party/protocols/README.md` records upstreams + pinned SHA-256; CMake
  verifies every vendored file at configure time and prefers the system
  `wayland-protocols` copy of `ext-data-control-v1` when present.
- **`CrashReport` invariant** (2026-11-29): `extraLogs` callers are
  clipboard-free by construction (documented on the field), and every bundled
  string additionally passes `SensitiveDataDetector::redact` (credit cards,
  credentials, tokens) in `redactForSharing` as a backstop.
- **D-Bus allowlist path policy** (hardening): `isTrustedControlClient`
  no longer trusts the `/proc/<pid>/exe` basename alone (a same-UID copy at
  `/tmp/egoboard` or `/tmp/krunner` would match it). The canonical path
  must be a system install root (`/usr`, `/opt`, `/snap`, Nix store,
  Flatpak), or the running egoboard binary itself; relative paths, `/tmp`,
  including AppImage-like `.mount_*` directories, `/dev/shm`, `/run/user`, the
  home directory and `(deleted)` executables are refused.
- **Byte-count ceilings + settings import cap** (hardening):
  `maxItemBytes`/`maxImageBytes`/`diskCapBytes`/`maxEntries` are
  positive-clamped (32 MiB / 64 MiB / 1 TiB / 5 M) in both setters and
  getters, so an imported or hand-edited value cannot amplify one capture
  into gigabytes (`0` = unlimited still works by design). The Settings ▸
  Import file is refused above 16 MiB before it is read into a
  `QJsonDocument`.
- **Sensitive-scan subject bound** (hardening): `SensitiveDataDetector`
  scans at most the first 5 MiB (`kMaxScanChars`, matching the default
  per-entry cap) in `scan()`/`isSensitive()`/`redact()`, bounding GUI-thread
  work on unbounded clipboard text; findings keep original offsets, and a
  secret starting past the bound is not reported.
- **Parser/read caps** (hardening): ZIP backup manifest streaming capped at
  1 MiB while reading (a lying central-directory size cannot balloon it),
  `history.json` memory-extract capped at 100 MiB (mirrors the import
  cap), `.approved-hashes` manifest capped at 256 KiB with bounded lines,
  script and nonce reads bounded, and a `ThemeFileAccess` prefix fix so a
  filesystem-root theme dir cannot break the canonical check.

## P2 — platform / supply chain (remaining process work)

- ◐ **AppImage provenance (release process).** Delivered (2026-12-11):
  appimagetool 1.9.1 and Type-2 runtime 20251108 are pinned by official
  per-architecture SHA-256 digests; downloads use temporary files and cached
  artifacts are re-verified before use. Custom offline tools/runtimes require
  explicit trusted digests. The complete AppDir is scanned before assembly;
  release mode (`EGOBOARD_RELEASE_BUILD=1`) fails closed on missing scanners,
  skip requests, HIGH/CRITICAL findings, or missing GPG signing keys. Checksum
  output is atomic. The validator no longer evaluates caller-controlled paths
  as shell code and has a crafted-filename regression test. Remaining: use a
  pinned host/container image for distro-managed Qt/KF6 and build dependencies,
  and follow the clean-host checksum/signature verification in
  `docs/release-checklist.md` before tagging.
