# Build

Build Egoboard from source on a Linux system with Qt 6 and KDE Frameworks 6.
The CMake project requires CMake 3.24+, a C++20 compiler, Qt 6.8+, and the
listed KF6 modules. Use a distro release whose repositories provide those
versions; older releases may need newer Qt/KF6 packages from an official
backports repository.

## Required build dependencies

Build dependencies are resolved from the selected distribution's package
repositories; this source tree does not claim a lockfile for host Qt/KF6 ABI
packages. For a repeatable release build, record the distribution/image digest
and package snapshot alongside the release.

- CMake 3.24 or newer, Ninja, and a C++20 compiler.
- Qt 6.8 or newer: Core, Gui, Widgets, Sql, DBus, Concurrent, Network,
  WaylandClient, and Qml. The Qt Test component is also needed when building
  tests (the default).
- KDE Frameworks 6: Config, ConfigWidgets, WidgetsAddons, GlobalAccel,
  Notifications, StatusNotifierItem, WindowSystem, and XmlGui.
- Extra CMake Modules (ECM), `pkg-config`, and the Wayland client development
  files plus `wayland-scanner`. Egoboard's Wayland protocol XML files are
  vendored in the repository; `wayland-protocols` is not needed to generate
  them.

## Install packages

These commands install the required dependencies on three common distributions.
They include development packages needed by CMake, not just runtime libraries.

### Arch Linux and Arch-based distributions

```bash
sudo pacman -S --needed base-devel cmake ninja pkgconf \
    qt6-base qt6-declarative qt6-wayland \
    wayland extra-cmake-modules \
    kconfig kconfigwidgets kwidgetsaddons kglobalaccel knotifications \
    kstatusnotifieritem kwindowsystem kxmlgui
```

See the [Arch package database](https://archlinux.org/packages/) for the
current repository packages.

### Fedora

```bash
sudo dnf install @development-tools cmake ninja-build pkgconf-pkg-config \
    qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtwayland-devel \
    wayland-devel extra-cmake-modules \
    kf6-kconfig-devel kf6-kconfigwidgets-devel kf6-kwidgetsaddons-devel \
    kf6-kglobalaccel-devel kf6-knotifications-devel \
    kf6-kstatusnotifieritem-devel kf6-kwindowsystem-devel kf6-kxmlgui-devel
```

Package names follow Fedora's [Qt 6 package index](https://packages.fedoraproject.org/pkgs/qt6-qtbase/)
and [KF6 development package index](https://packages.fedoraproject.org/pkgs/kf6-kconfig/kf6-kconfig-devel/).

### Debian 13 (Trixie) and newer

```bash
sudo apt update
sudo apt install build-essential cmake ninja-build pkg-config \
    qt6-base-dev qt6-declarative-dev qt6-wayland-dev \
    libwayland-dev extra-cmake-modules \
    libkf6config-dev libkf6configwidgets-dev libkf6widgetsaddons-dev \
    libkf6globalaccel-dev libkf6notifications-dev \
    libkf6statusnotifieritem-dev libkf6windowsystem-dev libkf6xmlgui-dev
```

Debian 13 provides Qt 6.8 and KF6 development packages; check the
[Debian package index](https://packages.debian.org/trixie/) if you use a
different release or architecture. Ubuntu users should check that their
enabled repositories provide Qt 6.8 or newer and all listed KF6 development
packages before building; older LTS repositories may not meet the minimum.

### Pinned Qt 6.8 compatibility environment

The `Qt 6.8 compatibility` workflow builds and tests in
`packaging/ci/debian13/Dockerfile`. It pins the Debian 13 slim image to
`sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0`
and installs from the signed Debian package snapshot dated
`2026-12-14T00:00:00Z` (`packaging/ci/debian13/apt.sources`). This resolves
Qt 6.8.2, KF6 6.13.0, and LayerShellQt 6.3.4, including the optional
SQLCipher/KWallet, ZIP, XTest, PipeWire, LayerShellQt, and KRunner build paths.
It also installs `kde-style-breeze-data`, `kf6-breeze-icon-theme`, and
`qt6-svg-plugins` so the UI tests can discover and render the same system themes
and icons expected on Plasma.
The workflow runs `./scripts/check-qt68.sh` with network access disabled after
the image is built; the script runs the full test/smoke gate with SQLCipher on,
checks that the feature was enabled, then builds and smoke-checks with it off.
Refresh the image digest and package snapshot together, then run this workflow
before using the environment for a release build.

## Optional integrations

These packages are not needed for a basic build. CMake enables the related
feature automatically when its development package is present:

- `libxtst` — XTest auto-paste on X11 (`libxtst` on Arch, `libxtst-dev` on
  Debian, `libXtst-devel` on Fedora).
- `layer-shell-qt` — Wayland quick-paste layer-shell support
  (`layer-shell-qt` on Arch, `liblayershellqtinterface-dev` on Debian,
  `layer-shell-qt-devel` on Fedora).
- `pipewire` / `libpipewire-0.3` — screencast detection and preview auto-blur
  (`pipewire` on Arch, `libpipewire-0.3-dev` on Debian, `pipewire-devel` on
  Fedora).
- `libzip` — single-file ZIP backups (`libzip` on Arch, `libzip-dev` on Debian,
  `libzip-devel` on Fedora). SQLite development files (`sqlite` on Arch,
  `libsqlite3-dev` on Debian, `sqlite-devel` on Fedora) must also be available.
  Without either one, backups use an atomic multi-file `.backup` folder.
- `kwallet` and `sqlcipher` — database encryption. The CMake option
  `EGOBOARD_USE_SQLCIPHER` defaults to ON and enables encryption only when both
  are found (`kwallet` and `sqlcipher` on Arch; `libkf6wallet-dev` and
  `libsqlcipher-dev` on Debian; `kf6-kwallet-devel` and `sqlcipher-devel` on
  Fedora).
- `krunner` — optional KRunner plugin, built when KF6Runner is found
  (`krunner` on Arch, `libkf6runner-dev` on Debian,
  `kf6-krunner-devel` on Fedora).

At runtime, install `tesseract` with matching language data for OCR and
`xdotool` for the X11 paste fallback. These are not build dependencies. Portal
paste requires a portal-providing Wayland compositor and is enabled in settings.

Two shipped features deliberately need no package: the usage dashboard paints
with Qt Widgets instead of QtCharts, and CopyQ `.cpq` import uses a built-in
QtCore parser (unencrypted v1–v4 exports; encrypted v5 exports are refused).

## Build

The repository helper uses Ninja and Release mode by default:

```bash
./scripts/build.sh
```

Set `EGOBOARD_BUILD_DIR` or `EGOBOARD_BUILD_TYPE` to override the build
directory or CMake configuration. To configure manually:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

## Build speed

The build uses Ninja with all available cores and is incremental: after a
configure, only changed translation units recompile and affected targets relink.
A no-op rebuild is immediate (~0.5 s on this host).

Shared app modules that several targets need — settings/theme indexes, clipboard
watcher, palette helpers, and the GUI-dependent group tree — compile once into a
static archive and are linked by the application and the affected tests instead
of being compiled per test. That removed dozens of redundant translations from
a clean build (compile units: 230 → 183 including generated protocol C files)
while keeping `egoboard_core` Qt Core + Sql only.

When `ccache` is installed, CMake routes C and C++ compiles through it; set
`-DEGOBOARD_USE_CCACHE=OFF` to opt out. Absent ccache the build is unchanged.
Clean rebuilds then reuse cached objects, and normal incremental builds behave
the same.

A clean build of the current tree takes about 7m20 s on this 8-core host
(GCC 16.2, Qt 6.12/KF6, Release). The benchmark database lives under the
temporary directory (`/tmp/egoboard-bench` per the docs; `QDir::tempPath()`
honours `TMPDIR`). On hosts where `TMPDIR` points at a disk-backed filesystem
(for example btrfs on `/home`), the bulk-insert stage can be disk-bound and
trip the 1.25 regression factor even when the code is fine; re-run the bench
with `TMPDIR` pointing at tmpfs (for example `/tmp`) before treating a bench
regression as a code change.

## Tests and diagnostics

Run the complete local verification sequence with:

```bash
./scripts/test.sh
```

The helper builds, runs CTest with `QT_QPA_PLATFORM=offscreen`, and runs the
headless smoke check. If running the suite manually:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke
```

X11 compatibility evidence runs on a throwaway X server instead:

```bash
./scripts/check-x11.sh   # Xvfb + xfwm4, QT_QPA_PLATFORM=xcb
```

The script skips cleanly when Xvfb is absent. It is evidence for the X11-only
pieces, not a substitute for a logged-in Plasma X11 session (see the release
checklist).

`BUILD_TESTING` is ON by default. Pass `-DBUILD_TESTING=OFF` for a build without
the test executables. Tests that use local sockets need AF_UNIX access; run the
suite outside containers or sandboxes that block local sockets.

`--smoke` checks storage, groups, search, export/import, transforms, snippets,
and platform probes, then exits. `--bench[=N]` (default 50,000 entries, up to
1,000,000) loads a scratch database and reports p50/p95 insertion, page, keyset
paging, MostUsed sort, FTS, JSON export and group timings against budgets. Two
stages prove the scale claims: *keyset depth invariance* fetches one page from
a cursor parked at the top, the middle and the last page of the history and
fails when the deep page costs more than four times the top page (20 ms slack),
so an OFFSET-style scan fails at any machine speed; *page during VACUUM* runs
`VACUUM` on the worker thread and fails when a page served by the GUI
connection waits more than 1 s. The benchmark removes and recreates
`/tmp/egoboard-bench` and `/tmp/egoboard-bench-export.json`.

Each stage keeps its samples and is gated on p95. When a recorded baseline
exists (`bench/baseline-<N>.json` in the source tree) the run also fails if a
stage's p95 grows by more than 25% over that baseline plus 50 ms of slack; a
stage under 2 ms is compared at the 1 ms timer resolution. Re-record the
baseline after a planned change:

```bash
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000 --bench-record-baseline
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000 --bench-baseline=bench/baseline-100000.json
# 500k keyset proof (long run, records bench/baseline-500000.json)
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=500000 --bench-record-baseline
```

`-DEGOBOARD_USE_SQLCIPHER=OFF` disables SQLCipher even when its dependencies
are installed. To disable ZIP backups, use `-DEGOBOARD_ENABLE_ZIP_BACKUPS=OFF`.

## AppImage

```bash
./scripts/build-appimage.sh
./scripts/validate-appimage.sh
```

AppImage packaging also needs `mksquashfs` (usually from `squashfs-tools`),
Python 3, `binutils` for `readelf` during validation, `curl`, and `sha256sum`.
The packaging script installs a Release build into an AppDir, bundles Qt/KF6
plugins and shared libraries, scans the complete AppDir when `trivy` or `grype`
is installed, then creates the image under `dist/`. The default tool inputs are
appimagetool 1.9.1 and the AppImage Type-2 runtime 20251108, pinned by
architecture-specific SHA-256 digests from their official GitHub release asset
metadata. Downloads are written to a temporary file and verified before they
are made executable or used; cached files are re-verified on every run. The
private cache directory is `packaging/appimage/tools/` (mode `0700`).

The script removes and recreates its AppDir staging directory
(`build-appimage/AppDir`) on each run. It refuses staging paths that resolve to
the repository root, build/output directories, home directory, or protected
system roots; a staging path inside the source tree must be below the build
directory. Set `EGOBOARD_APPIMAGE_BUILD_DIR`, `EGOBOARD_APPIMAGE_APPDIR`, or
`EGOBOARD_APPIMAGE_OUTPUT_DIR` to move generated files elsewhere, choosing a
dedicated staging directory because its contents are recreated.

For offline builds, set `EGOBOARD_APPIMAGETOOL` to a local executable and
`EGOBOARD_APPIMAGETOOL_SHA256` to its trusted 64-digit SHA-256. A custom
`EGOBOARD_APPIMAGE_RUNTIME_FILE` likewise requires
`EGOBOARD_APPIMAGE_RUNTIME_SHA256`. The script does not silently select an
unverified `appimagetool` from `PATH`.

A normal developer build may continue without a vulnerability scanner (with a
warning), or explicitly skip scanning with `EGOBOARD_SKIP_VULN_SCAN=1`. A
release build is fail-closed: run with `EGOBOARD_RELEASE_BUILD=1`, install
`trivy` or `grype`, and configure `EGOBOARD_SIGN_KEY` for an available GPG
secret key. Release mode refuses scan skips or missing tooling/keys; scan
findings stop packaging before the AppImage is assembled.
