#!/usr/bin/env bash
# ==============================================================================
# Egoboard AppImage Packaging Script
# Builds, bundles dependencies, and packages Egoboard into a standalone AppImage.
# ==============================================================================

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"

BUILD_DIR="${EGOBOARD_APPIMAGE_BUILD_DIR:-${ROOT_DIR}/build-appimage}"
APPDIR="${EGOBOARD_APPIMAGE_APPDIR:-${BUILD_DIR}/AppDir}"
OUTPUT_DIR="${EGOBOARD_APPIMAGE_OUTPUT_DIR:-${ROOT_DIR}/dist}"
TOOLS_DIR="${ROOT_DIR}/packaging/appimage/tools"

VERSION="0.4.0"
APPIMAGETOOL_VERSION="1.9.1"
APPIMAGE_RUNTIME_VERSION="20251108"
RELEASE_BUILD="${EGOBOARD_RELEASE_BUILD:-0}"
ARCH="$(uname -m)"
OUTPUT_APPIMAGE="${OUTPUT_DIR}/Egoboard-${VERSION}-${ARCH}.AppImage"

# ANSI colors for terminal output
BOLD="\033[1m"
GREEN="\033[32m"
YELLOW="\033[33m"
BLUE="\033[34m"
RED="\033[31m"
RESET="\033[0m"

log_info() {
    echo -e "${BLUE}${BOLD}[INFO]${RESET} $1"
}

log_success() {
    echo -e "${GREEN}${BOLD}[SUCCESS]${RESET} $1"
}

log_warn() {
    echo -e "${YELLOW}${BOLD}[WARN]${RESET} $1"
}

log_error() {
    echo -e "${RED}${BOLD}[ERROR]${RESET} $1" >&2
}

# ------------------------------------------------------------------------------
# 1. Environment & Prerequisite Checks
# ------------------------------------------------------------------------------
log_info "Starting Egoboard AppImage packaging for architecture ${BOLD}${ARCH}${RESET}..."

case "${ARCH}" in
    x86_64)
        APPIMAGETOOL_PIN="ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0"
        RUNTIME_PIN="2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d"
        ;;
    aarch64)
        APPIMAGETOOL_PIN="f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158"
        RUNTIME_PIN="00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444"
        ;;
    armhf)
        APPIMAGETOOL_PIN="42b61cba5495d8aaf418a5c9a015a49b85ad92efabcbd3c341f1540440e4e23d"
        RUNTIME_PIN="e9060d37577b8a29914ec12d8740add24e19ff29012fb1fa0f60daf62db0688e"
        ;;
    i686)
        APPIMAGETOOL_PIN="7ad9ff47c203aae0149b18f6df9e3018b2e2f470ea644a0413e3ded39e9e3bdb"
        RUNTIME_PIN="e72ea0b140a0a16e680713238a6f30aad278b62c4ca17919c554864124515498"
        ;;
    *)
        log_error "Unsupported AppImage architecture: ${ARCH}"
        exit 1
        ;;
esac

verify_sha256() {
    local expected="$1"
    local file="$2"
    local actual
    [[ "${expected}" =~ ^[[:xdigit:]]{64}$ ]] || return 1
    [[ -f "${file}" && ! -L "${file}" ]] || return 1
    actual="$(sha256sum -- "${file}")" || return 1
    actual="${actual%% *}"
    [[ "${actual}" == "${expected}" ]]
}

download_pinned_asset() {
    local url="$1"
    local destination="$2"
    local expected="$3"
    local temporary="${destination}.download.$$"

    rm -f -- "${temporary}"
    if ! curl --fail --location --silent --show-error --retry 3 --max-time 180 \
        --proto '=https' --proto-redir '=https' --output "${temporary}" "${url}"; then
        rm -f -- "${temporary}"
        log_error "Download failed: ${url}"
        return 1
    fi
    if ! verify_sha256 "${expected}" "${temporary}"; then
        rm -f -- "${temporary}"
        log_error "SHA-256 mismatch for downloaded artifact: ${url}"
        return 1
    fi
    chmod 0755 "${temporary}"
    mv -f -- "${temporary}" "${destination}"
}

resolve_and_verify_artifact() {
    local destination="$1"
    local url="$2"
    local expected="$3"
    local executable="$4"

    if ! verify_sha256 "${expected}" "${destination}"; then
        if [ "${executable}" = "1" ] && [ -n "${EGOBOARD_APPIMAGETOOL:-}" ]; then
            log_error "Custom appimagetool is missing or has an invalid SHA-256; set EGOBOARD_APPIMAGETOOL_SHA256 to its trusted digest."
            return 1
        fi
        log_info "Fetching pinned artifact into ${destination}..."
        download_pinned_asset "${url}" "${destination}" "${expected}" || return 1
    fi
    if [ "${executable}" = "1" ]; then
        chmod 0755 "${destination}"
        [[ -x "${destination}" ]] || { log_error "appimagetool is not executable."; return 1; }
    fi
}

case "${RELEASE_BUILD}" in
    0|1) ;;
    *) log_error "EGOBOARD_RELEASE_BUILD must be 0 or 1."; exit 1 ;;
esac
case "${EGOBOARD_SKIP_VULN_SCAN:-0}" in
    0|1) ;;
    *) log_error "EGOBOARD_SKIP_VULN_SCAN must be 0 or 1."; exit 1 ;;
esac

if [ "${RELEASE_BUILD}" = "1" ]; then
    if [ "${EGOBOARD_SKIP_VULN_SCAN:-0}" = "1" ]; then
        log_error "Release builds cannot skip vulnerability scanning."
        exit 1
    fi
    if ! command -v trivy >/dev/null 2>&1 && ! command -v grype >/dev/null 2>&1; then
        log_error "Release builds require trivy or grype; install a scanner before packaging."
        exit 1
    fi
    if [ -z "${EGOBOARD_SIGN_KEY:-}" ] || ! command -v gpg >/dev/null 2>&1; then
        log_error "Release builds require gpg and EGOBOARD_SIGN_KEY."
        exit 1
    fi
    if ! gpg --batch --list-secret-keys "${EGOBOARD_SIGN_KEY}" >/dev/null 2>&1; then
        log_error "No secret GPG key is available for EGOBOARD_SIGN_KEY."
        exit 1
    fi
fi

ROOT_CANON="$(realpath -e -- "${ROOT_DIR}")"
BUILD_CANON="$(realpath -m -- "${BUILD_DIR}")"
APPDIR="$(realpath -m -s -- "${APPDIR}")"
APPDIR_TARGET_CANON="$(realpath -m -- "${APPDIR}")"
OUTPUT_DIR="$(realpath -m -- "${OUTPUT_DIR}")"
OUTPUT_CANON="${OUTPUT_DIR}"
HOME_CANON="$(realpath -e -- "${HOME}")"
BUILD_DIR="${BUILD_CANON}"
OUTPUT_APPIMAGE="${OUTPUT_DIR}/Egoboard-${VERSION}-${ARCH}.AppImage"
path_is_same_or_parent() {
    [[ "$1" == "$2" || "$2" == "$1/"* ]]
}
for protected_path in / /tmp /var /usr /opt /etc /run /home /root /mnt /media /srv \
    /boot /dev /proc /sys "${ROOT_CANON}" "${BUILD_CANON}" "${OUTPUT_CANON}" "${HOME_CANON}"; do
    if path_is_same_or_parent "${APPDIR_TARGET_CANON}" "${protected_path}"; then
        log_error "Refusing to clear unsafe AppDir staging path: ${APPDIR}"
        exit 1
    fi
done
if [[ "${APPDIR_TARGET_CANON}" == "${ROOT_CANON}/"* \
    && "${APPDIR_TARGET_CANON}" != "${BUILD_CANON}/"* ]]; then
    log_error "An AppDir inside the source tree must be below the build directory."
    exit 1
fi

if [ -L "${TOOLS_DIR}" ]; then
    log_error "Refusing symlinked AppImage tool cache: ${TOOLS_DIR}"
    exit 1
fi
mkdir -p -m 0700 "${TOOLS_DIR}"
TOOLS_CANON="$(realpath -e -- "${TOOLS_DIR}")"
if [ "${TOOLS_CANON}" != "${ROOT_CANON}/packaging/appimage/tools" ]; then
    log_error "AppImage tool cache resolves outside the repository packaging directory."
    exit 1
fi
chmod 0700 "${TOOLS_DIR}"
mkdir -p "${OUTPUT_DIR}"

if [ -n "${EGOBOARD_APPIMAGETOOL:-}" ]; then
    APPIMAGETOOL="${EGOBOARD_APPIMAGETOOL}"
    APPIMAGETOOL_SHA256="${EGOBOARD_APPIMAGETOOL_SHA256:-}"
    if [ -z "${APPIMAGETOOL_SHA256}" ]; then
        log_error "EGOBOARD_APPIMAGETOOL requires EGOBOARD_APPIMAGETOOL_SHA256."
        exit 1
    fi
    if ! verify_sha256 "${APPIMAGETOOL_SHA256}" "${APPIMAGETOOL}" || [ ! -x "${APPIMAGETOOL}" ]; then
        log_error "Custom appimagetool failed SHA-256 or executable validation."
        exit 1
    fi
else
    APPIMAGETOOL="${TOOLS_DIR}/appimagetool-${APPIMAGETOOL_VERSION}-${ARCH}.AppImage"
    APPIMAGETOOL_URL="https://github.com/AppImage/appimagetool/releases/download/${APPIMAGETOOL_VERSION}/appimagetool-${ARCH}.AppImage"
    resolve_and_verify_artifact "${APPIMAGETOOL}" "${APPIMAGETOOL_URL}" \
        "${APPIMAGETOOL_PIN}" 1
fi

if [ -n "${EGOBOARD_APPIMAGE_RUNTIME_FILE:-}" ]; then
    RUNTIME_FILE="${EGOBOARD_APPIMAGE_RUNTIME_FILE}"
    RUNTIME_SHA256="${EGOBOARD_APPIMAGE_RUNTIME_SHA256:-}"
    if [ -z "${RUNTIME_SHA256}" ] || ! verify_sha256 "${RUNTIME_SHA256}" "${RUNTIME_FILE}"; then
        log_error "A custom runtime requires a valid EGOBOARD_APPIMAGE_RUNTIME_SHA256."
        exit 1
    fi
else
    RUNTIME_FILE="${TOOLS_DIR}/runtime-${APPIMAGE_RUNTIME_VERSION}-${ARCH}.bin"
    RUNTIME_URL="https://github.com/AppImage/type2-runtime/releases/download/${APPIMAGE_RUNTIME_VERSION}/runtime-${ARCH}"
    resolve_and_verify_artifact "${RUNTIME_FILE}" "${RUNTIME_URL}" "${RUNTIME_PIN}" 0
fi

# appimagetool 1.9.1 parses --runtime-file with GLib, which rejects a path
# containing non-ASCII bytes even when the locale is UTF-8. Keep the pinned
# runtime in the tool cache, and hand the assembler a verified copy on an
# ASCII temp path. Force /tmp so TMPDIR under a non-ASCII home cannot
# reintroduce the same failure.
RUNTIME_TOOL_FILE="$(mktemp /tmp/egoboard-appimage-runtime.XXXXXX)"
trap 'rm -f -- "${RUNTIME_TOOL_FILE}"' EXIT
cp -- "${RUNTIME_FILE}" "${RUNTIME_TOOL_FILE}"

# ------------------------------------------------------------------------------
# 2. Build & Install into AppDir
# ------------------------------------------------------------------------------
log_info "Configuring and compiling Egoboard with CMake..."
rm -rf -- "${APPDIR}"
mkdir -p -- "${APPDIR}"

cmake -B "${BUILD_DIR}" -S "${ROOT_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DBUILD_TESTING=OFF

cmake --build "${BUILD_DIR}" --target egoboard krunner_egoboard

log_info "Installing to AppDir staging area..."
DESTDIR="${APPDIR}" cmake --install "${BUILD_DIR}"

# KRunner plugin targets the host KDE install, not the AppImage. Strip it
# from the staging area so it doesn't ship inside the AppImage.
rm -f -- "${APPDIR}/usr/lib/qt6/plugins/kf6/krunner/libkrunner_egoboard.so"
rm -rf -- "${APPDIR}/usr/lib/qt6/plugins/kf6/krunner"
rm -f -- "${APPDIR}/usr/plugins/kf6/krunner/libkrunner_egoboard.so"
rm -rf -- "${APPDIR}/usr/plugins/kf6/krunner"

# ------------------------------------------------------------------------------
# 3. Deploy Desktop File, Icons, and AppRun
# ------------------------------------------------------------------------------
log_info "Setting up AppDir metadata and icons..."

# Root-level desktop file and icons required by AppImage standard
cp "${ROOT_DIR}/data/org.egoboard.Egoboard.desktop" "${APPDIR}/org.egoboard.Egoboard.desktop"
cp "${ROOT_DIR}/data/egoboard.svg" "${APPDIR}/egoboard.svg"
ln -sf egoboard.svg "${APPDIR}/.DirIcon"

# Ensure scalable icon directory is populated
mkdir -p "${APPDIR}/usr/share/icons/hicolor/scalable/apps"
cp "${ROOT_DIR}/data/egoboard.svg" "${APPDIR}/usr/share/icons/hicolor/scalable/apps/egoboard.svg"

# Create AppRun entry point
cat <<'EOF' > "${APPDIR}/AppRun"
#!/bin/sh
set -e

# Resolve AppDir location
SELF=$(readlink -f "$0")
APPDIR=$(dirname "$SELF")
export APPDIR

# Configure binary search paths
export PATH="${APPDIR}/usr/bin:${PATH}"

# Configure dynamic linker search paths
export LD_LIBRARY_PATH="${APPDIR}/usr/lib:${APPDIR}/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# Configure Qt plugin search path
export QT_PLUGIN_PATH="${APPDIR}/usr/plugins:${APPDIR}/usr/lib/qt6/plugins:${QT_PLUGIN_PATH:+:$QT_PLUGIN_PATH}"

# Configure QML import path
export QML2_IMPORT_PATH="${APPDIR}/usr/qml:${APPDIR}/usr/lib/qt6/qml:${QML2_IMPORT_PATH:+:$QML2_IMPORT_PATH}"

# Configure XDG data and config directories
export XDG_DATA_DIRS="${APPDIR}/usr/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
export XDG_CONFIG_DIRS="${APPDIR}/etc/xdg:${XDG_CONFIG_DIRS:-/etc/xdg}"

# Execute application
exec "${APPDIR}/usr/bin/egoboard" "$@"
EOF
chmod +x "${APPDIR}/AppRun"

# ------------------------------------------------------------------------------
# 4. Deploy Essential Qt 6 & KF6 Plugins
# ------------------------------------------------------------------------------
log_info "Deploying targeted Qt 6 & KF6 plugins..."

QT_PLUGIN_SRC="$(qmake6 -query QT_INSTALL_PLUGINS 2>/dev/null || echo "/usr/lib/qt6/plugins")"
QT_DEST_PLUGINS="${APPDIR}/usr/plugins"
mkdir -p "${QT_DEST_PLUGINS}"

# Specific plugin directories required by Egoboard
copy_plugin_dir() {
    local sub="$1"
    if [ -d "${QT_PLUGIN_SRC}/${sub}" ]; then
        mkdir -p "${QT_DEST_PLUGINS}/${sub}"
        cp -a "${QT_PLUGIN_SRC}/${sub}"/* "${QT_DEST_PLUGINS}/${sub}/" 2>/dev/null || true
    fi
}

copy_plugin_dir "platforms"
# Only the SQLite driver is used. Copying every sqldrivers plugin also pulls in
# optional client libraries (e.g. Firebird's libfbclient) that may be absent on
# the build host, which makes dependency bundling fail hard.
if [ -d "${QT_PLUGIN_SRC}/sqldrivers" ]; then
    mkdir -p "${QT_DEST_PLUGINS}/sqldrivers"
    if [ -f "${QT_PLUGIN_SRC}/sqldrivers/libqsqlite.so" ]; then
        cp -a "${QT_PLUGIN_SRC}/sqldrivers/libqsqlite.so" "${QT_DEST_PLUGINS}/sqldrivers/"
    fi
fi
copy_plugin_dir "wayland-shell-integration"
copy_plugin_dir "wayland-decoration-client"
copy_plugin_dir "wayland-graphics-integration-client"
copy_plugin_dir "iconengines"
copy_plugin_dir "platformthemes"

# Targeted image formats (SVG, JPEG, ICO, WEBP, GIF)
if [ -d "${QT_PLUGIN_SRC}/imageformats" ]; then
    mkdir -p "${QT_DEST_PLUGINS}/imageformats"
    for fmt in libqsvg.so libqjpeg.so libqico.so libqwebp.so libqgif.so; do
        if [ -f "${QT_PLUGIN_SRC}/imageformats/${fmt}" ]; then
            cp -a "${QT_PLUGIN_SRC}/imageformats/${fmt}" "${QT_DEST_PLUGINS}/imageformats/"
        fi
    done
fi

# KF6 specific plugins if present
for kf_sub in "kf6/kwindowsystem" "kf6/knotifications6" "kf6/org.kde.kglobalacceld.platforms"; do
    copy_plugin_dir "${kf_sub}"
done

# ------------------------------------------------------------------------------
# 5. Dependency Collection (Fast BFS Dependency Bundling)
# ------------------------------------------------------------------------------
log_info "Collecting shared library dependencies..."

mkdir -p "${APPDIR}/usr/lib"

EGOBOARD_APPIMAGE_APPDIR="${APPDIR}" python3 - <<'PYEOF'
import os
import re
import subprocess
import shutil

appdir = os.environ["EGOBOARD_APPIMAGE_APPDIR"]
lib_dir = os.path.join(appdir, "usr", "lib")
os.makedirs(lib_dir, exist_ok=True)

# System library exclusion patterns (host glibc / kernel ABI)
exclude_patterns = [
    r"^libc\.so",
    r"^libm\.so",
    r"^libdl\.so",
    r"^libpthread\.so",
    r"^librt\.so",
    r"^ld-linux",
    r"^libresolv\.so",
    r"^libgcc_s\.so",
]
exclude_regex = re.compile("|".join(exclude_patterns))

def is_excluded(name):
    return bool(exclude_regex.search(name))

def get_dependencies(filepath):
    try:
        res = subprocess.run(["ldd", filepath], capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError) as error:
        raise RuntimeError(f"ldd failed for {filepath}: {error}") from error
    deps = []
    for line in res.stdout.splitlines():
        line = line.strip()
        if "not found" in line:
            raise RuntimeError(f"unresolved library for {filepath}: {line}")
        if "=>" in line:
            parts = line.split("=>")
            if len(parts) > 1:
                target = parts[1].strip().split()[0]
                if target.startswith("/"):
                    deps.append(target)
    return deps

# Initial queue: main binary and all deployed plugins
initial_files = []
bin_path = os.path.join(appdir, "usr", "bin", "egoboard")
if os.path.exists(bin_path):
    initial_files.append(bin_path)

plugins_dir = os.path.join(appdir, "usr", "plugins")
for root, _, files in os.walk(plugins_dir):
    for f in files:
        if f.endswith(".so") or ".so." in f:
            initial_files.append(os.path.join(root, f))

visited_libs = set()
queue = list(initial_files)

while queue:
    current = queue.pop(0)
    deps = get_dependencies(current)
    for dep in deps:
        libname = os.path.basename(dep)
        if is_excluded(libname):
            continue
        dest = os.path.join(lib_dir, libname)
        if not os.path.exists(dest):
            try:
                shutil.copy2(dep, dest)
                visited_libs.add(libname)
                queue.append(dest)
            except OSError as error:
                raise RuntimeError(f"failed to bundle {dep}: {error}") from error

print(f"Successfully bundled {len(visited_libs)} shared libraries into AppDir.")
PYEOF

# ------------------------------------------------------------------------------
# 6. Deploy KDE / Freedesktop Resources
# ------------------------------------------------------------------------------
log_info "Bundling desktop notifications and icon data..."

if [ -d "/usr/share/knotifications6" ]; then
    mkdir -p "${APPDIR}/usr/share/knotifications6"
    cp -a /usr/share/knotifications6/* "${APPDIR}/usr/share/knotifications6/" 2>/dev/null || true
fi

# ------------------------------------------------------------------------------
# 7. Vulnerability gate before artifact assembly
# ------------------------------------------------------------------------------
if [ "${EGOBOARD_SKIP_VULN_SCAN:-0}" = "1" ]; then
    log_warn "vulnerability scan skipped (EGOBOARD_SKIP_VULN_SCAN=1)."
elif command -v trivy >/dev/null 2>&1; then
    log_info "Scanning the complete AppDir with trivy..."
    trivy filesystem --scanners vuln --severity HIGH,CRITICAL --exit-code 1 --quiet \
        "${APPDIR}" \
        || { log_error "trivy reported HIGH/CRITICAL findings in the AppDir."; exit 1; }
elif command -v grype >/dev/null 2>&1; then
    log_info "Scanning the complete AppDir with grype..."
    grype "dir:${APPDIR}" --fail-on high --quiet \
        || { log_error "grype reported HIGH/CRITICAL findings in the AppDir."; exit 1; }
else
    log_warn "neither trivy nor grype installed — AppDir not scanned (required for release builds)."
fi

# ------------------------------------------------------------------------------
# 8. Assemble AppImage with the digest-verified runtime
# ------------------------------------------------------------------------------
log_info "Assembling AppImage with appimagetool..."

export ARCH
export APPIMAGE_EXTRACT_AND_RUN=1
"${APPIMAGETOOL}" --no-appstream --runtime-file "${RUNTIME_TOOL_FILE}" \
    "${APPDIR}" "${OUTPUT_APPIMAGE}"
chmod +x "${OUTPUT_APPIMAGE}"

# ------------------------------------------------------------------------------
# 9. Provenance: checksum + signature
# ------------------------------------------------------------------------------
CHECKSUM_FILE="${OUTPUT_APPIMAGE}.sha256"
CHECKSUM_TEMP="${CHECKSUM_FILE}.tmp.$$"
(
    cd "${OUTPUT_DIR}"
    sha256sum "$(basename "${OUTPUT_APPIMAGE}")" > "${CHECKSUM_TEMP}"
)
mv -f -- "${CHECKSUM_TEMP}" "${CHECKSUM_FILE}"
log_success "Checksum written to ${CHECKSUM_FILE}"
if [ -n "${EGOBOARD_SIGN_KEY:-}" ]; then
    gpg --batch --yes --detach-sign -u "${EGOBOARD_SIGN_KEY}" "${OUTPUT_APPIMAGE}" \
        || { log_error "GPG signing failed."; exit 1; }
    log_success "Signature written to ${OUTPUT_APPIMAGE}.sig"
else
    log_warn "EGOBOARD_SIGN_KEY unset — AppImage not signed (sign it for release builds)."
fi

# Create convenient symlink: Egoboard-x86_64.AppImage
ln -sf "$(basename "${OUTPUT_APPIMAGE}")" "${OUTPUT_DIR}/Egoboard-${ARCH}.AppImage"

log_success "AppImage created successfully at:"
log_success "  ${OUTPUT_APPIMAGE}"
log_success "  ${OUTPUT_DIR}/Egoboard-${ARCH}.AppImage"
