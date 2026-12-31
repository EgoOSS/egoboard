find_package(Qt6 6.8 REQUIRED COMPONENTS Core Test Sql Gui)
find_package(KF6Config 6.0 REQUIRED)

# Unit tests run against the core library (egoboard_core: Qt Core + Sql only),
# each on its own temporary database file.

function(egoboard_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE egoboard::core Qt6::Test Qt6::Sql)
    target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

egoboard_add_test(tst_storage)
egoboard_add_test(tst_schema)
egoboard_add_test(tst_vacuum)
# The encrypted-database vacuum test needs SQLCipher reachable through the
# QSQLITE driver (see the tst_encryption note above).
if(TARGET PkgConfig::SQLCIPHER)
    target_link_libraries(tst_vacuum PRIVATE PkgConfig::SQLCIPHER)
endif()
# Auto-paste MIME reconstruction is headless-safe with the offscreen platform
add_executable(tst_autopaster tst_autopaster.cpp ../src/app/AutoPaster.cpp ../src/app/PortalPaster.cpp)
target_include_directories(tst_autopaster PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_autopaster PRIVATE egoboard::core egoboard_support Qt6::Gui Qt6::Widgets Qt6::DBus Qt6::Test KF6::ConfigCore KF6::Notifications)
target_compile_options(tst_autopaster PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_autopaster COMMAND tst_autopaster)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
find_package(KF6ConfigWidgets 6.0 REQUIRED) # KColorScheme, used to build theme expectations
add_executable(tst_ui tst_ui.cpp ../src/app/ThemeManager.cpp ../src/app/IconThemeManager.cpp)
target_include_directories(tst_ui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_ui PRIVATE egoboard_support Qt6::Widgets Qt6::Gui Qt6::Test KF6::ConfigCore KF6::ConfigWidgets)
target_compile_options(tst_ui PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_ui COMMAND tst_ui)

# Clipboard classification and privacy-policy tests use the offscreen QClipboard
add_executable(tst_clipboardwatcher tst_clipboardwatcher.cpp)
target_include_directories(tst_clipboardwatcher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_clipboardwatcher PRIVATE egoboard::core egoboard_support Qt6::Gui Qt6::Test KF6::ConfigCore)
target_compile_options(tst_clipboardwatcher PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_clipboardwatcher COMMAND tst_clipboardwatcher)

# OCR boundary tests; recognition assertions remain environment-independent
find_package(Qt6 6.8 REQUIRED COMPONENTS Concurrent)
add_executable(tst_ocrworker tst_ocrworker.cpp ../src/app/OcrWorker.cpp)
target_include_directories(tst_ocrworker PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core)
target_link_libraries(tst_ocrworker PRIVATE egoboard::core Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Test)
target_compile_options(tst_ocrworker PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_ocrworker COMMAND tst_ocrworker)

egoboard_add_test(tst_sensitive)
egoboard_add_test(tst_expire)
target_sources(tst_expire PRIVATE ../src/app/ExpireScheduler.cpp)
target_link_libraries(tst_expire PRIVATE egoboard_support)
target_include_directories(tst_expire PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_expire PRIVATE KF6::ConfigCore Qt6::Gui)

egoboard_add_test(tst_bookmarks)
egoboard_add_test(tst_exportimport)

# Automatic backups: service + worker thread + export pipeline end to end
add_executable(tst_backupservice tst_backupservice.cpp ../src/app/BackupService.cpp ../src/app/BackupArchive.cpp)
target_include_directories(tst_backupservice PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_backupservice PRIVATE egoboard::core egoboard_support Qt6::Test Qt6::Gui KF6::ConfigCore)
target_compile_options(tst_backupservice PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_backupservice COMMAND tst_backupservice)
if(EGOBOARD_HAVE_SQLITE_BACKUP)
    target_compile_definitions(tst_backupservice PRIVATE EGOBOARD_HAVE_SQLITE_BACKUP=1)
    if(EGOBOARD_HAVE_SQLCIPHER AND TARGET PkgConfig::SQLCIPHER)
        target_link_libraries(tst_backupservice PRIVATE PkgConfig::SQLCIPHER)
    else()
        target_link_libraries(tst_backupservice PRIVATE SQLite::SQLite3)
    endif()
endif()
if(EGOBOARD_HAVE_ZIP_BACKUPS)
    target_compile_definitions(tst_backupservice PRIVATE EGOBOARD_HAVE_ZIP_BACKUPS=1)
    target_link_libraries(tst_backupservice PRIVATE PkgConfig::LIBZIP)
endif()
egoboard_add_test(tst_transforms)
# Snippet storage logic stays in egoboard_core; the dialog checks below drive
# the real SnippetDialog (polished shell heights + preview/create flow),
# so this target is a widget test. QTEST_MAIN in the .cpp runs offscreen.
add_executable(tst_snippets tst_snippets.cpp ../src/app/ui/SnippetDialog.cpp ../src/app/HotkeyManager.cpp)
target_include_directories(tst_snippets PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_snippets PRIVATE egoboard::core egoboard_support Qt6::Gui Qt6::Widgets Qt6::Test KF6::ConfigCore KF6::ConfigWidgets KF6::GlobalAccel KF6::XmlGui)
target_compile_options(tst_snippets PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_snippets COMMAND tst_snippets)
egoboard_add_test(tst_encryption)
target_sources(tst_encryption PRIVATE ../src/app/EncryptionManager.cpp)
target_include_directories(tst_encryption PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src)
# The round-trip test needs SQLCipher reachable through the QSQLITE driver:
# linking it here makes its sqlite3 symbols win the interposition that the
# app gets from BackupArchive's direct sqlite3 calls.
if(TARGET PkgConfig::SQLCIPHER)
    target_link_libraries(tst_encryption PRIVATE PkgConfig::SQLCIPHER)
endif()
egoboard_add_test(tst_searchengine)
# P10-34: locale search matrix (tr-TR, de-DE, ja-JP) against the shipped FTS5
# tokenizer. Known gaps carry QEXPECT_FAIL, so a fix fails this test as XPASS.
egoboard_add_test(tst_searchlocales)
egoboard_add_test(tst_listmodel)

# Speed tests: QBENCHMARK instructions on the capture/search/bulk hot paths
# plus a µs/op report with loose regression tripwires. Numbers from the
# benchmarks print when the binary is run directly (./tests/tst_perf).
egoboard_add_test(tst_perf)

add_executable(tst_grouptreemodel tst_grouptreemodel.cpp)
target_include_directories(tst_grouptreemodel PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_grouptreemodel PRIVATE egoboard::core egoboard_support Qt6::Test Qt6::Gui)
target_compile_options(tst_grouptreemodel PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_grouptreemodel COMMAND tst_grouptreemodel)

add_executable(tst_singleinstance tst_singleinstance.cpp ../src/app/SingleInstanceGuard.cpp)
target_include_directories(tst_singleinstance PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_singleinstance PRIVATE Qt6::Core Qt6::Network Qt6::Test)
target_compile_options(tst_singleinstance PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_singleinstance COMMAND tst_singleinstance)

add_executable(tst_settings tst_settings.cpp ../src/app/SystemThemeWatcher.cpp)
target_include_directories(tst_settings PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_settings PRIVATE egoboard::core egoboard_support Qt6::Test Qt6::Gui KF6::ConfigCore)
target_compile_options(tst_settings PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_settings COMMAND tst_settings)

find_package(Qt6 6.8 REQUIRED COMPONENTS Qml)
add_executable(tst_scripts tst_scripts.cpp)
target_include_directories(tst_scripts PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_scripts PRIVATE egoboard::core egoboard_support Qt6::Test Qt6::Qml)
target_compile_options(tst_scripts PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_scripts COMMAND tst_scripts)

# Layer-shell helper: needs Gui + LayerShellHelper (app-level), but test is headless-safe (offscreen)
find_package(Qt6 6.8 REQUIRED COMPONENTS Gui)
add_executable(tst_layershell tst_layershell.cpp ../src/app/LayerShellHelper.cpp)
target_include_directories(tst_layershell PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core)
target_link_libraries(tst_layershell PRIVATE Qt6::Gui Qt6::Test)
if(TARGET LayerShellQt::Interface)
    # The compositor probe talks to the native wl_display directly.
    find_package(Qt6 6.8 REQUIRED COMPONENTS WaylandClient)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    target_link_libraries(tst_layershell PRIVATE LayerShellQt::Interface Qt6::WaylandClient PkgConfig::WAYLAND_CLIENT)
    target_compile_definitions(tst_layershell PRIVATE EGOBOARD_HAVE_LAYERSHELLQT=1)
endif()
target_compile_options(tst_layershell PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_layershell COMMAND tst_layershell)

# wlr-data-control helper: Gui + WaylandClient, headless-safe offscreen test
find_package(Qt6 6.8 REQUIRED COMPONENTS WaylandClient)
find_package(KF6Config 6.0 QUIET)
pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
add_executable(tst_datacontrol tst_datacontrol.cpp ../src/app/WlrDataControlHelper.cpp)
target_include_directories(tst_datacontrol PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/app
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_BINARY_DIR}/../build
    ${CMAKE_CURRENT_BINARY_DIR}/..
)
# generated qwayland protocol headers live in the top build dir
target_include_directories(tst_datacontrol PRIVATE ${CMAKE_BINARY_DIR} ${CMAKE_CURRENT_BINARY_DIR}/../build)
if(KF6Config_FOUND)
    target_link_libraries(tst_datacontrol PRIVATE KF6::ConfigCore)
endif()
target_link_libraries(tst_datacontrol PRIVATE egoboard::core egoboard_support Qt6::Gui Qt6::WaylandClient Qt6::Concurrent Qt6::Test)
if(TARGET PkgConfig::WAYLAND_CLIENT)
    target_link_libraries(tst_datacontrol PRIVATE PkgConfig::WAYLAND_CLIENT)
endif()
qt_generate_wayland_protocol_client_sources(tst_datacontrol
    FILES
        ${EGOBOARD_XML_WLR_DATA_CONTROL}
        ${EGOBOARD_XML_EXT_DATA_CONTROL})
target_compile_options(tst_datacontrol PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_datacontrol COMMAND tst_datacontrol)

add_executable(tst_krunner tst_krunner.cpp ../src/app/EgoboardDbusAdaptor.cpp ../src/krunner/EntryRow.cpp ../src/krunner/RunnerActions.cpp)
target_include_directories(tst_krunner PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/krunner ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(tst_krunner PRIVATE EGOBOARD_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(tst_krunner PRIVATE egoboard::core Qt6::Test Qt6::Sql Qt6::DBus)
target_compile_options(tst_krunner PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_krunner COMMAND tst_krunner)

# Snippet shortcut resolution: pure logic, no KGlobalAccel instance is created
find_package(KF6GlobalAccel 6.0 REQUIRED)
find_package(KF6XmlGui 6.0 REQUIRED) # KActionCollection
add_executable(tst_hotkeys tst_hotkeys.cpp ../src/app/HotkeyManager.cpp)
target_include_directories(tst_hotkeys PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_hotkeys PRIVATE egoboard::core Qt6::Test Qt6::Gui KF6::GlobalAccel KF6::XmlGui)
target_compile_options(tst_hotkeys PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_hotkeys COMMAND tst_hotkeys)

# The palette's '>' command language: parsing, aliases, completion — no widgets
add_executable(tst_palette tst_palette.cpp ../src/app/ui/PaletteCommands.cpp)
target_include_directories(tst_palette PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core)
target_link_libraries(tst_palette PRIVATE Qt6::Core Qt6::Test)
target_compile_options(tst_palette PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_palette COMMAND tst_palette)

# The palette widget itself: mode switching, argument completion, signals.
# Runs offscreen and against a temporary database.
add_executable(tst_paletteui tst_paletteui.cpp
    ../src/app/ui/CommandPalette.cpp)
target_include_directories(tst_paletteui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_paletteui PRIVATE egoboard::core egoboard_support Qt6::Widgets Qt6::Test Qt6::Qml)
target_compile_options(tst_paletteui PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_paletteui COMMAND tst_paletteui)

# Design polish (Track M): the colors the delegate, palette, timeline and code
# highlighter derive must stay readable on every installed scheme, and the row /
# timeline geometry must not drift. Headless, offscreen, same pattern as tst_paletteui.
# The UI sources under test live in egoboard_support (compiled once), so this
# target only adds its own test translation unit.
add_executable(tst_uidesign tst_uidesign.cpp
    ../src/app/ui/AppearancePreview.cpp
    ../src/app/ui/DashboardDialog.cpp
    ../src/app/ui/DashboardStats.cpp
    ../src/app/ui/SnippetDialog.cpp
    ../src/app/HotkeyManager.cpp)
target_include_directories(tst_uidesign PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_uidesign PRIVATE egoboard::core egoboard_support Qt6::Widgets Qt6::Sql Qt6::Concurrent Qt6::Test KF6::ConfigCore KF6::ConfigWidgets KF6::GlobalAccel KF6::XmlGui)
target_compile_options(tst_uidesign PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_uidesign COMMAND tst_uidesign)

# P9-20: integrated task-flow and interaction-contract tests (MainWindow,
# CommandPalette, GroupsDock, SettingsDialog, BackupService).
add_executable(tst_taskflows tst_taskflows.cpp)
target_link_libraries(tst_taskflows PRIVATE egoboard_runtime Qt6::Test)
target_compile_options(tst_taskflows PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_taskflows COMMAND tst_taskflows)

# P9-31: X11-only evidence (tracking, capture seam, paste focus guard, XTest).
# Skips on offscreen; scripts/check-x11.sh runs it on Xvfb + a window manager.
add_executable(tst_x11 tst_x11.cpp
    ../src/app/AutoPaster.cpp
    ../src/app/PortalPaster.cpp
    ../src/app/X11ActiveWindowTracker.cpp)
target_include_directories(tst_x11 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_link_libraries(tst_x11 PRIVATE egoboard::core egoboard_support Qt6::Gui Qt6::Widgets Qt6::DBus Qt6::Test KF6::ConfigCore KF6::Notifications KF6::WindowSystem)
target_compile_options(tst_x11 PRIVATE -Wall -Wextra -Wpedantic)
if(EGOBOARD_HAVE_XTEST)
    target_compile_definitions(tst_x11 PRIVATE EGOBOARD_HAVE_XTEST=1)
    target_include_directories(tst_x11 PRIVATE ${X11_INCLUDE_DIR})
    target_link_libraries(tst_x11 PRIVATE ${X11_Xtst_LIB} ${X11_LIBRARIES})
endif()
add_test(NAME tst_x11 COMMAND tst_x11)

# P9-30: plain-text-only preview rendering per content type, live toggle, blur.
add_executable(tst_preview tst_preview.cpp
    ../src/app/ui/PreviewPane.cpp
    ../src/app/OcrWorker.cpp
    ../src/app/ThemeManager.cpp)
target_include_directories(tst_preview PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui)
target_link_libraries(tst_preview PRIVATE egoboard_support Qt6::Widgets Qt6::Sql Qt6::Concurrent Qt6::Test KF6::ConfigCore KF6::ConfigWidgets)
target_compile_options(tst_preview PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_preview COMMAND tst_preview)

# Wheel-over-tray-icon icon state machine (header-only, so no extra sources)
add_executable(tst_traycycle tst_traycycle.cpp)
target_include_directories(tst_traycycle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core)
target_link_libraries(tst_traycycle PRIVATE Qt6::Core Qt6::Test)
target_compile_options(tst_traycycle PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_traycycle COMMAND tst_traycycle)

# Shortcut cheatsheet (? in the main window): static content, offscreen-safe
add_executable(tst_cheatsheet tst_cheatsheet.cpp ../src/app/ui/ShortcutCheatsheet.cpp)
target_include_directories(tst_cheatsheet PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core)
target_link_libraries(tst_cheatsheet PRIVATE egoboard_support Qt6::Widgets Qt6::Test)
target_compile_options(tst_cheatsheet PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_cheatsheet COMMAND tst_cheatsheet)

# P9-28: transform chain dialog keyboard-only add/remove/reorder, focus return.
# No ScriptActionManager: the built-in transform path is what is under test.
add_executable(tst_chaindialog tst_chaindialog.cpp)
target_include_directories(tst_chaindialog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_chaindialog PRIVATE egoboard_support Qt6::Widgets Qt6::Test)
target_compile_options(tst_chaindialog PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_chaindialog COMMAND tst_chaindialog)

# P9-28: quick-paste activation is exactly-once for mouse and keyboard. The
# popup is shown offscreen; layer-shell stays unavailable, which only selects
# the plain move() placement path (the list is what the test drives).
add_executable(tst_quickpaste tst_quickpaste.cpp
    ../src/app/ui/QuickPasteMenu.cpp
    ../src/app/KWinCursorTracker.cpp
    ../src/app/LayerShellHelper.cpp
    ../src/app/ThemeManager.cpp)
target_include_directories(tst_quickpaste PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(tst_quickpaste PRIVATE egoboard::core egoboard_support Qt6::Widgets Qt6::DBus Qt6::Test KF6::ConfigCore KF6::ConfigWidgets)
target_compile_options(tst_quickpaste PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_quickpaste COMMAND tst_quickpaste)

# First-run tour (U15): data-only steps + offscreen navigation, same pattern
add_executable(tst_tour tst_tour.cpp)
target_include_directories(tst_tour PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_tour PRIVATE egoboard_support Qt6::Widgets Qt6::Test KF6::ConfigCore KF6::ConfigWidgets)
target_compile_options(tst_tour PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_tour COMMAND tst_tour)

# Crash/support reports: QtCore-only (schema, redaction, gdb/ELF parsing), no
# GUI or database, so the report path itself never depends on the app running.
add_executable(tst_crashreport tst_crashreport.cpp ../src/app/CrashReport.cpp ../src/core/SensitiveDataDetector.cpp)
target_include_directories(tst_crashreport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/core)
target_link_libraries(tst_crashreport PRIVATE Qt6::Core Qt6::Test)
target_compile_options(tst_crashreport PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_crashreport COMMAND tst_crashreport)

# Screencast awareness (R6): pure node heuristic + live PipeWire probe,
# headless-safe (inactive without a daemon or a share). The PipeWire client
# code only compiles when the headers were found (graceful stub otherwise).
add_executable(tst_screencast tst_screencast.cpp ../src/app/ScreencastWatcher.cpp)
target_include_directories(tst_screencast PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_link_libraries(tst_screencast PRIVATE Qt6::Concurrent Qt6::Test)
if(EGOBOARD_HAVE_PIPEWIRE)
    target_compile_definitions(tst_screencast PRIVATE EGOBOARD_HAVE_PIPEWIRE=1)
    target_link_libraries(tst_screencast PRIVATE PkgConfig::PIPEWIRE)
endif()
target_compile_options(tst_screencast PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_screencast COMMAND tst_screencast)

# P1 packaging verification: shipped metadata stays valid and installable.
add_executable(tst_packaging tst_packaging.cpp)
target_link_libraries(tst_packaging PRIVATE Qt6::Test)
target_compile_options(tst_packaging PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_packaging COMMAND tst_packaging)

# P2-A usage dashboard: aggregates + QPainter fallback dialog, offscreen-safe.
add_executable(tst_dashboard tst_dashboard.cpp
    ../src/app/ui/DashboardDialog.cpp
    ../src/app/ui/DashboardStats.cpp)
target_include_directories(tst_dashboard PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app ${CMAKE_CURRENT_SOURCE_DIR}/../src/app/ui ${CMAKE_CURRENT_SOURCE_DIR}/../src/core ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(tst_dashboard PRIVATE egoboard::core egoboard_support Qt6::Widgets Qt6::Sql Qt6::Test KF6::ConfigCore KF6::ConfigWidgets)
target_compile_options(tst_dashboard PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME tst_dashboard COMMAND tst_dashboard)

# P5-14 consistency sweeps: static source checks that run as ordinary ctest
# entries, so the command that gates behaviour also gates the conventions
# (DesignTokens, tr(), SQLCipher boundary, database-handle pairing).
find_program(EGOBOARD_BASH NAMES bash REQUIRED)
foreach(_egoboard_sweep IN ITEMS check-designtokens check-tr check-sqlcipher check-qsqldatabase)
    add_test(NAME ${_egoboard_sweep}
        COMMAND ${EGOBOARD_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/../scripts/${_egoboard_sweep}.sh)
endforeach()

# Sanitizer suites run hermetic: QT_QPA_PLATFORM=offscreen pins them off the
# ambient session (under a Wayland compositor the uninstrumented
# libQt6WaylandClient adds LSAN leak noise and TSan bogus mutex reports that
# say nothing about egoboard code; tests are QPA-tolerant and anticipate
# offscreen runs). The suppression presets keep the remaining third-party
# classes documented: scripts/lsan.supp (LSan, mirrors tsan.supp) gates on
# egoboard leaks only.
if(EGOBOARD_SANITIZE MATCHES "address")
    get_property(_egoboard_tests DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY TESTS)
    foreach(_egoboard_test IN LISTS _egoboard_tests)
        set_tests_properties(${_egoboard_test} PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/../scripts/lsan.supp")
    endforeach()
endif()

# Pin the TSan suppression preset on every test in analysis builds so
# `ctest --test-dir build-tsan` gates on egoboard races only; the rationale
# and known blind spots live in scripts/tsan.supp.
if(EGOBOARD_SANITIZE MATCHES "thread")
    get_property(_egoboard_tests DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY TESTS)
    foreach(_egoboard_test IN LISTS _egoboard_tests)
        set_tests_properties(${_egoboard_test} PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/../scripts/tsan.supp")
    endforeach()
    # tst_backupservice cannot complete under TSan: it drives several QThread
    # lifecycles and Qt's worker threads are never pthread_join'ed, so a dead
    # thread's recycled pthread_t handle trips GCC libtsan's internal
    # CHECK(live_.try_emplace) on the next QThread::start (reproduced standalone;
    # report_thread_leaks=0 and glibc stack-cache tunables do not help). This is
    # a TSan bookkeeping limitation, not an egoboard defect — the test is fully
    # covered by the ASan/UBSan pass.
    set_tests_properties(tst_backupservice PROPERTIES DISABLED TRUE)
endif()
