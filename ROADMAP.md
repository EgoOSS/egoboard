# Egoboard — Roadmap

> Local-first clipboard history for KDE Plasma. Qt 6.8 + KF6 Widgets, local-only, MIT.
> Constraints (binding for all new work): Qt Widgets + KF6 only (no QML rewrite); no cloud/account/telemetry/network listeners; no bundled themes/icons (runtime-discovered, read-only); `egoboard_core` stays QtCore+Sql-only; additive data-safe migrations; parameterized SQL; Wayland-safe paste (notification/portal over injection); QPalette + contrast floors; keyboard-first AT + `Reduce motion`; every item ships with headless ctest + `--smoke` (+ `--bench` where data-scale) and a release-checklist row.
> Full history of this file: `git log -- ROADMAP.md`.

**Revision 2026-12-12 (P7-16 deep drawer keyboard coverage):** Expanded `groupsOverlayDrawerFloats` to a three-level tree with a long group name; arrow-key navigation now verifies `groupSelected` emits the child and grandchild IDs, and live count updates plus rendered repaint are checked at depth three in the 240 px drawer. Focused `tst_uidesign` passed at default scale and at 125%/150%; `./scripts/test.sh` passed (`100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`). Wayland compositor, touch-device, visual, and high-contrast desktop acceptance remain open; this session has no `cua-driver` or `peekaboo`.

**Revision 2026-12-12 (P9-29–P9-31 platform, settings and preview plan):** Set Wayland-first priority for upcoming UX work while preserving existing X11 behavior and deferring X11-specific manual parity checks to a later follow-up. Added plan-only milestones for a no-horizontal-scroll settings layout with a dedicated Appearance section and evaluated preference ideas, a default-on plain-text-only entry preview mode, and the deferred X11 review. No implementation or test run is claimed.

**Revision 2026-12-12 (P7-16 selected-count contrast and keyboard coverage):** selected group counts now preserve `HighlightedText` when it meets the 4.5:1 floor and adjust it against `Highlight` otherwise; a regression check exposed and fixed the Breeze Classic contrast failure. `tst_uidesign` checks idle and selected count contrast across installed schemes, group-tree accessible metadata and arrow-key navigation, and maps the rendered count region through the screenshot device-pixel ratio. Full gate passed: 40/40 tests and `egoboard smoke test: OK`; focused `tst_uidesign` passed at 125% and 150%. X11/Wayland compositor, touch hardware, and visual acceptance remain manual.

**Revision 2026-12-12 (P7-16 group-count contrast):** idle group-count text now gets a 4.5:1 contrast check against the composited translucent highlight over both Base and AlternateBase; selected rows continue to use `HighlightedText`. `cmake --build build --parallel` passed. Automated and desktop contrast acceptance were not run.

**Revision 2026-12-12 (P7-16 narrow-drawer count space):** overlay mode now uses `DesignTokens::SpaceL` tree indentation to preserve horizontal room for nested group names and counts; normal dock mode restores the style's original indentation. `cmake --build build --parallel` passed. Tests and compositor acceptance were not run.

**Revision 2026-12-12 (P7-16 group-tree keyboard access):** the groups drawer tree now exposes a translated accessible name and keyboard navigation guidance; the high-contrast checklist includes the drawer. `cmake --build build --parallel` passed. Tests and desktop acceptance were not run.

**Revision 2026-12-12 (P7-16 narrow-drawer count rendering):** `tst_uidesign::groupsOverlayDrawerFloats` now compares actual viewport renders after a nested group's count changes from 1 to 2 at the 240 px drawer floor, asserting pixels change in the right-side count region while the expanded tree remains reset-free. Focused `tst_uidesign` passed 1/1. This proves offscreen repaint visibility, not real-compositor legibility or touch behavior.

**Revision 2026-12-12 (P7-16 group-drawer touch scrolling):** `GroupsDock` now registers the shared touch-scroll gesture on the group-tree viewport, enabling swipe scrolling while retaining mouse drag-and-drop. `tst_uidesign::groupsOverlayDrawerFloats` verifies the scroller and drag settings. `./scripts/test.sh` passed (`100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`); `git diff --check` passed. Compositor, touch-device, and visual acceptance remain open.

**Revision 2026-12-12 (P7-16 narrow-drawer count updates):** `tst_uidesign::groupsOverlayDrawerFloats` now exercises live assignment/removal in an expanded nested group tree at the drawer's 240 px floor, verifying row-level count updates without model resets or collapsing the hierarchy. Focused `tst_uidesign` passed 1/1 (5.36 s), including reruns at scale factors 1.25 and 1.5 (1/1 each); `./scripts/test.sh` passed (`100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`). X11/Wayland scale, real touch, and visual acceptance remain manual.

**Revision 2026-12-12 (P9 trust/accessibility audit):** Appended P9-27 and P9-28 from repository review of bounded privacy/search behavior, retention parsing, live preview blur, keyboard access and contrast. These are plan-only follow-ups; prior milestone text is preserved verbatim.

**Revision 2026-12-12 (P2-B encryption-state guard coverage):** Added a hermetic backup regression test that rejects a plaintext payload marked encrypted by its manifest and verifies the existing target history survives. Focused `tst_backupservice` passed 1/1 (7.14 s); `./scripts/test.sh` passed (`100% tests passed, 0 tests failed out of 40`; smoke OK). SQLCipher backup preservation and interactive desktop checks remain unverified on this Plasma Wayland host.

**Revision 2026-12-12 (P9 UX design backlog):** Added plan-only milestones P9-19–P9-26, ordered from consented usability research through interaction design, accessibility, visual consistency, responsive layouts, onboarding, perceived performance and privacy-preserving feedback. Existing milestones remain unchanged; no product behavior, research sessions or desktop validation is claimed.

**Revision 2026-12-12 (P7-17 diagnostics):** Settings ▸ Diagnostics now formats effective capture, privacy, OCR, automatic-backup and portal settings plus FTS, ZIP/database-snapshot, portal and PipeWire build-support status through a pure helper. OCR language is capped and single-line sanitized; `tst_uidesign` covers settings, availability branches, fallbacks and report-line injection. `./scripts/test.sh` passed (`100% tests passed, 0 tests failed out of 40`; smoke OK). Live desktop parity remains an explicit release-checklist action and is not claimed here.

**Revision 2026-12-12 (P7-16 count-update cache):** `GroupTreeModel` now resolves group IDs through a non-owning node hash, taking `membershipCountChanged` target lookup from a recursive tree walk to O(1). `tst_grouptreemodel` covers 256 siblings, a nested child count update, the exact `dataChanged` target, and cache invalidation on rebuild. Verified: `./scripts/test.sh` (40/40; smoke OK); `--bench=100000` passed all 14 stages, including group-tree rebuild p95 18 ms (17 ms baseline; 67 ms limit). No direct narrow-drawer UI timing is claimed; that remains a manual release check.

**Revision 2026-12-12 (P7-16 portability discoverability):** the first-run tour, keyboard cheatsheet, and `>` command catalog now point to Settings ▸ Storage for ZIP/multi-file backups and unencrypted CopyQ `.cpq` imports; the tour calls out that backups include sensitive entries. Added the P7-16 fractional-scale, touch, narrow-drawer, high-contrast, and keyboard-only release matrix. Verified: `./scripts/test.sh` built cleanly, `100% tests passed, 0 tests failed out of 40`, `egoboard smoke test: OK`; `tst_uidesign` also passed with `QT_SCALE_FACTOR=1.25` and `1.5`. No direct import/restore palette action was added: those flows retain their preview and overwrite safeguards in Settings ▸ Storage. The later count-update cache addresses model lookup cost; real compositor/touch checks and direct narrow-drawer responsiveness measurement remain open.

**Revision 2026-12-12 (P6-15 1M benchmark):** `QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=1000000` completed with `egoboard benchmark: OK`; all absolute stage budgets passed. Key p95: insert 48,900 ms; paging 10k 36 ms; keyset 1 ms at rows 200 / 500,000 / 999,800; depth proof 681 μs (deepest 702 μs vs 20,702 μs limit); page during VACUUM 17 ms while serving 7,051 pages in 27.829 s; FTS 3,762 ms; JSON export 39,560 ms. No 1M baseline existed, so no baseline comparison was made. The 447,537,152-byte scratch database was removed after the run.

**Revision 2026-12-12 (P2-B validation preflight):** Focused `tst_backupservice` passes 1/1 (12.31 s); full `./scripts/test.sh` passes the build, `100% tests passed, 0 tests failed out of 40`, and `egoboard smoke test: OK`. This pass did not claim manual validation: the active session is Plasma Wayland with no separate Plasma X11 session, `EGOBOARD_USE_SQLCIPHER=OFF`, and the running packaged app/user profile was left untouched. P2-B remains open for the manual X11, Wayland UI, and SQLCipher backup-preservation rows.

**Revision 2026-12-11 (AppImage supply-chain hardening):** the validator now passes assertions as argv instead of evaluating caller-controlled path text; a crafted existing filename regression test proved the old `eval` ran shell commands. AppImage packaging pins appimagetool 1.9.1 and Type-2 runtime 20251108 by architecture-specific SHA-256, verifies cached/custom/downloaded files before use, rejects unsafe staging roots, avoids interpolating AppDir into Python source, scans the complete AppDir before assembly, and makes release scanning/signing fail closed. Docs specify the release invocation and clean-host verification. Gate: `bash -n` and `git diff --check` pass; packaging tests 6/6; `./scripts/test.sh` passes with `100% tests passed, 0 tests failed out of 40` and `egoboard smoke test: OK`.

**Revision 2026-12-11 (hardening audit pass):** a fresh full-tree audit (D-Bus adaptor, script sandbox, single-instance transport, backup archive restore, ELF/crash-report parsing, KWin cursor tracker, OCR subprocess, search/FTS builder, settings normalization, temp-file handling) confirmed the earlier hardening passes hold, and closed four residual gaps. *CopyQ decompression bomb*: both `qUncompress` sites in the `.cpq` importer now validate the qCompress 4-byte expected-size header against a 32 MiB cap before expanding, so a small compressed payload cannot announce gigabytes (negative-tested by a crafted bomb `.cpq`). *Inert fortify by default*: `CMAKE_BUILD_TYPE` now defaults to Release when unset — a bare `cmake -S . -B build` previously got `-O0`, where glibc's `_FORTIFY_SOURCE=3` silently does nothing. *Scratch-dir TOCTOU*: `prepareScratchDir` re-verifies symlink/ownership after `mkpath`, closing the check-vs-create race the old comment only acknowledged. *Probe hygiene*: timed-out `tesseract`/`kwin --version` probes are killed instead of left running; a duplicated `Version.h` include is gone. Gate: build clean, ctest 40/40, `--smoke` OK.

**Revision 2026-12-11 (P6-15 scale proofs):** two stages now prove the scale claims instead of trusting a generous budget. *Keyset depth invariance* parks a cursor at the top, the middle and the last full page of the history and fetches one page from each (9 samples, microseconds); the gate fails when the deepest p95 exceeds 4× the top p95 plus 20 ms, so an OFFSET-style scan fails at any machine speed. *Page during VACUUM* starts `VacuumWorker` on its own thread and pages the GUI connection meanwhile; the worst page is gated at 1 s and the run fails when VACUUM did not finish or the row count changed. The bench ceiling rose to 1,000,000 entries, the FTS budget now scales with the corpus (500 ms at 100k), and `bench/baseline-500000.json` records the 500k reference run. Measured: keyset page p95 1–2 ms at rows 200 / 250,000 / 499,800 (deepest 1.5 ms vs top 0.8 ms), VACUUM 1.7 s with 462 pages served and a 3 ms worst page, FTS 1.43 s at 500k, export 16.7 s at 500k. Gate: build clean, ctest 40/40, `--smoke` OK, `--bench=100000` 14/14 stages against the baseline OK, `--bench=500000` OK.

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

**Status:** `v0.2.1` · Last updated: 2026-12-12 (P2-B encryption-state coverage added; manual validation remains open).

## Shipped

History core (SQLite+WAL dedup, keyset paging, FTS5 + field/regex/OR/NOT filters, saved searches, tags, sort modes), capture (text/HTML/image/files, X11/Wayland trackers, data-control, layer-shell, pause/lock awareness), organize/paste (pins, nested groups, timeline, shortcuts, paste-as, portal/notification fallback), enrichment (OCR, code/link/color previews, 17 transforms + JS sandbox, snippets, KRunner/D-Bus, palette, tray, screencast blur), privacy/durability (sensitive detect/mark/redact/exclude, SQLCipher+KWallet, expiry/quota, trash undo, JSON/Markdown/CSV/HTML/image exports, JSON/Klipper/CopyQ imports, ZIP backups + restore, integrity check, redacted crash reports), responsive themed shell (R0–R6, P2-A–C), security hardening pass (D-Bus control split + allowlist, capture dedup gate, theme TOCTOU, script trust boundary, snippet/transform caps, single-instance transport, Wayland-XML pins, AppImage provenance).

Phase evidence: P0 (R4/R5/R6/U10 tail) ✅ 2026-09-23; P1 docs/packaging/data-safety/privacy/coverage ✅ 2026-09-23; P2-A dashboard ✅ 2026-09-25; P2-B `.zip` ◐ (implementation complete; milestone validation manual, pending); P2-C CopyQ import ✅ 2026-10-16; P2 docs ✅ 2026-10-22; P3-4…8 correctness ✅ (gates recorded 2026-11-23); P4-9 sanitizers ✅ 2026-11-23; P4-10 capture/paste reliability ✅ 2026-11-23 (gates 2026-12-01); P4-11 threads/lifecycle ✅ 2026-11-29 (sanitizer re-runs 2026-12-01); P4-12 probe honesty ◐ (implementation complete 2026-12-01; Wayland/GNOME manual rows pending, X11 row deferred to P9-31); P7-16 UX tails ◐ (narrow-drawer behavior, contrast, accessible metadata, and three-level keyboard/count regression coverage delivered 2026-12-12; Wayland compositor/touch acceptance pending, X11 row deferred to P9-31); P7-17 diagnostics ✅ 2026-12-12.

Gates at last record (2026-12-01, Qt 6.8 + KF6 host): build clean (zero `-Wall -Wextra -Wpedantic` warnings), `ctest` 36/36 (37.9 s), `--smoke` OK, ASan+UBSan 36/36 + `--smoke`, TSan 35/35 (`tst_backupservice` disabled for the libtsan thread-registry CHECK) + `--smoke`, `check-qsqldatabase.sh` PASS, `--bench` budgets held.

## Open work (delivery order)

1. **P2-B milestone validation (manual, host-blocked)** — current automated evidence (2026-12-12): `tst_backupservice` passed 1/1 after adding encryption-state mismatch coverage (7.14 s); `./scripts/test.sh` passed with `100% tests passed, 0 tests failed out of 40` and `egoboard smoke test: OK`. Coverage includes ZIP/fallback round-trip and overwrite, cancel cleanup, corrupt/hostile-archive rejection, encryption-state mismatch rejection without changing target history, and 50k-entry backup/restore. Still needed now: Plasma Wayland UI flow and SQLCipher encrypted-backup preservation. The logged-in Plasma X11 backup/restore row remains open and is deferred to P9-31. This host is currently Plasma Wayland (Xwayland `:0` is not a separate Plasma X11 session); `pkg-config sqlcipher` is unavailable and `EGOBOARD_USE_SQLCIPHER=OFF`. No local desktop automation driver is installed, so the UI flow was not run. The running packaged app and real user profile were left untouched; no manual UI result is claimed.
2. **P4-12 manual rows (manual, host-blocked)** — complete the Plasma Wayland and GNOME/Mutter data-control warning rows in the current pass; defer the X11-specific manual row to P9-31. Compositor-dependent behavior stays manual per `docs/release-checklist.md`.
3. **P5-13 composition-root split** — preflight (2026-12-01, re-measured 2026-12-04): `ApplicationContext` constructor + `start()` wiring is 366 lines, below the 400–500-line split trigger, so no root extraction is warranted yet. Seam-coverage acceptance closed 2026-12-04: tests exercise both seams with fakes (`IActiveWindowTracker` fakes in `tst_clipboardwatcher`/`tst_datacontrol`; `IClipboardStorage` fake in `tst_listmodel` via `tests/FakeClipboardStorage.h`). Re-measure before any future split into `PlatformServicesFactory` + `UiWiring`; keep dependencies acyclic and behavior unchanged.
4. ~~**P5-14 consistency sweeps** — delivered 2026-12-11: `scripts/check-designtokens.sh`, `scripts/check-tr.sh`, `scripts/check-sqlcipher.sh` plus `check-qsqldatabase.sh` wired as `ctest` entries (40/40); `scripts/test.sh` runs all four before the build. No theme-behavior change.~~
5. **P6-15 performance budgets** ◐ — p50/p95 baseline + fail-on-regression policy delivered 2026-12-11 (`bench/baseline-100000.json`, `--bench-record-baseline`, `--bench-baseline=<file>`, gate at p95 > baseline × 1.25 + 50 ms). Recorded p95 at 100k: insert 2770 ms per 20k chunk, page 1 1 ms, paging 10k rows 53 ms, most-used 2 ms, FTS 374 ms, JSON export 3447 ms, group tree 27 ms. Keyset O(1) proof delivered 2026-12-11: depth-invariance stage (top/middle/last page, 4× + 20 ms gate) and `bench/baseline-500000.json`; keyset page p95 stays 1–2 ms at row 499,800. `VACUUM`-never-blocks-GUI proof delivered 2026-12-11: worst page served during a worker-thread VACUUM is gated at 1 s (measured 3 ms at 500k, 462 pages served). Remaining: real scroll FPS for `EntryDelegate` at tens of thousands of rows (needs a compositor, so it stays a manual row in `docs/release-checklist.md`). The 1M benchmark ran 2026-12-12 and passed all absolute budgets: insert p95 48,900 ms, keyset p95 1 ms through row 999,800 (depth proof 681 μs; deepest 702 μs vs 20,702 μs limit), page during VACUUM worst 17 ms (7,051 pages served in 27.829 s), FTS p95 3,762 ms, JSON export p95 39,560 ms. No 1M baseline was recorded. P8 consumes the recorded numbers.
6. **P7-16 UX tails** ◐ ← next — G6 snippet-editor stacking and ZIP/CopyQ discoverability delivered; `GroupTreeModel` membership-count notifications use an O(1) node cache, and the group-tree viewport enables touch swipe scrolling while preserving mouse drag-and-drop. The groups tree exposes its accessible name and keyboard guidance; overlay mode uses tighter tree indentation to preserve horizontal room for nested counts and names, restoring the style default in dock mode. Idle count text meets a 4.5:1 contrast floor against the composited highlight over Base and AlternateBase; selected count text preserves `HighlightedText` when readable and adjusts it against `Highlight` when the role misses the floor. `tst_uidesign` checks count contrast across installed schemes, tree accessibility metadata, keyboard navigation and emitted group filters through three nested levels, drawer gesture setup, drag settings, live assignment/removal at the 240 px floor without reset/collapse, and a rendered count change in device-pixel coordinates. `./scripts/test.sh` passes (40/40 + smoke), and `--bench=100000` passes 14/14 stages with 10k group-tree rebuild p95 18 ms (17 ms baseline; 67 ms limit). Offscreen `tst_uidesign` passed at default scale and at 1.25/1.5. Remaining manual checks: Wayland fractional-scale and touch/HiDPI, real nested count legibility/responsiveness, and high-contrast keyboard-only acceptance. This Wayland session has no `cua-driver` or `peekaboo` installed, so no compositor, touch-device, or visual result is claimed; the corresponding X11-specific manual checks are deferred to P9-31.
7. ~~**P7-17 discoverability** — delivered 2026-12-12: Diagnostics reports effective P2–P4 capture/privacy/OCR/backup/portal values and FTS, backup-format, portal, and PipeWire build-support status via a tested pure formatter; future settings pages still require search-index, per-page-reset, and responsive-scroll coverage.~~
8. **P8-18 release gate (repeated per release)** — clean build; 100% `ctest` + offscreen `--smoke`; `--bench=100000` at/above baseline; ASan/UBSan/TSan clean; manual X11 + Plasma Wayland smoke (paste sim, shortcuts, tray, dashboard, zip, cpq); SQLCipher-on and -off compile + smoke; AppImage builds + validates with `EGOBOARD_RELEASE_BUILD=1`, pinned appimagetool/runtime, a clean AppDir scan, checksum and signature verification; desktop-entry/autostart + diagnostics sane.
9. **AppImage host reproducibility** — Qt/KF6 and build-tool packages remain distro-managed with no repository lockfile. Record a pinned container/image digest and package snapshot for releases; do not claim the host dependencies are locked by the source tree.
10. **P9-19–P9-26 UX/design sequence (planned)** — research-led improvements to task flows, accessibility, visual consistency, responsive layouts, onboarding, performance perception and privacy-preserving feedback; detailed objectives and acceptance criteria are appended below.
11. **P9-27 privacy and bounded-result truth (planned)** — reconcile per-entry storage limits with sensitive-data scan coverage across the existing X11/Wayland capture paths; make malformed retention rules fail safely; surface incomplete bounded regex searches; and apply privacy-blur changes to the active preview immediately. Prioritize Wayland manual acceptance; defer X11-specific manual validation to P9-31.
12. **P9-28 keyboard and contrast closure (planned)** — make existing shortcut-reference and transform-chain flows keyboard-operable, then verify secondary-text contrast across installed themes.
13. **P9-29–P9-31 settings, preview and platform follow-ups (planned)** — remove horizontal settings overflow and give Appearance its own sidebar section, add a default-on plain-text-only entry preview mode, then complete the deferred X11-specific compatibility review without removing existing support.

Out of horizon (never-line): no semantic search, LAN-sync pairing, or browser companion without a fresh scoped proposal (privacy/compat/dep/migration/perf review each); cloud/account/telemetry/AI-exfiltration/listeners never.

## Delivery ledger (one line each; detail in `git log`)

- 2026-12-12 — P7-16 deep drawer keyboard coverage: expanded the narrow-drawer regression to a three-level tree with a long group name, verified arrow-key selection emits the matching child/grandchild group IDs, and checked count updates plus repaint at depth three. Focused `tst_uidesign` passed at default, 125%, and 150%; `./scripts/test.sh`: `100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`. Wayland compositor, touch-device, visual and high-contrast desktop acceptance remain open; no desktop-control driver is installed.

- 2026-12-12 — P7-16 selected-count contrast and keyboard coverage: preserve `HighlightedText` when it meets the 4.5:1 floor and ensure contrast against `Highlight` otherwise (caught by the installed-scheme regression on Breeze Classic); test idle/selected count contrast, accessible group-tree metadata, arrow-key navigation, and device-pixel-aware count repaint coverage. `./scripts/test.sh`: `100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`. `tst_uidesign` passed at `QT_SCALE_FACTOR=1.25` and `1.5`. X11/Wayland compositor, touch hardware, and visual acceptance remain manual.

- 2026-12-12 — P7-16 group-count contrast: idle count text is checked against the actual translucent highlight composite on Base and AlternateBase with the existing 4.5:1 text floor; selected counts keep the palette's `HighlightedText`. Release checklist now calls out idle and selected counts. Build passed; automated and desktop contrast acceptance were not run.

- 2026-12-12 — P7-16 narrow-drawer count space: overlay mode uses `DesignTokens::SpaceL` indentation and restores the style default when docked, reserving more width for nested group names and counts. The release checklist now checks count visibility at each nested depth. Build passed; tests and compositor acceptance were not run.

- 2026-12-12 — P7-16 group-tree keyboard access: added a translated accessible name and keyboard navigation guidance to the group tree; included it in the high-contrast keyboard checklist. `cmake --build build --parallel` passed. Tests and compositor acceptance were not run.

- 2026-12-12 — P7-16 narrow-drawer count rendering: `tst_uidesign::groupsOverlayDrawerFloats` compares actual viewport images after a nested group count changes from 1 to 2 at the 240 px floor; right-side pixels change without model reset or hierarchy collapse. Focused `tst_uidesign` passed 1/1. This is offscreen repaint evidence only; real-compositor legibility, touch, scaling, and accessibility remain manual.

- 2026-12-12 — P7-16 group-drawer touch scrolling: `GroupsDock` applies the shared `TouchGesture` scroller to the tree viewport; `tst_uidesign::groupsOverlayDrawerFloats` checks touch-scroll registration and retained mouse drag-and-drop. `./scripts/test.sh`: `100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`. `git diff --check` passed. Real touch hardware, X11/Wayland scaling, narrow-drawer responsiveness, and high-contrast keyboard acceptance remain manual.

- 2026-12-12 — P7-16 narrow-drawer count regression: `tst_uidesign::groupsOverlayDrawerFloats` assigns and removes an entry in an expanded nested group tree at the 240 px drawer floor, checking targeted `dataChanged`, no model reset, and retained expansion. Focused `tst_uidesign` passed 1/1 (5.36 s), as did reruns at scale factors 1.25 and 1.5 (1/1 each); `./scripts/test.sh`: `100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`. X11/Wayland scale, touch-device, direct narrow-drawer visual/responsiveness, and high-contrast keyboard acceptance remain manual.

- 2026-12-12 — P2-B validation advance: `tst_backupservice::encryptedBackupIsRejectedBeforePlaintextOverwrite` verifies a valid manifest claiming encryption cannot overwrite a plaintext database and leaves existing history intact. Focused `ctest --test-dir build -R '^tst_backupservice$' --output-on-failure` passed 1/1 (7.14 s); final `./scripts/test.sh` passed (`100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`). This does not prove SQLCipher snapshot/restore. Manual Plasma X11, Wayland UI, and SQLCipher rows remain open; this host is Wayland, SQLCipher is unavailable, and no local desktop automation driver is installed. No user profile or running app was used.

- 2026-12-12 — P9-27/P9-28 audit follow-ups appended from repository review; added matching open release-checklist rows for P9-19–P9-28. Planning only: no product fixes, research sessions, or manual acceptance are claimed.
- 2026-12-12 — P9-29–P9-31 plan added after reviewing platform seams, SettingsDialog, PreviewPane, tests and release docs. Sets Wayland-first UX validation, defers X11-specific manual parity checks, and adds scoped plans for responsive settings/Appearance navigation, plain-text-only previews enabled by default, and a later X11 review. No code or tests changed.

- 2026-12-12 — P9 UX/design roadmap added: repository review informed eight planned milestones covering usability research, interaction design, accessibility, visual consistency, responsive layouts, onboarding, perceived performance and privacy-preserving feedback; existing milestone text was preserved. Plan-only change; no implementation or desktop/research acceptance is claimed. First `./scripts/test.sh` had one `tst_exportimport::copyQTenThousandEntriesWithinBudget` timing overrun (5,337 ms vs 5,000 ms); the focused test passed (5.00 s), and the final `./scripts/test.sh` passed (`100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`).

- 2026-12-12 — P7-17 diagnostics delivered: added a pure formatter and regression coverage for effective capture/privacy/OCR/backup/portal values, FTS and optional subsystem availability, fallback status, and single-line OCR-language sanitization. `./scripts/test.sh`: `100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`. Live desktop settings parity remains a release-checklist check and was not run in this headless pass.

- 2026-12-12 — P7-16 partial: added first-run tour, cheatsheet, and `>export` ZIP/CopyQ guidance plus a release-checklist matrix; kept import/restore in Settings ▸ Storage for preview/overwrite safeguards. Added an O(1) group-ID-to-node cache for membership-count updates and a wide/deep regression test (256 siblings, nested update, targeted `dataChanged`, rebuild invalidation). Verified: `./scripts/test.sh` (40/40 + smoke), `--bench=100000` (14 stages; group-tree rebuild p95 18 ms vs 17 ms baseline, under 67 ms limit), and `tst_uidesign` at 1.25/1.5 (1/1 each). No narrow-drawer UI timing is claimed; manual compositor/touch/accessibility rows remain open.

- 2026-12-12 — P6-15 1M scale run: `QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=1000000` returned `egoboard benchmark: OK`; all reported absolute budgets passed. Recorded insert p95 48,900 ms; keyset p95 1 ms at row 999,800; depth proof 681 μs; VACUUM worst page 17 ms while serving 7,051 pages; FTS p95 3,762 ms; JSON export p95 39,560 ms. No baseline was written; the 447,537,152-byte scratch database was removed.

- 2026-12-12 — P2-B validation preflight: re-ran focused `tst_backupservice` (1/1, 12.31 s) and the full gate. `./scripts/test.sh` verified the build, `100% tests passed, 0 tests failed out of 40`, and `egoboard smoke test: OK`; backup-service coverage includes package round-trip/overwrite, cancellation, corrupt/hostile archives, and 50k-entry backup/restore. Manual X11/Wayland UI and SQLCipher rows remain open: current session is Plasma Wayland, SQLCipher is disabled, and the running user AppImage/profile was left untouched.

- 2026-12-11 — AppImage supply-chain/validator hardening: removed path-to-`eval`, regression-tested a command-bearing existing filename, pinned appimagetool 1.9.1 + Type-2 runtime 20251108 by architecture and SHA-256, verifies custom/cache/download inputs, protects staging roots, scans full AppDir, and fails closed for release scanning/signing; build/release/security docs updated. Verified: `bash -n`, `git diff --check`, packaging tests 6/6, `./scripts/test.sh` (`100% tests passed, 0 tests failed out of 40`; `egoboard smoke test: OK`).
- 2026-12-11 — Hardening audit pass: CopyQ-import decompression-bomb guard (qCompress header cap before `qUncompress`, negative-tested), default `CMAKE_BUILD_TYPE=Release` so `_FORTIFY_SOURCE` is never inert, `prepareScratchDir` post-create symlink/ownership re-check (TOCTOU), timed-out version probes killed, duplicate include removed. Gate green (build, ctest 40/40, `--smoke`).
- 2026-12-11 — P6-15 scale proofs: keyset depth-invariance stage (one page from a cursor at the top/middle/last page, gated at 4× the top page + 20 ms so an OFFSET-style scan fails at any speed), VACUUM-never-blocks-GUI stage (worker-thread VACUUM while the GUI connection pages, worst page gated at 1 s), bench ceiling 1M, corpus-scaled FTS budget, `bench/baseline-500000.json` recorded; 500k measured keyset p95 1–2 ms at row 499,800, VACUUM 1.7 s / 462 pages / 3 ms worst page, FTS 1.43 s, export 16.7 s. Gate green (build, ctest 40/40, `--smoke`, `--bench=100000` 14/14 vs baseline, `--bench=500000`).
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
- `EntryDelegate` scroll FPS at 50k+ rows: needs a compositor, so it is a manual row in `docs/release-checklist.md` §1; `--bench` covers the data path, not the frame rate.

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

## P9 UX & design milestones (planned; chronological dependency order)

This is a plan, not shipped behavior. The sequence builds on the current five-step `FirstRunTour`, `DesignTokens`, `UiHelpers`, responsive shell, `Settings ▸ Diagnostics` and widget tests; it does not propose a parallel UI architecture or telemetry/data-collection service. Calendar dates are intentionally unset; the IDs and dependencies define delivery order. Every implementation remains within Qt Widgets + KF6 and the local-only/privacy constraints above, adds widget tests and a release-checklist row, and runs the headless test/`--smoke` gate; run `--bench` for changed data paths.

**Platform order:** prioritize Plasma Wayland for the planned P9 UX work. Keep shipped X11 behavior and shared platform-neutral regression coverage; do not remove X11 code or treat its checks as passed. Defer X11-specific feature expansion and the matching manual parity rows from P2-B, P4-12, P7-16 and P9-19–P9-30 to P9-31, after the settings and preview work. The general X11 release checklist remains in force for release acceptance and changes that directly affect X11.

### P9-19 — Evidence-led usability research

**Objective:** Replace assumptions with evidence about where people lose time or confidence in Egoboard's core clipboard workflows.

**Deliverables:** A consent-based task protocol using synthetic clipboard entries for first capture/retrieval, search and filter recovery, pin/group/delete/undo, privacy settings, and backup/restore; an observation template; and a prioritized, de-identified findings register with task success, completion time, errors and confidence measures. Include keyboard-only and assistive-technology participants and observe Plasma Wayland workflows in this sequence; defer equivalent X11 observation to P9-31. Do not record real clipboard payloads or add telemetry.

**Dependencies:** None. Host-blocked P2-B/P4-12 manual validation is not a prerequisite; use a separate supported session when needed.

**Acceptance criteria:** The protocol and target cohort are documented before sessions; the findings report states sample limits and ties each issue to a reproducible step and evidence; no personal clipboard content or identifying participant data is retained; findings are prioritized and traceable into later P9 milestones; a research-session row is added to `docs/release-checklist.md`.

### P9-20 — Task flows and interaction contracts

**Objective:** Make Egoboard's frequent actions predictable across the main window, quick-paste popup, command palette and settings.

**Deliverables:** Research-backed flow/state maps for capture → find/filter → preview → paste, quick-paste, `Ctrl+K`/`>` commands, pin/group/delete/undo, settings search, and backup/import/restore. Specify keyboard-first focus, selection, Escape/Back behavior, empty/loading/error states, stale selections, permission fallbacks and destructive-action recovery using the existing Qt Widgets surfaces.

**Dependencies:** P9-19.

**Acceptance criteria:** Each flow names its entry point, success state, recovery path and keyboard path; each interaction rule maps to a Qt Test case or a named manual checklist step; no flow requires a network service, a new UI toolkit, or a change to the `egoboard_core` boundary.

### P9-21 — Accessibility and input parity

**Objective:** Validate assistive use end to end, beyond the accessible names and keyboard coverage already present in the widgets.

**Deliverables:** An accessibility inventory and test matrix for history/search, preview, quick-paste, command palette, timeline, groups drawer, settings, dashboard, dialogs and the existing tour. Cover accessible roles/names/descriptions, focus order/restoration, keyboard operation, selected/disabled state, contrast, text scaling, touch targets and `Reduce motion`.

**Dependencies:** P9-20.

**Acceptance criteria:** Add automated tests for custom-control accessibility metadata, keyboard navigation and focus recovery; run a screen-reader pass (Orca where available) and keyboard-only acceptance on Plasma Wayland; check high-contrast schemes, pseudo-long translations, 125%/150% scaling and reduced motion. Defer the matching X11 screen-reader, keyboard-only and scale acceptance to P9-31. Record the exact session/tool availability and unresolved issues in the release checklist; do not treat offscreen tests as compositor or screen-reader evidence.

### P9-22 — Visual consistency and theme integrity

**Objective:** Make hierarchy, states and affordances feel coherent across all user-facing surfaces without fighting Plasma themes.

**Deliverables:** A component/state inventory covering primary and secondary actions, hover/focus/selection/disabled states, sensitive previews, empty/error/loading panels and dialogs; consolidate any verified drift through `DesignTokens`, `UiHelpers`, `QPalette`, `TextAppearance` and runtime-discovered icons/schemes. Keep appearance changes on the shared apply path; add no hardcoded color palette or bundled assets.

**Dependencies:** P9-21.

**Acceptance criteria:** `check-designtokens.sh` and contrast tests pass; light, dark and high-contrast installed schemes retain readable text, focus and selected-row states; missing optional theme resources degrade to the system default; manual visual review is recorded for the surfaces in the inventory and a release-checklist row is added.

### P9-23 — Responsive layouts and touch validation

**Objective:** Ensure the existing narrow/medium/wide shell, settings sidebar, preview and group drawers remain usable at real window sizes and input scales.

**Deliverables:** Boundary-focused geometry tests for the existing 560/640/720/1100 px layout thresholds and widget coverage for history, settings, popups, preview and nested groups; documented minimum-size and overflow behavior. Extend the current fractional-scale, touch and narrow-drawer checklist rather than introducing competing breakpoints.

**Dependencies:** P9-22.

**Acceptance criteria:** Offscreen tests cover threshold transitions and 600/800/1366 px windows; Plasma Wayland manual checks at 125%/150% confirm no clipped or unreachable controls, preview/group actions remain discoverable, touch scrolling and taps work, and group counts remain visible. Defer matching X11 checks to P9-31. Verify interactive targets against the existing `DesignTokens` floors and record compositor-dependent evidence separately.

### P9-24 — First-success onboarding

**Objective:** Help a new user complete the first useful capture → find → paste cycle without making onboarding a prerequisite or weakening privacy.

**Deliverables:** Research-backed updates to the existing five-step `FirstRunTour` and no-history empty state, with a clear first-success path, truthful platform/permission guidance, and obvious skip, replay and help paths. Keep the tour's privacy and backup cautions; do not create or capture sample clipboard data. Align the stale tour-step count in `AGENT.md` with the implementation and tests.

**Dependencies:** P9-23.

**Acceptance criteria:** `tst_tour` covers first-run, skip/dismiss, completion, replay and accessible progress; `tst_uidesign` covers the empty-state path and keyboard activation. A manual first-run task succeeds on Wayland without storing personal content or requiring optional integrations; defer the matching X11 task to P9-31. Long text, focus, `Reduce motion` and accessibility behavior pass the P9-21 matrix.

### P9-25 — Perceived performance and state feedback

**Objective:** Keep the interface responsive and honest about work, complementing the existing storage benchmarks and first-page skeleton.

**Deliverables:** A local, non-telemetry timing baseline for cold first page, search-to-results, preview opening and quick-paste activation, using synthetic 50k+ histories; state rules for fast versus slow completion, stale results, empty results, errors and cancelable long operations. Reuse existing loading helpers and the P6-15 benchmark rather than adding a second performance system.

**Dependencies:** P6-15 and P9-24.

**Acceptance criteria:** Publish measured p50/p95 interaction timings and explicitly chosen targets; automated tests prove loading feedback clears, stale content is not presented as current, selection/focus are preserved, and reduced motion disables shimmer; data-path changes stay within `--bench=100000`/recorded p95 budgets. Update the existing real-compositor 50k+ scroll-FPS checklist row; do not claim headless benchmark timing as frame-rate evidence.

### P9-26 — Privacy-preserving feedback and iteration loop

**Objective:** Turn user feedback into visible product decisions without telemetry, accounts, cloud services or automatic submission.

**Deliverables:** A local, opt-in feedback template/flow that users can review and explicitly export, optionally using only the sanitized `SettingsStructure::DiagnosticsSnapshot`; a maintainer triage/disposition process that maps findings to a change, deferred item or documented no-change decision and feeds the next P9 research cycle. Never include clipboard contents, source-app/window names, local paths or unreviewed diagnostic data by default.

**Dependencies:** P9-19 through P9-25.

**Acceptance criteria:** Tests prove the default feedback artifact excludes clipboard payloads and sensitive/local identifiers, is created only on explicit user action, and is not automatically transmitted or persisted by Egoboard; the release checklist records one complete pilot loop from opt-in feedback through a documented disposition. Feed de-identified outcomes back into the next research/roadmap revision and keep every communication user-controlled.

### P9-27 — Privacy policy and bounded-result truth

**Objective:** Make privacy, retention, search and preview behavior match the limits the application actually enforces, without hiding uncertainty or creating unbounded GUI-thread work.

**Deliverables:** Trace `ClipboardWatcher`, `WlrDataControlHelper`, `SensitiveDataDetector`, and `MaxItemBytes` together. Reconcile the 20,000-character custom-pattern scan, 5 Mi-character built-in scan, configurable 32 MiB entry ceiling, UTF-8 byte accounting, and Wayland's 5 MiB offer cap; define a safe, explicit outcome when a payload cannot be fully checked. Reject malformed serialized `ExpireRule::keepPinned` values rather than silently treating them as `false`. Give regex searches a user-visible incomplete-results state when `StorageManager::fetchPageRegex` reaches its row/subject cap. Route a `PrivacyBlur` setting change through the active preview immediately and make the hover/focus reveal policy during best-effort screen-sharing detection explicit. Keep clipboard data local and out of diagnostics/logs.

**Dependencies:** P9-19, P9-20, P9-25, and the existing P6-15 scale/performance gate.

**Acceptance criteria:** Tests place built-in and custom sensitive matches beyond current scan boundaries and exercise multibyte text at the configured byte limit through both X11 and Wayland capture paths; incomplete scans are never presented as a clean privacy result, and all work remains explicitly bounded. Malformed retention booleans cannot cause pinned history to be expired. A synthetic history that reaches the regex row cap reports incomplete results rather than an ordinary empty/no-match state. Changing `PrivacyBlur` updates the already-selected preview without reselection; the sharing indicator remains best-effort and the reveal action is clearly signaled. Run `./scripts/test.sh` and `--smoke`; storage/query changes must stay within the existing `--bench=100000` p95 gate. Record Wayland manual checks with this milestone and defer the X11 manual row to P9-31.

### P9-28 — Keyboard and contrast closure for existing surfaces

**Objective:** Close verified keyboard and secondary-text gaps in shipped widgets before treating the broader accessibility and visual-consistency work as complete.

**Deliverables:** Make the shortcut cheatsheet's table navigable and meaningfully exposed to assistive technology; provide keyboard activation for adding/removing transforms in `TransformChainDialog` and preserve focus through reorder/remove actions. Route hint and secondary text—including the appearance preview—through the contrast-checked `TextAppearance` path instead of using raw `QPalette::Mid` as foreground text. Add exactly-once activation coverage for quick-paste mouse and keyboard paths. Keep the existing Qt Widgets architecture, `DesignTokens`, system theme discovery, and `Reduce motion` behavior.

**Dependencies:** P9-21, P9-22, and P9-23.

**Acceptance criteria:** Qt tests navigate every cheatsheet row and add, remove, and reorder a transform using only the keyboard; assistive-technology roles/names and focus return are verified. Contrast tests cover the actual hint/preview foregrounds against their rendered surfaces across installed light, dark, and high-contrast schemes and meet the project's floors. Quick-paste click, double-click, and Enter each cause no more than one paste. Complete keyboard-only and Orca review, plus 125%/150% scale checks on Plasma Wayland; defer the matching X11 checks to P9-31. Record desktop evidence in `docs/release-checklist.md`. Run `./scripts/test.sh` and `--smoke`.

### P9-29 — Responsive settings and dedicated Appearance section

**Objective:** Keep every settings page usable without a horizontal scrollbar and make appearance controls easy to find as a first-class settings section.

**Deliverables:** Move the existing color-scheme, icon-theme, text-size, text-color and live-preview controls out of General into a dedicated Appearance sidebar page; keep preview-enrichment controls in their existing Search and Preview context. Reflow wide form rows at narrow widths instead of allowing content to widen the scroll area. Keep keyboard navigation, accessible names and `Reduce motion`. Evaluate, without duplicating current settings, a stronger-contrast preset, preview line wrapping/max-lines, and a settings-page density preference; prioritize only candidates supported by P9 research.

**Dependencies:** P9-19, P9-21, P9-22 and P9-23.

**Acceptance criteria:** No settings page shows a horizontal scrollbar at its supported minimum width or at 600/800/1366 px; vertical scrolling remains available where needed. Widget tests cover every page at the minimum, narrow and wide sizes, 125%/150% scaling, and pseudo-long labels. Appearance has its own keyboard-reachable sidebar entry and all moved values still save, reset, search and apply through the existing SettingsManager/theme path. The candidate-settings review records which ideas were accepted or deferred and confirms no duplicate key or control was added. Run `./scripts/test.sh` and `--smoke`, then record the live-dialog checks in the release checklist.

### P9-30 — Plain-text-only entry preview mode

**Objective:** Let users see clipboard previews as text only, with the mode enabled by default.

**Deliverables:** Add a persistent `Plain-text-only previews` setting, default `true`, and apply it immediately to the selected entry and subsequent selections. When enabled, text and rich-text records use plain text without active HTML, syntax/link/color rendering or other rich decoration; image records show OCR text when available or a short translated type/size summary; file records show a text list of names/paths. Do not display embedded image or rich-HTML widgets in this mode. Turning the setting off restores the existing per-type preview. Keep sensitive-preview blur independent, and do not mutate stored records or paste payloads.

**Dependencies:** P9-20, P9-21, P9-22 and P9-29.

**Acceptance criteria:** A fresh settings file enables text-only mode; the setting survives restart and toggles the active preview live. Widget tests cover plain text, rich text, image with/without OCR, file lists, and missing payload fallbacks; verify no HTML is rendered in the enabled mode and turning it off restores existing previews. Tests also prove preview changes do not alter stored data or paste content and that sensitive blur still applies. Wire the setting end to end through `SettingsManager`, diagnostics, and `Settings ▸ Search and Preview`; run `./scripts/test.sh` and `--smoke`, then record Wayland UI evidence.

### P9-31 — Deferred X11 scope and compatibility review

**Objective:** Revisit X11-specific work after the Wayland-first settings and preview milestones, using observed compatibility needs before expanding or reducing support.

**Deliverables:** Separate X11-specific implementations (`X11ActiveWindowTracker`, XTest/`xdotool` paste selection, and X11-specific diagnostics/fallbacks) from shared platform seams such as `ActiveWindowTracker`, `ClipboardWatcher` and `PortalPaster`. Complete the deferred manual rows from P2-B, P4-12, P7-16 and P9-19–P9-30 on a logged-in Plasma X11 session. Preserve existing shipped X11 behavior and shared regression tests; propose any removal or further scope reduction separately with compatibility evidence.

**Dependencies:** P9-19 through P9-30, P2-B, P4-12 and P7-16 implementation; a suitable Plasma X11 session is required only for the deferred manual acceptance.

**Acceptance criteria:** The release checklist records each deferred X11 row with its environment and result; existing X11 capture, source tracking, paste fallback, shortcuts, backup/restore and settings flows are verified without weakening Wayland coverage. Shared paths are not misclassified as X11-only, no existing X11 behavior is removed by this roadmap item, and any future deprecation requires a separate evidence-backed proposal.

Last updated: 2026-12-12 (P7-16 three-level narrow-drawer keyboard/count regression coverage added; Wayland compositor, touch, visual and high-contrast desktop acceptance remain open; X11-specific manual acceptance stays deferred to P9-31).
