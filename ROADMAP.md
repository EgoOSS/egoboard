# Egoboard — Roadmap

> Local-first clipboard history for KDE Plasma. Qt 6.8 + KF6 Widgets, local-only, MIT.
>
> **Binding constraints:** Qt Widgets + KF6 only (no QML rewrite); no cloud, account, telemetry, or network listeners; no bundled themes or icons (runtime-discovered, read-only); `egoboard_core` stays QtCore+Sql-only; additive data-safe migrations; parameterized SQL; Wayland-safe paste (notification or portal, never injection); `QPalette` + contrast floors; keyboard-first accessibility and `Reduce motion`; every item ships with headless ctest + `--smoke` (+ `--bench` where data-scale) and a release-checklist row.
>
> Full history of this file: `git log -- ROADMAP.md`.

**Revision 2026-12-30 (security hardening pass, branch `ux-redesign`):** a full-repo audit of the IPC/file, parser/import and capture/paste surfaces found and fixed six concrete defects. (1) Default `Exclude` mode dropped every ordinary copy longer than 20,000 chars: the custom-regex fail-closed fired even with zero custom patterns although the built-in detector already scans 5 MiB. The size gate now applies only when compiled custom patterns exist, in both `ClipboardWatcher` and `WlrDataControlHelper`; with patterns present the P9-27 fail-closed tail behaviour is unchanged. Tests: `tst_clipboardwatcher` long ordinary capture + long custom-pattern exclusion. (2) KWin held the whole Control-interface trust although it only reports the cursor: new `EgoboardDbusAdaptor::controlMethodAllowed(method, exe)` scopes `kwin`/`kwin_wayland`/`kwin_x11` to `ReportCursorPos`, closing the KWin-scripting confused-deputy path (any same-UID process can load a KWin script). Test: `tst_krunner::controlMethodScopeLimitsKwinToCursorReport`. (3) The opt-in portal paste path was deterministically broken: `RemoteDesktop.Start` was sent `(o, a{sv})` but the portal contract is `(o session, s parent_window, a{sv} options)`; the empty parent string is now sent. (4) Imported/restored settings could install an arbitrary autostart `Exec=` path: the imported command is applied only when it is an existing, user- or root-owned executable that is not group/other-writable; an untrusted command fails closed for the whole autostart pair. Test: `tst_settings::importRejectsUnsafeAutostartCommand`; the round-trip fixture is now a real `0700` executable. (5) Imported snippets could grab `Ctrl+V`/`Alt+Tab` and hijack the desktop: `HotkeyManager::resolveSnippetShortcuts` now refuses the bare editing/window chords even with an empty reserved list; `Meta+…`/`Ctrl+Alt+…` stay allowed. Test: `tst_hotkeys::rejectsEverydayEditingChords`. (6) File/process hardening: the ZIP temp is created inside the private `0700` staging dir instead of the final folder (removes the close/reopen symlink-swap window); `xdotool` launches via its resolved absolute path; data-control pipe fds set `FD_CLOEXEC`; settings export writes through `QSaveFile` and chmods `0600`. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 43.79 sec`, `egoboard smoke test: OK`. Not run: `--bench` (no storage/query change), ASan/TSan and clang-tidy builds, live portal/KWin/X11 checks (need a session). Audit leftovers recorded in §1.

**Revision 2026-12-30 (0.4.0 AppImage, branch `ux-redesign`):** `dist/Egoboard-0.4.0-x86_64.AppImage` built and validated (`All AppImage validation tests passed successfully!`, AppImage `--smoke`: `egoboard smoke test: OK`, SHA-256 `7984b4006aa14cf6e5c7cb1b594d6c9b5de94aed9e1667b8571cee90305c6661`). appimagetool 1.9.1 rejected `--runtime-file` when the checkout path contained non-ASCII bytes (`Masaüstü`); the packaging script now copies the verified runtime to an ASCII `/tmp` path before assembly. `tst_packaging::appimageInputsHavePinnedDigests` pins that hand-off. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) =  43.36 sec`, `egoboard smoke test: OK`. Daily `~/Applications/Egoboard` is still the 2026-12-17 `0.3.0` image.

**Revision 2026-12-30 (version 0.4.0, branch `ux-redesign`):** CMake `project(VERSION)`, `EGOBOARD_VERSION`, the AppImage script, and the release-checklist artifact names now read `0.4.0`. Historical `0.3.0` AppImage notes stay as the last packaged daily build. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) =  61.65 sec`, `egoboard smoke test: OK`.

**Revision 2026-12-30 (inactive selection text, branch `ux-redesign`):** selected history, quick-paste, palette and group rows now contrast-check their text against the highlight the style actually paints. An inactive view keeps the option palette on the Active group while the style paints the Inactive highlight, so light-on-light correction used to push the text dark and the dark text disappeared on the dark inactive fill. `tst_uidesign::inactiveSelectionKeepsTextReadableOnThePaintedFill` pins the inactive pair.

**Revision 2026-12-30 (settings spin text alignment, branch `ux-redesign`):** settings pages no longer apply the 32 px touch floor to the line editor inside a `QSpinBox` or an editable `QComboBox`. That floor made the editor taller than the style's edit field, so special-value text such as "Unlimited" sat below the arrows and the form label. The outer control still carries the floor. `tst_taskflows::settingsSpinEditorsStayCenteredWithTheirLabels` checks the editor stays inside its control and shares its vertical center.

**Revision 2026-12-30 (compact UX, keyboard paste path, appearance extras, branch `ux-redesign`):** remaining layout and workflow friction after the KDE-native pass. The bulk-action bar sits above the list and joins the Tab chain; command-bar and bulk-button heights follow density; preview side padding uses the page margin; empty-state spacing is 12 px. Opening the window or changing a filter selects the first listed entry; Enter in search pastes it; Shift+Enter pastes and keeps the window open; Ctrl+C copies the selected entry in the history list and in quick paste. Appearance gains source-app, payload-size, alternate-row and monospace-preview knobs; the timeline toggle lives on Appearance and applies immediately; Appearance reset owns the timeline and two-line quick-paste rows; Preview is its own Appearance group. Tests: `tst_taskflows` (+search Enter paste, first-match selection, Ctrl+C, Shift+Enter), `tst_settings` (+new knobs, reset ownership), `tst_quickpaste` (+Ctrl+C copy). `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 49.12 sec`, `egoboard smoke test: OK`.

**Revision 2026-12-30 (KDE-native UI overhaul, branch `feat/kde-native-ui-overhaul`):** the appearance layer is runtime-tunable and the chrome is compact. `DesignTokens` exposes the corner-radius and density values as accessors and `UiHelpers::restyleAll()` regenerates every token-derived stylesheet and margin, so a change reaches windows that are already open. Settings ▸ Appearance is five groups (Theme, Text, Layout, Windows, History list) around a live preview, and every knob applies the moment it changes: color and icon themes (unchanged, still loaded from the system), **accent color** (Highlight/HighlightedText/Link with the contrast floors), **corner radius** (0–12 px), **layout density** (margins, control heights and history rows: Compact/Comfortable/Spacious), **item preview style** (single line, two lines, extended two-line preview), **window opacity** (60–100 %, applied as windows are shown; popup fades end at it), text size/colors, reduce motion and the list options — persisted in `egoboardrc`, carried by settings export/import and profiles, reset by the page's reset row. `ApplicationContext::applyAppearance()` is the single appearance entry path (the settings dialog's separate live-preview path is gone). Window chrome: 8 px outer margins and section gaps (20 px before), 12 px page and card insets (20–24 px before), flat auto-raise tool buttons painted by the widget style instead of stylesheet pills, a persistent status bar with keycap hints (Enter, Ctrl+K, /, ?) and the listed-entry count, and a settings dialog that opens onto its search field and pages with the save-model hint beside the buttons. Rendering pass fixes: icon tiles shrink with compact single-line rows instead of spilling into neighbours, the history list no longer grows a horizontal scrollbar beside the vertical one, and each settings page's scroll area (a real Tab stop) announces itself. Tests: `tst_settings` (+accent overrides, knob persistence/normalization/export), `tst_uidesign` (+density/radius token scaling, row styles), `tst_ui` (+window opacity and fade target), `tst_taskflows` (+appearance knobs apply instantly and reset, Appearance page keyboard reachability). Offscreen gate: build clean, `100% tests passed out of 46`, `--smoke` OK, `check-designtokens`/`check-tr`/`check-sqlcipher`/`check-qsqldatabase` PASS. Not run in this sandbox: `check-x11.sh` (no Xvfb/xauth), `--bench` (no storage change), sanitizer and clang-tidy builds.

**Revision 2026-12-30 (UX-first redesign pass, branch `ux-redesign`):** a full audit of the shipped UI (main window, settings, quick paste, palette, preview, groups, dashboard, export/import, cheatsheet) produced 15 focused fixes — the re-audit round added the narrow-shell reachability fix (the labeled command bar held the window's minimum at 838 px, above the 720 px breakpoint, so the entire Narrow shell was dead code on any resizable width; the primary buttons' minimum is now their icon-only width, the label→icon threshold is measured from the bar's real sizeHint, and the window's minimum is 461 px — `tst_taskflows::narrowShellIsReachableByResize`): tab order follows the painted layout (`tst_taskflows::tabOrderFollowsTheVisualLayout`); the command bar sits flush with the search row; settings pages share one page-chrome rhythm (single margin, Automation joins `makeScrollable`, Usage insets itself); one checkbox idiom per group with the clock row under Timestamps and the two-line quick-paste option on Appearance; a truthful mixed-save-model hint and a stable search count; eight reset rows share one factory; palette rows center and the no-result state explains itself (`tst_paletteui::emptyResultIsAStateNotABlankBox`); quick paste gains PageUp/PageDown and gated digits everywhere (`tst_quickpaste::pageKeysJumpToEndsAndDigitsStayGatedOutsideTheField`); the preview zoom state can never disagree with the image (`tst_preview::zoomControlsNeverLieAboutFitState`); the groups toolbar returns to platform hover; the dashboard marks the real today bar and hovers (`tst_dashboard::todayBarIsTheOneMarkedNotTheTallest`); export/import notes share the hint/warning voices and the reversed date range says so (`tst_uidesign::dateRangeDialogSaysSoWhenReversed`); the type scale closes (no literals below it) with one icon language and a shared keycap helper; tooltips for unlabeled controls and honest caption lengths. Full suite on the branch: `100% tests passed out of 46`, `egoboard smoke test: OK`. Manual Wayland rows unaffected and still open.

**Revision 2026-12-29 (P9-22 visual consistency inventory):** `docs/visual-consistency-inventory.md` maps component states; leftover preview/footer/tree/dashboard chrome now goes through `UiHelpers`; stylesheet padding literals resolve through `DesignTokens`. Nested KWin history + quick-paste review on light, dark and a temporary high-contrast scheme is recorded in the inventory. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 38.27 sec`, `egoboard smoke test: OK`. Next: P9-23 after the parallel manual track.

**Revision 2026-12-29 (P9-25a filtered reload):** the history list paints its first page before the timeline recount; day bins use FTS MATCH like the list and clear stale counts immediately. `tst_uidesign::timelineSearchCountsFollowTheListQuery` pins AND-term membership. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 44.91 sec`, `egoboard smoke test: OK`. Next: P9-22 after the parallel manual track.

**Revision 2026-12-29 (R0-6 stacked settings reflow recorded):** P9-29 now names `6f6d030` beside the existing ledger line and P9-23 note. No behaviour change. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 59.78 sec`, `egoboard smoke test: OK`. R0 is closed. Next implementable Now item after the parallel manual track: P9-25a.

**Revision 2026-12-29 (R0-5 AGENT.md Wayland cursor row):** the style-guide popup-positioning row now names `KWinCursorTracker` on Wayland with `QCursor::pos()` fallback, matching `AGENTS.md` and the tracker. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 59.96 sec`, `egoboard smoke test: OK`. Next: R0-6.

**Revision 2026-12-29 (R0-4 settings sidebar comment):** `SettingsStructure.h` now lists Normal pages as General, Appearance, Capture, History, Usage, Shortcuts, Storage, matching `sidebarRows()`. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 69.12 sec`, `egoboard smoke test: OK`. Next: R0-5.

**Revision 2026-12-29 (R0-3 LIKE fallback orthographic variants):** when FTS5 is unavailable, `StorageManager::fetchPageSql` ORs the same bounded `SearchEngine::orthographicVariants` spellings for include and exclude terms. `tst_searchengine::likeFallbackHonorsOrthographicVariants` drops `entries_fts` and drives the query through `parseQuery`. FTS MATCH expressions are unchanged. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 55.75 sec`, `egoboard smoke test: OK`. `--bench=100000` held every absolute p95 budget (FTS query p95 67 ms vs 500 ms); the 2026-12-23 baseline compare failed on this host for the pre-change binary as well. Next: R0-4.

**Revision 2026-12-29 (R0-2 checklist image-preview text):** `docs/release-checklist.md` P9-30 now says images stay the bitmap with OCR as secondary footer metadata, matching `PreviewPane` and `tst_preview`. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 47.19 sec`, `egoboard smoke test: OK`. Next: R0-3.

**Revision 2026-12-29 (R0-1 tour step-count comments):** `AGENT.md`, `FirstRunTour.h`, and the `tst_tour.cpp` file comment now say five steps, matching `FirstRunTour::defaultSteps()` and `tst_tour`. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 54.86 sec`, `egoboard smoke test: OK`. Next: R0-2.

**Revision 2026-12-28 (modern rewrite from a full-repo review):** the queue is now a status board, a Now/Next/Later split, and a condensed archive. Every prior ID is kept. No shipped milestone is reopened, and no manual row is marked passed without evidence. New work comes from the tree at `6f6d030`, not from unused P10 ideas.

**Revision 2026-12-24 (P8-18 automated gate refresh):** `--bench=100000` OK across 14 stages against the re-recorded baseline (FTS query p95 44 ms vs limit 98 ms, page during VACUUM p95 2 ms); ASan/UBSan build + full CTest `100% tests passed out of 46`, `Total Test time (real) = 71.06 sec`; SQLCipher-off build + `--smoke` OK. Remaining release-gate rows are manual X11 + Plasma Wayland smoke and a release-mode signed AppImage, so P8-18 stays open for the actual release.

**Revision 2026-12-24 (P7-16 high-contrast visual pass):** a synthetic high-contrast colour scheme installed in a temporary `XDG_DATA_HOME/color-schemes` at 1.25× KWin nested Wayland showed the history shell, command palette (`Ctrl+K`), selected rows and the three-level group drawer with white-on-black text, yellow focus/selection accents, and the `12`/`128`/`1280` pills still readable. Palette keyboard search works. Orca, physical-display scaling, touch hardware and pseudo-long German labels stay manual.

**Revision 2026-12-24 (P7-16 compositor scale pass + list-focus cheatsheet fix):** 125%/150% compositor row exercised through KWin 6.8.4 nested Wayland (`--virtual --no-lockscreen`, 1280x800 logical, Qt 6.12 Wayland backend) with 1,420 synthetic entries and three nested groups. History shell, tour, preview, settings and the narrow group drawer rendered at 1.25× and 1.5× with no clipped controls; the group name elides (`Egobo…`) while each count pill stays fully visible. Item views consume `?` for incremental search, so `MainWindow::eventFilter` now handles `?` and `/` before the view; pinned by `tst_taskflows::cheatsheetAndSearchShortcutsWorkFromFocusedViews`. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 44.10 sec`, `egoboard smoke test: OK`. Evidence is a virtual output, not a physical-display eye review.

**Revision 2026-12-23 (P6-15 scroll-FPS gate + broad-FTS paging fix):** 50k-entry scroll through KWin 6.8.4 nested Wayland matched the compositor ceiling (50–55 fps, p50 16.7 ms / p95 33 ms). Broad FTS paging now walks the sort index (`INDEXED BY` + row-value keyset cursors); filtered page fetch 115 → 20 ms at 50k; FTS p95 248 → 45 ms at 100k and 1433 → 345 ms at 500k. New `tst_storage::broadFtsPaginationCoversAllSortModes`. Initial filtered reload still blocks ~170 ms at 50k (P9-25).

**Revision 2026-12-23 (P9-21 accessibility inventory):** `docs/accessibility-inventory.md` maps all ten surfaces; `tst_uidesign` (76 checks) plus existing widget suites cover custom-control interfaces, focus restoration, contrast floors, scaled/pseudo-long geometry and 32 px touch floors. Manual rows remain: Orca, keyboard-only + high-contrast + 125%/150% on Plasma Wayland; X11 deferred to P9-31.

**Revision 2026-12-20 (active queue re-sequenced):** P4-12 removed from active work at user request. Historical P4-12 preflight remains in the ledger.

**Revision 2026-12-13 (condensed rewrite):** previous ~78 KB revision log condensed; per-revision detail lives in `git log -- ROADMAP.md`. This 2026-12-28 rewrite repeats that condensation after the December notes accumulated again.

**Status:** `v0.4.0` · Last updated: 2026-12-30 — same-day security hardening pass on `ux-redesign` (six concrete fixes: long-text false exclusion, KWin D-Bus scope, portal `Start` signature, imported-autostart trust, snippet chord denylist, temp/fd/file-perm hardening); `./scripts/test.sh` green at 46/46 + smoke, audit leftovers in §1. `dist/Egoboard-0.4.0-x86_64.AppImage` is built and validated. Source version is `0.4.0`. Inactive selected-row text stays readable on the fill the style paints; settings spin and editable-combo text stay centered with the form labels; the `ux-redesign` branch also tightens remaining chrome, puts the bulk-action bar above the list, and adds the search-Enter paste path plus four Appearance knobs (source app, payload size, alternate rows, monospace preview). Product surface is shipped. The open queue is manual acceptance, the unfinished P9 sequence, then the P10 horizon.

---

## 1. Snapshot

| | |
| --- | --- |
| Version | `0.4.0` (`CMakeLists.txt`, `EGOBOARD_VERSION`) |
| Tree | `main` at `6f6d030` (2026-12-24, stacked settings reflow). Working tree clean at review time. |
| Shape | 139 `src/**/*.{h,cpp}` files · 41 test binaries + 4 sweeps = **46** CTest entries · Qt Widgets shell, no QML |
| Largest units | `SettingsDialog.cpp` 3409 · `ExportImportManager.cpp` 2682 · `MainWindow.cpp` 2564 · `SettingsManager.cpp` 1998 · `ApplicationContext.cpp` 1819 |
| Composition root | `ApplicationContext` constructor + `start()` = **388** physical lines (2026-12-28 remeasure; was 366 on 2026-12-15). Still below the 400–500 split trigger. Recheck when it crosses 400. |
| Search | FTS5 `unicode61`. Locale matrix **13/15**. Two ja-JP CJK-run cells stay `QEXPECT_FAIL`. Host SQLite **3.55.0**: ICU tokenizer absent; **trigram is present** (re-probe; the 2026-12-13 review measured 3.54.1). |
| Gates last recorded | 2026-12-24: bench 14/14, ASan/UBSan 46/46, SQLCipher-off smoke OK. This rewrite did not re-run the suite. |
| Installed daily build | `~/Applications/Egoboard` is the 2026-12-17 `0.3.0` AppImage. `dist/` holds `Egoboard-0.4.0-x86_64.AppImage`, its `.sha256`, and the `Egoboard-x86_64.AppImage` symlink. |
| ← next | **P9-23** responsive layouts. Manual acceptance stays a parallel track. |

### What is actually left

The product already captures, searches, organizes, pastes, encrypts, backs up, imports, and themes. Remaining work is four kinds:

1. **Truth** — R0 delivered.
2. **Manual evidence** — Wayland/X11/Orca/touch/physical-scale rows that offscreen tests cannot close.
3. **P9 sequence** — research, onboarding, perceived performance, feedback loop. P9-25a (filtered reload) and P9-22 (inventory + drift consolidation) are delivered; P9-22 still has a Wayland eye-review leftover.
4. **P10 horizon** — proposals only, each needing a scoped review before it enters Now.

#### Hardening audit leftovers (2026-12-30, not fixed in the pass above)

Concrete findings from the same audit, recorded so a future batch can scope them; the fixed items are in the top Revision note and §6.

- **Source-app attribution race (privacy-policy correctness):** `ClipboardWatcher::processPending` reads `activeWindow()` after the 250 ms–5 s debounce and `WlrDataControlHelper` reads it after the async pipe drain, so copying from an ignored app then switching windows can attribute the capture to the new app and bypass `isSourceIgnored`. Capture `ActiveWindowInfo` at the change/offer event and carry it in the pending state on both paths.
- **Wayland MIME starvation:** `WlrDataControlHelper` services offer fds sequentially under one shared ~1200 ms budget; a high-priority flavor that never writes/ closes its fd consumes the budget and later flavors are skipped. Move to one concurrent `poll()` set with independent per-flavor caps/timeouts.
- **GUI-thread clipboard reads:** the QClipboard path still calls `mimeData()`/typed accessors synchronously on the GUI thread (X11 only path; Wayland fallback while data-control is active). A hung selection owner can stall the UI; suspend that path when a data-control device is live and/or add an async X11 selection reader with timeout.
- **Backup-folder trust:** `BackupArchive::write` ignores the `chmod` result and does not check destination owner/write bits; the private `0700` staging dir, temp relocation and final `0600` file close the symlink-swap/leak window, but a shared or attacker-writable destination still deserves an explicit policy that keeps FAT/removable-media backups working.
- **D-Bus executable trust:** `isTrustedControlClient` does not require system binaries to be root-owned/non-group-writable and the `/proc/<pid>/exe` read is a check-time/use-time exec race; add an ownership check for system roots and document that path-based identification is not strong against same-UID code (which already owns the user's data).
- **Smaller items:** save dialogs add no canonical extension when the user types none; a few `qInfo/qWarning` lines log full database/backup paths to journald (log basename/redacted path instead). Hostile-parser fuzzing remains P10-36 (the JSON/Klipper/CopyQ/ZIP parsers were re-verified as bounded and fail-closed in this audit).

---

## 2. Now — delivery order

P0 before P1. A terse “start next” takes the first unfinished Now item.

### R0 — Truth and drift (P0) ✅

Grounded in the 2026-12-28 tree. Small, user-visible or contract-visible, no new architecture.

| ID | Gap | Evidence | Done when |
| --- | --- | --- | --- |
| ~~**R0-1**~~ | ~~Tour step count drift — delivered 2026-12-29~~ | Comments and `AGENT.md` now say five steps; `tst_tour` stays the source of truth. | ~~Comments and `AGENT.md` say five steps; `tst_tour` stays the source of truth.~~ |
| ~~**R0-2**~~ | ~~Release-checklist image preview text — delivered 2026-12-29~~ | Checklist now matches `PreviewPane` + `tst_preview`: images stay the bitmap, OCR is footer metadata. | ~~Checklist matches `PreviewPane` + `tst_preview`.~~ |
| ~~**R0-3**~~ | ~~LIKE fallback ignores orthographic variants — delivered 2026-12-29~~ | LIKE fallback ORs the same bounded variants; `tst_searchengine::likeFallbackHonorsOrthographicVariants` drives the fallback path; FTS path unchanged. | ~~LIKE fallback ORs the same bounded variants; a core test drives the fallback path; FTS path unchanged.~~ |
| ~~**R0-4**~~ | ~~Settings sidebar comment omits Appearance — delivered 2026-12-29~~ | Header comment now lists General, Appearance, Capture, … matching `sidebarRows()`. | ~~Header comment matches `sidebarRows()`.~~ |
| ~~**R0-5**~~ | ~~`AGENT.md` Wayland cursor row — delivered 2026-12-29~~ | Table now names `KWinCursorTracker` with `QCursor::pos()` fallback. | ~~Table matches `AGENTS.md` and the tracker.~~ |
| ~~**R0-6**~~ | ~~Stacked settings reflow unrecorded — delivered 2026-12-29~~ | Ledger line + P9-23/P9-29 notes mention `6f6d030`; no behaviour change. | ~~Ledger line + P9-23/P9-29 notes mention the commit; no behaviour change in this item.~~ |

R0 does not bump the version, rebuild the AppImage, or close any manual checklist row.

### R1 — Manual acceptance (P0, parallel)

These rows need a person, a compositor, or a signing key. Offscreen ctest is not evidence.

| ID | Remaining | Blocker |
| --- | --- | --- |
| **P7-16** UX tails ◐ | Physical-display Wayland fractional-scale/HiDPI; touch-hardware swipe/tap/drag; Orca + pseudo-long German labels. Nested 1.25×/1.5× and high-contrast palette passes landed 2026-12-24. X11 rows deferred to P9-31. | Physical display, touch hardware, Orca |
| **P8-18** release gate | Manual X11 + Plasma Wayland smoke; release-mode signed AppImage (`EGOBOARD_RELEASE_BUILD=1`, pinned tools, scan, signature). Automated subset refreshed 2026-12-24. | Logged-in sessions + GPG key |
| **P2-B** backup UI ◐ | Plasma Wayland ZIP create/restore; SQLCipher encrypted-backup preservation. Automated round-trip/hostile-archive coverage already green. | Plasma Wayland session |
| **P9-19** usability research ◐ | Protocol and templates exist (`docs/usability-research.md`). No participant sessions have been run. | Volunteers; synthetic fixtures only |
| **P9-20** task flows ◐ | Automated `tst_taskflows` / `tst_quickpaste` delivered 2026-12-18. Remaining: revise against P9-19 findings; Wayland checks for all six flows. | P9-19 + Wayland session |
| **P9-21** accessibility ◐ | Inventory + automated coverage delivered 2026-12-23. Remaining: Orca pass; keyboard-only / high-contrast / 125–150% on Plasma Wayland. | Orca + Wayland |
| **P9-22** visual consistency ◐ | Inventory + shared chrome delivered 2026-12-29. Nested history/quick-paste review recorded. Remaining: palette, settings, groups, preview, cheatsheet and tour on a physical Wayland display. | Wayland session |
| **P9-27** privacy truth ◐ | Code delivered (keepPinned, live PrivacyBlur, incomplete regex, UTF-8 MaxItemBytes). Remaining: Wayland manual acceptance. | Wayland session |
| **P9-28** keyboard/contrast ◐ | Code delivered 2026-12-13. Remaining: Orca + 125%/150% on Plasma Wayland. | Orca + Wayland |
| **P9-29** Appearance page ◐ | Code delivered 2026-12-13; stacked reflow follow-up in `6f6d030`. Remaining: Plasma Wayland visual pass at 125%/150%. | Wayland session |
| **P9-30** plain-text previews ◐ | Code delivered; image-first correction 2026-12-16. Checklist text aligned in R0-2 (2026-12-29). Remaining: Plasma Wayland visual pass. | Wayland session |
| **P9-31** X11 review ◐ | Scope audit + `tst_x11` + `scripts/check-x11.sh` delivered 2026-12-13. Remaining: logged-in Plasma X11 rows (backup UI, scale/touch, P9 visual/AT, shortcuts, tray, autostart, cross-app XTest paste). | Plasma X11 session |
| Tray / portal / screencast | Wayland tray D-Bus menu landed 2026-12-17; live portal handshake; positive screencast detection. Best-effort limits stay documented. | Compositor |

### R2 — Perceived performance leftover (P1)

| ID | Gap | Evidence |
| --- | --- | --- |
| ~~**P9-25a**~~ | ~~Initial filtered history reload still blocks ~170 ms at 50k — delivered 2026-12-29~~ | List first page paints before the histogram recount; day bins use FTS membership. |

### Delivered and struck (kept for the archive)

1. ~~**P5-13 composition-root split** — threshold review 2026-12-15 at 366 lines; 2026-12-28 remeasure 388 lines, still below the 400–500 trigger. Seam coverage closed 2026-12-04.~~
2. ~~**P5-14 consistency sweeps** — delivered 2026-12-11 (four sweeps as ctest entries).~~
3. ~~**P6-15 performance budgets** — delivered 2026-12-23 (baselines, 1M proof, nested-Wayland scroll FPS, broad-FTS paging fix). Follow-up: P9-25a.~~
4. ~~**P7-17 discoverability** — delivered 2026-12-12.~~
5. ~~**AppImage host reproducibility** — delivered 2026-12-15 (Debian 13 / Qt 6.8.2 guards, pinned image + snapshot, SQLCipher on/off smoke).~~
6. ~~**KDE-native UI overhaul** — delivered 2026-12-30 on `feat/kde-native-ui-overhaul`: runtime design tokens + one restyle pass; accent color, corner radius, layout density, item preview style and window opacity as instant, persisted, resettable Appearance settings; 8 px window chrome, flat native tool buttons, status bar with keyboard hints and entry count; tile/horizontal-scrollbar/scroll-area-name fixes found while rendering. `100% tests passed out of 46`.~~

Out of horizon (never-line): no semantic search, LAN-sync pairing, or browser companion without a fresh scoped proposal (privacy/compat/dep/migration/perf review each); cloud/account/telemetry/AI-exfiltration/listeners never.

---

## 3. Next — P9 UX sequence

Research/design sequence. Builds on `FirstRunTour`, `DesignTokens`, `UiHelpers`, the responsive shell, Diagnostics, and widget tests. No parallel UI architecture, no telemetry. Dates unset; IDs and dependencies define order. Wayland-first; X11-specific manual rows stay on P9-31.

P9-27 through P9-31 already have code in tree; their leftover is manual (see R1). P9-22 through P9-26 were planned and then dropped from the numbered Open-work list; they return here.

### P9-19 — Evidence-led usability research ◐
**Objective:** Replace assumptions with evidence about where people lose time or confidence.
**Deliverables:** consent-based protocol with synthetic entries; observation template; de-identified findings register. Keyboard-only and AT participants; Plasma Wayland; no real clipboard payloads, no telemetry.
**Status:** protocol delivered; sessions not run.
**Acceptance:** protocol documented before sessions; findings state sample limits; nothing personal retained; checklist row added.

### P9-20 — Task flows and interaction contracts ◐
**Objective:** Frequent actions stay predictable across the main window, quick-paste, palette and settings.
**Status:** `docs/task-flows.md` + `tst_taskflows` / `tst_quickpaste` delivered 2026-12-18. Remaining: participant validation after P9-19; Wayland checks for all six flows.
**Acceptance:** each flow names entry, success, recovery and keyboard path; each rule maps to a Qt Test or a named manual step.

### P9-21 — Accessibility and input parity ◐
**Objective:** Assistive use end to end, beyond names and keyboard coverage already present.
**Status:** inventory delivered 2026-12-23. Remaining: Orca + keyboard-only/high-contrast/fractional-scale on Plasma Wayland.
**Acceptance:** automated custom-control metadata, keyboard navigation, focus recovery; screen-reader + keyboard-only acceptance on Plasma Wayland.

### P9-22 — Visual consistency and theme integrity ◐
**Objective:** Coherent hierarchy, states and affordances without fighting Plasma themes.
**Deliverables:** component/state inventory; consolidate drift through `DesignTokens`, `UiHelpers`, `QPalette`, `TextAppearance`; shared apply path; no hardcoded palette or bundled assets.
**Status:** inventory delivered 2026-12-29 in `docs/visual-consistency-inventory.md`. Preview bars, popup footers, the groups tree and the dashboard top-apps card now share `UiHelpers`; leftover stylesheet padding resolves through `DesignTokens`. Nested KWin history + quick-paste review on light, dark and a temporary high-contrast scheme is recorded. Remaining: palette/settings/groups/preview/cheatsheet/tour on a physical Wayland display.
**Dependencies:** P9-21.
**2026-12-28 note:** the 2026-12-14–17 UI passes already landed tokens, tiles, accents, dialog polish and command-bar pills. This item is the remaining inventory + light/dark/high-contrast review, not a new visual language.
**Acceptance:** sweeps + contrast tests pass; missing optional resources degrade to system default; manual visual review recorded.

### P9-23 — Responsive layouts and touch validation
**Objective:** Narrow/medium/wide shell, settings sidebar, preview and group drawers stay usable at real sizes and input scales.
**Deliverables:** boundary geometry tests for 560/640/720/1100 px; widget coverage for history, settings, popups, preview, nested groups; documented minimum-size/overflow; extend the fractional-scale/touch checklist.
**Dependencies:** P9-22.
**2026-12-28 note:** nested KWin 1.25×/1.5× already showed no clipped history/tour/preview/settings/drawer controls. `6f6d030` stacked narrow horizontal rows. Remaining: touch hardware, physical display, 600/800/1366 px eye review.
**Acceptance:** offscreen threshold tests; Plasma Wayland 125%/150% (no clipped/unreachable controls, touch scroll/tap, visible group counts).

### P9-24 — First-success onboarding
**Objective:** A new user completes capture → find → paste without onboarding as a prerequisite or privacy weakening.
**Deliverables:** research-backed updates to the **five-step** `FirstRunTour` and no-history empty state; truthful platform/permission guidance; skip/replay/help; no sample clipboard data. The stale four-step count in `AGENT.md` was aligned in R0-1 (2026-12-29).
**Dependencies:** P9-23.
**Acceptance:** `tst_tour` + `tst_uidesign` pass; a manual first-run task succeeds on Wayland without storing personal content.

### P9-25 — Perceived performance and state feedback
**Objective:** The interface stays responsive and honest about work.
**Deliverables:** local timing baseline (cold first page, search-to-results, preview, quick-paste on synthetic 50k+); state rules for fast/slow, stale, empty, error, cancelable operations; reuse P6-15 — no second performance system. **P9-25a** (filtered reload) delivered 2026-12-29: list first page paints before the timeline recount; day bins use FTS membership.
**Dependencies:** P6-15, P9-24.
**Acceptance:** published p50/p95 interaction timings; loading feedback clears; stale content never presented as current; reduced motion disables shimmer; `--bench=100000` holds.

### P9-26 — Privacy-preserving feedback and iteration loop
**Objective:** Turn user feedback into product decisions without telemetry or automatic submission.
**Deliverables:** local opt-in feedback template the user reviews and explicitly exports (optionally from sanitized `DiagnosticsSnapshot`); maintainer disposition process. Never include clipboard contents, source-app/window names, local paths, or unreviewed diagnostics by default.
**Dependencies:** P9-19 through P9-25.
**2026-12-28 note:** no feedback export surface exists in `src/` today. Diagnostics already prints config + counts, never clipboard contents.
**Acceptance:** default artifact excludes payloads and local identifiers; created only on explicit user action; never transmitted; one pilot loop recorded.

### P9-27 — Privacy policy and bounded-result truth ◐
Code delivered. Remaining: Wayland manual acceptance (R1). Scan bounds still in force: regex 20k chars / 200-row batches, built-in sensitive scan 5 MiB, 32 MiB entry ceiling, UTF-8 byte accounting, Wayland 5 MiB offer cap.

### P9-28 — Keyboard and contrast closure ◐
Code delivered 2026-12-13. Remaining: Orca + 125%/150% on Plasma Wayland.

### P9-29 — Responsive settings and dedicated Appearance section ◐
Code delivered 2026-12-13. Appearance is its own sidebar page with a page-scoped reset. `6f6d030` stacked narrow horizontal rows on settings pages. Remaining: Plasma Wayland 125%/150%.

### P9-30 — Plain-text-only entry preview mode ◐
Code delivered; images stay bitmaps with optional OCR footer. Checklist text aligned in R0-2 (2026-12-29). Remaining: Plasma Wayland visual pass.

### P9-31 — Deferred X11 scope and compatibility review ◐
Scope audit delivered 2026-12-13. Remaining: logged-in Plasma X11 manual rows. No X11 behaviour removed.

---

## 4. Later — P10 forward horizon

Candidate proposals, drafted 2026-12-13 and expanded the same day. **Not commitments.** Each enters Now only after a scoped proposal review (privacy/compat/dependency/migration/performance). Never-line unchanged. IDs stay stable.

**2026-12-28 overlap audit** — do not re-plan shipped pieces as if they were missing:

| Already in tree | P10 item that must start from the shipped baseline |
| --- | --- |
| Debian 13 / Qt 6.8.2 guards + `.github/workflows/qt68.yml` + `scripts/check-qt68.sh` | P10-32 (floor is held; Qt 7/KF7 probe and deprecation-clean newest leg remain) |
| `CONTRIBUTING.md`, `SECURITY.md`, additive migrations | P10-39 (cadence, good-first-issue labels, public compatibility promise remain) |
| Versioned D-Bus XML, read/control split, `tst_krunner` | P10-35 (CLI target is the missing half; contract already exists) |
| `docs/usage.md` + `?` cheatsheet | P10-55 (F1 per-page help is absent: no `F1`/`WhatsThis` in `src/app/ui`) |
| Snippet placeholders `{{clipboard}}`/`{{date}}`/`{{time}}`/`{{datetime}}`/`{{timestamp}}` and per-snippet global shortcuts | P10-49 (custom fill-in fields and a keyboard expansion dialog are the remainder) |
| `TransformChainDialog` + 17 built-in transforms | P10-50 (named chains on global shortcuts are the remainder; the composer exists) |
| Settings profiles (`>profile`) | Not P10-42. Profiles switch settings, not databases. Work-spaces remain unbuilt. |
| Query-side `ı`/`i`, `ß`/`ss`, full-width folds; LIKE fallback variants (R0-3, 2026-12-29) | P10-34 remainder: CJK runs, half-width katakana, locale sort |

Sequencing: Cluster A may run beside P9. Cluster B pairs with P9-27 close-out. C/D/E queue after P9 or an explicit re-sequence. F/G/H are start-anytime. Optimization items may slot beside any open row whose bench they tighten.

### Cluster A — Platform and supply chain

**P10-32 — Platform longevity.** Hold the Qt 6.8 floor; probe Qt 7 / KF7 when tags appear; deprecation-clean newest leg. Floor work largely delivered 2026-12-15. Remaining: newest-leg `QT_DISABLE_DEPRECATED_UP_TO`, Qt 7/KF7 compile probe, a written minimum-version policy.

**P10-33 — Distribution beyond AppImage.** Native `.deb` / COPR / AUR from the CMake install rules; publish the pinned container digest per release. Flatpak only behind a sandbox-fit review (tray, KWallet, portal paste, KRunner).

**P10-40 — Bit-for-bit reproducible AppImage.** `SOURCE_DATE_EPOCH`, normalized AppDir, `verify-rebuild` SHA-256 match. Depends on P10-32/33.

**P10-41 — Wayland protocol watch.** Per-release protocol snapshot; compositor matrix (KWin, Mutter, wlroots, Hyprland) for capture, paste fallback, layer-shell, fractional scale. Degradation stays warning + fallback.

### Cluster B — Data sovereignty and privacy depth

**P10-42 — Work-spaces.** Separate databases and SQLCipher keys per space; `SpaceManager` at the app layer; core stays per-DB. Zero cross-space leakage in queries, FTS, quick-paste, exports, diagnostics, crash reports.

**P10-43 — Backup trust.** Manifest v2 checksums; detached signatures; optional `age`/GPG wrapper; `--verify` without restore. Key material never in diagnostics.

**P10-44 — Device migration.** Guided “move my history” bundle on top of P10-43; strip machine-specific paths; merge/replace; dry-run; resumable failure.

**P10-45 — Retention rules engine v2.** Pure evaluator in `egoboard_core`; per-app/type/size/tag conditions; dry-run table; pinned-never-expired under every combination.

**P10-46 — Screen-share policy.** Pause capture, blur, or exclude-while-sharing. Detector stays best-effort; never a false “safe”.

### Cluster C — Capture and local enrichment

**P10-47 — OCR engine pluggability.** Runtime-discovered engines; capability reporting; missing engine degrades to the type/size summary. Nothing downloaded or bundled.

**P10-48 — Image entry intelligence.** Async pHash; near-duplicate merge; dimensions and palette chip; similarity lens. No model, no network. Sensitive entries persist no derived artifact.

**P10-49 — Snippet variables.** Built-in placeholders already ship. Remainder: custom fill-in fields, documented grammar, keyboard expansion dialog, unresolved variables never silently dropped, expansion never executes code.

**P10-50 — Quick-actions.** Composer and 17 transforms already ship. Remainder: named chains bound to global shortcuts, collision reported, exactly-once activation, failing member aborts with the member named.

### Cluster D — Search, organization and scale

**P10-34 — Lexical search truth for non-ASCII scripts.** ◐ scoped. Matrix 13/15. Delivered: evidence matrix, `ı`/`i` + `ß`/`ss` variants, full-width fold, LIKE fallback variants (R0-3, 2026-12-29). Open: two CJK-run cells; half-width katakana; locale-aware sort; mixed-script/emoji cells. Tokenizer stays `unicode61` until a new scoped review. **2026-12-28:** host SQLite 3.55.0 still has no ICU tokenizer; **trigram is available** and still needs its own review because it changes prefix semantics for every script.

**P10-51 — Query grammar unification.** One documented grammar for search box, saved searches, CLI and D-Bus. Pure parser in core; legacy saved searches migrate with notice.

**P10-52 — The 10M-entry ceiling.** `--bench=10000000` leg; storage-format review; documented limit if the ceiling is real.

**P10-53 — Time-machine timeline.** Scrubber, jump-to-day, per-source-app lanes from tracking that already exists. Keyboard-operable; `Reduce motion` respected.

### Cluster E — Surfaces and ecosystem

**P10-35 — Headless CLI and stable D-Bus contract.** D-Bus contract is shipped. Remainder: `egoboard_cli` on `egoboard_core` only (read-only WAL list/search/read/export) plus optional paste request over the existing D-Bus surface. No payloads in logs.

**P10-54 — Import parity and interchange.** GPaste / Parcellite / Clipman importers behind the existing seam; versioned JSON interchange schema derived from the shipped export.

**P10-55 — User manual and in-app help.** `docs/usage.md` exists. Remainder: offline manual, F1 per settings page, Wayland FAQ, translation-ready.

### Cluster F — Engineering health

**P10-36 — Persistent fuzzing.** Hostile ZIP/CopyQ/JSON/rule parsers; corpus as fixtures; crash → ctest before the next release. JS engine stays out of scope.

**P10-37 — Translation infrastructure.** Linguist/KI18n; `check-tr` already guards `tr()`; pseudo-locale and RTL audit; translations as runtime-discovered read-only resources.

**P10-38 — Multi-year database health.** Simulated multi-year bench; idle re-pack/checkpoint never on the GUI thread; retention guidance in Diagnostics.

**P10-56 — Property tests and interaction replay.** Dedup identity, additive migrations, pinned-safe expiry, quota/trash. Replay files capture input events only, never clipboard payloads.

**P10-57 — Visual-regression and coverage gates.** Deterministic offscreen goldens; `egoboard_core` coverage ratchet. Theme-discovery differences must not false-diff.

### Cluster G — Community and process

**P10-39 — Governance.** CONTRIBUTING and SECURITY already exist. Remainder: stated release cadence, versioning policy, public additive-migration promise, triage rules aligned with P9-26.

**P10-58 — Community content pipeline.** Reviewed PRs only; runtime-discovered, never auto-downloaded. Depends on P10-39.

### Cluster H — Performance and footprint

No behaviour change; bench-gated; GUI thread stays free of blocking work. Extends P6-15/P9-25.

**P10-59** time-to-interactive budget · **P10-60** memory footprint · **P10-61** capture-path cost ceiling · **P10-62** FTS5 write amortization · **P10-63** scroll/render path · **P10-64** SQLite pragma audit · **P10-65** AppImage size budget · **P10-66** idle power · **P10-67** build-time budget.

**Reading order:** A alongside P9; B with P9-27 close-out; C/D/E after P9 or a recorded re-sequence; F/G/H start-anytime. P10 never pre-empts an open P9 row without a re-sequencing note here.

---

## 5. Shipped

History core (SQLite+WAL dedup, keyset paging, FTS5 + field/regex/OR/NOT filters, saved searches, tags, sort modes), capture (text/HTML/image/files, X11/Wayland trackers, data-control, layer-shell, pause/lock awareness), organize/paste (pins, nested groups, timeline, shortcuts, paste-as, portal/notification fallback), enrichment (OCR, code/link/color previews, 17 transforms + JS sandbox, snippets with placeholders and shortcuts, KRunner/D-Bus, palette, tray, screencast blur), privacy/durability (sensitive detect/mark/redact/exclude, SQLCipher+KWallet, expiry/quota, trash undo, JSON/Markdown/CSV/HTML/image exports, JSON/Klipper/CopyQ imports, ZIP backups + restore, integrity check, redacted crash reports), responsive themed shell, security hardening pass, shared-support static archive, consistency sweeps, 1M-entry benchmark proof, UI modernization (search-first shell, tiles/accents, dialog polish, command-bar pills), query-side lexical variants, broad-FTS paging, accessibility inventory.

Phase evidence: P0, P1 docs/packaging/data-safety ✅ 2026-09-23; P2-A dashboard ✅ 2026-09-25; P2-B `.zip` ◐ (implementation complete; manual validation pending); P2-C CopyQ import ✅ 2026-10-16; P2 docs ✅ 2026-10-22; P3-4…8 ✅ 2026-11-23; P4-9 ✅ 2026-11-23; P4-10 ✅ (gates 2026-12-01); P4-11 ✅ 2026-11-29; P4-12 removed from active work 2026-12-20 (preflight recorded); P6-15 ✅ 2026-12-23; P7-16 ◐; P7-17 ✅ 2026-12-12; P9-19 ◐; P9-20 ◐; P9-21 ◐; P9-22 ◐; P9-27 ◐; P9-28 ◐; P9-29 ◐; P9-30 ◐; P9-31 ◐; P10-34 ◐ (13/15).

---

## 6. Delivery ledger (condensed; full detail in `git log`)

- 2026-12-30 — Security hardening pass on `ux-redesign`: long ordinary text is no longer falsely excluded when no custom sensitive regex exists (fail-closed retained with custom patterns); KWin D-Bus trust scoped to `ReportCursorPos` via `controlMethodAllowed`; portal `RemoteDesktop.Start` gains the required parent-window string; imported/restored autostart commands require an existing user/root-owned non-group/other-writable executable (whole pair skipped otherwise); bare editing/window chords refused for global snippet shortcuts; ZIP temp moved into the private staging dir, `xdotool` launched by absolute path, data-control pipes `CLOEXEC`, settings export via `QSaveFile` + `0600`. New tests in `tst_clipboardwatcher` (2), `tst_krunner` (1), `tst_settings` (1 + round-trip fixture), `tst_hotkeys` (1). `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 43.79 sec`, `egoboard smoke test: OK`. Audit leftovers recorded in §1.
- 2026-12-30 — 0.4.0 AppImage on `ux-redesign`: `dist/Egoboard-0.4.0-x86_64.AppImage` validated; packaging copies the runtime to ASCII `/tmp` so appimagetool accepts a non-ASCII checkout path. `./scripts/validate-appimage.sh`: `All AppImage validation tests passed successfully!`. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) =  43.36 sec`, `egoboard smoke test: OK`.
- 2026-12-30 — Version bump to `0.4.0` on `ux-redesign`: CMake project version, `EGOBOARD_VERSION`, AppImage script, release-checklist artifact names, and roadmap status. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) =  61.65 sec`, `egoboard smoke test: OK`.
- 2026-12-30 — Compact UX on `ux-redesign`: bulk-action bar above the list, density-synced command chrome, search Enter pastes the first match, Shift+Enter keeps the window open, Ctrl+C copies without pasting, Appearance knobs for source app / payload size / alternate rows / monospace preview. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 49.12 sec`, `egoboard smoke test: OK`.
- 2026-12-29 — P9-22: visual-consistency inventory, shared hairline/footer/tree/surface chrome, tokenized stylesheet padding. Nested KWin light/dark/high-contrast history + quick-paste review recorded. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 38.27 sec`, `egoboard smoke test: OK`. Remaining: full-surface physical Wayland eye review.
- 2026-12-29 — P9-25a: filtered reload paints the list first page before the timeline recount; day bins use FTS MATCH. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 44.91 sec`, `egoboard smoke test: OK`.
- 2026-12-29 — R0-6: P9-29 now names `6f6d030` stacked settings reflow; ledger and P9-23 already did. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 59.78 sec`, `egoboard smoke test: OK`.
- 2026-12-29 — R0-5: `AGENT.md` popup-positioning row now names `KWinCursorTracker` on Wayland. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 59.96 sec`, `egoboard smoke test: OK`.
- 2026-12-29 — R0-4: `SettingsStructure.h` sidebar comment now includes Appearance in Normal page order. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 69.12 sec`, `egoboard smoke test: OK`.
- 2026-12-29 — R0-3: LIKE fallback ORs the same bounded orthographic variants as FTS. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 55.75 sec`, `egoboard smoke test: OK`. `--bench=100000` absolute p95 budgets held; baseline compare failed on this host for the pre-change binary as well.
- 2026-12-29 — R0-2: `docs/release-checklist.md` P9-30 now says images stay the bitmap with OCR as secondary footer metadata. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 47.19 sec`, `egoboard smoke test: OK`.
- 2026-12-29 — R0-1: tour comments and `AGENT.md` now say five steps, matching `FirstRunTour::defaultSteps()` and `tst_tour`. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 54.86 sec`, `egoboard smoke test: OK`.
- 2026-12-28 — Modern roadmap rewrite after a full-repo review. Queue split into R0 truth/drift, R1 manual acceptance, R2/P9 sequence, P10 horizon. Findings recorded: five-step tour vs four-step comments; P9-30 checklist image text; LIKE fallback without variants; Appearance omitted from the sidebar header comment; `AGENT.md` Wayland cursor row; unrecorded `6f6d030` stacked reflow; composition-root 388 lines; SQLite 3.55.0 trigram available, ICU still absent; P9-22–P9-26 restored to the sequence; P10 overlap audit. Suite not re-run in this docs-only pass.
- 2026-12-24 — `6f6d030` stacked layout reflow for narrow width horizontal rows (`SettingsStructure.cpp`). Not previously ledgered.
- 2026-12-24 — P8-18 automated gate refresh: `--bench=100000` OK (14/14; FTS p95 44 ms vs 98 ms; VACUUM-page p95 2 ms); ASan/UBSan `100% tests passed out of 46`, `Total Test time (real) = 71.06 sec`; SQLCipher-off smoke OK. Manual X11/Wayland + signed AppImage remain.
- 2026-12-24 — P7-16 high-contrast visual pass on nested KWin Wayland at 1.25×. Manual rows remain.
- 2026-12-24 — P7-16 compositor scale pass + list-focus `?`/`/` fix. `./scripts/test.sh`: `100% tests passed out of 46`, `Total Test time (real) = 44.10 sec`, `egoboard smoke test: OK`.
- 2026-12-23 — P6-15 close-out (scroll-FPS + broad-FTS paging). `./scripts/test.sh`: 46/46 + smoke; `--bench=100000` / `--bench=500000`: OK. Filtered reload ~170 ms at 50k remains (P9-25).
- 2026-12-23 — P9-21 accessibility inventory and automated coverage. 46/46 + smoke. Manual Orca/Wayland rows remain.
- 2026-12-20 — Active queue update: P4-12 removed from active work at user request. P4-12 live KWin preflight: `ext_data_control_manager_v1` v1 + `zwlr_layer_shell_v1` v5; `tst_layershell` 8/8; `tst_datacontrol` 11/11; 46/46 + smoke.
- 2026-12-18 — P9-20 automated interaction slice; `egoboard_runtime` test seam. 46/46 + smoke.
- 2026-12-18 — P10-34 third slice: full-width folding; matrix 13/15. 45/45 + smoke; `--bench=100000` OK.
- 2026-12-18 — P10-34 second slice: query-side `ı`/`i` and `ß`/`ss` variants; matrix 12/15. 45/45 + smoke; bench OK.
- 2026-12-17 — Wayland tray context menu uses Plasma’s D-Bus menu; X11 keeps local QMenu. 45/45 + smoke.
- 2026-12-17 — Command-bar pills; paste MIME priority (`text/plain` before HTML); HTML/plain-text mismatch handling; hostile-input hardening; import fail-closed; import/restore hardening. Each batch 45/45 + smoke.
- 2026-12-16 — UI redesign passes 1–5; theme propagation; image-first preview; compact Quick Paste; responsive drawer/command-bar follow-up. 45/45; ASan/UBSan 45/45.
- 2026-12-15 — Debian 13 / Qt 6.8.2 compatibility; P5-13 wiring recheck at 366 lines.
- 2026-12-14 — UI modernization: tokens, shell, dialogs, popups, cheatsheet, filter-chip Enter/Space, dialog test coverage (`SnippetDialog::onUpdate` bug fixed).
- 2026-12-13 — Release 0.3.0 AppImage; list-model touch fix; hardening + build-speed (`egoboard_support`); P10-34 scoped + 15-cell matrix; P9-31 X11 review; P9-30/29/28 code; P10 horizon expanded to P10-32–P10-67; condensed roadmap rewrite.
- 2026-12-12 — P4-12 Wayland preflight; P9-19 protocol; P9-20 draft; P7-16 UX tails; P7-17 diagnostics; P6-15 1M benchmark; P2-B preflight; P9-27/28 audit + P9-29–31 planning.
- 2026-12-11 — Release 0.2.1; AppImage supply-chain hardening; P6-15 scale proofs; P5-14 sweeps.
- 2026-12-10 — Backup restore oversized-manifest reject; database-handle audit PASS.
- 2026-12-04 — P5-13 seam coverage; CSV formula-injection neutralization.
- 2026-12-01 — P4-10/11/12 gate close-out; hermetic sanitizer runs.
- 2026-11-29 — Security hardening pass; P4-11 lifecycle fixes.
- 2026-11-23 — P3 close-out; P4-9 sanitizers; P4-10 capture/paste reliability.
- 2026-10-16→26 — P2-C CopyQ import; P2-B `.zip`; P2 docs; P3 correctness.
- 2026-09-20→25 — P0/P1 foundations, docs, packaging, R6 portal/screencast/KRunner, accessibility, tour, responsive shell, tray, crash reports; P2-A dashboard.
- 2026-09-20–23 — R0–R3 shell/list/popups; U11–U20 undo, motion, states, notifications, export, threading.

---

## 7. Open tails (manual verification)

- Best-effort screencast: absence of a recognizable node reads as inactive; positive case needs a manual Plasma Wayland check.
- Live portal handshake needs a compositor.
- Compositor-dependent behaviour stays manual per `docs/release-checklist.md`.
- G10 fractional-scale + full touch/HiDPI validation.
- ~~Scroll FPS at 50k+~~ — measured 2026-12-23 through nested KWin Wayland; virtual output, not a physical-display eye review.
- **Popups/cheatsheet visual pass:** Plasma Wayland at 100/125/150% for command palette, quick-paste and cheatsheet. Nested compositor evidence exists for history/tour/preview/settings/drawer; these three surfaces are still `not checked` in the table below.

  | Surface | 100% | 125% | 150% |
  | --- | --- | --- | --- |
  | Command palette (`Ctrl+K`) | not checked | not checked | not checked |
  | Quick-paste popup (`Meta+V`) | not checked | not checked | not checked |
  | Shortcut cheatsheet (`?`) | not checked | not checked | not checked |

- Local packaging hygiene (not a product milestone): `dist/` now holds the validated `0.4.0` AppImage. Daily autostart stays `~/Applications/Egoboard` until that install is replaced.

---

## 8. Quality gates (every batch)

`cmake --build build && ctest --test-dir build --output-on-failure && QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke` (ctest includes `check-designtokens`, `check-tr`, `check-sqlcipher`, `check-qsqldatabase`), plus `--bench` budgets where data-scale (`--bench=100000` gates p95 against `bench/baseline-100000.json`), sanitizer suites (`build-asan` / `build-tsan`), and `scripts/check-x11.sh` / `scripts/check-qt68.sh` when the change touches those surfaces. New/changed widgets get offscreen tests (geometry at 600/800/1366 px, contrast over installed schemes). Boundary check: no `QtWidgets`/`KF6` in `src/core`; feature flags in `SettingsManager` with `changed()` → live UI → diagnostics.

Preferred full gate: `./scripts/test.sh`.

---

## 9. Guiding principles

1. Local-first, private by default. No telemetry, no network.
2. Performance is a feature — instant at 50k+ entries.
3. No core pollution — `egoboard_core` stays GUI-free.
4. Wayland parity — notification/portal over injection.
5. `QPalette` over stylesheets; theme-safe on every installed scheme.
6. Accessible by default — keyboard-first, screen-reader names, `Reduce motion` respected.

## 10. Non-goals

- No QML/Electron rewrite — Qt Widgets + KF6 stays.
- No cloud, no account, no telemetry, no AI exfiltration.
- No bundled themes/icons — runtime-discovered, read-only.
- No vacuum/DB work on the GUI thread; no hardcoded paths (`QStandardPaths` + `SettingsManager`).
- No semantic search, LAN sync, or browser companion without a fresh scoped proposal.

---

## Settings and QoL backlog (candidates, not queued)

Ideas grouped by area. None enter Now without a scoped item. Shipped behaviour is omitted.

**Capture:** per-type size ceilings already exist; candidate — pause capture while a chosen app is focused, beyond the ignore list. **List:** source app, payload size and alternate rows are Appearance knobs; history density is shipped. **Pasting:** search Enter pastes the first match; Shift+Enter keeps the window open; Ctrl+C copies without pasting; paste-as already transforms payload only. **Privacy:** P10-46 screen-share policy. **Preview:** monospace preview text is an Appearance knob; P9-30 leftover visual pass. **Automation:** P10-49/P10-50 remainders. **App UX:** P9-24 first-success path; P10-55 F1 help.

---

Last updated: 2026-12-30 (security hardening pass on branch `ux-redesign`: long ordinary text is captured again without custom sensitive patterns, KWin D-Bus trust is limited to cursor reports, portal `Start` sends the parent window, imported autostart commands must be trusted local executables, dangerous bare snippet chords are refused, and backup temp/xdotool/pipe/export file handling is hardened; 46/46 ctest + smoke green; audit leftovers in §1. Prior 0.4.0 AppImage: `dist/Egoboard-0.4.0-x86_64.AppImage` built and validated; packaging copies the runtime to ASCII `/tmp` for appimagetool. Prior version bump to `0.4.0`. Prior inactive selection text: selected-row text is contrast-checked against the Active or Inactive highlight the style paints, so an unfocused window no longer leaves dark text on the dark inactive fill. Prior settings spin alignment: the touch floor stays on the spin box and editable combo, not on their internal editors. Prior compact UX: bulk-action bar above the list, density-synced command chrome, search Enter pastes the first match, Shift+Enter keeps the window open, Ctrl+C copies without pasting, Appearance knobs for source app / payload size / alternate rows / monospace preview. Next: P9-23 responsive layouts. Manual acceptance stays parallel. P10 remains unscoped. Prior revision notes condensed into §6; full text in `git log -- ROADMAP.md`.)
