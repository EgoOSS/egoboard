# Egoboard — Roadmap

> Local-first clipboard history for KDE Plasma. Qt 6.8 + KF6 Widgets, local-only, MIT.
> Constraints (binding for all new work): Qt Widgets + KF6 only (no QML rewrite); no cloud/account/telemetry/network listeners; no bundled themes/icons (runtime-discovered, read-only); `egoboard_core` stays QtCore+Sql-only; additive data-safe migrations; parameterized SQL; Wayland-safe paste (notification/portal over injection); QPalette + contrast floors; keyboard-first AT + `Reduce motion`; every item ships with headless ctest + `--smoke` (+ `--bench` where data-scale) and a release-checklist row.
> Full history of this file: `git log -- ROADMAP.md`.

**Revision 2026-12-16 (UI redesign passes 1–5):** the interface was restyled around a quieter, search-first shell while every action, shortcut, filter, setting and persistence path stayed intact. Pass 1: the window leads with the search field and places primary actions beneath it; 20 px shell margins/gaps; one quiet pill style for Filters/saved searches; hairline history rows (skipped when selected); centred, width-capped empty-state cards; the timeline loses its card and gains a baseline. Pass 2: preview header/transform bars sit on Base with single hairline rules and 32 px quiet actions; image/file panes match; the formatted-view toggle no longer lingers on plain text; Settings opens with a display heading and a save-model note. Pass 3: timeline baseline, groups empty state centred as a card. Pass 4: Usage dashboard gets a pinned header (Usage + aggregate + refresh), descriptions under section titles, a card for top apps, and the shell 20 px dialog margin. Pass 5: settings pages/dialog body use the 20 px section gap. Shared components: pill buttons, full-pill filter chips, toast/empty-state radius, search focus ring, quick-paste footer rule and number/type hierarchy, palette footer rule and roomier rows. `ctest` 45/45; no settings key, shortcut, storage query or behaviour change. Why: the previous passes fixed tokens and controls, but the shell still read as a toolbar-first list; this pass establishes the visual hierarchy (search → actions → data) and one card/rule language. Follow-up: Plasma Wayland visual acceptance at 100/125/150% (including the two popups) remains manual; the headless harness captured geometry/pixel evidence but the review was not eye-graded here. Debian 13 / Qt 6.8.2 compatibility is now upstream (`QTP0006` version guard; bounded manifest traversal via `QJsonObject::keys()`; `QString::fromLatin1` wallet names; `requires` checks for optional LayerShellQt hints). The pinned Debian 13 image digest and 2026-12-14 APT snapshot live in `packaging/ci/debian13`, with an offline Qt 6.8 workflow. The optional integrations build passed; CTest 45/45 and primary + SQLCipher-off smoke passed. No AppImage was rebuilt in this batch.

**Revision 2026-12-15 (P5-13 wiring threshold recheck):** remeasured the `ApplicationContext` constructor and `start()` composition wiring at 366 physical lines, still below the 400–500-line split trigger. The review is complete; defer any split until the wiring grows to that threshold. No code or runtime behavior changed.

**Revision 2026-12-14 (UI modernization pass, filter-chip keyboard):** the open Enter/Space decision is settled. On a focused filter chip, `Enter`/`Return` and `Space` remove that one filter — the same callback as the × button, so mouse and keyboard do one identical action (mirrors `TimelineStrip` Enter/Space activation; one Tab stop per chip is unchanged because the × stays `NoFocus`). Why both keys: buttons activate on Space and lists apply on Enter, and a keyboard-first app must not make the user guess which one a focused control takes; a wrong-key guess here costs only the same one-filter clear. Alternatives rejected: Enter-only (Space is the standard button key and screen-reader users press it), Space-only (Enter is the app's apply key everywhere else), and a second focus stop on the × (two stops, no visible ring, breaks the one-stop chip rule). Implemented in `UiHelpers::makeChip` via a small `ChipWidget::keyPressEvent`; covered by `tst_uidesign::filterChipEnterSpaceClearThisFilter` (Return, Enter and Space each fire once, a letter does not, × stays `NoFocus`); documented in `docs/usage.md` and the `?` cheatsheet. This closes the follow-up carried by the three earlier 2026-12-14 revision notes; the Plasma Wayland visual pass stays open. No milestone status changed; no settings key added; left uncommitted for review.

**Revision 2026-12-14 (shared design-token consolidation):** the spacing scale is now a 4 px grid with explicit page/section values; row glyphs are distinct from their icon tiles, badges have a named gap, and minimum widths/text measure are tokens. Page margins and framed QFrame surfaces use shared helpers; empty states gain more breathing room, a stronger title and a readable text measure. Values and behavior changes are covered in `tst_uidesign`; the separate Plasma Wayland visual pass remains open.

**Revision 2026-12-14 (UI token sweep):** replaced clear hardcoded spacing, widths and radii with their shared tokens: preview minimum width, app-filter floor, Groups toolbar icon, preview blur inset and command-palette key radius. Values remain unchanged from the local token pass; `tst_uidesign` pins the swept values. Plasma Wayland visual review remains open.

**Revision 2026-12-14 (UI modernization pass, popups and cheatsheet):** the same shared language now reaches the last surfaces the earlier passes left on the old look, with widgets, signals, order and behaviour unchanged. `CommandPalette::PaletteDelegate` paints the type icon in the same `iconTileFill` tile and the selected row with the same `rowAccent` bar as `EntryDelegate`; `QuickPasteMenu` gets a real row delegate (number chip, tiled type icon from the item icon, title/meta lines, selected accent) and its item text drops the painted "1  " prefix, so screen readers read the plain preview. `UiHelpers::styleReferenceTable` (alternating palette surfaces, token padding, no grid) plus `styleDialog`/`styleDialogButtons` give `ShortcutCheatsheet` the shared shell; its Close button now reaches the 32 px floor. The remaining `PreviewPane` buttons (Save/Cancel/Close, Copy Result/Revert, image zoom −/+/Fit) reach `TouchTargetCompact`, the blur overlay inset and the dashboard chart floors (120/110 px) move to named `DesignTokens` constants, and `FirstRunTour` uses `IconXl` instead of a 32 px literal. Tests: `tst_paletteui::historyRowsPaintTileAndAccent` and `tst_quickpaste::rowsCarryIconTileAndAccent` (real grabs), `tst_preview::previewButtonsReachTouchFloor`, `tst_cheatsheet::dialogShellPolishMatchesMainWindow`, `tst_uidesign::referenceTableAndDashboardHeightsFollowTokens`; `tst_cheatsheet` now links `egoboard_support` for the shared helpers. Why: the palette and quick-paste popups are the most-used surfaces after the main window, and they were the only ones that did not show the selection language. Follow-up: unchanged — Plasma Wayland visual pass at 100/125/150% (incl. the two popups and the cheatsheet). The filter-chip Enter/Space decision is settled separately (see the filter-chip keyboard revision note). No milestone status changed; no settings key added; left uncommitted for review.

**Revision 2026-12-14 (UI modernization pass):** the shipped widgets are restyled in place (no QML, no new surfaces, no behaviour change): one outer window margin and section gap from `DesignTokens::WindowMargin`/`SectionSpacing`; a shared rounded palette surface for search fields (`UiHelpers::styleSearchField`); larger card/popup/toast radius (`RadiusXl`) in the shared card helpers; a tiled content-type icon and a left accent bar on the selected history row (`IconTileSize`, `RowAccentWidth`, `iconTileFill`/`rowAccent` in `DesignTokens.h`, painted by `EntryDelegate`); a larger empty-state icon (`IconXl`); one keyboard stop per filter chip with a visible focus ring; tappable header controls (Filters button, filter combos, day combo, toolbar icon size, bulk-action bar as a card, preview header/transform bars with a separating rule and 32 px buttons). Colour comes only from `QPalette` roles, spacing/radii only from `DesignTokens`, motion still goes through `UiHelpers::animate` so `Reduce motion` skips it, and the responsive shell breakpoints are untouched. Why: the pre-pass UI already had tokens, but the top bar, list rows and preview header read as flat, cramped and hard to scan; this pass makes hierarchy, selection and tappable areas consistent without fighting Plasma themes. Follow-up: Plasma Wayland visual pass at 100/125/150% (recorded in the release checklist), and a check whether the shared search-field surface reads well on every installed scheme (contrast is pinned by `tst_uidesign::rowTileAndAccentFollowTheTokens` / `modernShellSpacingAndTappableControls`). No milestone status changed; no settings key added.

**Revision 2026-12-14 (UI modernization pass, dialog test coverage):** `SnippetDialog`, `DashboardDialog` and `AppearancePreview` now have real offscreen widget tests in the existing targets instead of app-build-only compilation: `tst_snippets` is a widget test (`SnippetDialog.cpp` + `HotkeyManager.cpp`, `QTEST_MAIN`) driving the polished heights/shell plus the create → preview → save → copy-expanded flow through the real dialog; `tst_dashboard` gains `dialogShellPolishMatchesMainWindow`; `tst_uidesign` compiles the three sources and gains `polishedDialogsConstructAndPaintOffscreen` and `appearancePreviewPaintsLiveTileAccentAndRows` (real grabs: selected highlight, `rowAccent` colour, blended tile over Base, delegate row metrics). The new flow check found and fixed a real bug: `SnippetDialog::onUpdate` lost the saved row because `reload()` cleared `m_currentId` via `currentRowChanged`, so it now remembers the id, re-selects and reloads the form (no widget/behaviour change beyond the broken save). Why: the dialog pass had no executable evidence for three of its surfaces. Follow-up: unchanged — Plasma Wayland visual pass 100/125/150% (the filter-chip Enter/Space decision is settled separately; see the filter-chip keyboard revision note).

**Revision 2026-12-14 (UI modernization pass, dialogs):** the dialog polish extends the main-window pass to settings, groups and the preview-adjacent dialogs, keeping widgets, signals, order, settings keys and behaviour unchanged. New shared helpers in `UiHelpers` (`styleDialog`, `styleDialogButtons`, `ensureControlHeight`, `styleFocusRing`) apply the same outer `WindowMargin`/`SectionSpacing` and the 32 px `TouchTargetCompact` floor everywhere instead of per-dialog literals. Applied to: `SettingsDialog` (top shell and every scroll page via `makeScrollable`, incl. reset buttons, combos, spins and edits; checkboxes/radios keep label-target height) and its two `palette(mid)` text spots (checking-KWin hint now `mutedColor()`, palette key chip padding/radius on tokens); `GroupsDock` container and `GroupDialog` (name edit, colour buttons, icon combo, Show all, toolbar icon size/height on tokens); `TransformChainDialog` (Up/Down/Remove/Clear and preview-adjacent buttons); `SnippetDialog` (Create/Update/Delete/Insert and name/shortcut edits); `ExportImportDialogs` (all five dialogs: path/folder edits, Browse, combos, spins, date edits, button boxes; CopyQ/restore long notes wrap); `DashboardDialog` shell; `FirstRunTour` shell buttons; and `AppearancePreview`, which now paints the same icon tile (`iconTileFill`, glyph centred in `tileSize`) and selected-row accent (`rowAccent`) as the live list instead of a raw `Mid` border. Why: dialogs were the last surfaces on default 11/6 px spacing with sub-32 px controls, so the main window read polished while its children did not. Follow-up: same Plasma Wayland visual pass (100/125/150%, incl. settings pages at narrow widths). The filter-chip Enter/Space question from the first pass is settled separately (see the filter-chip keyboard revision note). No milestone status changed; no settings key added.

**Revision 2026-12-13 (condensed rewrite):** re-condensed from the accumulated ~78 KB revision log into one page; no milestone status changed. Per-revision detail lives in `git log -- ROADMAP.md`; the ledger below keeps the chronology.

**Revision 2026-12-13 (forward horizon, expanded same day):** §P10 rewritten from 8 to 36 candidate proposals (P10-32–P10-67) in eight themed clusters — platform/supply chain, data sovereignty, capture/enrichment, search/scale, surfaces, engineering health, community, performance/footprint; future directions drafted from the Debian 13 build findings plus a pass over every shipped subsystem. Shipped status, P9 sequencing and the never-line unchanged. Each becomes Open work only through a scoped proposal review.

**Revision 2026-12-13 (P9-30):** plain-text-only previews are completed and default-on, with their own `tst_preview` suite; the toggle moved from Appearance to Search and Preview. No milestone status regressed.

**Revision 2026-12-13 (P9-31):** X11 scope reviewed and the parts that do not need a Plasma X11 desktop are delivered: an X11-only test suite plus a headless X server evidence script, and a settings-reflow fix that only xcb exposed. The deferred manual rows stay open with their environment recorded.

**Revision 2026-12-13 (P10-34 scoped):** the first P10 candidate passed its scoped proposal review (`docs/p10-34-lexical-search.md`); the evidence matrix `tst_searchlocales` shipped and pins 15 cells across tr-TR, de-DE and ja-JP, with the 7 failures recorded as tracked gaps. No tokenizer change: the ICU candidate is not in this SQLite build, trigram is a wider behavior change and `remove_diacritics 2` changes nothing (measured). The query-side variant layer is the next slice.

**Revision 2026-12-13 (hardening + build speed):** snippet expansion is now one pass over the template only (clipboard text is appended verbatim, never rescanned) and JSON import clamps out-of-range timestamps/size values in double space before the integer cast; six widget translation units moved into `egoboard_support` so the app and three test binaries compile them once. No milestone status changed.

**Revision 2026-12-13 (release 0.3.0):** version 0.3.0 ships, with the AppImage SQL driver set narrowed to SQLite only so optional client libraries cannot break packaging. Status, packaging script and checklist updated.

**Revision 2026-12-13 (list-model touch):** a dedup touch of an entry outside the loaded window now reloads the model so the now-newest entry appears at the top instead of being dropped silently; `tst_listmodel` covers the case.

**Status:** `v0.3.0` · Last updated: 2026-12-16 — UI redesign passes 1–5 committed (search-first shell, row/list surfaces, preview/settings/dashboard polish); Plasma Wayland visual rows remain open.  Qt 6.8.2 compatibility delivered: pinned Debian 13 image + package snapshot, full 45/45 CTest and SQLCipher on/off smoke; P5-13 wiring threshold rechecked at 366 lines; the split remains deferred below its trigger. UI modernization pass delivered in the working tree (uncommitted, for review): shared shell spacing, search/card/toast surfaces, tiled row icons with a selected-row accent, chip focus ring, tappable header/preview controls, the same dialog spacing/height/focus/contrast polish across settings, groups, transform-chain, snippet, export/import, dashboard and tour dialogs plus the appearance-preview tile/accent, and the palette/quick-paste tile+accent rows and cheatsheet table style, all palette- and token-driven; Plasma Wayland visual rows still open. P10-34 scoped with its evidence matrix delivered (7 tracked gaps; tokenizer unchanged); P9-31 X11 review delivered (Xvfb evidence green; Plasma X11 manual rows open); P9-30 code delivered (plain-text-only previews default-on; Wayland visual row open); P9-29 code delivered (responsive settings + dedicated Appearance page; Wayland visual rows open); P9-28 code delivered (manual AT/scale rows open); P9-27 in progress (Wayland manual acceptance remaining); P4-12 visible Wayland/GNOME-Mutter checks open; P2-B host-blocked validation scheduled after P9-20; P9-19 sessions and P9-20 participant validation pending; P7-16 X11 checks deferred to P9-31; P10 forward-horizon candidates drafted and expanded (§P10: P10-32–P10-67, eight clusters incl. performance & footprint).

## Shipped

History core (SQLite+WAL dedup, keyset paging, FTS5 + field/regex/OR/NOT filters, saved searches, tags, sort modes), capture (text/HTML/image/files, X11/Wayland trackers, data-control, layer-shell, pause/lock awareness), organize/paste (pins, nested groups, timeline, shortcuts, paste-as, portal/notification fallback), enrichment (OCR, code/link/color previews, 17 transforms + JS sandbox, snippets, KRunner/D-Bus, palette, tray, screencast blur), privacy/durability (sensitive detect/mark/redact/exclude, SQLCipher+KWallet, expiry/quota, trash undo, JSON/Markdown/CSV/HTML/image exports, JSON/Klipper/CopyQ imports, ZIP backups + restore, integrity check, redacted crash reports), responsive themed shell (R0–R6, P2-A–C), security hardening pass (D-Bus split/allowlist, capture dedup gate, theme TOCTOU, script trust boundary, caps, single-instance transport, Wayland-XML pins, AppImage provenance), shared-support static archive (183 compile units, ccache wiring), consistency sweeps, 1M-entry benchmark proof.

Phase evidence: P0, P1 docs/packaging/data-safety ✅ 2026-09-23; P2-A dashboard ✅ 2026-09-25; P2-B `.zip` ◐ (implementation complete; manual validation pending); P2-C CopyQ import ✅ 2026-10-16; P2 docs ✅ 2026-10-22; P3-4…8 ✅ 2026-11-23; P4-9 ✅ 2026-11-23; P4-10 ✅ (gates 2026-12-01); P4-11 ✅ 2026-11-29; P4-12 ◐ (warning contract covered 2026-12-12; visible Wayland UI + GNOME/Mutter rows pending; X11 deferred to P9-31); P7-16 ◐ (delivered 2026-12-12; compositor/touch acceptance pending); P7-17 ✅ 2026-12-12; P9-19 ◐ (protocol delivered; sessions open); P9-20 ◐ (draft delivered; validation open); P9-28 ◐ (code delivered 2026-12-13); P9-29 ◐ (responsive settings + Appearance page delivered 2026-12-13; Wayland 125%/150% visual rows pending); P9-30 ◐ (plain-text-only previews delivered 2026-12-13; Wayland visual row pending); P9-31 ◐ (X11 scope review + Xvfb evidence delivered 2026-12-13; Plasma X11 manual rows open).

Gates at last full record (2026-12-01): build clean, `ctest` 36/36, `--smoke` OK, ASan+UBSan 36/36, TSan 35/35, sweeps PASS, `--bench` budgets held. Latest batch (2026-12-13): `./scripts/test.sh` 44/44 + smoke (P9-28/P9-29/P9-30/P9-31), clean build 7m20 s, 14-stage bench pass; `scripts/check-x11.sh` (Xvfb + xfwm4, xcb) smoke OK, 7/7 + 2/2.

## Open work (delivery order)

1. **P4-12 manual rows (manual, host-blocked)** — preflight 2026-12-12: KWin 6.8.3 advertises `ext_data_control_manager_v1` v1 + `zwlr_layer_shell_v1` v5; `tst_layershell` 8/8 on KWin; `tst_datacontrol` asserts missing-global names + QClipboard fallback. Remaining: visual Settings/quick-paste acceptance on Plasma Wayland; missing-protocol warning + no-crash fallback on GNOME/Mutter (no `gnome-shell`/GUI driver here). X11 row deferred to P9-31.
2. ~~**P5-13 composition-root split** — threshold review delivered 2026-12-15: constructor + `start()` wiring remains at 366 lines, below the 400–500 trigger; split deferred until remeasurement reaches it. Seam coverage closed 2026-12-04 (tracker + storage fakes).~~
3. ~~**P5-14 consistency sweeps** — delivered 2026-12-11 (four sweeps as ctest entries).~~
4. **P6-15 performance budgets** ◐ — p50/p95 baselines + fail-on-regression policy (`baseline-100000.json`, gate p95 > ×1.25 + 50 ms); keyset O(1) depth proof; VACUUM-never-blocks proof; `baseline-500000.json`; 1M run passed all absolute budgets. Remaining: real scroll FPS for `EntryDelegate` at 50k+ rows (manual, needs a compositor).
5. **P7-16 UX tails** ◐ — delivered: contrast floors, accessible tree metadata, touch swipe, O(1) count cache, three-level drawer keyboard/count coverage, rendered count-change verification at 1.25/1.5 scale. Remaining manual: Wayland fractional-scale/touch/HiDPI, nested-count legibility, high-contrast keyboard-only acceptance; X11 rows deferred to P9-31.
6. ~~**P7-17 discoverability** — delivered 2026-12-12.~~
7. **P8-18 release gate (repeated per release)** — clean build; 100% `ctest` + offscreen `--smoke`; `--bench=100000` at/above baseline; sanitizers clean; manual X11 + Plasma Wayland smoke; SQLCipher on/off compile + smoke; release-mode AppImage (pinned tools, clean scan, signature).
8. ~~**AppImage host reproducibility** — delivered 2026-12-15: Debian 13 / Qt 6.8.2 fixes are upstream (guard QTP0006; copy manifest keys within the existing size bound; check optional LayerShellQt hints with `requires`; use `QString::fromLatin1` for wallet names), and the pinned image digest + 2026-12-14 package snapshot now have an offline Qt 6.8 gate. SQLCipher-off CMake linkage uses `SQLite::SQLite3`; the full gate passed CTest 45/45 and smoke with SQLCipher on/off. The earlier compatibility-trial AppImage (179 bundled libs) passed packaged `--smoke`; no AppImage rebuild was part of this delivery.~~
9. **P9-19 usability research** ◐ — protocol and templates delivered; run sessions, report sample limits + reproducible evidence, prioritize findings without retaining clipboard content or participant identifiers.
10. **P9-20 task flows and interaction contracts** ◐ — draft delivered (`docs/task-flows.md`); validate with P9-19 findings, name tests for uncovered contracts, complete Wayland UI checks; X11 deferred to P9-31.
11. **P2-B milestone validation (manual, host-blocked)** — after P9-20. Automated coverage (2026-12-12): round-trip/overwrite, cancel cleanup, corrupt/hostile archives, encryption-state mismatch, 50k-entry backup/restore; gate 40/40 + smoke. Still needed: Plasma Wayland UI flow and SQLCipher encrypted-backup preservation; X11 row deferred to P9-31.
12. **P9-27 privacy and bounded-result truth** ◐ — delivered: malformed `keepPinned` rejection; live `PrivacyBlur` re-apply with guarded hover/focus reveal; regex incomplete-results surfacing; oversized scans report "incomplete"; UTF-8 byte accounting for MaxItemBytes in both capture paths. Remaining: Wayland manual acceptance.
13. **P9-28 keyboard and contrast closure** ◐ — delivered 2026-12-13: cheatsheet arrow navigation that skips section titles (focus lands on the table), transform-chain `Enter`/`Delete`/`Alt+↑↓` with focus returned to the chain list, hint text plus `metaTextColor`/`timelineCaptionColor` derived through `TextAppearance::ensureContrast` instead of raw `QPalette::Mid`, exactly-once quick-paste activation covered for click+activated and Enter. New `tst_chaindialog`/`tst_quickpaste`; `tst_cheatsheet`/`tst_uidesign` extended. Remaining manual: Orca review and 125%/150% on Plasma Wayland.
14. **P9-29 responsive settings and dedicated Appearance section** ◐ — delivered 2026-12-13: Appearance is its own sidebar page (theme, icon theme, text size, text colors, density, timestamps, row options, live preview) and has its own *Reset this page* (`SettingsPage::Appearance`; a General reset no longer touches appearance). Every page reflows to the viewport width: long option labels wrap at word boundaries (original text kept for search and for the redaction-kind lookup, now stored as data), form rows stack label over field, and one-line labels gain word wrap; the reflow re-runs on resize and on font change. `tst_uidesign` proves a pseudo-long probe page fits 560/600/800/1366 px at 100/125/150% text with no horizontal scrollbar and that the wrap restores; `tst_settings` pins the page-scoped Appearance reset. Remaining manual: Plasma Wayland visual pass at 125%/150%.
15. **P9-30 plain-text-only previews** ◐ — delivered 2026-12-13: the Search and Preview page owns the default-on toggle (it left the Appearance page); text/HTML entries render as plain text with no syntax colours, links or swatches, images as their OCR text or a translated size summary, files as a text list; the pane re-renders live on a settings change, the formatted view stays available per HTML entry, and sensitive blur plus stored/pasted content are untouched. New `tst_preview`; `tst_settings` pins default, persistence and page-scoped reset; diagnostics reports `plainTextOnly`. Remaining manual: Plasma Wayland visual pass.
16. **P9-31 deferred X11 compatibility review** ◐ ← next — delivered 2026-12-13: the X11 pieces stay behind the existing seams (`X11ActiveWindowTracker`, XTest/xdotool inside `AutoPaster`, the `PortalPaster` decision) and shared paths were not changed into X11-only ones; new `tst_x11` proves active-window title + `/proc` process, X11 clipboard capture with source metadata, the paste focus guard falling back to the manual notification, and XTest availability; `scripts/check-x11.sh` runs the smoke check plus 9 suites on Xvfb + xfwm4; the run exposed and fixed a stale settings horizontal scrollbar on xcb. Remaining manual: the deferred rows that need a logged-in Plasma X11 session (P2-B backup UI, P4-12 layer-shell/theme rows, P7-16 scale/touch rows, P9-19–P9-30 visual/AT rows, shortcuts, tray, autostart, cross-app XTest paste), recorded in the release checklist with environment and result.

Out of horizon (never-line): no semantic search, LAN-sync pairing, or browser companion without a fresh scoped proposal (privacy/compat/dep/migration/perf review each); cloud/account/telemetry/AI-exfiltration/listeners never.

## Delivery ledger (condensed; full detail in `git log`)

- 2026-12-15 — Debian 13 / Qt 6.8.2 compatibility delivered: QTP0006, manifest traversal, wallet literals, LayerShellQt hints, and the SQLite fallback target are compatible; the pinned image/snapshot and offline Qt 6.8 workflow are in place. Final result: `100% tests passed, 0 tests failed out of 45`; primary and SQLCipher-off smoke checks passed. No AppImage rebuild.
- 2026-12-15 — P5-13 wiring threshold recheck: `ApplicationContext` constructor + `start()` remain at 366 lines, below the 400–500 split trigger; no split or runtime change was warranted.
- 2026-12-14 — shared design-token consolidation: widened the spacing/radius scale, named page and section margins, added row-icon and badge-gap metrics plus minimum-width/text-measure tokens; `UiHelpers` centralizes QFrame card styling and page chrome, while empty states gain section spacing, a stronger title and a capped text width. `tst_uidesign` pins row geometry and token values. Follow-up: Plasma Wayland visual pass at 125%/150%; no storage, search, shortcut or paste behavior changed.
- 2026-12-14 — UI token sweep: named the preview width, app-filter floor, Groups toolbar icon, blur-label inset and command-palette key radius; call sites use shared tokens. `tst_uidesign` pins the swept values; no behavior change intended.
- 2026-12-14 — filter-chip keyboard decision (uncommitted, for review): `Enter`/`Return` and `Space` on a focused chip remove that one filter (same callback as ×); implemented in `UiHelpers::makeChip` (`ChipWidget::keyPressEvent`), × stays `NoFocus` (one Tab stop per chip); `tst_uidesign::filterChipEnterSpaceClearThisFilter`; `docs/usage.md` and the `?` cheatsheet updated. Why: one identical action for mouse and keyboard, no key guessing, mirrors the timeline strip. Follow-up: Plasma Wayland visual pass only.
- 2026-12-14 — UI modernization pass, popups and cheatsheet (uncommitted, for review): `CommandPalette` rows and the new `QuickPasteDelegate` paint the shared icon tile and selected-row accent; quick-paste item text drops the painted number prefix; `UiHelpers::styleReferenceTable` gives `ShortcutCheatsheet` the shared dialog shell; remaining `PreviewPane` buttons, the blur inset and the dashboard chart floors use tokens; `FirstRunTour` uses `IconXl`. New slots in `tst_paletteui`, `tst_quickpaste`, `tst_preview`, `tst_cheatsheet` and `tst_uidesign`; `tst_cheatsheet` links `egoboard_support`. Why: the most-used popups now show the same selection language as the list. Follow-up: Plasma Wayland visual pass 100/125/150% incl. both popups and the cheatsheet — manual steps and the result table are recorded under “Open tails” (2026-12-14).
- 2026-12-14 — UI modernization pass (uncommitted working-tree changes for review; no commit): `DesignTokens.h` gained `SpaceXl`, `RadiusXl`, `IconXl`, `WindowMargin`, `SectionSpacing`, `IconTileSize`, `RowAccentWidth`, `iconTileFill()` and `rowAccent()`; `UiHelpers.cpp` gives search fields one rounded palette surface, cards/toasts the larger radius, empty states a larger icon, and filter chips a single keyboard stop with a focus ring; `EntryDelegate.cpp` paints the type icon in a tile and a contrast-checked accent bar on the selected row; `MainWindow.cpp` uses the shared margin/section spacing, 32 px filter controls, a smaller toolbar icon size, and the bulk bar as a card; `PreviewPane.cpp` separates its header with a rule and raises its bars/buttons to the tappable floor. `tst_uidesign` gained `modernShellSpacingAndTappableControls` and `rowTileAndAccentFollowTheTokens`, and the row-metrics pin now follows the tile. Why: clearer hierarchy, selection and touch targets with no behaviour, settings or QML change. Follow-up: Plasma Wayland visual pass at 100/125/150% and the release-checklist rows.
- 2026-12-14 — UI modernization pass, dialogs (uncommitted, for review): `UiHelpers` gained `styleDialog`/`styleDialogButtons`/`ensureControlHeight`/`styleFocusRing`; settings pages/buttons, `GroupsDock`/`GroupDialog`, `TransformChainDialog`, `SnippetDialog`, all `ExportImportDialogs`, `DashboardDialog` and `FirstRunTour` use the shared margin/section spacing and 32 px floor; `SettingsDialog` `palette(mid)` hint replaced by contrast-checked `mutedColor()`; `AppearancePreview` paints the live tile/accent. `tst_uidesign` gained `dialogHelpersApplySharedSpacingAndHeights` and `dialogPolishReachesGroupsSettingsAndPreviewDialogs`. Why: one shell language in every child dialog, no behaviour/settings change. Follow-up: Plasma Wayland visual pass 100/125/150% incl. narrow settings pages.
- 2026-12-14 — UI modernization pass, dialog test coverage (uncommitted, for review): `tests/CMakeLists.txt` links `SnippetDialog.cpp`/`HotkeyManager.cpp` into `tst_snippets` (now `QTEST_MAIN`) and `AppearancePreview.cpp`/`DashboardDialog.cpp`/`DashboardStats.cpp`/`SnippetDialog.cpp`/`HotkeyManager.cpp` into `tst_uidesign`; new slots in `tst_snippets` (shell heights + create/preview/save/insert flow), `tst_dashboard` (dialog+panel shell) and `tst_uidesign` (construct/show/grab all three, preview tile/accent paint). Bug found by the flow test and fixed in `SnippetDialog::onUpdate` (saved row/form preserved across `reload()`). Why: executable evidence for the polished dialogs, not compilation alone.
- 2026-12-13 — release 0.3.0 (AppImage built, validated, packaged smoke OK): version bumped from 0.2.1 in `CMakeLists.txt`, `packaging/appimage/build-appimage.sh`, `docs/release-checklist.md` and this status line; AppImage bundles only the SQLite driver instead of every `sqldrivers` plugin, because copying the optional Firebird driver failed dependency bundling on hosts without `libfbclient`. `dist/Egoboard-0.3.0-x86_64.AppImage` (69 MB) passed every validation row and the packaged `--smoke`; deployed to `~/Applications/Egoboard`.
- 2026-12-13 — list-model touch fix (tests 45/45 + smoke): `ClipboardListModel::onEntryTouched` refreshed only filtered views when the touched entry was outside the loaded window, so in the plain Newest view a dedup touch of an older, not-yet-loaded entry was lost and the entry never rose to the top. It now reloads from page 1 for that case; `tst_listmodel::touchingEntryOutsideWindowReloadsToTop` fills two pages, touches an off-window entry and asserts one reset plus row 0.
- 2026-12-13 — hardening + build-speed batch (tests 45/45 + smoke): snippet expansion rewrote itself as a single pass over the template, so a placeholder-looking string inside the clipboard payload (`{{date}}`) is pasted literally instead of expanding; JSON import clamps timestamps and byte sizes in double space before the `qint64` cast (a `1e308` value was undefined behaviour and a negative `sizeBytes` corrupted the disk-cap sum) and drops negative sizes; both paths gained test slots. Build: `EntryDelegate`, `ExportImportDialogs`, `GroupsDock`, `SettingsStructure`, `TimelineStrip`, `TransformChainDialog` moved into `egoboard_support`, removing seven duplicate translation-unit compiles across the app and three test binaries.
- 2026-12-13 — P10-34 scoped + evidence matrix (tests 45/45 + smoke): the first P10 candidate passed its scoped proposal review (`docs/p10-34-lexical-search.md`) and the smallest useful part shipped — `tst_searchlocales` measures 15 cells over tr-TR, de-DE and ja-JP through the real search path and prints the SQLite version and the live FTS DDL. 8 cells pass, 7 are tracked gaps (tr-TR dotless-ı splits one word into two tokens, de-DE ß↔ss, ja-JP mid-run and full-width), each pinned with `QEXPECT_FAIL` so a fix lands as a failing XPASS. No tokenizer change: ICU is absent from this SQLite build, `remove_diacritics 2` changes nothing (measured) and trigram is a wider behavior change; query-side orthographic variants are the next slice.
- 2026-12-13 — P9-31 X11 compatibility review (partial; tests 44/44 + smoke; `scripts/check-x11.sh` 7/7 + 2/2 on Xvfb/xcb): audit confirms the X11-only code stays behind `ActiveWindowTracker`/`AutoPaster`/`PortalPaster` seams; new `tst_x11` covers tracking, capture source metadata, the paste focus guard and XTest availability; the evidence script runs smoke plus nine suites on Xvfb + xfwm4. Found and fixed an xcb-only stale settings horizontal scrollbar (layout activation + one queued reflow). Plasma X11 manual rows remain open in the release checklist with environment recorded.
- 2026-12-13 — P9-30 plain-text-only previews (tests 43/43 + smoke): default-on mode on Search and Preview renders text/HTML as plain text, images as OCR or a size summary and files as a text list, with a live re-render on toggle, a per-entry formatted reveal and sensitive blur untouched; new `tst_preview`, `tst_settings` default/persistence/page-scope coverage, and `plainTextOnly` in diagnostics.
- 2026-12-13 — P9-29 responsive settings + dedicated Appearance page (tests 42/42 + smoke): Appearance owns colour/icon theme, text size and colours, density, timestamps, row options and the live preview with its own page-scoped reset (`SettingsPage::Appearance`; General reset no longer changes appearance). New `SettingsStructure::reflowPage`/`installResponsiveReflow` wrap long option labels, stack form rows and wrap one-line labels on viewport resize and font change; every page goes through it, redaction-kind toggles carrying their kind as data so wrapped labels cannot break Redact; `tst_uidesign` fits a pseudo-long page at 560/600/800/1366 px and 100/125/150% text with no horizontal scrollbar, `tst_settings` pins the scoped reset.
- 2026-12-13 — P9-28 keyboard/contrast closure (tests 42/42 + smoke): cheatsheet table navigates shortcut rows only (section titles non-selectable, keyboard skip), transform chain dialog gains Enter/Delete/Alt+↑↓ with accessible names and focus return, hints and secondary/caption text routed through the contrast-checked path (HintLabel, `metaTextColor`, `timelineCaptionColor`), quick-paste exactly-once proven for click+activated and Enter; tests 42/42 + smoke. Same day: hardening/build-speed batch: shared `egoboard_support` archive (230 → 183 compile units, ccache), FilterSpec normalization, 500-row page cap, transactional clear/soft-delete rollback, UTF-8 capture clipping (512 KiB regression), file-list/RichText bounds, async key-read lifetime, private SQLCipher probe; tests 40/40 + smoke; ASan/UBSan 40/40; bench 14/14. Same day: P9-27 progress ×4. Also 2026-12-13 — roadmap forward-horizon addendum: P10-32–P10-39 drafted (platform longevity, distribution beyond AppImage, non-ASCII lexical search, CLI + D-Bus contract, hostile-input fuzzing, i18n, multi-year DB health, governance), then expanded to P10-32–P10-58 across seven clusters (adds: reproducible builds, protocol watch, work-spaces, backup signing, device migration, retention v2, screen-share policy, OCR pluggability, image intelligence, snippet templates, quick-actions, query grammar, 10M-entry ceiling, time-machine timeline, interchange standard, user manual, property/replay tests, visual/coverage gates, community content pipeline), then a Cluster H optimization pass to P10-67 (startup budget, memory discipline, capture ceiling, FTS amortization, scroll path, SQLite audit, artifact size, idle power, build time — all bench-gated, zero behavior change) — proposals only, never-line unchanged.
- 2026-12-12 — P4-12 Wayland preflight (KWin observations, `tst_layershell` 8/8); P9-19 protocol; P9-20 draft; P7-16 UX tails (contrast, keyboard, touch, count rendering, O(1) cache, drawer coverage at 1.25/1.5); P7-17 diagnostics; P6-15 1M benchmark; P2-B preflight + encryption-state guard; P9-27/28 audit + P9-29–31 planning.
- 2026-12-11 — release 0.2.1 (AppImage built, validated, packaged smoke OK); AppImage supply-chain hardening (pinned appimagetool 1.9.1 + Type-2 runtime 20251108, no path-`eval`, fail-closed release mode); hardening audit (CopyQ bomb cap, default-Release fortify, scratch-dir TOCTOU re-check, probe kills); P6-15 scale proofs; P5-14 sweeps; groups-panel + minimal search-first UX passes.
- 2026-12-10 — backup restore rejects oversized fallback-bundle manifests; database-handle audit PASS.
- 2026-12-04 — P5-13 seam coverage (`FakeClipboardStorage`); CSV formula-injection neutralization; timeline test anchoring.
- 2026-12-01 — P4-10/11/12 gate close-out; hermetic sanitizer runs; probe honesty.
- 2026-11-29 — security hardening pass (D-Bus, CaptureGate, theme TOCTOU, script boundary, caps, transport, Wayland-XML pins, crash-report redaction; 18 new slots); P4-11 lifecycle fixes (async probes, bounded queues, watchdogs; 5 new slots).
- 2026-11-23 — P3 close-out; P4-9 sanitizers green; P4-10 capture/paste reliability (8 new slots).
- 2026-10-16→26 — P2-C CopyQ import; P2-B `.zip` implementation (Xvfb X11 flow verified); P2 docs; P3 correctness (dedup blob safety, merge, trash metadata, savepoint deletes, honest caps).
- 2026-09-20→25 — P0/P1 foundations, docs, packaging tests, R6 portal/screencast/KRunner, accessibility, tour, responsive shell, tray, crash reports; P2-A dashboard.
- 2026-09-20–23 — R0–R3 shell/list/popups; U11–U20 undo, motion, states, notifications, export, threading.

## Open tails (manual verification, verbatim)

- Best-effort screencast limits: absence of a recognizable node reads as inactive; positive case needs a manual Plasma Wayland check.
- The live portal handshake itself needs a compositor (manual Plasma Wayland check).
- Compositor-dependent behavior stays manual per `docs/release-checklist.md`.
- G10 fractional-scale + full touch/HiDPI validation.
- `EntryDelegate` scroll FPS at 50k+ rows: needs a compositor, so it is a manual row in `docs/release-checklist.md` §1; `--bench` covers the data path, not the frame rate.
- **Popups/cheatsheet visual pass (2026-12-14 pass, manual):** on Plasma Wayland, with the current uncommitted build, check the command palette (`Ctrl+K`), quick-paste popup (`Meta+V`) and shortcut cheatsheet (`?` in the history window) at 100%, 125% and 150% display scale. At each scale, confirm: (1) no cut-off text or icons; (2) the icon tile and the selected-row accent bar are visible and the selected row stays readable; (3) the quick-paste number and the cheatsheet Close button are reachable and not clipped; (4) no horizontal scroll bar appears. Record one result per cell below (`pass`, or the fault you saw plus the scale). Faults become a new revision note and a fix; they do not change milestone status.

  | Surface | 100% | 125% | 150% |
  | --- | --- | --- | --- |
  | Command palette (`Ctrl+K`) | not checked | not checked | not checked |
  | Quick-paste popup (`Meta+V`) | not checked | not checked | not checked |
  | Shortcut cheatsheet (`?`) | not checked | not checked | not checked |

## Quality gates (every batch)

`cmake --build build && ctest --test-dir build --output-on-failure && QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke` (ctest includes the four source sweeps: `check-designtokens`, `check-tr`, `check-sqlcipher`, `check-qsqldatabase`), plus `--bench` budgets where data-scale (`--bench=100000` gates p95 against `bench/baseline-100000.json`), sanitizer suites (`build-asan`/`build-tsan`, hermetic: offscreen + supp files), and `check-qsqldatabase.sh`. New/changed widgets get offscreen tests (geometry at 600/800/1366 px, contrast over installed schemes, no fixed-pixel regressions). Boundary check: no `QtWidgets`/`KF6` in `src/core`; feature flags in `SettingsManager` with `changed()` → live UI reaction → diagnostics entry.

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

Research/design sequence, not shipped behavior. Builds on the current `FirstRunTour`, `DesignTokens`, `UiHelpers`, responsive shell, `Settings ▸ Diagnostics` and widget tests; no parallel UI architecture or telemetry. Dates intentionally unset; IDs and dependencies define order. Every implementation stays within Qt Widgets + KF6 and the local-only/privacy constraints, adds widget tests and a release-checklist row, and runs the headless test/`--smoke` gate; `--bench` for changed data paths.

**Platform order:** Wayland-first; keep shipped X11 behavior and shared regression coverage; defer X11-specific expansion and the deferred manual parity rows from P2-B, P4-12, P7-16 and P9-19–P9-30 to P9-31.

### P9-19 — Evidence-led usability research
**Objective:** Replace assumptions with evidence about where people lose time or confidence in the core workflows.
**Deliverables:** consent-based protocol with synthetic entries (capture/retrieval, search recovery, pin/group/delete/undo, privacy settings, backup/restore); observation template; de-identified findings register (success, time, errors, confidence). Include keyboard-only and AT participants; observe Plasma Wayland; no real clipboard payloads, no telemetry.
**Dependencies:** none.
**Acceptance:** protocol documented before sessions; findings state sample limits and tie each issue to reproducible evidence; nothing personal retained; findings traceable into later milestones; checklist row added.

### P9-20 — Task flows and interaction contracts
**Objective:** Make frequent actions predictable across the main window, quick-paste popup, palette and settings.
**Deliverables:** research-backed flow/state maps for capture → find/filter → preview → paste, quick-paste, `Ctrl+K`/`>` commands, pin/group/delete/undo, settings search, backup/import/restore — keyboard focus, Escape/Back, empty/loading/error states, stale selections, permission fallbacks, destructive recovery on existing surfaces.
**Dependencies:** P9-19.
**Acceptance:** each flow names entry point, success state, recovery and keyboard path; each rule maps to a Qt Test case or named manual step; no network service, new toolkit, or `egoboard_core` boundary change.

### P9-21 — Accessibility and input parity
**Objective:** Validate assistive use end to end, beyond the accessible names and keyboard coverage already present.
**Deliverables:** accessibility inventory and test matrix (history/search, preview, quick-paste, palette, timeline, groups, settings, dashboard, dialogs, tour): roles/names, focus order/restoration, keyboard operation, state, contrast, text scaling, touch targets, `Reduce motion`.
**Dependencies:** P9-20.
**Acceptance:** automated tests for custom-control metadata, keyboard navigation, focus recovery; screen-reader pass (Orca where available) + keyboard-only acceptance on Plasma Wayland; high-contrast, pseudo-long translations, 125%/150%. X11 equivalents deferred to P9-31; offscreen tests are not compositor or screen-reader evidence.

### P9-22 — Visual consistency and theme integrity
**Objective:** Coherent hierarchy, states and affordances without fighting Plasma themes.
**Deliverables:** component/state inventory (actions, hover/focus/selection/disabled, sensitive previews, empty/error/loading panels, dialogs); consolidate drift through `DesignTokens`, `UiHelpers`, `QPalette`, `TextAppearance`, runtime-discovered icons/schemes; shared apply path; no hardcoded palette or bundled assets.
**Dependencies:** P9-21.
**Acceptance:** sweeps + contrast tests pass; light/dark/high-contrast schemes keep readable text, focus, selected rows; missing optional resources degrade to system default; manual visual review recorded; checklist row added.

### P9-23 — Responsive layouts and touch validation
**Objective:** The narrow/medium/wide shell, settings sidebar, preview and group drawers stay usable at real window sizes and input scales.
**Deliverables:** boundary geometry tests for the 560/640/720/1100 px thresholds; widget coverage for history, settings, popups, preview, nested groups; documented minimum-size/overflow behavior; extend (not duplicate) the fractional-scale/touch/narrow-drawer checklist.
**Dependencies:** P9-22.
**Acceptance:** offscreen tests cover threshold transitions and 600/800/1366 px; Plasma Wayland manual checks at 125%/150% (no clipped/unreachable controls, touch scroll/tap, visible group counts). X11 checks deferred to P9-31; compositor evidence recorded separately.

### P9-24 — First-success onboarding
**Objective:** A new user completes the first useful capture → find → paste cycle without onboarding as prerequisite or privacy weakening.
**Deliverables:** research-backed updates to the five-step `FirstRunTour` and no-history empty state — clear first-success path, truthful platform/permission guidance, obvious skip/replay/help; keep privacy/backup cautions; create no sample clipboard data; align the stale tour-step count in `AGENT.md`.
**Dependencies:** P9-23.
**Acceptance:** `tst_tour` (first-run, skip/dismiss, completion, replay, accessible progress) and `tst_uidesign` (empty state, keyboard activation) pass; a manual first-run task succeeds on Wayland without storing personal content or requiring optional integrations (X11 task deferred to P9-31).

### P9-25 — Perceived performance and state feedback
**Objective:** Keep the interface responsive and honest about work, complementing the storage benchmarks and first-page skeleton.
**Deliverables:** local, non-telemetry timing baseline (cold first page, search-to-results, preview opening, quick-paste activation on synthetic 50k+ histories); state rules for fast/slow completion, stale results, empty results, errors, cancelable long operations; reuse existing loading helpers and the P6-15 benchmark — no second performance system.
**Dependencies:** P6-15, P9-24.
**Acceptance:** published p50/p95 interaction timings with explicit targets; tests prove loading feedback clears, stale content never presented as current, selection/focus preserved, reduced motion disables shimmer; data-path changes within `--bench=100000` budgets. Update the real-compositor 50k+ scroll-FPS row; headless timing is not frame-rate evidence.

### P9-26 — Privacy-preserving feedback and iteration loop
**Objective:** Turn user feedback into visible product decisions without telemetry, accounts, cloud services or automatic submission.
**Deliverables:** local opt-in feedback template/flow the user reviews and explicitly exports (optionally from the sanitized `DiagnosticsSnapshot`); maintainer triage/disposition process mapping findings to change, deferred item, or documented no-change; feeds the next research cycle. Never include clipboard contents, source-app/window names, local paths, or unreviewed diagnostic data by default.
**Dependencies:** P9-19 through P9-25.
**Acceptance:** tests prove the default feedback artifact excludes clipboard payloads and sensitive/local identifiers, is created only on explicit user action, never automatically transmitted or persisted; the checklist records one complete pilot loop from opt-in feedback to documented disposition.

### P9-27 — Privacy policy and bounded-result truth
**Objective:** Privacy, retention, search and preview behavior match the limits actually enforced — without hiding uncertainty or unbounded GUI-thread work.
**Deliverables:** trace `ClipboardWatcher`, `WlrDataControlHelper`, `SensitiveDataDetector`, `MaxItemBytes` together; reconcile the 20k-character custom scan, 5 Mi-character built-in scan, 32 MiB entry ceiling, UTF-8 byte accounting, Wayland's 5 MiB offer cap; explicit safe outcome for payloads that cannot be fully checked; reject malformed `ExpireRule::keepPinned`; incomplete-results state for capped regex searches; live `PrivacyBlur` re-apply and guarded hover/focus reveal during screen-share detection; clipboard data stays out of diagnostics/logs.
**Dependencies:** P9-19, P9-20, P9-25, P6-15 gate.
**Acceptance:** tests place sensitive matches beyond scan boundaries and exercise multibyte text at the byte limit through both capture paths; incomplete scans never presented as clean; malformed retention booleans cannot expire pinned history; capped regex searches report incomplete; `PrivacyBlur` updates the selected preview without reselection; sharing indicator stays best-effort with a clearly signaled reveal. `./scripts/test.sh` + `--smoke`; storage/query changes within `--bench=100000` p95; Wayland manual checks here, X11 row deferred to P9-31.

### P9-28 — Keyboard and contrast closure for existing surfaces
**Objective:** Close verified keyboard and secondary-text gaps in shipped widgets before the broader accessibility and visual-consistency work is treated as complete.
**Deliverables:** navigable, AT-exposed shortcut cheatsheet; keyboard transform add/remove/reorder in `TransformChainDialog` with focus preserved; hint and secondary text (including the appearance preview) through contrast-checked `TextAppearance` instead of raw `QPalette::Mid`; exactly-once quick-paste activation for mouse and keyboard.
**Dependencies:** P9-21, P9-22, P9-23.
**Acceptance:** Qt tests navigate every cheatsheet row and add/remove/reorder transforms keyboard-only with AT roles/names and focus return; contrast tests cover actual hint/preview foregrounds across light/dark/high-contrast schemes; quick-paste click, double-click and Enter cause at most one paste; keyboard-only + Orca review + 125%/150% on Plasma Wayland (X11 deferred to P9-31); `./scripts/test.sh` + `--smoke`.

### P9-29 — Responsive settings and dedicated Appearance section
**Objective:** Every settings page usable without a horizontal scrollbar; appearance controls as a first-class section.
**Deliverables:** move color-scheme, icon-theme, text-size, text-color and live-preview controls into a dedicated Appearance sidebar page; keep preview-enrichment controls in Search and Preview; reflow wide form rows at narrow widths; evaluate (without duplicating) a stronger-contrast preset, preview wrapping/max-lines, settings density — only if supported by P9 research.
**Dependencies:** P9-19, P9-21, P9-22, P9-23.
**Acceptance:** no horizontal scrollbar at supported minimum width or 600/800/1366 px; widget tests per page at minimum/narrow/wide, 125%/150%, pseudo-long labels; Appearance keyboard-reachable with values still saving/resetting/searching/applying through the existing path; candidate review records accept/defer with no duplicate keys; `./scripts/test.sh` + `--smoke`.
**Delivered (2026-12-13):** dedicated Appearance page (already in `7a501c0`) with its own page-scoped reset; `SettingsStructure::reflowPage()`/`installResponsiveReflow()` wrap long option labels, stack form rows (`WrapLongRows`) and wrap one-line labels, re-running on viewport resize and font change; the dialog routes every page through it in `makeScrollable()`; redaction-kind toggles keep their kind name as widget data, so a wrapped label cannot break `Redact`. Offscreen coverage: `tst_uidesign::settingsPagesFitWithoutHorizontalScroll` (560/600/800/1366 px × 100/125/150% text, pseudo-long labels, widest-child diagnostics), `settingsPageReflowWrapsAndRestoresOptionText` (wrap, search still matches, single line returns), `tst_settings::resetAppearanceRestoresDefaults` + General scope. Gate 42/42 + smoke. Remaining manual: Plasma Wayland visual check at 125%/150% (recorded in the release checklist).

### P9-30 — Plain-text-only entry preview mode
**Objective:** Previews as text only, enabled by default.
**Deliverables:** persistent `Plain-text-only previews` setting, default `true`, applied live; text/rich-text records show plain text (no active HTML, syntax/link/color rendering); images show OCR text or a translated type/size summary; files show a text list; no embedded image or rich-HTML widgets in this mode; toggling off restores per-type preview; sensitive blur stays independent; stored records and paste payloads never mutated.
**Dependencies:** P9-20, P9-21, P9-22, P9-29.
**Acceptance:** fresh settings file enables the mode; survives restart; toggles live; widget tests cover plain text, rich text, image with/without OCR, file lists, missing-payload fallbacks; no HTML rendered when enabled; off restores previews; no stored-data or paste-content change; sensitive blur still applies; wired through `SettingsManager`, diagnostics, `Settings ▸ Search and Preview`; `./scripts/test.sh` + `--smoke` with Wayland UI evidence.
**Delivered (2026-12-13):** the toggle now lives on `Settings ▸ Search and Preview` (leaving Appearance and its page reset) and is default `true`; `PreviewPane` reads it once per render, so text entries drop syntax colours/links/swatches, HTML entries show extracted plain text with the per-entry “Show formatted” reveal, images show their OCR text or a translated `Image · W × H px · size` summary instead of the image widget, and file entries stay a text list. A `SettingsManager::changed` handler re-renders the open entry when the mode flips, leaving edits and transformed views alone; sensitive blur stays on its own path. `tst_preview` covers text, HTML, image with/without OCR, files, missing payloads, live on/off and blur; `tst_settings` pins default-on, restart persistence and the Search-and-Preview-scoped reset; diagnostics prints `plainTextOnly`. Remaining manual: Plasma Wayland visual pass.

### P9-31 — Deferred X11 scope and compatibility review
**Objective:** Revisit X11-specific work after the Wayland-first milestones, using observed compatibility needs before expanding or reducing support.
**Deliverables:** separate X11-specific implementations (`X11ActiveWindowTracker`, XTest/`xdotool` paste selection, X11 diagnostics/fallbacks) from shared seams (`ActiveWindowTracker`, `ClipboardWatcher`, `PortalPaster`); complete the deferred manual rows from P2-B, P4-12, P7-16 and P9-19–P9-30 on a logged-in Plasma X11 session; preserve shipped X11 behavior and shared regression tests; removal or scope reduction only via separate compatibility-evidence-backed proposal.
**Dependencies:** P9-19 through P9-30, P2-B, P4-12, P7-16; a Plasma X11 session is required only for the deferred manual acceptance.
**Acceptance:** the release checklist records each deferred X11 row with environment and result; X11 capture, source tracking, paste fallback, shortcuts, backup/restore and settings flows verified without weakening Wayland coverage; shared paths not misclassified as X11-only; no existing X11 behavior removed by this item.
**Delivered (2026-12-13, partial):** scope audit confirms the X11 code sits behind the shipped seams — `X11ActiveWindowTracker` implements `IActiveWindowTracker`, XTest/xdotool live inside `AutoPaster` behind `PortalPaster::pasteMethodForPlatform`, and `ClipboardWatcher`/`PortalPaster` contain no X11 includes. New `tst_x11` runs only on xcb and proves active-window title plus `/proc/<pid>/comm` source process, real X11 clipboard capture carrying that metadata, the paste focus guard choosing the manual notification when our own window still has focus, and XTest availability matching the build. New `scripts/check-x11.sh` starts Xvfb + xfwm4 and runs the smoke check plus nine suites on `xcb` (last run: smoke OK, 7/7 + 2/2). The run found a real xcb-only defect: a settings page stayed wider than the viewport after wrapping, leaving a stale horizontal scrollbar; `SettingsStructure` now activates the layout and re-runs the reflow once on the next event-loop turn (`tst_uidesign` passes on both offscreen and xcb). `docs/build.md` records the script; `docs/release-checklist.md` records the environment, the results and every row that still needs a logged-in Plasma X11 session. No X11 behavior was removed.

## P10 — Forward horizon (candidate proposals; drafted 2026-12-13, expanded same day; not commitments)

Directions beyond the P9 sequence, drafted in response to the Debian 13 build findings: a drifting platform floor is now a measured fact, not a hypothesis. These are proposals — each enters "Open work" only after the standard scoped proposal review (privacy/compat/dependency/migration/performance) and ships under the binding constraints above. Nothing here crosses the never-line: no cloud, account, telemetry, network listeners or AI exfiltration; no QML rewrite; no semantic search; no LAN-sync pairing or browser companion (those stay behind their own fresh scoped proposals, per the out-of-horizon note); `egoboard_core` stays QtCore+Sql-only. IDs continue the global counter from P9-31 and are stable references; the themed clusters are suggested reading order, not a queue.

Sequencing guidance: Platform & supply-chain items may run alongside P9 (build/packaging work, not UX); Data-sovereignty items extend the shipped privacy work and pair naturally with P9-27 close-out; Capture & enrichment, Search & scale, and Surfaces & ecosystem items queue after the P9 UX sequence or an explicit re-sequencing decision; Engineering-health, Community and Performance & footprint items are start-anytime — optimization items in particular may slot beside any open row whose bench they tighten. Until scoped, this section is the record of intent, not a delivery list.

### Cluster A — Platform & supply chain

### P10-32 — Platform longevity: hold the floor, probe Qt 7 / KF7
**Objective:** The documented Qt 6.8 minimum stays true on real distros, and the arrival of Qt 7 / KF7 is a planned compile probe, not an incident.
**Evidence:** Debian 13 (Qt 6.8.2 · layer-shell-qt 6.3.4) fails to build against four Qt 6.9+/6.4+ APIs while the README claims a Qt 6.8 floor (`egoboard-debian13-compat.patch` proves the gap).
**Deliverables:** upstream the four compat guards and add the Qt 6.8 CI leg (closes the "AppImage host reproducibility" action in Open work §8); a written minimum-version policy enforced by CI rather than docs; deprecation-clean builds on the newest Qt leg (`QT_DISABLE_DEPRECATED_UP_TO`); Qt 7 / KF7 compile probes when tags appear.
**Acceptance:** CI builds on both the floor and the newest leg with no new deprecation warnings; a release cannot ship claiming a minimum the CI never built.

### P10-33 — Distribution beyond AppImage
**Objective:** Users install from their own package manager; release AppImages become reproducible from a pinned recipe.
**Deliverables:** native packages (Debian 13 `.deb`, Fedora COPR `.rpm`, AUR) built from the upstream CMake install rules; the pinned container digest + package snapshot published per release (completes the reproducibility record in Open work §8); Flatpak only behind a sandbox-fit review — tray, KWallet, portal paste and KRunner must survive the sandbox or degrade truthfully.
**Risk:** per-distro Qt versions re-expose the floor problem; P10-32's guards are the mitigation. Each recipe adds a release-checklist row.
**Acceptance:** each native package installs on a clean VM and passes `--smoke`; the reproducibility record is pinned and dated.

### P10-40 — Bit-for-bit reproducible release artifact
**Objective:** The same source tree plus the pinned recipe produces byte-identical AppImages, so third parties can verify what we shipped.
**Deliverables:** reproducible-build recipe (SOURCE_DATE_EPOCH, zeroed mtimes/uid/gid, sorted AppDir + Type-2 archive entries, locale-archive normalization) on top of the already-pinned appimagetool/runtime; a `verify-rebuild` script that rebuilds a tagged release and diffs SHA-256; release-checklist row and published rebuild instructions.
**Dependencies:** P10-32 (pinned toolchain), P10-33 (record structure).
**Acceptance:** two independent clean-room rebuilds of a release tag hash-match the published artifact and its `.sha256`; any mismatch blocks release; the recipe documents which knobs were normalized and why.

### P10-41 — Wayland protocol watch and compositor compatibility matrix
**Objective:** New protocol versions (`ext_data_control` v2, `wp_fractional_scale` follow-ups, security-context) and compositor differences are adopted deliberately, with recorded compatibility instead of surprises.
**Deliverables:** per-release protocol snapshot imported by a maintainer from the local `wayland-scanner` XML and offline registry exports (no auto-fetch, no listener); a compatibility matrix row per compositor (KWin, Mutter, wlroots-based, Hyprland) covering capture, paste fallback, layer-shell and fractional scale; degradation contracts stay warning + fallback, never crash.
**Acceptance:** every release records the matrix; a new protocol version adoption is its own checklist row with an off-switch; no matrix cell silently claims coverage CI never exercised.

### Cluster B — Data sovereignty & privacy depth

### P10-42 — Work-spaces: compartmentalized histories
**Objective:** Work and personal clipboard histories stay separate databases with separate encryption keys, switchable on demand — compartmentalization as a privacy feature.
**Deliverables:** `SpaceManager` at the application layer (one active `egoboard_core` store per space; core stays per-DB and unchanged); tray/KRunner/CLI space switching with clean close/reopen on the storage worker; per-space retention rules and quota; KWallet maps space to its SQLCipher key; settings and diagnostics scoped per space.
**Acceptance:** switching proves zero cross-space leakage in queries, FTS indexes, quick-paste, exports, diagnostics and crash reports (dedicated ctest); a wrong key reports which space failed without echoing key material; switch latency budgeted under the existing `--bench` first-page path.

### P10-43 — Backup trust: external encryption and integrity signing
**Objective:** ZIP backups are independently verifiable and optionally encrypted with user-held keys beyond SQLCipher-at-rest, so a backup on someone else's USB stick is still the user's alone.
**Deliverables:** manifest v2 with per-member checksums; detached signatures (ed25519 key from KWallet or a user-supplied file) plus `--verify` without restoring; optional `age`/GPG encryption wrapper over the existing archive path; key material never in diagnostics or crash reports.
**Dependencies:** shipped P2-B backup machinery; hostile-archive corpus from P10-36.
**Acceptance:** tamper tests flip one byte in each member and are refused with the exact member named; verification runs offline and read-only; encrypted backup round-trip on a synthetic 50k-entry DB stays within the P2-B budgets.

### P10-44 — Device migration flow ("move my history")
**Objective:** Moving clipboard history to a new machine is one guided flow, not a manual export/import exercise with settings lost.
**Deliverables:** migration bundle = P10-43-encrypted ZIP + settings payload with machine-specific paths stripped (`QStandardPaths` respected on import) + integrity manifest; import side with merge/replace conflict policy, dry-run diff report, and resumable partial failure; wizard stays keyboard-first and Wayland-safe.
**Dependencies:** P10-43.
**Acceptance:** round-trip on a synthetic 50k history passes ctest; no absolute paths from the old machine survive import; dry-run output matches executor exactly; interrupted resume loses no committed entries.

### P10-45 — Retention rules engine v2
**Objective:** Expiry graduates from coarse `ExpireRule` to a declarative, inspectable rules engine: per-source-app, per-content-type, per-size and per-tag conditions with explicit precedence.
**Deliverables:** pure rule evaluator in `egoboard_core` (no I/O, fully property-testable); settings UI with precedence ordering and a "what will expire" dry-run table; evaluation on the existing expiry worker off the GUI thread.
**Dependencies:** P9-27 close-out (pinned-safety invariants stay binding).
**Acceptance:** property tests prove the pinned-never-expired invariant under every rule combination, including conflicting rules and malformed precedence; dry-run agrees with the executor case-for-case; rule evaluation itself budgeted in `--bench` as data-scale work.

### P10-46 — Screen-share awareness beyond blur
**Objective:** The shipped screencast blur becomes a user policy: pause capture entirely, blur, or exclude-while-sharing, chosen per session.
**Deliverables:** policy setting reacting to the existing screencast detector; a per-session "sharing detected" counter in Diagnostics (count only, never content or window names); guarded reveal keeps its P9-27 contract; policy switch takes effect without restart.
**Dependencies:** P9-27 live `PrivacyBlur` re-apply.
**Acceptance:** synthetic screencast-state tests cover all three policies; detector-unavailable environments report best-effort as today, never a false "safe"; blur policy still honored when the user pauses instead.

### Cluster C — Capture & local enrichment

### P10-47 — OCR engine pluggability
**Objective:** OCR quality and language coverage improve without bundling anything: engines are runtime-discovered, user-installed, and honestly reported.
**Deliverables:** engine abstraction over the existing OCR path with capability reporting in Diagnostics (name, version, languages found); language packs as user-installed, runtime-discovered resources under the themes/icons policy; missing engine degrades previews to the translated type/size summary instead of an error.
**Acceptance:** engine probing is offline, time-bounded and non-fatal (watchdog-guarded like the async probes); OCR stays off the capture path (async, bounded queue); no engine or pack is ever downloaded or bundled.

### P10-48 — Image entry intelligence
**Objective:** Images get the same local findability as text: perceptual-duplicate detection, dimension and palette metadata, and "visually similar" grouping — no model, no network.
**Deliverables:** async perceptual-hash (pHash) column computed off the GUI thread with a bounded queue; near-duplicate merge that respects the existing dedup setting; dimensions in list rows and a palette chip in previews; similarity grouping as a timeline-style lens.
**Acceptance:** pHash never blocks capture (budgeted in a new image-heavy `--bench` leg at 50k images); near-dupe merge is user-undoable; no image payloads or hashes in diagnostics; grouping works entirely on local hashes.

### P10-49 — Snippet variables and template expansion
**Objective:** Snippets graduate from static text to templates with fill-in variables (`{{date}}`, `{{clipboard}}`, custom fields with defaults), expanded through a keyboard-first dialog.
**Deliverables:** documented variable grammar with parser and property tests (timezone/DST correctness); expansion dialog reusing accessible-widget patterns from P9-28; unresolved variables never silently dropped; expansion output is plain text — variables are data, not code, so nothing is executed.
**Dependencies:** P9-28 keyboard closure for dialog focus behavior.
**Acceptance:** grammar tests cover quoting, nesting-free placeholders, locale dates and missing fields; expansion never runs script, regex or transform machinery; template storage stays plain data in the snippets store.

### P10-50 — Quick-actions: user transform chains on shortcuts
**Objective:** Users compose the existing 17 transforms into named chains ("paste as Markdown code") bound to global shortcuts — power without new mechanism.
**Deliverables:** chain storage as data via the existing TransformChainDialog infrastructure and its trust boundary; chain length capped; binding reuses shipped global-shortcut machinery; collision reported, never silently overwritten; exactly-once activation contract inherited from P9-28.
**Dependencies:** P9-28.
**Acceptance:** ctest proves chain execution equals running the member transforms in order; sandbox and policy checks apply per member, unchanged; a failing member aborts the chain with the member named; shortcut activation pastes at most once.

### Cluster D — Search, organization & scale

### P10-34 — Lexical search truth for non-ASCII scripts
**Objective:** Find-as-typed honors each script's own rules — Turkish dotless-i, German ß, CJK segmentation, locale-aware sort. Lexical correctness only: semantic search stays behind the never-line.
**Deliverables:** evidence first — a scripted search matrix (tr-TR, de-DE, ja-JP) against the current FTS5 tokenizer; change only if the matrix fails (candidate: ICU tokenizer, local and in-process, no model downloads); if the tokenizer changes, add an FTS leg to `--bench=100000`.
**Acceptance:** the matrix passes under the named locales; p95 budgets hold with any new tokenizer; no network at any point.
**Scoped review (2026-12-13, `docs/p10-34-lexical-search.md`):** constraint audit holds (core-only test, no bundled content, no migration, parameterized SQL); the performance clause stays open. The matrix fails: 8 of 15 cells pass. tr-TR gets two tokens for one word (uppercase `I` folds to `i`, stored `ı` stays dotless), so a search finds only the half that matches the typed case; de-DE never folds ß↔ss; ja-JP matches a CJK run only as a prefix and does not fold full-width forms. `remove_diacritics 2` changes none of the seven cells (measured). ICU is rejected for now — this SQLite build has no ICU tokenizer (`no such tokenizer: icu`), so it would mean bundling ICU and a custom SQLite build. `trigram` would improve CJK but changes prefix semantics for every script, so it needs its own review. Decision: keep `unicode61`, keep the matrix as the gate, and take query-side orthographic variants (`ı`/`i`, `ß`/`ss`) as the next slice — no migration, no dependency, no index change. Locale-aware sort stays open: no shipped surface uses a collation yet.
**Delivered (2026-12-13, first step):** `tests/tst_searchlocales.cpp` runs the 15-cell matrix through the shipped path (`FilterSpec.searchText` → `buildFtsQuery` → `entries_fts`) and prints `sqlite_version` plus the live `entries_fts` DDL, so the evidence names the build it measured. Desired behavior is asserted directly and each known gap carries `QEXPECT_FAIL`, so a fix lands as an XPASS and fails the test until this row and the review move together. Four installed-diome folds (İ, Ş, Ü, `SIRKET`) are pinned so a tokenizer change cannot regress them.

### P10-51 — Query grammar unification
**Objective:** One documented grammar everywhere — search box, saved searches, CLI and D-Bus — instead of several filter dialects: `field:value`, quoted phrases, ranges, `-negation`, regex as an explicit flag.
**Deliverables:** grammar spec plus a pure parser in `egoboard_core` with property tests; migration of legacy saved-search strings with a notice; grammar documented in the P10-55 manual and the P10-35 CLI contract.
**Dependencies:** P10-34 evidence (grammar rides the chosen tokenizer).
**Acceptance:** every legacy saved search parses or migrates with user notice (ctest); parser is pure — no DB, no I/O; SQL stays parameterized; FTS leg in `--bench=100000` holds p95.

### P10-52 — The 10M-entry ceiling
**Objective:** 1M entries are proven; the next order of magnitude is planned, not discovered: multi-GB databases, page-cache policy, index growth and cold-start budgets.
**Deliverables:** `--bench=10000000` leg with new baselines; storage-format review (row width, blob externalization, index page fill); documented limit if the ceiling is real — a measured limit beats a vague promise.
**Dependencies:** P6-15 baselines; P10-38 multi-year simulation (both extend the same bench harness).
**Acceptance:** budgets published or the ceiling documented with numbers; WAL checkpoint and backup/restore times bounded at 10M; zero GUI-thread regressions at any size (enforced by the existing sanitizer + bench gates).

### P10-53 — Time-machine timeline
**Objective:** The shipped timeline becomes a first-class browsing mode: a scrubber with an entry-density histogram, jump-to-day, and per-source-app lanes from tracking that already exists.
**Deliverables:** histogram aggregation off the GUI thread (cached, invalidated like the O(1) count cache); keyset-paged day jumps; lanes render existing source-app names — no new tracking of anything; scrub navigation is keyboard-operable per P9-21 rules.
**Dependencies:** P6-15 (depth-stable paging), P9-23 (responsive thresholds for the scrubber).
**Acceptance:** scrubbing across a 1M-entry history stays O(log) lookups (bench leg); DST-day boundaries tested; lanes never add capture-side data; `Reduce motion` disables scrub animation per the shipped contract.

### Cluster E — Surfaces & ecosystem

### P10-35 — Headless surface: CLI and a stable D-Bus contract
**Objective:** Scripting and automation against a running or at-rest Egoboard without a GUI and without new listeners.
**Deliverables:** `egoboard_cli` as its own thin target on `egoboard_core` only — list/search/read/export via read-only WAL access, plus optional request-paste to the running instance over the already-shipped D-Bus surface (D-Bus wiring stays out of `egoboard_core`); a versioned, documented D-Bus API contract for the KRunner-facing interface with compatibility tests before any signature change.
**Acceptance:** CLI covered by ctest with a man page; the D-Bus contract is versioned; no clipboard payloads in CLI logs or crash reports.

### P10-54 — Import parity and an interchange standard
**Objective:** GPaste, Parcellite and Clipman users arrive as easily as CopyQ/Klipper users did; and the export format becomes a versioned interchange schema other clipboard managers can emit.
**Deliverables:** importers behind the existing Importer seam with the same hostile-input hardening; documented JSON interchange schema (manifest, per-entry checksums, additive versioning) derived from the shipped export; schema documented with a migration policy for other tools.
**Dependencies:** P2-C patterns; P10-36 fuzz corpus reuse.
**Acceptance:** hostile-import tests reuse the P2-B/P2-C corpus patterns; our own export round-trips through the schema losslessly; the schema requires no network and no Egoboard-specific fields to read.

### P10-55 — Real user manual and in-app help
**Objective:** Shipped features deserve discoverable documentation: a manual, F1 context help per settings page, and the FAQ for Wayland quirks users actually hit.
**Deliverables:** Markdown manual rendered into the packaged docs (offline, no external links required for use); F1 per settings section opens the matching anchor; FAQ for data-control fallbacks, portal paste and screencast best-effort behavior; keyboard cheatsheet poster (companion to P9-28's in-app cheatsheet).
**Acceptance:** docs build in the release gate with zero dead anchors; F1 opens the correct section offline; manual states the no-network guarantee explicitly; translation-ready per P10-37.

### Cluster F — Engineering health

### P10-36 — Persistent fuzzing of hostile-input paths
**Objective:** Hostile-input handling (corrupt ZIP backups, hostile CopyQ/JSON imports, malformed rules) becomes continuously fuzzed, not one-shot test cases.
**Deliverables:** hermetic fuzz targets for backup-archive parsing, CopyQ/JSON import and the transform-chain policy boundary (the JS engine itself stays out of scope); corpus committed as fixtures; a fuzz leg in the release gate beside the sanitizer suites.
**Acceptance:** targets run fully offline; every crash found is reproducible as a ctest case before the next release; corpus growth bounded.

### P10-37 — Translation infrastructure
**Objective:** Non-English users get Egoboard in their language with no network access and no bundled-content policy change.
**Deliverables:** end-to-end Qt Linguist/KI18n wiring (the `check-tr` sweep already guards tr() coverage); English source, pseudo-locale tests and an RTL layout audit; community translations accepted as runtime-discovered, read-only resources — the same policy as themes/icons.
**Acceptance:** pseudo-locale (long strings, RTL) widget tests pass; no UI strings outside tr(); absent translations degrade without crash.

### P10-38 — Multi-year database health
**Objective:** The 1M-entry proof extends from volume to years of retention.
**Deliverables:** a simulated multi-year history bench (dead-page growth, FTS index drift, WAL checkpoint behavior over long uptimes); an idle-time re-pack/checkpoint policy proven never to block the GUI thread — extending the existing VACUUM-never-blocks proof; retention guidance surfaced in Settings ▸ Diagnostics.
**Acceptance:** a five-year simulation holds all `--bench` budgets; re-pack/checkpoint work demonstrably off the GUI thread.

### P10-56 — Property-based core tests and interaction record/replay
**Objective:** Core invariants (dedup identity, additive-only migrations, pinned-safe expiry, quota/trash semantics) get property-based generators instead of only fixed cases; manual UI rows get a record/replay harness so Wayland flows can be replayed on demand.
**Deliverables:** `tst_property_*` targets in ctest with deterministic seeds and shrinking (failures reduce to minimal reproducible cases committed as fixed tests); documented replay format capturing input events only — never clipboard payloads; Xvfb replay for at least three currently-manual checklist rows.
**Acceptance:** generators cover the four invariants above; a failing property shrinks to a seed printed in CI logs; replay files contain no entry content (privacy contract); each converted manual row notes its replay in the checklist.

### P10-57 — Visual-regression and coverage gates
**Objective:** Widget drift is caught before release, and coverage only moves forward.
**Deliverables:** golden screenshot set per theme-mode at the standard 600/800/1366 px widths on the offscreen platform (fonts resolved from the installed set, rendering deterministic); coverage measurement on `egoboard_core` with a ratchet at the current level; nightly job optional, release gate mandatory.
**Dependencies:** P7-16 contrast/geometry groundwork.
**Acceptance:** goldens render deterministically across two runs (no font AA/timing noise); ratchet fails below the recorded level with the module named; theme-discovery differences never produce false diffs (goldens pin the discovered scheme set per run).

### Cluster G — Community & process

### P10-39 — Project process and governance
**Objective:** The project is ready for its first outside contributor and a predictable release rhythm.
**Deliverables:** CONTRIBUTING with the build/test matrix and good-first-issue labeling; a stated release cadence and versioning policy; a public data-compatibility promise (additive-only migrations, matching the existing migration tests); triage rules consistent with the P9-26 disposition process.
**Acceptance:** docs merged; one release executed under the stated cadence.

### P10-58 — Community content pipeline
**Objective:** Transforms, translations and themes from contributors arrive as reviewed PRs — never auto-downloaded, never bundled at build time.
**Deliverables:** content review checklist (privacy, sandbox policy, no network, no payload exfiltration possible) for community transforms; schema and versioning for community content so `SettingsManager` can feature-gate per version; a pilot transform accepted through the process.
**Dependencies:** P10-39.
**Acceptance:** the only install path stays read-only runtime discovery (policy unchanged); the review checklist merges; one community transform ships through it end to end with its review recorded.

---

### Cluster H — Performance & footprint optimization

The guiding principle "performance is a feature" gets its own cluster: latency, memory, storage I/O, artifact size, idle power and build time — every one measured on synthetic data through the existing gates (`--bench` baselines, ctest, sanitizers, release checklist). Guardrails that keep this inside the project's spirit: no optimization ships as a behavior or feature change; no stored-data, paste-payload or export-format mutation; no new threads or background services beyond the existing storage/worker seams; the GUI thread stays free of blocking work by construction, not convention; every published number comes from local synthetic runs — no telemetry, no network. Items extend the P6-15/P9-25 machinery rather than building a second performance system.

### P10-59 — Time-to-interactive budget
**Objective:** Cold and warm start get a published, regression-gated budget like every other data path — startup becomes a tracked metric, not folklore.
**Deliverables:** `--bench` startup leg (cold: fresh state dir; warm: repeated launch) measuring time-to-first-window and time-to-first-page on the offscreen platform via an event-loop-ready probe; lazy initialization for optional integrations (OCR, KRunner, screencast, palette) behind existing `SettingsManager` feature flags — first paint never waits on a disabled feature; per-release startup numbers recorded with the other baselines.
**Dependencies:** P9-25 (state-feedback honesty rules).
**Acceptance:** cold/warm p50/p95 baselines committed as JSON with the P6-15-style ×1.25 + fixed-ms regression gate; instrumentation proves a disabled integration does zero startup work; no feature is removed to hit the budget.

### P10-60 — Memory footprint discipline
**Objective:** RSS stays bounded and predictable from 100k to 1M entries — memory becomes a budgeted resource, not a discovered one.
**Deliverables:** memory leg in `--bench` (RSS and peak RSS offscreen at 100k/500k/1M synthetic entries); bounded LRU caches for decoded preview payloads and OCR results with documented caps; disk-cached thumbnails under the `QStandardPaths` cache directory — never for sensitive-marked entries, whose derived artifacts stay in memory only.
**Acceptance:** RSS at 1M entries within a published ceiling; LRU eviction and cap behavior proven by ctest; sensitive entries provably persist no thumbnail or OCR artifact to disk; the hermetic sanitizer suites run extended-duration without leaks.

### P10-61 — Capture-path cost ceiling
**Objective:** The capture path — the one code every copy runs through — gets a hard, enforced cost budget.
**Deliverables:** capture-latency leg in `--bench` (p50/p95 from tracker signal to committed entry; text, image and file offers; against 50k and 500k histories); deferred rich-payload parsing — HTML/code preview data computed at view time, not capture time — with zero change to stored bytes or paste payloads; the dedup gate proven O(1) at the P10-52 depths.
**Acceptance:** p95 capture budget gated like P6-15; round-trip tests prove paste fidelity is byte-identical with deferral enabled; no new lock contended on the GUI thread.

### P10-62 — FTS5 write amortization
**Objective:** Index maintenance cost stays flat as history grows — an insert at 10M entries costs what it costs at 100k.
**Deliverables:** FTS5 merge-policy tuning bench-gated by an index-maintenance leg (insert p95 and index size at 100k/1M/10M); documented index-size-per-100k figure and its checkpoint interplay; no query-path change without the P6-15 p95 gate.
**Dependencies:** P10-52 (shared 10M bench harness).
**Acceptance:** insert p95 flat within ×1.25 across sizes; index size published per 100k entries; auto-checkpoint behavior unchanged for the GUI thread.

### P10-63 — Scroll and render path
**Objective:** The list's render cost is bounded per frame — offscreen-measurable guarantees complementing the manual real-compositor FPS row.
**Deliverables:** partial-repaint discipline for `EntryDelegate` (dirty-region elide-recompute cache); text elision computed once per entry width and reused; image preview decode budget riding the P10-60 LRU; an event-loop stall counter in Diagnostics (longest main-thread block during scripted offscreen scrolling) — a local number, not a listener.
**Dependencies:** P7-16, P9-25.
**Acceptance:** offscreen scroll of 50k+ rows shows zero stalls above a published threshold; the elision cache stays correct at 125%/150% text scaling; the real-compositor 50k+ scroll-FPS checklist row remains the frame-rate authority and is re-run with any change here.

### P10-64 — SQLite configuration audit
**Objective:** Every tuning knob (`cache_size`, `mmap_size`, `page_size`, `wal_autocheckpoint`, `synchronous`) is chosen by measurement and written down, not inherited folklore.
**Deliverables:** pragma audit with a before/after bench matrix at 100k and 1M (query p95, checkpoint-pause distribution, backup/restore time); chosen settings documented next to the connection code; any deployment-specific defaults exposed only through `SettingsManager` — no hidden auto-tuning.
**Acceptance:** every changed knob carries a bench table justifying it; the VACUUM-never-blocks proof extends to auto-checkpoint pauses (GUI thread never blocked by construction); WAL and durability semantics unchanged.

### P10-65 — Artifact size discipline
**Objective:** The ~60 MB AppImage gets a size budget and a documented knob set — smaller downloads, same features.
**Deliverables:** size budget in the release gate (artifact bytes plus a per-bundled-library share report for the 179 libs); split debug symbols published beside, not inside, the AppImage; CMake switches documented for optional integrations (a lighter local build without feature loss in the official artifact); a strip/slim audit of bundled libraries where upstream licensing and ABI allow.
**Dependencies:** P10-33/P10-40 (same packaging machinery).
**Acceptance:** a release fails the gate if the artifact exceeds budget without a recorded waiver naming the cause; the official artifact keeps all features enabled (feature-parity check with the shipped build); slimming never removes a bundled runtime dependency the smoke run uses.

### P10-66 — Idle power discipline
**Objective:** An idle Egoboard is invisible to the battery — event-driven throughout, zero polling loops, wake-ups counted.
**Deliverables:** timer/poll audit across trackers, tray, KRunner and screencast detection (single-shot timers and event-driven signals only); a wake-ups-per-hour counter in Diagnostics (local, never transmitted); pause mode proven to suspend tracker signal handling itself, not just the capture gate.
**Dependencies:** shipped pause/lock awareness.
**Acceptance:** a scripted idle run shows no periodic wake-ups above a published threshold (event-loop instrumentation, offscreen); paused capture demonstrably stops tracker work; no behavior change ships as part of this item — scheduling only.

### P10-67 — Build-time budget
**Objective:** The 7m20s clean build becomes a tracked budget with a target, so contributor iteration speed is defended like runtime speed.
**Deliverables:** CI wall-clock metric for clean and ccache builds; precompiled headers for the 183-unit shared archive where measured to help; an optional unity-build configuration for CI speed with per-unit debug builds still available; ccache hit-rate reported per CI leg.
**Dependencies:** shipped shared-support archive + ccache wiring.
**Acceptance:** clean-build wall clock at or below the current baseline, or a recorded reason; unity build passes the full `ctest` + `--smoke` gate with identical behavior; PCH changes zero semantics for the four source sweeps.

**Reading order for the clusters:** A (platform) may proceed alongside P9; B (data sovereignty) pairs with P9-27 close-out; C/D/E (UX-facing capture, search, surfaces) queue behind the P9 sequence or an explicit re-sequencing; F (engineering health), G (community) and H (performance & footprint) are start-anytime. Items never pre-empt an open P9 row without a re-sequencing decision recorded here.

Last updated: 2026-12-15 (Qt 6.8.2 gate delivered: Debian 13 image + 2026-12-14 snapshot; CTest 45/45 and SQLCipher on/off smoke; P10-34 scoped with its 15-cell locale search matrix delivered — 7 tracked gaps, tokenizer unchanged, next slice is query-side orthographic variants; P9-31 X11 scope review delivered with Xvfb/xcb evidence and an xcb-only reflow fix; Plasma X11 manual rows recorded as open in the release checklist; P9-30 plain-text-only previews delivered with its Wayland visual row open; condensed rewrite — see revision note; P9-29 responsive settings + dedicated Appearance page delivered with the Plasma Wayland 125%/150% visual row open; P9-28 keyboard/contrast code delivered with Orca + 125%/150% manual rows open; P9-27 in progress with Wayland manual acceptance remaining; P4-12 visible Wayland/GNOME checks open; P2-B host-blocked validation scheduled after P9-20; P9-19 sessions and P9-20 participant validation pending; P7-16 X11 checks deferred to P9-31; Debian 13/Qt 6.8 build-compatibility findings recorded under AppImage host reproducibility; §P10 forward horizon expanded to 36 candidate proposals P10-32–P10-67 across eight themed clusters including performance & footprint — still not scoped-proposal-reviewed, never-line unchanged).
