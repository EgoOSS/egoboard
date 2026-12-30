cmake_minimum_required(VERSION 3.24)

project(egoboard
    VERSION 0.4.0
    DESCRIPTION "KDE Plasma clipboard history manager"
    LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# Compilation cache: when ccache is installed, route compilers through it so
# clean and configuration-change rebuilds reuse objects. Absent ccache this is
# a no-op; no extra dependency is required to build.
option(EGOBOARD_USE_CCACHE "Use ccache for compilation when available" ON)
if(EGOBOARD_USE_CCACHE)
    find_program(EGOBOARD_CCACHE_EXE NAMES ccache)
    if(EGOBOARD_CCACHE_EXE)
        set(CMAKE_C_COMPILER_LAUNCHER "${EGOBOARD_CCACHE_EXE}" CACHE FILEPATH "ccache launcher" FORCE)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${EGOBOARD_CCACHE_EXE}" CACHE FILEPATH "ccache launcher" FORCE)
    endif()
endif()

# Security hardening needs optimization: glibc's _FORTIFY_SOURCE (added below)
# is inert at -O0 and GCC warns about it. Default to Release when the build
# type is unset so a bare `cmake -S . -B build` is still a hardened build.
# Multi-config generators pick the config per-build, so only single-config
# generators need the default.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (default Release)" FORCE)
endif()

# --- Sanitizer / static-analysis build wiring ---------------------------------
# Analysis builds live in separate dirs so the release build stays clean:
#   cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
#         -DEGOBOARD_SANITIZE=address,undefined
#   cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
#         -DEGOBOARD_SANITIZE=thread
set(EGOBOARD_SANITIZE "" CACHE STRING
    "Sanitizer instrumentation ('address,undefined' or 'thread'); separate analysis build dirs only")
if(EGOBOARD_SANITIZE)
    get_filename_component(_egoboard_binary_dir "${CMAKE_CURRENT_BINARY_DIR}" ABSOLUTE)
    get_filename_component(_egoboard_default_build_dir "${CMAKE_CURRENT_SOURCE_DIR}/build" ABSOLUTE)
    if(_egoboard_binary_dir STREQUAL _egoboard_default_build_dir)
        message(FATAL_ERROR
            "EGOBOARD_SANITIZE is set but this is the default build dir; "
            "configure a separate analysis dir (build-asan / build-tsan)")
    endif()
    add_compile_options(-fsanitize=${EGOBOARD_SANITIZE} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${EGOBOARD_SANITIZE})
    # UBSan findings must fail the run instead of printing and continuing.
    if(EGOBOARD_SANITIZE MATCHES "undefined")
        add_compile_options(-fno-sanitize-recover=undefined)
    endif()
endif()

# Opt-in clang-tidy preset (.clang-tidy, report-only): off by default so the
# normal build stays fast.
option(EGOBOARD_ENABLE_CLANG_TIDY "Run clang-tidy during compilation (report-only)" OFF)
if(EGOBOARD_ENABLE_CLANG_TIDY)
    find_program(EGOBOARD_CLANG_TIDY_EXE NAMES clang-tidy)
    if(EGOBOARD_CLANG_TIDY_EXE)
        set(CMAKE_CXX_CLANG_TIDY "${EGOBOARD_CLANG_TIDY_EXE}")
    else()
        message(WARNING "EGOBOARD_ENABLE_CLANG_TIDY is ON but clang-tidy was not found")
    endif()
endif()

# Human-facing release label. CMake's project VERSION remains numeric for
# package tooling; the app and generated artifacts use this full label.
set(EGOBOARD_VERSION "0.4.0")

# Embed the commit that produced this binary. Watch the active Git ref as a
# configure dependency so a new commit refreshes the value on the next build.
execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --short=12 HEAD
    OUTPUT_VARIABLE EGOBOARD_GIT_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE EGOBOARD_GIT_RESULT)
if(NOT "${EGOBOARD_GIT_RESULT}" STREQUAL "0" OR EGOBOARD_GIT_COMMIT STREQUAL "")
    set(EGOBOARD_GIT_COMMIT "unknown")
endif()

execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --git-path HEAD
    OUTPUT_VARIABLE EGOBOARD_GIT_HEAD_PATH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE EGOBOARD_GIT_PATH_RESULT)
if("${EGOBOARD_GIT_PATH_RESULT}" STREQUAL "0")
    get_filename_component(EGOBOARD_GIT_HEAD_PATH "${EGOBOARD_GIT_HEAD_PATH}"
        ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${EGOBOARD_GIT_HEAD_PATH}")
endif()

execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" symbolic-ref -q HEAD
    OUTPUT_VARIABLE EGOBOARD_GIT_REF
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE EGOBOARD_GIT_REF_RESULT)
if("${EGOBOARD_GIT_REF_RESULT}" STREQUAL "0")
    execute_process(
        COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --git-path "${EGOBOARD_GIT_REF}"
        OUTPUT_VARIABLE EGOBOARD_GIT_REF_PATH
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE EGOBOARD_GIT_REF_PATH_RESULT)
    if("${EGOBOARD_GIT_REF_PATH_RESULT}" STREQUAL "0")
        get_filename_component(EGOBOARD_GIT_REF_PATH "${EGOBOARD_GIT_REF_PATH}"
            ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(EXISTS "${EGOBOARD_GIT_REF_PATH}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                "${EGOBOARD_GIT_REF_PATH}")
        else()
            execute_process(
                COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --git-path packed-refs
                OUTPUT_VARIABLE EGOBOARD_GIT_PACKED_REFS_PATH
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET
                RESULT_VARIABLE EGOBOARD_GIT_PACKED_REFS_RESULT)
            if("${EGOBOARD_GIT_PACKED_REFS_RESULT}" STREQUAL "0")
                get_filename_component(EGOBOARD_GIT_PACKED_REFS_PATH
                    "${EGOBOARD_GIT_PACKED_REFS_PATH}" ABSOLUTE
                    BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                    "${EGOBOARD_GIT_PACKED_REFS_PATH}")
            endif()
        endif()
    endif()
endif()

# --- Dependencies -------------------------------------------------------------

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Sql DBus Concurrent Network WaylandClient Qml)
# System zlib (already loaded by Qt6::Core) for hard-capped inflate of untrusted
# CopyQ streams: qUncompress ignores a lying small size header and can OOM.
find_package(ZLIB REQUIRED)
# Keep generated Wayland protocol sources private to their consuming target.
# QTP0006 was added in Qt 6.9; older supported Qt versions use the default.
if(Qt6_VERSION VERSION_GREATER_EQUAL "6.9")
    qt_policy(SET QTP0006 NEW)
endif()
find_package(KF6Config 6.0 REQUIRED)
find_package(KF6ConfigWidgets 6.0 REQUIRED) # KColorScheme: reads *.colors schemes
find_package(KF6WidgetsAddons 6.0 REQUIRED) # KColorButton: text color pickers
find_package(KF6GlobalAccel 6.0 REQUIRED)
find_package(KF6Notifications 6.0 REQUIRED)
find_package(KF6StatusNotifierItem 6.0 REQUIRED)
find_package(KF6WindowSystem 6.0 REQUIRED)
find_package(KF6XmlGui 6.0 REQUIRED)

# ECM provides FindWaylandScanner (the Wayland::Scanner target required by
# qt_generate_wayland_protocol_client_sources). ECM_PATH is an explicit local
# override only: the environment is never trusted for module lookup, so a
# poisoned ECM_PATH cannot inject toolchain modules into the build.
if(DEFINED ECM_PATH AND NOT ECM_PATH STREQUAL "")
    message(WARNING "ECM_PATH override in use: ${ECM_PATH} — ensure it is trusted")
    find_package(ECM REQUIRED NO_MODULE PATHS ${ECM_PATH} NO_DEFAULT_PATH)
else()
    find_package(ECM REQUIRED NO_MODULE PATHS /usr/share/ECM NO_DEFAULT_PATH)
endif()
list(APPEND CMAKE_MODULE_PATH "${ECM_MODULE_DIR}" "${ECM_FIND_MODULE_DIR}" /usr/share/ECM/find-modules)
find_package(WaylandScanner REQUIRED)

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT IMPORTED_TARGET wayland-client)
# Best-effort screencast detection (R6) reads the local PipeWire registry.
# Absent headers degrade to "never sharing" with no behavior change.
pkg_check_modules(PIPEWIRE QUIET IMPORTED_TARGET libpipewire-0.3)
if(PIPEWIRE_FOUND)
    set(EGOBOARD_HAVE_PIPEWIRE ON)
endif()

option(EGOBOARD_USE_SQLCIPHER "Enable SQLCipher at-rest encryption (opt-in, KWallet-held key)" ON)
option(EGOBOARD_ENABLE_ZIP_BACKUPS "Enable single-file ZIP backups when libzip is available" ON)
find_package(SQLite3 QUIET)
if(SQLite3_FOUND)
    set(EGOBOARD_HAVE_SQLITE_BACKUP ON)
endif()

if(EGOBOARD_ENABLE_ZIP_BACKUPS)
    pkg_check_modules(LIBZIP QUIET IMPORTED_TARGET libzip)
    if(LIBZIP_FOUND AND EGOBOARD_HAVE_SQLITE_BACKUP)
        set(EGOBOARD_HAVE_ZIP_BACKUPS ON)
    endif()
endif()

find_package(KF6Wallet QUIET)
if(EGOBOARD_USE_SQLCIPHER AND KF6Wallet_FOUND)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(SQLCIPHER QUIET IMPORTED_TARGET sqlcipher)
        if(SQLCIPHER_FOUND)
            set(EGOBOARD_HAVE_SQLCIPHER ON)
        endif()
    endif()
endif()

# Optional: X11 XTest extension for auto-paste simulation on X11.
find_package(X11 COMPONENTS Xtst QUIET)

find_package(KF6Runner QUIET)
find_package(LayerShellQt QUIET)
if(LayerShellQt_FOUND)
    set(EGOBOARD_HAVE_LAYERSHELLQT ON)
endif()

configure_file(cmake/Version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h")

# --- Core library (Qt Core + Sql + system zlib, no GUI/KF6 => unit-testable) ---

add_library(egoboard_core STATIC
    src/core/IClipboardStorage.h # Q_OBJECT interface; AUTOMOC needs it listed
    src/core/DatabaseSchema.cpp
    src/core/StorageManager.cpp
    src/core/SearchEngine.cpp
    src/core/TransformEngine.cpp
    src/core/SnippetManager.cpp
    src/core/VacuumWorker.cpp
    src/core/BookmarkManager.cpp
    src/core/ExportImportManager.cpp
    src/core/SensitiveDataDetector.cpp
    src/core/ExpirePolicy.cpp
    src/core/ClipboardListModel.cpp
)
add_library(egoboard::core ALIAS egoboard_core)
target_include_directories(egoboard_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(egoboard_core
    PUBLIC Qt6::Core Qt6::Sql
    PRIVATE ZLIB::ZLIB)

# Shared app support compiled once into a static archive. Several test
# binaries link the same modules (settings/theme indexes, clipboard watcher,
# palette helpers, the GUI group tree), so compiling them per test duplicated
# dozens of translation units for no behavioral difference. The app and the
# tests that need these modules link the archive instead.
add_library(egoboard_support STATIC
    src/app/ClipboardWatcher.cpp
    src/app/ColorSchemeIndex.cpp
    src/app/IconThemeIndex.cpp
    src/app/SettingsManager.cpp
    src/app/TextAppearance.cpp
    src/app/ScriptActionManager.cpp
    src/app/ui/CodePreviewHighlighter.cpp
    src/app/ui/DesignTokens.cpp
    src/app/ui/FirstRunTour.cpp
    src/app/ui/PaletteCommands.cpp
    src/app/ui/UiHelpers.cpp
    # Widget sources linked by both the app and several test binaries; compiled
    # once here instead of per target.
    src/app/ui/EntryDelegate.cpp
    src/app/ui/ExportImportDialogs.cpp
    src/app/ui/GroupsDock.cpp
    src/app/ui/SettingsStructure.cpp
    src/app/ui/TimelineStrip.cpp
    src/app/ui/TransformChainDialog.cpp
    src/core/GroupTreeModel.cpp)
target_include_directories(egoboard_support PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app/ui
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(egoboard_support PUBLIC
    egoboard::core
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml
    KF6::ConfigCore)

if(X11_FOUND AND X11_Xtst_FOUND)
    set(EGOBOARD_HAVE_XTEST ON)
endif()

# --- Application runtime + executable -------------------------------------------

add_library(egoboard_runtime STATIC
    src/app/ApplicationContext.cpp
    src/app/SingleInstanceGuard.cpp
    src/app/ThemeManager.cpp
    src/app/IconThemeManager.cpp
    src/app/SystemThemeWatcher.cpp
    src/app/LayerShellHelper.cpp
    src/app/KWinCursorTracker.cpp
    src/app/WlrDataControlHelper.cpp
    src/app/ActiveWindowTracker.h
    src/app/X11ActiveWindowTracker.cpp
    src/app/WaylandActiveWindowTracker.cpp
    src/app/ExpireScheduler.cpp
    src/app/AutoPaster.cpp
    src/app/PortalPaster.cpp
    src/app/ScreencastWatcher.cpp
    src/app/BackupService.cpp
    src/app/BackupArchive.cpp
    src/app/HotkeyManager.cpp
    src/app/TrayController.cpp
    src/app/EncryptionManager.cpp
    src/app/EgoboardDbusAdaptor.cpp
    src/krunner/EntryRow.cpp
    src/krunner/RunnerActions.cpp
    src/app/ui/MainWindow.cpp
    src/app/ui/AppearancePreview.cpp
    src/app/CrashReport.cpp
    src/app/ui/DesignTokens.h
    src/app/ui/PreviewPane.cpp
    src/app/ui/QuickPasteMenu.cpp
    src/app/ui/SettingsDialog.cpp
    src/app/ui/CommandPalette.cpp
    src/app/ui/DashboardDialog.cpp
    src/app/ui/DashboardStats.cpp
    src/app/ui/ShortcutCheatsheet.cpp
    src/app/ui/SnippetDialog.cpp
    src/app/OcrWorker.cpp
)
target_include_directories(egoboard_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app
    ${CMAKE_CURRENT_SOURCE_DIR}/src/krunner
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app/ui
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    ${CMAKE_CURRENT_BINARY_DIR})

# Vendored Wayland protocol XML provenance (security hardening, supply chain):
# every vendored protocol file is pinned by SHA-256 and verified at configure
# time (see third_party/protocols/README.md for upstreams), and a system
# wayland-protocols copy is preferred when it ships the same protocol.
set(EGOBOARD_PROTOCOLS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/protocols)
execute_process(
    COMMAND pkg-config --variable=pkgdatadir wayland-protocols
    OUTPUT_VARIABLE EGOBOARD_WAYLAND_PROTOCOLS_DATADIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)

function(egoboard_protocol_xml outVar fileName pinnedSha256 systemRelativePath)
    if(EGOBOARD_WAYLAND_PROTOCOLS_DATADIR AND NOT systemRelativePath STREQUAL "")
        set(systemPath ${EGOBOARD_WAYLAND_PROTOCOLS_DATADIR}/${systemRelativePath})
        if(EXISTS ${systemPath})
            set(${outVar} ${systemPath} PARENT_SCOPE)
            return()
        endif()
    endif()
    set(vendoredPath ${EGOBOARD_PROTOCOLS_DIR}/${fileName})
    file(SHA256 ${vendoredPath} actualSha256)
    if(NOT actualSha256 STREQUAL pinnedSha256)
        message(FATAL_ERROR
            "vendored protocol ${fileName} failed its SHA-256 check "
            "(expected ${pinnedSha256}, got ${actualSha256}); see "
            "third_party/protocols/README.md for the upstream source")
    endif()
    set(${outVar} ${vendoredPath} PARENT_SCOPE)
endfunction()

egoboard_protocol_xml(EGOBOARD_XML_FOREIGN_TOPLEVEL
    wlr-foreign-toplevel-management-unstable-v1.xml
    f508c021f37f7d6cc452d4713dd4577c01079be661db5467a7cb865fedc45643
    "")
egoboard_protocol_xml(EGOBOARD_XML_WLR_DATA_CONTROL
    wlr-data-control-unstable-v1.xml
    5ac39552975b28d0ea42f636a79b7fc8e2d1fcfa31cbe173f549bd4b044ae2de
    "")
# ext-data-control is standardized in wayland-protocols; prefer that copy.
egoboard_protocol_xml(EGOBOARD_XML_EXT_DATA_CONTROL
    ext-data-control-v1.xml
    293deba5dfdb974fbcf8dcf891a30a51a36a8bba0047dc6bdf6a03194089b7fb
    unstable/ext-data-control/ext-data-control-v1.xml)

qt_generate_wayland_protocol_client_sources(egoboard_runtime
    FILES
        ${EGOBOARD_XML_FOREIGN_TOPLEVEL}
        ${EGOBOARD_XML_WLR_DATA_CONTROL}
        ${EGOBOARD_XML_EXT_DATA_CONTROL})

target_link_libraries(egoboard_runtime PUBLIC
    egoboard::core
    egoboard_support
    Qt6::Gui Qt6::Widgets Qt6::DBus Qt6::Concurrent Qt6::Network Qt6::WaylandClient Qt6::Qml
    KF6::ConfigCore
    KF6::ConfigWidgets
    KF6::WidgetsAddons
    KF6::GlobalAccel
    KF6::Notifications
    KF6::StatusNotifierItem
    KF6::WindowSystem
    KF6::XmlGui
    PkgConfig::WAYLAND_CLIENT)

target_compile_definitions(egoboard_runtime PUBLIC
    EGOBOARD_VERSION="${EGOBOARD_VERSION}"
    EGOBOARD_GIT_COMMIT="${EGOBOARD_GIT_COMMIT}"
    # --bench finds its recorded regression baseline next to the sources.
    EGOBOARD_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

if(EGOBOARD_HAVE_LAYERSHELLQT)
    target_link_libraries(egoboard_runtime PUBLIC LayerShellQt::Interface)
    target_compile_definitions(egoboard_runtime PUBLIC EGOBOARD_HAVE_LAYERSHELLQT=1)
endif()

if(EGOBOARD_HAVE_XTEST)
    target_compile_definitions(egoboard_runtime PUBLIC EGOBOARD_HAVE_XTEST=1)
    target_include_directories(egoboard_runtime PUBLIC ${X11_INCLUDE_DIR})
    target_link_libraries(egoboard_runtime PUBLIC ${X11_Xtst_LIB} ${X11_LIBRARIES})
endif()

if(EGOBOARD_HAVE_SQLCIPHER)
    target_compile_definitions(egoboard_runtime PUBLIC EGOBOARD_HAVE_SQLCIPHER=1)
    target_link_libraries(egoboard_runtime PUBLIC KF6::Wallet)
    if(TARGET PkgConfig::SQLCIPHER)
        target_link_libraries(egoboard_runtime PUBLIC PkgConfig::SQLCIPHER)
    endif()
endif()

if(EGOBOARD_HAVE_SQLITE_BACKUP)
    target_compile_definitions(egoboard_runtime PUBLIC EGOBOARD_HAVE_SQLITE_BACKUP=1)
    if(EGOBOARD_HAVE_SQLCIPHER AND TARGET PkgConfig::SQLCIPHER)
        target_link_libraries(egoboard_runtime PUBLIC PkgConfig::SQLCIPHER)
    else()
        target_link_libraries(egoboard_runtime PUBLIC SQLite::SQLite3)
    endif()
endif()

if(EGOBOARD_HAVE_ZIP_BACKUPS)
    target_compile_definitions(egoboard_runtime PUBLIC EGOBOARD_HAVE_ZIP_BACKUPS=1)
    target_link_libraries(egoboard_runtime PUBLIC PkgConfig::LIBZIP)
endif()

if(EGOBOARD_HAVE_PIPEWIRE)
    target_compile_definitions(egoboard_runtime PUBLIC EGOBOARD_HAVE_PIPEWIRE=1)
    target_link_libraries(egoboard_runtime PUBLIC PkgConfig::PIPEWIRE)
endif()

add_executable(egoboard
    src/main.cpp
    data/resources.qrc
)
target_link_libraries(egoboard PRIVATE egoboard_runtime)

if(KF6Runner_FOUND)
    add_subdirectory(src/krunner)
endif()

# --- Warnings + hardening --------------------------------------------------------

# Every shipped target gets the same compile hardening — including the KRunner
# plugin (a MODULE loaded into krunner), which previously fell outside these
# loops and shipped without stack protector, fortify or the format-security
# error. The plugin target only exists when KF6Runner was found.
set(EGOBOARD_HARDENED_TARGETS egoboard_core egoboard_support egoboard_runtime egoboard)
if(TARGET krunner_egoboard)
    list(APPEND EGOBOARD_HARDENED_TARGETS krunner_egoboard)
endif()
foreach(target ${EGOBOARD_HARDENED_TARGETS})
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror=format-security
        -fstack-protector-strong -fstack-clash-protection -D_FORTIFY_SOURCE=3)
endforeach()

# CET (Intel IBT + shadow stack) only exists on x86: GCC rejects the flag on
# other architectures. Guarded so the build stays portable to e.g. aarch64.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND CMAKE_SYSTEM_PROCESSOR MATCHES "(x86_64|AMD64|i[3-6]86)")
    foreach(target ${EGOBOARD_HARDENED_TARGETS})
        target_compile_options(${target} PRIVATE -fcf-protection=full)
    endforeach()
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # Full RELRO + immediate binding for every linked artifact (the executable
    # and the KRunner plugin; STATIC libraries only carry these to their own
    # final link, which is why the loops list the concrete linked targets).
    foreach(target egoboard_core egoboard_support egoboard)
        target_link_options(${target} PRIVATE LINKER:-z,relro,-z,now LINKER:-z,noexecstack)
    endforeach()
    if(TARGET krunner_egoboard)
        target_link_options(krunner_egoboard PRIVATE LINKER:-z,relro,-z,now LINKER:-z,noexecstack)
    endif()
    # PIE must not rely on distribution compiler defaults: build the main
    # executable as position-independent explicitly. (The MODULE plugin is
    # position-independent by nature of being a shared object.)
    target_compile_options(egoboard PRIVATE -fPIE)
    target_link_options(egoboard PRIVATE -pie)
endif()

# --- Tests --------------------------------------------------------------------

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

# --- Install ------------------------------------------------------------------

include(GNUInstallDirs)
install(TARGETS egoboard DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/org.egoboard.Egoboard.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/egoboard.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
