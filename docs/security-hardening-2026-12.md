# Security Hardening Report — `security/hardening` branch

**Base:** `main` @ `5a3c926` (2026-12-30) · **Scope:** full audit + hardening pass
**Verification host:** Debian 13 (trixie), Qt 6.8.2, KF6 6.13, GCC 14.2, SQLCipher 4.x (sqlite 3.46.1), PCRE2 10.46

---

## 1. Summary

A threat-model-driven audit of egoboard's sensitive-clipboard lifecycle
(capture → detection → storage → export/backup → deletion), its IPC surfaces
(D-Bus, KRunner, KWin scripting, Wayland data-control, X11), all file-format
parsers (CopyQ `.cpq`, JSON, Klipper SQLite, ZIP backups, theme INI), the SQL
layer, and the build. The codebase already carried substantial prior
hardening (documented in `docs/security-next-steps.md`); this pass found and
fixed **13 defects**, added **compiler/linker hardening to every shipped
target**, and left a verified-green test gate.

| # | Severity | Finding | Status |
|---|----------|---------|--------|
| 1 | **High** | SQLCipher at-rest encryption never worked (invalid `PRAGMA key` grammar + no decrypt path) | **Fixed** — `b3a2435` |
| 2 | **High** | Activation nonce written *through* a planted symlink (Qt 6 `QSaveFile` follows symlinks) | **Fixed** — `ef334ce` |
| 3 | Medium | Crafted ZIP backup can exhaust disk/tmpfs (32 GiB declared payload, no free-space check) | **Fixed** — `02f14c9` |
| 4 | Medium | Markdown export: metadata injection (XSS in viewers) via attacker-controlled window titles | **Fixed** — `b59db37` |
| 5 | Medium | "Clear history (keep pinned)" deleted pinned entries, contradicting two confirmations | **Fixed** — `73e5543` |
| 6 | Medium | Deleted secrets persisted in the soft-delete trash for up to 1 h with no UI trace | **Mitigated** — `41f1a29` |
| 7 | Low | Scheduled VACUUM never ran on encrypted databases (worker had no key) | **Fixed** — `82a6598`, `2756e7c` |
| 8 | Low | Klipper import: no file-size cap, whole file materialized on the GUI thread | **Fixed** — `c725220` |
| 9 | Low | Exports briefly world-readable (0600 set after commit, not before) | **Fixed** — `20b3baf` |
| 10 | Low | JSON import trusted the file's `sensitive` flag (un-flagged secrets import clean) | **Fixed** — `c725220` |
| 11 | Low | D-Bus control surface over-privileged for KRunner; caller-identity TOCTOU; bare-name PATH launch; silent name squat | **Fixed** — `ed269bc` |
| 12 | Low | Script names with whitespace/newlines could corrupt the approval allowlist | **Fixed** — `38b5b45` |
| 13 | Build | KRunner plugin shipped without any hardening flags; PIE not guaranteed | **Fixed** — `d642395` |

Test-infrastructure repairs (upstream `main` was not green):

| Finding | Status |
|---------|--------|
| Two `tst_exportimport` suites asserted payload text through payload-less `fetchAll()` — always failed | **Fixed** — `acd2a45` |
| Custom-redact budget test used a pattern newer PCRE2 optimizes away | **Fixed** — `f23ea81` |
| LSan: Qt-internal `QScroller` exit-time leak failed the sanitizer gate on Qt 6.8.2 | Suppressed per policy — `d642395` |

---

## 2. Findings in detail

### F1 (High) — SQLCipher at-rest encryption was non-functional

`DatabaseSchema::keyBlobLiteral` emitted a bare blob token
(`PRAGMA key = x'…'`), but the SQLite pragma grammar only accepts string
literals, identifiers and numbers — **every key operation failed with a
syntax error on every SQLite/SQLCipher build** (verified empirically against
SQLCipher 4.x/sqlite 3.46.1). Enabling encryption therefore always failed
(fail-safe), and the "disable encryption" path additionally issued
`PRAGMA rekey = x''`, which SQLCipher cannot decrypt with at all — on
parsers that accept the token it re-encrypts under the constant passphrase
`x''`, on current builds it syntax-errors.

**Fix:** the documented wrapped form `PRAGMA key = "x'hex'"` (a double-quoted
string containing the blob syntax) plus SQLCipher's real conversion
primitive for both directions — `ATTACH … KEY` + `sqlcipher_export()` into a
sibling file that is chmod 0600, opened and `quick_check`-verified on a
private connection, then swapped in under a closed connection with the
previous file kept aside until the converted one reopens. Rotation of an
unlocked database stays on in-place `PRAGMA rekey` (now also proven live).
`tst_encryption` gained a real encrypt → unlock → wrong-key-refused →
rotate → decrypt round trip — the suite previously never exercised a live
SQLCipher (the empty-rekey test asserted nothing when the cipher was built
in), because the test binary never linked the library through which
QSQLITE reaches SQLCipher (symbol interposition; the app gets it from
BackupArchive's direct `sqlite3_*` calls — the tests now anchor it too).

**Impact of the old state:** users who enabled encryption got a clear
failure (no data loss), i.e. the defect was availability of a security
feature, not a confidentiality breach. With the fix the feature actually
delivers its promise (verified end to end).

### F2 (High, same-UID) — nonce written through a planted symlink

`SingleInstanceGuard` wrote its activation nonce with `QSaveFile`, whose
documented-in-code assumption ("renames over any planted symlink, never
truncating through one") is **false on Qt 6**: `QSaveFile::open` resolves
the symlink chain and writes the temp file next to the *target*. A planted
`<lock>.nonce → <victim>` symlink made egoboard clobber the victim file
while the `.nonce` path stayed a symlink — the shipped regression test
caught it on Qt 6.8.2 (it was failing on `main`).

**Fix:** `mkstemp` (O_CREAT|O_EXCL, mode 0600) in the lock directory plus
`rename(2)` onto the target — rename replaces the directory entry itself,
never following it. The test now also covers a symlink *chain* and verifies
the written nonce. Reachability requires a writable lock directory (the
guard already refuses those) or a same-UID attacker, hence defense-in-depth
against data destruction rather than a cross-user hole.

### F3 (Medium) — ZIP restore disk/tmpfs exhaustion

The restore path accepted a declared payload of up to 32 GiB with **no
free-space check anywhere**: manifest, central directory and actual stream
only had to agree, so a ~30 MB compressed `.zip` could stream 30 GiB into
the (often tmpfs-backed) extraction workspace → disk full or effective
session OOM.

**Fix:** `statvfs` free-space checks before the first extracted byte
(extraction workspace) and again before an overwrite restore grows the live
database (data volume), both with WAL headroom; unknown volumes fall back
to the existing absolute size caps. Guard logic unit-tested (impossible
payload refused, exact-fit refused, unknown volume passthrough).

### F4 (Medium) — Markdown export metadata injection (stored XSS in viewers)

The Markdown export fenced entry bodies but wrote `sourceApp`, window title
and tags verbatim. A window title is attacker-influenceable web content
(`document.title`), so `Invoice\n\n<script>…</script>` or
`[x](javascript:…)` injected headings, links and inline HTML into the
exported `.md` — stored XSS in any HTML-permitting Markdown renderer.

**Fix:** all three metadata fields go through `markdownSafeMetadata()`
(one line, HTML-escaped `& < >`, backslash-escaped Markdown-active
characters); fenced bodies unchanged. Round-tripped with a hostile title and
tags.

### F5 (Medium) — "Clear history (keep pinned)" deleted pinned entries

The Settings maintenance button passed `clearHistory(true)` — `true` means
*include pinned* — while both the button label and the confirmation dialog
promised pinned entries survive. Hard delete, no trash.

**Fix:** pass `false`; a task-flow test now drives the real dialog, answers
the modal confirmation, and asserts the pinned row survives.

### F6 (Medium, mitigated) — deleted secrets lingered in the trash

All user-facing deletes are soft (undo window) with full payloads (text,
blobs, OCR) retained up to **1 hour** (crash-session grace), invisible after
the 5-second toast. A deleted password stayed on disk in plaintext (unless
encrypted) for the rest of the session.

**Mitigation:** the session-lock signal now purges the trash on every lock
(`secure_delete=ON` zeroes the freed pages). The lock signal is always
watched; the capture pause itself still follows the pause-on-lock setting,
checked at event time. Residual: between delete and the next lock (or app
close) the undo copy exists by design.

### F7–F12 (Low) — see commit messages for full detail

- **F7** VacuumWorker opened its connection without `PRAGMA key`, so daily
  VACUUM/WAL-truncation silently failed on every encrypted database
  (`82a6598`, plus a pairing fix the project's own static audit caught,
  `2756e7c`). Now keyed via a provider, verified by a real encrypted-vacuum
  test.
- **F8** Klipper import had no size cap (unlike CopyQ/JSON) and
  materializes all rows before inserting (`c725220`).
- **F9** Exports set 0600 only *after* the atomic rename — a window where
  the complete plaintext export was world-readable to the umask (`20b3baf`).
- **F10** JSON import trusted the file's `sensitive` flag, so a hand-edited
  export could un-flag secrets and make them eligible for non-sensitive
  exports; now re-flagged locally, user flags kept (OR) (`c725220`).
- **F11** D-Bus control: KRunner (scriptable by any same-UID plugin) had the
  full control surface — now scoped to exactly its per-match actions;
  caller UID+PID now come from one `GetConnectionCredentials` snapshot and
  `/proc/<pid>` is pinned by fd before the exe readlink (no PID-recycle
  race); the KRunner "Start Egoboard" bare-name PATH fallback is gone; a
  failed D-Bus name registration is logged (`ed269bc`).
- **F12** Script basenames with whitespace/newlines desynced or injected
  into the `.approved-hashes` allowlist line format; ids now restricted to
  `[A-Za-z0-9._-]` (`38b5b45`).

### F13 (Build) — hardening flags

The KRunner plugin (a MODULE loaded into krunner's process) compiled with
**no** hardening flags, and PIE relied on distro defaults. All five shipped
targets now share one flag set: `-fstack-protector-strong
-D_FORTIFY_SOURCE=3 -fstack-clash-protection -fcf-protection=full` (x86) +
`-Werror=format-security`, full RELRO + `BIND_NOW`, and `-fPIE/-pie` for the
executable. Verified on the produced ELFs (PIE, `BIND_NOW`, GNU_RELRO);
the KRunner module intentionally stays PIC (a `-fPIE` MODULE does not link).

---

## 3. What was audited and found already solid

Verified during this pass (no action needed) — acknowledging the prior
hardening rounds:

- **D-Bus read/control split** with per-client method scoping, same-UID
  checks, token-bucket rate limit, 256-char query cap, sensitive entries
  never disclosed, static error strings only.
- **SQL:** every user-controlled value bound; FTS terms double-quoted with
  quote-doubling; LIKE escaped with `ESCAPE '\'`; keyset pagination; regex
  search bounded (rows, subject, 150 ms budget); expire wildcards escaped.
- **Parser hardening:** CopyQ `.cpq` bounded readers (no raw
  `QDataStream >>`), two-layer zip-bomb guard, JSON import caps everywhere,
  `clampedJsonInt64` (no UB on doubles), CSV formula-injection guard, HTML
  export escaped, image-folder export `NewOnly` + safe names.
- **Sensitive-data lifecycle:** bounded fail-closed detector (Luhn, budgets,
  truncation ⇒ sensitive), Exclude/Mark/Redact modes applied to text
  derived from HTML too, custom patterns capped (32 × 200 chars, budgets),
  per-app ignore before any policy, capture-type filters, dedup gate.
- **Files:** DB/-wal/-shm 0700 dir + 0600 lockdown, settings 0600,
  `secure_delete=ON`, WAL + `synchronous=NORMAL`, export/backup destination
  trust checks, `ThemeFileAccess` single-open verified parse (O_NOFOLLOW +
  fstat + canonical prefix), script sandbox (clean QJSEngine, watchdog,
  hash-pinned allowlist, 0700 dir), `QImageReader` 64 MB allocation limit,
  Wayland offer caps (5 MiB, 256 MIME types, 16 Mpixel pre+post decode).
- **No network surface** (`QNetworkAccessManager`, sockets, `system()`,
  `popen()` all absent); the only listener is the owner-only
  `QLocalServer` with `SO_PEERCRED` + nonce handshake.
- **Logs:** no clipboard content in any `qDebug`/`qWarning`; DB log lines
  print only the file name; crash reports redacted and 0600.
- **Dependencies:** vendored Wayland protocol XML pinned by SHA-256 and
  verified at configure time; AppImage tooling digest-pinned upstream.

## 4. Static & dynamic analysis results

- **clang-tidy 19.1.7** (`.clang-tidy` preset, report-only): 1 668 findings,
  99% stylistic (`misc-include-cleaner` 1 218, const-correctness 127,
  swappable parameters 50). **Zero memory-safety findings** (no
  use-after-move/dangling/uninitialized/analyzer bugs). The
  narrowing/widening warnings are pre-existing Qt idioms on small constant
  values; left as-is per the project's report-only policy.
- **ASan + UBSan** (`RelWithDebInfo`, full suite): **46/46 green**, no
  sanitizer findings (one Qt-internal `QScroller::grabGesture` exit-time
  leak suppressed per the documented third-party policy in
  `scripts/lsan.supp` — no egoboard frame in the stack).
- **Project static sweeps:** `check-qsqldatabase`, `check-sqlcipher`,
  `check-tr`, `check-designtokens` — PASS.
- **Feature matrix:** main build has SQLCIPHER, KRUNNER, XTEST, PIPEWIRE,
  ZIP_BACKUPS enabled; the `-DEGOBOARD_USE_SQLCIPHER=OFF` fallback build
  compiles and passes `--smoke`.
- **`--bench=100000`:** every p95 within budget; see §6 for the one
  non-timing bench assertion (pre-existing, under investigation).

## 5. Verification gate (all green)

- Clean Release build (GCC 14.2, hardened flags): **ctest 46/46**, `--smoke` OK.
- ASan/UBSan build: **ctest 46/46**.
- No-SQLCipher build: builds + `--smoke` OK.
- SQLCipher round trip against the real library: encrypt → reopen+unlock →
  wrong-key refused → rotate → decrypt → plaintext header verified.

## 6. Residual risks & recommendations

1. **Trash-before-lock window (accepted):** deleted entries remain on disk
   from deletion until the next lock/quit/open for undo. Shortening the
   1 h retention further trades against crash-session recovery; the lock
   purge is the balanced boundary.
2. **Backups are plaintext ZIPs by design.** Even with encryption on, a
   backup extracts a plaintext database (0600, but plaintext on disk, and
   the default folder `~/Documents/egoboard-backups` is often cloud-synced).
   Recommendation: optional AES-256 member encryption (libzip
   `ZIP_EM_AES_256`) or re-encrypting the payload under the KWallet key.
3. **`group import path matching failed` bench assertion (pre-existing on
   `main`):** a non-timing benchmark assertion fails on the 100k run. A
   pristine-`main` comparison build (`5a3c926`, same host) fails identically,
   so this is an upstream defect in the child-first group-merge fixture (or
   its expectation), not a regression from this branch; it reproduces at
   every bench size while every group-import ctest suite passes. All
   *timing* budgets pass on both builds. Recommend an upstream follow-up.
4. **PATH-resolved helper binaries** (`tesseract`, `xdotool`, `canberra`,
   journal tools): argv-form launches with sanitized arguments, but the
   binary itself resolves through a user-writable PATH (`~/.local/bin`).
   Same-UID threat model; could prefer system paths.
5. **X11 `_NET_WM_PID` attribution is spoofable** (client-settable property)
   and the X11 focus check before keystroke injection is check-then-act;
   inherent to X11. Wayland paths avoid both.
6. **D-Bus name squatting:** a same-UID process can own
   `org.egoboard.Egoboard` first and receive KRunner queries; now at least
   logged loudly. Fully fixing needs bus policy.
7. **Key material residency:** the SQLCipher key transits QString buffers
   (heap copies until process exit) despite wiping discipline at the
   boundaries — inherent to the Qt plumbing.
8. **`exportImages`/JSON exports into shared dirs** rely on the pre-commit
   0600 now applied to the *file*; the containing folder's permissions
   remain the user's choice (FAT-formatted targets cannot hold 0600).
9. **Not verified here (environment):** X11 end-to-end run (no xvfb),
  LayerShellQt integration (not packaged in the audit host), AppImage
  build/validate pipeline, TSan.

## 7. Branch contents

15 commits on `security/hardening` (31 files, +1 190/−158), each verified
with the full offscreen ctest suite before committing, per the repo's
verification gate. Commit list: `git log --oneline main..security/hardening`.
