# Egoboard Agent Instructions & Style Guide

This document defines the strict writing style, coding standards, architectural boundaries, and engineering practices required when developing, refactoring, or maintaining the **Egoboard** repository.

---

## 1. Project Overview & Technology Stack

**Egoboard** is a native KDE Plasma clipboard history manager engineered with modern C++ and Qt/KF6. It provides unlimited SQLite-backed history, source application tracking, fast two-pane browsing, quick-paste popup navigation, and rich categorization.

- **Language Standard**: C++20 (`-std=c++20`, `CMAKE_CXX_STANDARD 20`)
- **Build System**: CMake ≥ 3.24 + Ninja
- **Core Frameworks**:
  - **Qt 6**: `Core`, `Gui`, `Widgets`, `Sql`, `DBus`, `Concurrent`, `Network`, `WaylandClient`, `Qml`
  - **KDE Frameworks 6 (KF6)**: `ConfigCore`, `GlobalAccel`, `Notifications`, `StatusNotifierItem`, `WindowSystem`, `XmlGui`
  - **Wayland**: `wayland-client` + `wayland-scanner` (vendored `wlr-foreign-toplevel-management-unstable-v1.xml` + `wlr-data-control-unstable-v1.xml`)
  - **X11 / XTest**: `libXtst` (optional build-time auto-paste simulation) + `xdotool` (runtime fallback)
  - **Database**: SQLite 3 (WAL mode, foreign keys enabled); optional SQLCipher (`-DEGOBOARD_USE_SQLCIPHER=ON`, KWallet key)

---

## 2. Architectural Structure & Module Boundaries

The codebase is strictly layered into distinct modules:

```
src/
├── core/                  # egoboard_core (STATIC library; Qt6::Core + Qt6::Sql only)
│   ├── IClipboardStorage.h       # Storage seam (history interface + signals)
│   ├── StorageManager.{h,cpp}    # SQLite implementation with WAL mode & dedup
│   ├── DatabaseSchema.{h,cpp}    # DDL, additive migrations, indexes, FTS5
│   ├── SearchEngine.{h,cpp}      # FTS5 query builder & LIKE fallback
│   ├── TransformEngine.{h,cpp}   # Built-in string transforms & chains
│   ├── SnippetManager.{h,cpp}    # Snippet templates + placeholder expansion
│   ├── VacuumWorker.{h,cpp}      # Dedicated-thread DB compaction
│   ├── BookmarkManager.{h,cpp}   # Pinned status & hierarchical group tree
│   ├── GroupTreeModel.{h,cpp}    # QAbstractItemModel for bookmark groups
│   ├── ExportImportManager.{h,cpp} # Versioned JSON export/import & merge engine
│   ├── SensitiveDataDetector.{h,cpp} # Luhn card & credential regex scanner
│   ├── ExpirePolicy.{h,cpp}      # Rule-based expiry (age/type/source app)
│   ├── ClipboardListModel.{h,cpp}# Virtualized paged model for QListView
│   ├── ClipboardRecord.h         # Value type for clipboard records
│   ├── ContentType.h             # Enum: Text, RichText, Image, Files
│   └── FilterSpec.h              # Search query & filter specifications
│
├── app/                   # Desktop runtime & platform integration
│   ├── ApplicationContext.{h,cpp} # Composition root & dependency wiring
│   ├── ClipboardWatcher.{h,cpp}  # QClipboard listener, filters & sensitive policy
│   ├── WlrDataControlHelper.{h,cpp} # wlr-data-control capture (Wayland, focus-free)
│   ├── AutoPaster.{h,cpp}        # Clipboard restoration & paste-back
│   ├── PortalPaster.{h,cpp}      # Opt-in Wayland RemoteDesktop paste source
│   ├── ScreencastWatcher.{h,cpp} # Best-effort PipeWire sharing detection
│   ├── BackupService.{h,cpp}     # Worker-thread automatic backups
│   ├── CrashReport.{h,cpp}       # QtCore-only crash bundle collect/reader
│   ├── HotkeyManager.{h,cpp}     # KGlobalAccel global shortcut manager
│   ├── ExpireScheduler.{h,cpp}   # Applies expire rules on a timer/after captures
│   ├── TrayController.{h,cpp}    # KStatusNotifierItem system tray integration
│   ├── SettingsManager.{h,cpp}   # KConfig abstraction for ~/.config/egoboardrc
│   ├── SingleInstanceGuard.{h,cpp} # Lock file & local socket communication
│   ├── ScriptActionManager.{h,cpp} # Sandboxed QJSEngine user transforms
│   ├── EncryptionManager.{h,cpp} # KWallet-held SQLCipher key (opt-in build flag)
│   ├── EgoboardDbusAdaptor.{h,cpp} # D-Bus automation API / KWin callback
│   ├── OcrWorker.{h,cpp}         # Tesseract OCR on a worker pool
│   ├── LayerShellHelper.{h,cpp}  # Layer-shell capability probe (Wayland)
│   ├── KWinCursorTracker.{h,cpp} # Global cursor position via KWin scripting
│   ├── ActiveWindowTracker.h     # Interface for window metadata tracking
│   ├── X11ActiveWindowTracker.{h,cpp}     # X11 / EWMH active window tracker
│   ├── WaylandActiveWindowTracker.{h,cpp} # Wayland wlr-foreign-toplevel tracker
│   ├── ThemeManager / ColorSchemeIndex / IconThemeManager / IconThemeIndex
│   │                             # KDE color-scheme + icon-theme discovery/apply
│   ├── TextAppearance.{h,cpp}    # Text size/color overrides with contrast floors
│   ├── SystemThemeWatcher.{h,cpp}# Re-applies themes when Plasma changes them
│   └── ui/                       # Qt Widgets presentation layer
│       ├── MainWindow.{h,cpp}          # Main two-pane browser window
│       ├── DesignTokens.{h,cpp}        # Spacing/radii/icons, row + timeline metrics, colors; runtime density + radius
│       ├── UiHelpers.{h,cpp}           # Hint labels, keycaps, humanSize, search-field style, motion
│       ├── EntryDelegate.{h,cpp}       # High-performance custom item delegate
│       ├── PreviewPane.{h,cpp}         # Multi-format preview stack
│       ├── QuickPasteMenu.{h,cpp}      # Frameless overlay with numeric shortcuts
│       ├── GroupsDock.{h,cpp}          # Collapsible tree dock with drag & drop
│       ├── CommandPalette.{h,cpp}      # Ctrl+K fuzzy palette + >commands (incl. >dashboard)
│       ├── PaletteCommands.{h,cpp}     # Pure '>' command table (parse/suggest/complete)
│       ├── FirstRunTour.{h,cpp}        # 5-step once-only onboarding overlay
│       ├── ShortcutCheatsheet.{h,cpp}  # '?' keyboard reference table
│       ├── DashboardStats.{h,cpp}      # Read-only local aggregates (day/app/type/size/streak)
│       ├── DashboardDialog.{h,cpp}     # QPainter dashboard (dialog + embeddable panel)
│       ├── SettingsStructure.{h,cpp}   # Settings sidebar plan, grouping, About content
│       ├── TimelineStrip.{h,cpp}       # 14-day histogram above the list
│       ├── SnippetDialog.{h,cpp}       # Snippet editor
│       ├── TransformChainDialog.{h,cpp}# Multi-step transform composer
│       ├── SettingsDialog.{h,cpp}      # Grouped preferences (Normal/Advanced/About plan in SettingsStructure)
│       ├── AppearancePreview.{h,cpp}   # Live theme/text preview widget
│       ├── CodePreviewHighlighter.{h,cpp} # Syntax highlighting for previews
│       └── ExportImportDialogs.{h,cpp} # Export/import modal dialogs
│
├── krunner/               # KRunner plugin (`eb ` trigger, built when KF6Runner exists)
└── main.cpp               # Application entrypoint & --smoke self-test
```

### Strict Boundary Rules:
1. **Core Library Isolation**:
   - `src/core/` builds as the standalone library `egoboard_core` and links against `Qt6::Core` and `Qt6::Sql` (plus `ZLIB::ZLIB` privately, already a system dependency of Qt6::Core, solely for hard-capped `inflate` of untrusted CopyQ streams — `qUncompress` ignores lying small headers and can exhaust memory).
   - **Never** add UI (`QtWidgets`, `QPainter`, `QWidget`, `QApplication`) or `KF6*` headers to `src/core/` files.
   - Exception: `GroupTreeModel` uses `QIcon` for `Qt::DecorationRole` and is compiled into the app target.
   - Encryption: `DatabaseSchema` (`PRAGMA key/rekey/cipher_version`) and `StorageManager` (`setEncryptionKey`) stay headless; KWallet access lives in `src/app/EncryptionManager` only (guarded by `EGOBOARD_HAVE_SQLCIPHER`).
2. **Interface Seams**:
   - Use abstract interfaces (`IClipboardStorage`, `IActiveWindowTracker`) to allow unit testing with fakes and isolate platform-specific logic.
3. **Composition Root**:
   - Subsystem creation and cross-module signal/slot wiring belong strictly in `ApplicationContext`. Do not create cyclic dependencies across controllers.

---

## 3. C++20 & Qt 6 Coding Standards

### A. Naming Conventions
- **Types / Classes / Structs / Enums**: `PascalCase` (e.g., `ClipboardRecord`, `StorageManager`, `SensitiveDataDetector`).
- **Scoped Enums**: `enum class EnumName : qint8 { ValueOne, ValueTwo };` (always strongly typed and `PascalCase`).
- **Methods / Functions**: `camelCase` (e.g., `insertOrUpdate`, `enforceDiskCap`).
- **Getters**: Qt-style without `get` prefix (e.g., `databasePath()`, `startVisible()`, `activeWindow()`).
- **Setters**: Prefix with `set` (e.g., `setStartVisible(bool visible)`, `setDebounceInterval(int ms)`).
- **Member Variables**: Prefix with `m_` (e.g., `m_path`, `m_db`, `m_settings`, `m_watcher`).
- **File-Local Constants**: Prefix with `k` in `PascalCase` or `kCamelCase` (e.g., `kVacuumSizeThresholdBytes`, `kDiskCapCheckInterval`, `kMaxPathCount`).
- **Namespaces**: `PascalCase` for named namespaces (e.g., `namespace DatabaseSchema`, `namespace ExportImportDialogs`).

### B. Include Structure & Header Guards
- Every header must start with `#pragma once`.
- Structure includes in distinct blocks separated by single blank lines:
  1. Matching class header (in `.cpp` files)
  2. Internal project headers
  3. KDE Framework headers (`<KConfig>`, `<KNotification>`, `<KGlobalAccel>`)
  4. Qt headers (`<QString>`, `<QVector>`, `<QSqlDatabase>`)
  5. Standard library headers (`<memory>`, `<optional>`, `<atomic>`)
  6. Platform-specific / conditional headers (`#ifdef EGOBOARD_HAVE_XTEST ... #endif`)

### C. String Literals & Performance
- **Compile-time UTF-16 strings**: ALWAYS use `QStringLiteral("...")` for string constants passed to Qt methods.
- **Byte arrays / MIME types / Hashes**: ALWAYS use `QByteArrayLiteral("...")`.
- **Character literals**: ALWAYS use `QLatin1Char('x')`.
- **Latin1 string comparisons**: Use `QLatin1String("...")`.
- **Translatable strings**: Wrap all user-visible text in `tr("...")` or `QObject::tr("...")`.
- **Pre-allocations**: Use `.reserve(...)` on `QString`, `QVector`, or `QList` when appending in loops.

### D. Memory Management & Object Ownership
- **Qt Parent Hierarchy**: Pass `QObject *parent = nullptr` in constructors to leverage Qt's automatic object tree deletion.
- **Smart Pointers**: Use `std::unique_ptr` for exclusive ownership where Qt parentage is not applicable, and `std::shared_ptr` only when sharing interfaces across classes (e.g., `std::shared_ptr<IActiveWindowTracker>`).
- **Database Handles**: Explicitly reset `QSqlDatabase` local variables before calling `QSqlDatabase::removeDatabase(connectionName)` to prevent connection leak warnings.

### E. Signals and Modern Connections
- Use the modern Qt 5/6 function-pointer syntax for signal/slot connections:
  ```cpp
  connect(m_watcher, &ClipboardWatcher::captured, this, &ApplicationContext::onCaptured);
  ```
- Use lambdas for simple forwarding, UI synchronization, or ad-hoc notification handlers.

---

## 4. SQLite & Data Storage Conventions

- **WAL Mode**: Every database instance must execute `PRAGMA journal_mode=WAL` and `PRAGMA synchronous=NORMAL`.
- **Foreign Keys**: Enforce relational integrity with `PRAGMA foreign_keys=ON` and `ON DELETE CASCADE`.
- **Parameter Binding**: NEVER construct queries via string concatenation. Always use `query.prepare()` and `query.bindValue()`:
  ```cpp
  QSqlQuery query(m_db);
  query.prepare(QStringLiteral("SELECT id, text_data FROM entries WHERE id = :id"));
  query.bindValue(QStringLiteral(":id"), entryId);
  ```
- **Deduplication Strategy**: Compute SHA-256 over `contentTypeTag(type) + '\0' + payload`. On duplicate hash, update timestamp and increment `use_count` rather than inserting a duplicate row.
- **Keyset Pagination**: For infinite scrolling in `ClipboardListModel`, use keyset cursors (`timestamp_ms` + `id`) to ensure \(O(1)\) page lookups regardless of dataset size.
- **Compaction**: Database `VACUUM` operations must run on a background worker thread (`VacuumWorker`) with an isolated database connection.

---

## 5. Platform Awareness (X11 vs. Wayland)

The codebase must support both X11 and Wayland Plasma sessions cleanly:

| Feature | X11 Implementation | Wayland Implementation |
| :--- | :--- | :--- |
| **Active Window Tracking** | `KWindowSystem` + `_NET_WM_PID` → process name | `wlr-foreign-toplevel-management` protocol → `app_id` |
| **Paste Simulation** | `libXtst` key event injection (fallback: `xdotool`) | Passive `KNotification` asking user to press `Ctrl+V`, or portal-synthesized `Ctrl+V` when opted in (`PortalPaste`) |
| **Global Shortcuts** | `KF6::GlobalAccel` (`Meta+V`, `Meta+Shift+V`) | `KF6::GlobalAccel` (`Meta+V`, `Meta+Shift+V`) |
| **Popup Positioning** | `QCursor::pos()` multi-monitor aware | `KWinCursorTracker` (`workspace.cursorPos` over D-Bus); `QCursor::pos()` fallback off KWin or on timeout |

---

## 6. UI & Presentation Guidelines

- **Native Plasma Look**: Do not hardcode custom color stylesheets (`setStyleSheet`) that break dark/light mode switching. Rely on `QPalette` and system Qt styles. Tool buttons stay flat `autoRaise` buttons without a stylesheet, so the platform style (Breeze on Plasma) paints hover, checked and focus states itself.
- **Themed Icons**: Load icons via `QIcon::fromTheme(QStringLiteral("icon-name"))`.
- **Tunable chrome**: the corner-radius and density-dependent values are runtime accessors (`DesignTokens::radiusL()`, `shellMargin()`, `pageMargin()`, `commandBarHeight()` …), never constants. A window's outer margin goes through `UiHelpers::setOuterMargins()` / `setTokenSpacing()` / `applyPageMargins()`, and every token-derived stylesheet is registered with `UiHelpers::restyleAll()` (the helpers do this for you), so a radius or density change reaches windows that are already open.
- **One appearance path**: `ApplicationContext::applyAppearance()` is the only place that installs the palette, font, icon theme, corner radius and density. Settings pages write appearance keys to `SettingsManager` on change (nothing on the Appearance page waits for Apply/OK); the single `SettingsManager::changed` connection does the applying.
- **High-Performance Item Delegate**: `EntryDelegate` must keep item layouts lightweight, pre-cache group badge colors, and handle selection/hover rendering via `initStyleOption`.
- **Virtualized Lists**: Set `m_list->setUniformItemSizes(true)` and `m_list->setLayoutMode(QListView::Batched)` for smooth scrolling over tens of thousands of items. Reserve that flag for huge virtualized views — never for the settings sidebar.
- **Settings Sidebar**: Build it from the shared factory (`SettingsStructure::createSidebar`/`populateSidebar`) so the dialog and the tests share one source — a `ListMode` list with icon-left rows (an `IconMode` icon-on-top grid renders ragged content-width rows under Breeze).

---

## 7. Testing & Verification Requirements

- **Unit Testing Framework**: All tests reside in `tests/` using `Qt6::Test`.
- **Test Isolation**: Every test case must instantiate its own `QTemporaryDir` and isolated SQLite database to eliminate state leakage.
- **No GUI Dependency**: Core test executables must use `QTEST_GUILESS_MAIN(TestClassName)`.
- **Widget Tests**: Use `QTEST_MAIN` (QApplication) and run offscreen via `QT_QPA_PLATFORM=offscreen`; keep pure plan/content modules (e.g. `SettingsStructure`, `PaletteCommands`) free of widget dependencies so their logic stays testable without constructing dialogs.
- **Headless Smoke Test**: `main.cpp` must support the `--smoke` CLI flag to initialize storage, insert test entries, query them, and exit with code 0.

### Verification Protocol:
Before committing or marking any task complete, always verify:
```bash
cmake --build build
ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke
```

Changes to the storage/query layer should also stay within the scale budgets:
```bash
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000
```

---

## 8. Prohibited Practices & Anti-Patterns

1. ❌ **Do NOT introduce GUI/Widget dependencies into `src/core/`**.
2. ❌ **Do NOT use raw SQL string concatenation**; always use parameterized queries with `bindValue`.
3. ❌ **Do NOT inject synthetic keystrokes on Wayland** (Wayland security prohibits unprivileged client injection).
4. ❌ **Do NOT hardcode absolute file paths** for configuration or database files; use `QStandardPaths` and `SettingsManager`.
5. ❌ **Do NOT run SQLite `VACUUM` on the main GUI thread**.
6. ❌ **Do NOT use `get` prefix for getters** (use `name()` instead of `getName()`).
7. ❌ **Do NOT use C++ raw pointers with manual `delete` when `QObject` parentage or `std::unique_ptr` is suitable**.
