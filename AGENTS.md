# Egoboard — Agent Instructions

## Project Overview

- Build Egoboard: a local-only clipboard history manager for KDE Plasma (Qt Widgets + KF6). Support X11 and Wayland.
- Store history in SQLite at `~/.local/share/egoboard/history.db`. Send no data over a network.
- Add no accounts, telemetry, cloud, or network listeners. Make no QML rewrite.
- Read in this order before you edit: `AGENT.md` (extended style guide), `ROADMAP.md` (authoritative work queue), `README.md`, `docs/usage.md`.
- Keep keyboard-first input, accessibility names, and `Reduce motion` support in every UI change.
- Keep project documentation in English. Match the user's language in chat replies.

## Tech Stack

- Language: C++20. Compiler: GCC or Clang.
- Build: CMake 3.24+, Ninja.
- Frameworks: Qt 6.8+ (Core, Gui, Widgets, Sql, DBus, Concurrent, Network, WaylandClient, Qml) and KDE Frameworks 6.
- Database: SQLite 3 in WAL mode. Optional SQLCipher with a KWallet-held key.
- Platform: Wayland protocols (`wlr-data-control`, `wlr-foreign-toplevel-management`, `ext-data-control`), X11/XTest, PipeWire (optional), LayerShellQt (optional), libzip (optional).
- Tests: Qt Test via CTest. No CI: the local verification gate below is the source of truth.

## Directory Structure

- `src/core/` — `egoboard_core` static library. Storage, search, transforms, snippets, export/import, expiry, sensitive-data detection.
- `src/app/` — ApplicationContext (composition root), watchers, pasters, backup, encryption, D-Bus, tray, hotkeys, themes.
- `src/app/ui/` — Qt Widgets presentation layer. Shared helpers and `DesignTokens.h` live here.
- `src/krunner/` — KRunner plugin (`eb` trigger). Build only when KF6Runner is found.
- `src/main.cpp` — Entrypoint. Support `--smoke` and `--bench=N`.
- `tests/` — Qt Test suites (`tst_<area>.cpp`, class `Test<Area>`), plus `FakeClipboardStorage.h`.
- `scripts/` — `build.sh`, `test.sh`, AppImage scripts, and `check-*.sh` consistency sweeps (also CTest entries).
- `data/` — Desktop file, D-Bus XML, icon, `resources.qrc`. Treat bundled assets as read-only: read only, never rewrite or regenerate.
- `cmake/` — `Version.h.in` template.
- `third_party/protocols/` — Vendored Wayland protocol XML. Pinned by SHA-256 in `CMakeLists.txt`.
- `docs/` — `build.md`, `usage.md`, `release-checklist.md`, `security-next-steps.md`.
- `packaging/appimage/` — AppImage build and validation.
- `bench/` — Recorded benchmark baselines (`baseline-100000.json`).

## Build, Test, and Lint Commands

- Configure and build: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel`
- Or use the helper: `./scripts/build.sh` (honours `EGOBOARD_BUILD_DIR`, `EGOBOARD_BUILD_TYPE`).
- Run all tests and the smoke check: `./scripts/test.sh` (runs the `check-*.sh` sweeps, builds, runs CTest offscreen, runs `--smoke`)
- Run tests only: `QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure`
- Run one test: `ctest --test-dir build -R tst_storage --output-on-failure`
- Run the smoke check: `QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke`
- Run the benchmark for storage/query changes: `QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000` (gates p95 against `bench/baseline-100000.json`)
- Run lint (opt-in, report-only; separate build dir): `cmake -S . -B build-tidy -G Ninja -DEGOBOARD_ENABLE_CLANG_TIDY=ON && cmake --build build-tidy --parallel`
- Run sanitizers only in separate build dirs (`build-asan`, `build-tsan`), never in `build/`:
  ```bash
  cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DEGOBOARD_SANITIZE=address,undefined
  cmake --build build-asan --parallel && QT_QPA_PLATFORM=offscreen ctest --test-dir build-asan --output-on-failure
  ```
- Build AppImage: `./scripts/build-appimage.sh && ./scripts/validate-appimage.sh` (build, then validate; fix findings and rebuild in the same pass. `appimagetool` may need network on first run.)
- Deploy the AppImage atomically to the stable per-user path, never point autostart at `dist/`:
  ```bash
  cp dist/Egoboard-*-x86_64.AppImage ~/Applications/Egoboard.new && chmod +x ~/Applications/Egoboard.new && mv -f ~/Applications/Egoboard.new ~/Applications/Egoboard
  QT_QPA_PLATFORM=offscreen ~/Applications/Egoboard --smoke
  ```

## Workflow

- Implement only the scoped item. Make minimal edits. Touch no unrelated module.
- Plan multi-step tasks with a tracked todo list. Update statuses as you progress.
- Leave all changes in the working tree. Commit or push only on an explicit user instruction; then commit directly and keep the reply terse.
- Treat "read roadmap and start" / "start next step" as a go-ahead: read `ROADMAP.md`, take the next incomplete item (P0 before P1), and start. Ask no clarifying question.
- On "add to roadmap and build AppImage": fold all delivered work into `ROADMAP.md` and build *and* validate the AppImage in the same pass.
- Before you change a settings or API surface: grep all consumers in `src/` and `tests/`; read interface, implementation, tests, and `ROADMAP.md`; then plan.
- Wire each new setting end-to-end in one pass: `SettingsManager` key → enforcement point → UI reacting live to `SettingsManager::changed` → diagnostics output → tests → `ROADMAP.md`.
- Keep local planning files gitignored. Never commit them.
- If a new test finds a bug, fix the root cause, not the test. Rerun the full suite. Never weaken an existing assertion to pass.
- Verify third-party behaviour empirically before you rely on it: probe the real engine (e.g. `sqlite3 :memory:` for FTS5 precedence), grep installed headers for uncertain APIs, and research external file formats against upstream source. If a format is too complex to parse correctly in scope, defer it and record the precise finding in `ROADMAP.md`; ship no speculative parser.
- Diagnose desktop-integration bugs at the wire level before you change code: `WAYLAND_DEBUG=1` logs, `dbus-monitor`, KWin probe scripts read via `journalctl`, and `systemd-xdg-autostart-generator` under `env -i PATH=/usr/bin:/bin` for autostart faults. Use the journal error line as proof. Remove temporary `qDebug` diagnostics and unload probe scripts before the final build.
- If diagnosis requires stopping the user's running instance, restore it afterwards: relaunch the updated build detached (`setsid nohup`) and verify it (e.g. D-Bus `Ping`).
- Close each batch with a report: files changed, key design decisions, test results verbatim (the ctest summary line), then a short menu of next-step options. On a terse go-ahead ("tamam devam", "ok next"), pick up the next item without re-confirmation.

## Roadmap Rules

- Preserve every prior entry when you merge a revision. Condense; never delete content.
- Condense delivered items to struck-through one-liners (`~~item — delivered~~`). Remove delivered code blocks. Keep detail only for outstanding work.
- Bump the top `Revision YYYY-MM-DD` note and the `Last updated:` footer on every update. Keep phase status markers (✅ delivered, ◐ partial, `← next`) current.
- Add one delivery-ledger line per batch. Rewrite the open-work list to describe what actually remains.

## Coding Conventions

- Start every header with `#pragma once`.
- Group includes in blocks, separated by one blank line, in this order: matching header (in `.cpp` files), project headers, KDE headers, Qt headers, standard library headers, conditional platform headers.
- Use `QStringLiteral("...")` for string constants, `QByteArrayLiteral("...")` for byte arrays and MIME types, `QLatin1Char('x')` for characters, and `QLatin1String("...")` for Latin-1 comparisons.
- Wrap all user-visible text in `tr("...")`. Never hardcode user-visible literals in UI code.
- Use `.reserve(...)` before appending in loops.
- Connect with modern function-pointer syntax. Convert to a lambda when a slot has default arguments (a defaulted slot cannot be a PMF target for a signal with fewer parameters — grep all `&Class::slot` connects when you change a slot signature).
- Pass `QObject *parent = nullptr` to `QObject` constructors. Use `std::unique_ptr` for exclusive ownership without parentage; use `std::shared_ptr` only for shared interfaces. Release objects that own `QSqlDatabase` handles before the storage manager removes its connection.
- Reset local `QSqlDatabase` variables before `removeDatabase()`.
- Keep warnings clean: `-Wall -Wextra -Wpedantic`, plus format-security and hardening flags from `CMakeLists.txt`.
- Consolidate repeated widget styling into shared helpers (`UiHelpers`: `makeHint`, `makeStatusPanel`, `makeScrollable`). Duplicate no style string across UI builders.
- Comment every non-obvious invariant and coupling (index-order maps between widget lists and load/save, rounding that must not collapse a limit, budget reasons for caps).
- Delete dead code completely: function, declaration, and its test. Keep nothing "just in case".
- Cap all potentially unbounded GUI-thread work explicitly: bounded scans, small batches (e.g. 200-row pages), per-field length limits for regex. Hold each cap in a named `constexpr` with a comment that states the budget.
- Use `DesignTokens` constants or accessors for spacing, radii, and metrics. Hardcode no value the tokens cover; the radius and density values are runtime accessors (`DesignTokens::radiusL()`, `shellMargin()`), so never cache them in a stylesheet built once — register a restyle through the `UiHelpers` helpers.
- Load icons with `QIcon::fromTheme(QStringLiteral("..."))` (freedesktop names). Use `QPalette` and the system style; add no stylesheet that breaks light/dark themes.
- Never use raw `QPalette::Mid` as a foreground colour. Derive secondary text through the contrast-checked path in `TextAppearance`/`DesignTokens`; use `HighlightedText` on selected rows. Readability outranks theme fidelity: add a safeguard plus user settings (text size, text colours, live preview), not one hardcoded choice.
- Discover resources at runtime from standard KDE/XDG locations (`KConfig`, `QStandardPaths`, XDG `color-schemes` dirs). Hardcode no definition and bundle no colour schemes or icons: build colours from installed `*.colors` schemes via `KColorScheme::createApplicationPalette`, resolve icons via `QIcon::fromTheme`. Keep new subsystems data-driven so new schemes/themes need no code change.
- Make every hint and tooltip true. If a hint promises an immediate effect, implement the live effect through the shared apply path; do not weaken the text.
- Route all appearance changes (startup, settings change, system change) through one shared apply/entry path (`ApplicationContext::applyAppearance`). Memoize redundant re-applies; add a `force` re-apply for when the source file changed behind you. Appearance settings apply and persist the moment they change; there is no separate preview path.
- Degrade user customization gracefully: fall back to the Plasma/system default when nothing is selected or the chosen resource is missing. Validate stored selection ids against installed resources and collapse invalid ids to the default.
- Use `QInputDialog` for quick name/choose prompts. Rebuild dynamic menus lazily on `aboutToShow`.
- In multi-page dialogs, use no sideways tab text (`QTabWidget::West`) and no `IconMode` sidebar (Breeze lays it out ragged). Build the settings sidebar only via the shared factory (`SettingsStructure::createSidebar`/`populateSidebar`): a `ListMode` list, icon-left rows.

## Naming Rules

- Types, classes, structs, enums, and namespaces: `PascalCase` (e.g. `StorageManager`).
- Scoped enums: `enum class Name : qint8 { ValueOne, ValueTwo };`
- Functions, methods, variables, and parameters: `camelCase` (e.g. `insertOrUpdate`).
- Getters: no `get` prefix (e.g. `databasePath()`, not `getDatabasePath()`). Setters: `set` prefix.
- Members: `m_` prefix plus `camelCase` (e.g. `m_path`, `m_db`).
- Constants: `k` prefix plus `PascalCase` (e.g. `kVacuumSizeThresholdBytes`).
- Follow `.clang-tidy` (`readability-identifier-naming`). Fix new violations; suppress no rule without a stated reason.

## Architectural Constraints

- Keep `src/core/` GUI-free: link only `Qt6::Core` and `Qt6::Sql`. Include no Widgets, Gui, or KF6 header in `src/core/`.
- Exception: `GroupTreeModel` needs `QIcon`; compile it into the app target, not into `egoboard_core`.
- Wire all subsystems and cross-module signals in `ApplicationContext` (composition root). Add no cyclic dependencies between controllers.
- Test platform and storage code through interfaces (`IClipboardStorage`, `IActiveWindowTracker`). Use fakes in tests.
- Keep KWallet and SQLCipher key handling in `src/app/EncryptionManager` only, behind `EGOBOARD_HAVE_SQLCIPHER`. Keep `DatabaseSchema` and `StorageManager` headless.
- Use SQLite WAL mode, `synchronous=NORMAL`, and `foreign_keys=ON`.
- Bind all SQL values with `prepare()` and `bindValue()`. Concatenate no SQL string. DDL may stay literal.
- Migrate the database forward-only and additively. Never `DROP` user data.
- Version the settings schema (`[General] ConfigVersion`); migrate forward-only on load, normalize legacy values into accepted ranges, and never downgrade a file written by a newer build.
- Normalize invalid stored settings to safe defaults in `SettingsManager` getters (e.g. clamp `sortMode`, fall back `timestampStyle`/`listDensity`). Test the normalization.
- Deduplicate by SHA-256 of type tag plus payload. Update timestamp and `use_count` on duplicates.
- Page lists with keyset cursors: `PageCursor` (`timestampMs`, `id`, `useCount`). Keep the WHERE predicate and ORDER BY in sync with the active `FilterSpec::SortMode` (Newest/Oldest/MostUsed). Test cursor continuation per mode. Use no `OFFSET` paging.
- Prefer incremental model updates over full resets: splice new captures (`rowsInserted`), move dedup touches to the top, remove exactly the affected rows. Fall back to a full reload only for coarse changes (import, clear) or unknown row membership.
- Run bulk operations (imports) in one transaction with per-row signals suppressed, ending in one `storageReset`. Make the transaction helper reentrant: inner scopes join the outermost (SQLite does not nest).
- Open another app's data files read-only (`QSQLITE_OPEN_READONLY`, uniquely named on-demand connection). Route imported entries through the normal dedup/merge path.
- Run blocking maintenance (`VACUUM`, JSON backups, startup integrity checks) off the GUI thread on a worker with its own dedicated, uniquely named `QSqlDatabase` connection — never the GUI connection. Report results by signal; raise failures as `KNotification`.
- Ignore unknown keys when you parse persisted JSON (e.g. saved-search `FilterSpec`). Keep stored JSON forward-compatible.
- Transform only the payload in paste-as variants. Mutate no stored history entry.
- Make destructive actions conservative: the delete-last hotkey no-ops when the newest entry is pinned; it never removes an older entry instead.
- Never inject synthetic keystrokes on Wayland. Use passive notification or opt-in portal paste.
- On Wayland, trust no `QCursor::pos()` for global placement (it is stale). Ask KWin via `KWinCursorTracker` (KWin script reads `workspace.cursorPos`, reports over D-Bus `ReportCursorPos` with `int` args; `Math.round` coordinates in the script). Use a unique script plugin name per query and `unloadScript` when done; collision runs a stale script. Fall back to `QCursor::pos()` with a timeout off KWin/X11.
- Keep the D-Bus adaptor scriptable (`Search`, `Paste`, `ShowQuickPaste`) as the automation/debug seam; verify GUI flows from the shell through it.
- Self-heal managed files (autostart `.desktop`) on app start: rewrite only when the content is wrong, write nothing while the feature is off, compare before writing (no rewrite loop). Name the binary's absolute path (quoted) or `$APPIMAGE` in `Exec=` — never a bare command name, which `systemd-xdg-autostart-generator` silently skips. Honour `[General] AutostartCommand` (empty = running binary; a missing target falls back to it).
- Resolve paths with `QStandardPaths` and `SettingsManager`. Hardcode no absolute config or database paths.
- Do not edit vendored protocol XML in `third_party/protocols/` without updating the pinned SHA-256 in `CMakeLists.txt` and `third_party/protocols/README.md`.
- Do not trust `ECM_PATH` from the environment. It is a local override only.
- Support both X11 and Wayland, or state the limitation in the change description.
- Force console logging in diagnostic modes (`--smoke`/`--bench` set `QT_FORCE_STDERR_LOGGING=1`) so piped output stays visible to the AppImage validator.

## Hotkeys

- Register each global hotkey as a `HotkeyManager` `QAction` via `KGlobalAccel`, with a static `default*Shortcut()` helper.
- Add a `KKeySequenceWidget` row on the Shortcuts settings page and include the action in reset-to-defaults.
- Defaults: `Meta+V` quick paste, `Meta+Shift+V` toggle history window, `Meta+Shift+D` delete last. Give the most frequent action (quick paste) the simplest shortcut.
- Change a default shortcut in one pass everywhere: `HotkeyManager` defaults and header comment, `SettingsDialog` tooltips and reset-to-defaults label, `README.md`.

## Agent Responsibilities

- Read the code and tests for the touched area before you edit.
- Make the smallest change that meets the request.
- Add test slots to the existing `tst_*` suite for the area. Create a new test file only for a new area, and register it in `tests/CMakeLists.txt`.
- Drive new tests through the same entry path the app uses (e.g. the full query through `parseQuery`). Never construct internal state directly.
- Isolate each test: `QTemporaryDir` and its own database. Use `QTEST_GUILESS_MAIN` for core tests; use offscreen `QTEST_MAIN` for widget tests. If a test passes alone but fails in the suite, suspect leaked shared config: reset the leaked setting explicitly in the test.
- Keep pure plan/content modules (`SettingsStructure`, `PaletteCommands`) widget-free so tests need no widgets.
- Update `docs/usage.md` for user-visible changes, `AGENT.md` for convention changes, and `ROADMAP.md` for delivered work (ledger line, revision bump).
- Report only what you verified. State what you did not run.

## Permitted Actions

- Edit files under `src/`, `tests/`, `docs/`, `scripts/`, and `data/` (bundled assets read-only).
- Run `./scripts/test.sh`, one focused test, the smoke check, the benchmark, and the `check-*.sh` sweeps.
- Run an opt-in clang-tidy build in `build-tidy` or a sanitizer build in `build-asan`/`build-tsan`.
- Build, validate, and deploy the AppImage to `~/Applications/Egoboard` when the task includes packaging or a batch close-out.
- Stop and restore the running app instance for diagnosis, per Workflow.

## Prohibited Actions

- Do not add GUI, Widgets, or KF6 dependencies to `src/core/`.
- Do not use raw SQL string concatenation, manual `new`/`delete` where parentage or `unique_ptr` fits, or a `get` prefix on getters.
- Do not hardcode user-visible strings, colours, spacing, bundled themes/icons, or absolute paths (use `tr()`, `DesignTokens`, `QPalette`, `QStandardPaths`).
- Do not weaken tests, skip failing tests, suppress sanitizer findings, or commit on your own to make a run pass.
- Do not commit build output, generated headers, or AI-tool state (see `.gitignore`).
- Do not push, publish, deploy, or change production data unless the user asks.

## Commit Guidelines (only on explicit instruction)

- Use one subject line: `<type>(<scope>): <imperative summary>` (scope optional). Types: `feat`, `fix`, `refactor`, `docs`, `chore`, `test`, `build`, `perf`.
- Keep the subject under 72 characters. Explain the why in the message.
- Commit one logical change per commit.

## Pull Request Guidelines (only on explicit instruction)

- State the problem, the change, and the X11/Wayland impact.
- List the exact checks you ran and their verbatim results (build, ctest, smoke, bench, sanitizers).
- Link the issue. Keep the diff focused; mix no refactor with a feature.
- Merge with no red `./scripts/test.sh` run.

## Verification Before Completion

- Run `./scripts/test.sh`. It runs the `check-*.sh` sweeps, builds, runs CTest offscreen, and runs `--smoke`.
- Fix every failure you caused. Rerun only the failed check, then the full script once.
- For storage/query changes, also run `--bench=100000` and stay within p95 budgets (see `docs/build.md`).
- For threading, memory, or ownership changes, also run the ASan/UBSan build in `build-asan`.
- For naming or style changes, run the clang-tidy build (`EGOBOARD_ENABLE_CLANG_TIDY=ON`).
- Confirm: no GUI/KF6 include in `src/core/`, no concatenated SQL, no hardcoded user-visible string, no temporary diagnostic left behind, no probe script still loaded.
- In the final report, give files changed, key decisions, verbatim test results, and the checks you did not run.
