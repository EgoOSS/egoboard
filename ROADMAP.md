# Egoboard — Roadmap

> Local-first clipboard history for KDE Plasma. Qt 6.8 + KF6 Widgets, local-only, MIT.
> Constraints (binding for all new work): Qt Widgets + KF6 only (no QML rewrite); no cloud/account/telemetry/network listeners; no bundled themes/icons (runtime-discovered, read-only); `egoboard_core` stays QtCore+Sql-only; additive data-safe migrations; parameterized SQL; Wayland-safe paste (notification/portal over injection); QPalette + contrast floors; keyboard-first AT + `Reduce motion`; every item ships with headless ctest + `--smoke` (+ `--bench` where data-scale) and a release-checklist row.
> Full history of this file: `git log -- ROADMAP.md`.

**Revision 2026-12-11 (P6-15 bench baseline):** `--bench` now reports p50/p95 per stage instead of one number: nine samples for the query stages (page 1, deep keyset paging, most-used, FTS, group tree, drag MIME), five insert chunks of the bulk load, three JSON/group exports, one sample for the mutating group import. Every stage is gated on p95 against its absolute budget. The fail-on-regression policy is live: `bench/baseline-100000.json` records the p50/p95 of the reference host (slowest of three recording runs), a bench run compares against it, and fails the gate (`OVER BUDGET OR REGRESSION`, exit 1) when a stage's p95 grows past `baseline × 1.25 + 50 ms` slack (2 ms floor for sub-resolution stages). `--bench-record-baseline` re-records, `--bench-baseline=<file>` points at another file; a missing or malformed baseline is reported, not silently ignored (a broken file fails the run). Negative-tested by shrinking the FTS baseline. Gate: build clean, ctest 40/40, `--smoke` OK, `--bench=100000` against the baseline OK.

**Revision 2026-12-11 (P5-14 consistency sweeps):** three convention sweeps are now scripted and run as ordinary `ctest` entries, so the same command that gates behaviour gates the conventions: `check-designtokens` (src/app/ui: no literal margins/spacing beyond zeros, no hex/numeric/`Qt::` color literals, no literal `rgb()` channels, no fixed pixel sizes), `check-tr` (user-visible text passed to a setter or widget/item constructor must go through `tr()`; symbols, key names and pure format strings are allowed, `// i18n:ignore` is the escape hatch), and `check-sqlcipher` (wallet access only in `EncryptionManager.cpp`, every `KWallet::` use inside an `EGOBOARD_HAVE_SQLCIPHER` guard with an `#else` fallback, no flag in `src/core`, `KF6::Wallet` linked only under the switch). `check-qsqldatabase` is wired as a test too. The sweeps found and this pass fixed four real i18n gaps (fallback tray tooltip, three `[JS] %1` script labels, the `— match: ` tooltip prefix); both scanners were negative-tested against an injected violation before landing. Gate: build clean, ctest 40/40, `--smoke` OK.

**Revision 2026-12-11 (groups panel pass):** the groups pane is tighter. Each row paints its name and its entry count as a separate right-aligned pill (`GroupCountDelegate`, `GroupTreeModel::NameRole`), so a long name elides instead of pushing the count out of a narrow drawer. The empty state is one short line plus one action, "Show all entries" hides while no group exists, and Edit/Delete are disabled until a group is selected. The overlay drawer now sizes from `DesignTokens::groupDrawerWidth` and follows the host window on every resize (it used to keep the width it got when the mode flipped), with a 24 px list strip kept visible and a 240 px floor. Gate: build clean, ctest 36/36, `--smoke` OK.

**Revision 2026-12-11 (UX pass 3):** four interaction gaps closed. The snippet editor now stacks its list above the form below `BreakpointNarrow` instead of squeezing both panes (`DesignTokens::snippetStackedLayoutForWidth`, G6). The quick-paste popup shows "No matching entries" instead of an empty box when a filter matches nothing. Two or more active filters get a single "Clear all" button next to the chips. Delete on a focused history list moves the selected entries to the trash (cheatsheet row added). Gate: build clean, ctest 36/36, `--smoke` OK.

**Revision 2026-12-11 (release 0.2.1):** version raised to 0.2.1 in CMake (`project VERSION`, `EGOBOARD_VERSION`) and in the AppImage script. AppImage `dist/Egoboard-0.2.1-x86_64.AppImage` built and validated: all packaging checks pass and the packaged `--smoke` returns 0.

**Revision 2026-12-11 (top bar toggles):** "Pinned only" and "Groups" moved out of the More menu back onto the toolbar, after the four primary actions, because both are list toggles users switch often. More now holds only audit, delete-listed, palette, snippets, transforms, tour and clear.

**Revision 2026-12-11 (UX minimal pass):** the header is calmer: the duplicate Filters dropdown (a checkable button that also opened a combo menu) is gone, so the button now only shows and hides the filter row; saved searches became an icon-only button so the search field stays the single focus of the row; the toolbar groups Paste/Copy/Pin/Delete + More on the left with Settings alone on the right, and vertical spacing between the header, chips, timeline and list is tighter. Copy-only now reads "Copy", and the primary actions carry shortcut/purpose tooltips.

**Revision 2026-12-11:** Minimal, search-first shell: the filter combo row is collapsed behind the always-visible "Filters" toggle (chips still carry active filter state), the toolbar keeps only Paste/Copy/Pin/Delete + Settings and moves nine secondary actions into a "More" menu at every width, and the quick-paste popup lost its title row. The More button is now added visible — a toolbar widget inserted hidden was never laid out, so the overflow menu was unreachable off Wide. Gate: build clean, ctest 36/36 (43.63 s), `--smoke` OK.

**Revision 2026-12-10:** Backup restore now rejects fallback-bundle manifests that declare settings/history payloads beyond their tighter format limits before hashing or reading those files; regression coverage confirms oversized metadata is rejected without changing history. Full gate: build clean, ctest 36/36 (74.75 s), `--smoke` OK, database-handle audit PASS.

**Revision 2026-12-04:** Security follow-up audit delivered the CSV formula-injection guard in the CSV export (user-data columns neutralized; numeric prefixes preserved) plus hermetic timeline-test day anchoring (midnight-window flake fixed). Manual compositor and SQLCipher validation remains blocked.

**Revision 2026-12-04 (P5-13 seam coverage):** `IClipboardStorage` fake delivered (`tests/FakeClipboardStorage.h`, in-memory mirror of the documented dedup/summary/pagination contract); `tst_listmodel` gained two fake-driven slots (`fakeSeamPaginationAndFiltering`, `fakeSeamDedupAndLiveUpdates`) so the list model runs against the interface alone, not the concrete `StorageManager`. Composition-root wiring re-measured at 366 lines — still below the 400–500 split trigger, no split. Full gate green (36/36 + `--smoke`; new slots ASan-clean).

**Status:** `v0.2.1` · Last updated 2026-12-11.

## Shipped

History core (SQLite+WAL dedup, keyset paging, FTS5 + field/regex/OR/NOT filters, saved searches, tags, sort modes), capture (text/HTML/image/files, X11/Wayland trackers, data-control, layer-shell, pause/lock awareness), organize/paste (pins, nested groups, timeline, shortcuts, paste-as, portal/notification fallback), enrichment (OCR, code/link/color previews, 17 transforms + JS sandbox, snippets, KRunner/D-Bus, palette, tray, screencast blur), privacy/durability (sensitive detect/mark/redact/exclude, SQLCipher+KWallet, expiry/quota, trash undo, JSON/Markdown/CSV/HTML/image exports, JSON/Klipper/CopyQ imports, ZIP backups + restore, integrity check, redacted crash reports), responsive themed shell (R0–R6, P2-A–C), security hardening pass (D-Bus control split + allowlist, capture dedup gate, theme TOCTOU, script trust boundary, snippet/transform caps, single-instance transport, Wayland-XML pins, AppImage provenance).

Phase evidence: P0 (R4/R5/R6/U10 tail) ✅ 2026-09-23; P1 docs/packaging/data-safety/privacy/coverage ✅ 2026-09-23; P2-A dashboard ✅ 2026-09-25; P2-B `.zip` ◐ (implementation complete; milestone validation manual, pending); P2-C CopyQ import ✅ 2026-10-16; P2 docs ✅ 2026-10-22; P3-4…8 correctness ✅ (gates recorded 2026-11-23); P4-9 sanitizers ✅ 2026-11-23; P4-10 capture/paste reliability ✅ 2026-11-23 (gates 2026-12-01); P4-11 threads/lifecycle ✅ 2026-11-29 (sanitizer re-runs 2026-12-01); P4-12 probe honesty ◐ (implementation complete 2026-12-01; manual X11/Plasma rows pending).

Gates at last record (2026-12-01, Qt 6.8 + KF6 host): build clean (zero `-Wall -Wextra -Wpedantic` warnings), `ctest` 36/36 (37.9 s), `--smoke` OK, ASan+UBSan 36/36 + `--smoke`, TSan 35/35 (`tst_backupservice` disabled for the libtsan thread-registry CHECK) + `--smoke`, `check-qsqldatabase.sh` PASS, `--bench` budgets held.

## Open work (delivery order)

1. **P2-B milestone validation (manual, host-blocked)** — current-host `tst_backupservice` passed (1/1, 6.15 s), covering ZIP round-trip/overwrite, cancellation cleanup, corrupt-archive rejection, and 50k-entry backup/restore. Still needed: logged-in Plasma X11 backup/restore, Plasma Wayland UI flow, and SQLCipher encrypted-backup preservation. This session is Plasma Wayland, `pkg-config sqlcipher` is absent (`EGOBOARD_USE_SQLCIPHER=OFF`), and KWin rejects the virtual-keyboard/screenshot protocols used to drive the UI.
2. **P4-12 manual rows (manual, host-blocked)** — X11 + Plasma Wayland checklist rows per item; a GNOME/Mutter run for the data-control warning. Compositor-dependent behavior stays manual per `docs/release-checklist.md`.
3. **P5-13 composition-root split** — preflight (2026-12-01, re-measured 2026-12-04): `ApplicationContext` constructor + `start()` wiring is 366 lines, below the 400–500-line split trigger, so no root extraction is warranted yet. Seam-coverage acceptance closed 2026-12-04: tests exercise both seams with fakes (`IActiveWindowTracker` fakes in `tst_clipboardwatcher`/`tst_datacontrol`; `IClipboardStorage` fake in `tst_listmodel` via `tests/FakeClipboardStorage.h`). Re-measure before any future split into `PlatformServicesFactory` + `UiWiring`; keep dependencies acyclic and behavior unchanged.
4. ~~**P5-14 consistency sweeps** — delivered 2026-12-11: `scripts/check-designtokens.sh`, `scripts/check-tr.sh`, `scripts/check-sqlcipher.sh` plus `check-qsqldatabase.sh` wired as `ctest` entries (40/40); `scripts/test.sh` runs all four before the build. No theme-behavior change.~~
5. **P6-15 performance budgets** ◐ — p50/p95 baseline + fail-on-regression policy delivered 2026-12-11 (`bench/baseline-100000.json`, `--bench-record-baseline`, `--bench-baseline=<file>`, gate at p95 > baseline × 1.25 + 50 ms). Recorded p95 at 100k: insert 2770 ms per 20k chunk, page 1 1 ms, paging 10k rows 53 ms, most-used 2 ms, FTS 374 ms, JSON export 3447 ms, group tree 27 ms. Remaining: keyset O(1) proof at 500k/1M, real scroll FPS for `EntryDelegate` at tens of thousands, and `VACUUM`-never-blocks-GUI on a large DB. P8 consumes the recorded numbers.
6. **P7-16 UX tails** — G6 snippet-editor stacking delivered 2026-12-11; remaining: G10 fractional-scale + full touch/HiDPI validation; `GroupTreeModel` count-cache perf at narrow widths; tour/cheatsheet/`>commands` refreshed for zip/cpq. High-contrast + keyboard-first + pseudo-long German probes stay acceptance requirements.
7. **P7-17 discoverability** — effective-settings + subsystem-availability lines stay current for every flag/probe added in P2–P4; no new settings page without search-index + per-page-reset + responsive-scroll coverage.
8. **P8-18 release gate (repeated per release)** — clean build; 100% `ctest` + offscreen `--smoke`; `--bench=100000` at/above baseline; ASan/UBSan/TSan clean; manual X11 + Plasma Wayland smoke (paste sim, shortcuts, tray, dashboard, zip, cpq); SQLCipher-on and -off compile + smoke; AppImage builds + validates; desktop-entry/autostart + diagnostics sane.

Out of horizon (never-line): no semantic search, LAN-sync pairing, or browser companion without a fresh scoped proposal (privacy/compat/dep/migration/perf review each); cloud/account/telemetry/AI-exfiltration/listeners never.

## Delivery ledger (one line each; detail in `git log`)

- 2026-12-11 — P6-15 (partial) bench baseline: per-stage p50/p95 sampling (query stages 9 samples, insert 5 chunks, exports 3), p95 budget gate, `bench/baseline-100000.json` + `--bench-record-baseline` / `--bench-baseline` with a 1.25× + 50 ms fail-on-regression policy; negative-tested, baseline compare green.
- 2026-12-11 — P5-14 consistency sweeps: `check-designtokens` / `check-tr` / `check-sqlcipher` scripts added and wired into `ctest` together with `check-qsqldatabase` (40/40, 38.4 s); scanners negative-tested with an injected violation; fixed the untranslated fallback tray tooltip, three `[JS] %1` script labels and the `— match: ` tooltip prefix. `--smoke` OK.

- 2026-12-11 — Groups panel pass: right-aligned count pill per group row (`NameRole` + delegate), tightened empty state, "Show all entries" hidden while empty, Edit/Delete disabled without a selection, and the overlay drawer width now follows the host window through `DesignTokens::groupDrawerWidth` (240 px floor, 24 px list gutter). Gate green (build, ctest 36/36, `--smoke`).
- 2026-12-11 — UX pass 3: snippet editor stacks vertically under narrow widths (G6), quick-paste "No matching entries" state, "Clear all" button for two or more filter chips, Delete on a focused history list trashes the selection (cheatsheet row). Gate green (build, ctest 36/36, `--smoke`).
- 2026-12-11 — UX minimal pass: one behaviour per header control (Filters toggles only; the duplicate combo menu is removed), icon-only saved-searches button, primary toolbar group left + Settings right, tighter vertical rhythm, clearer action labels and tooltips. Gate green (build, ctest 36/36, `--smoke`).
- 2026-12-11 — Minimal search-first UI pass: collapsible filter row behind the Filters toggle, four primary toolbar actions plus Settings with a working More overflow menu, title-less quick-paste popup; the hidden-at-creation toolbar widget bug that made the overflow unreachable is fixed. Gate green (36/36 + `--smoke`).
- 2026-12-10 — Backup restore rejects fallback-bundle manifests declaring settings over 8 MiB or JSON history over 100 MiB before file hashing; regression test confirms oversized metadata leaves current history untouched. Full gate green: build clean, ctest 36/36 (74.75 s), `--smoke` OK, database-handle audit PASS.
- 2026-12-04 — P5-13 seam coverage: in-memory `IClipboardStorage` fake (`tests/FakeClipboardStorage.h`) + two fake-driven `tst_listmodel` slots (keyset pagination/filtering per sort mode, dedup contract incl. forward-only timestamps/pin preservation/payload-less blob guard, live splice/touch/remove/reset signals); composition-root wiring re-measured at 366 lines; gate green (36/36 + `--smoke`, touched test ASan-clean).
- 2026-12-04 — Security follow-up: CSV export neutralizes formula-injection prefixes (`=`/`@`, `+`/`-` before a non-digit, tab) in the clipboard-derived columns with a leading space; numeric prefixes survive verbatim; full gate green (36/36 + `--smoke`); timeline keyboard/AT fixtures anchored at local noon so they no longer flake in the 00:00–01:00 window.
- 2026-12-01 — P5-13 preflight: constructor/start wiring measures 366 lines (below the split trigger); tracker fakes are present, `IClipboardStorage` fake coverage remains open.
- 2026-12-01 — P2-B host preflight: `ctest --test-dir build --output-on-failure -R '^tst_backupservice$'` passed 1/1 (6.15 s); logged-in Plasma X11, Plasma Wayland UI driving, and SQLCipher/KWallet encrypted-backup rows remain unverified on this host.
- 2026-12-01 — P4-10/P4-11 gate close-out: `ctest` 36/36 + `--smoke` recorded; sanitizer re-runs green (ASan+UBSan 36/36, TSan 35/35, zero egoboard findings); sanitizer ctest made hermetic (`QT_QPA_PLATFORM=offscreen` pin + `scripts/lsan.supp`, third-party frames only, negative self-test verified).
- 2026-12-01 — P4-12 probe honesty + docs: `LayerShellHelper::isAvailable` requires compositor-advertised `zwlr_layer_shell_v1`; data-control diagnostics via pure `describeStatus()`; stale-lock-after-SIGKILL proven; theme fingerprint window + sibling churn pinned; screencast limits in `docs/release-checklist.md`. Manual rows pending.
- 2026-11-29 — Security hardening pass (queue minus AppImage tail): D-Bus read/control split + allowlist, shared `CaptureGate` dedup gate, theme TOCTOU via `ThemeFileAccess`, `SystemThemeWatcher` fingerprint + rate-limit + validation, script-actions trust boundary, snippet/transform caps, X11 paste focus check, `SingleInstanceGuard` transport, Wayland-XML SHA-256 pins, `CrashReport` extraLogs redaction, AppImage provenance steps; 18 new test slots.
- 2026-11-29 — P4-11 background-thread & lifecycle fixes: async `KWinCursorTracker`, bounded `OcrWorker` queue, shared `ScriptActionManager` watchdog, async `CrashReport` probes, `BackupService` busy-queue/key-rotation/generation-cancel, guarded `ExpireScheduler`, cached sensitive/ignored patterns, `SingleInstanceGuard` uid identity + lock-only degrade, live pause-on-lock, temp-PNG tracking, zeroed key material; 5 new test slots.
- 2026-11-23 — P4-10 capture/paste reliability: single `dispatchSelection` path + capped `wl_seat` retries, `PortalPaster` restart recovery + denied/timeout hints, real-injection-only `pasted(id)`, `pasteMethodForPlatform` (fixed unreachable Wayland portal path), async KRunner queries with 5 s timeout, `HotkeyManager::registrationProblem` + live Settings label; 8 new test slots.
- 2026-11-23 — P4-9 sanitizer runs to green: in-tree `EGOBOARD_SANITIZE`/clang-tidy/`-Wpedantic`/`check-qsqldatabase.sh`/`tsan.supp`; ASan+UBSan 36/36 (fixed `TimelineStrip` accessible-event leak + 8 fixture teardowns), TSan 35/35 triaged to third-party false positives.
- 2026-11-23 — P3 gate close-out: build + `ctest` 36/36 + `--smoke` recorded; P3-4…7 flipped ✅.
- 2026-11-23 — `tst_backupservice` hermeticity (restore/roundtrip slots pin `lastBackupMs` themselves).
- 2026-11-22 — Tray SNI owner watch (`TrayController`, retroactively recorded).
- 2026-11-09 — P3-4/P3-5 acceptance close-out: `insertOrUpdate` payload-less guard, `assignEntry` integrity guard, blob/legacy-hash/OCR merge slots, nested-delete/dangling-assign/duplicate-assign/cyclic slots; SQL verified headlessly.
- 2026-10-26 — P3 correctness implementation: dedup no longer clobbers blobs, fresh INSERTs carry `ocr_text`, legacy-hash rows merge, trash-restore preserves metadata, nestable `deleteGroup` savepoint, `moveGroup` validation, orphan/cyclic visibility, honest caps/regex/bounds reporting.
- 2026-10-22 — P2 docs close-out (README/usage/build/checklist match shipped set); group-tree/export/import/history-row micro-optimization (50k export 1.40 s, 10k groups 16 ms, all budgets held).
- 2026-10-16 — P2-C CopyQ `.cpq` import (v1–v4 QtCore-only parser, hash-dedup merge, encrypted refusal; 5 slots; 10k < 5 s); P2-B `.zip` backups implementation complete (ZIP + multi-file fallback, atomic write, manifest-validated restore; Xvfb Plasma X11 flow verified; SIGSEGV progress-dialog fix).
- 2026-09-25 — P2-A dashboard (read-only aggregates, `DashboardPanel` in Settings ▸ Usage, `>dashboard`, QPainter fallback; 9 slots); Settings Normal/Advanced + About + sidebar fixes.
- 2026-09-23 — P1 docs + packaging tests + checklist; R6 (portal paste, screencast blur, KRunner categories); accessibility touch + pseudo-long; U10 timeline/groups/narrow; U15 tour/cheatsheet/keys; U14 responsive/search/reset/profiles/portability.
- 2026-09-20–23 — R0–R3 foundations/shell/list/popups; U11 undo + cancel/progress; U12 motion; U13 empty/error states; U16 capture sound/notification; U17 image export; U18 tray; U19 thread hardening; U20 crash reports.

## Open tails (manual verification, verbatim)

- Best-effort screencast limits: absence of a recognizable node reads as inactive; positive case needs a manual Plasma Wayland check.
- The live portal handshake itself needs a compositor (manual Plasma Wayland check).
- Compositor-dependent behavior stays manual per `docs/release-checklist.md`.
- G10 fractional-scale + full touch/HiDPI validation.

## Quality gates (every batch)

`cmake --build build && ctest --test-dir build --output-on-failure && QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke` (ctest includes the four source sweeps: `check-designtokens`, `check-tr`, `check-sqlcipher`, `check-qsqldatabase`), plus `--bench` budgets where data-scale (`--bench=100000` also gates p95 against `bench/baseline-100000.json`), sanitizer suites (`build-asan`/`build-tsan`, hermetic: `QT_QPA_PLATFORM=offscreen` + `scripts/lsan.supp`/`scripts/tsan.supp`), and `check-qsqldatabase.sh`. New/changed widgets get offscreen tests (geometry at 600/800/1366 px, contrast over installed schemes, no fixed-pixel regressions). Boundary check: no `QtWidgets`/`KF6` in `src/core`; feature flags in `SettingsManager` with `changed()` → live UI reaction → diagnostics entry.

## Guiding principles

1. Local-first, private by default. No telemetry, no network.
2. Performance is a feature — instant at 50k+ entries.
3. No core pollution — `egoboard_core` stays GUI-free.
4. Wayland parity — notification/portal over injection.
5. QPalette over stylesheets; theme-safe on every installed scheme.
6. Accessible by default — keyboard-first, screen-reader names, `Reduce motion` respected.

## Non-goals

- No QML/Electron rewrite — Qt Widgets + KF6 stays.
- No cloud, no account, no telemetry, no AI exfiltration.
- No bundled themes/icons — runtime-discovered, read-only.
- No vacuum/DB work on the GUI thread; no hardcoded paths (`QStandardPaths` + `SettingsManager`).

Last updated: 2026-12-11.
