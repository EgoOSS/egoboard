#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${EGOBOARD_BUILD_DIR:-/tmp/egoboard-qt68-build}"
NO_CIPHER_BUILD_DIR="${EGOBOARD_NO_SQLCIPHER_BUILD_DIR:-${BUILD_DIR}-no-sqlcipher}"
BUILD_TYPE="${EGOBOARD_BUILD_TYPE:-Release}"

# The pinned image carries all optional build dependencies; ensure the primary
# build exercises each detected integration before checking the cipher fallback.
QT_TESTCASE_SOURCEDIR="${ROOT_DIR}/tests" \
EGOBOARD_BUILD_DIR="${BUILD_DIR}" \
EGOBOARD_BUILD_TYPE="${BUILD_TYPE}" \
    "${SCRIPT_DIR}/test.sh"
for feature in EGOBOARD_HAVE_SQLCIPHER EGOBOARD_HAVE_LAYERSHELLQT EGOBOARD_HAVE_XTEST \
    EGOBOARD_HAVE_PIPEWIRE EGOBOARD_HAVE_ZIP_BACKUPS; do
    if ! grep -q "${feature}" "${BUILD_DIR}/build.ninja"; then
        printf 'check-qt68: %s was not enabled in the primary build\n' "${feature}" >&2
        exit 1
    fi
done
if ! grep -q 'krunner_egoboard' "${BUILD_DIR}/build.ninja"; then
    printf 'check-qt68: KRunner target was not configured in the primary build\n' >&2
    exit 1
fi

cmake -S "${ROOT_DIR}" -B "${NO_CIPHER_BUILD_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
    -DEGOBOARD_USE_SQLCIPHER=OFF
cmake --build "${NO_CIPHER_BUILD_DIR}" --parallel
QT_QPA_PLATFORM=offscreen "${NO_CIPHER_BUILD_DIR}/egoboard" --smoke
