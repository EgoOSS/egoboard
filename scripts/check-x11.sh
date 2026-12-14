#!/usr/bin/env bash
# P9-31 X11 compatibility evidence.
#
# Runs the app and the X11-sensitive tests on a throwaway Xvfb server with an
# EWMH window manager (xfwm4), so source tracking, clipboard capture and the
# paste focus guard are exercised without touching the user's session. This is
# not a Plasma X11 session: global shortcuts, tray, layer-shell and the manual
# UI rows still need a logged-in Plasma X11 desktop (see the release checklist).
#
# Usage: scripts/check-x11.sh   (build must exist; EGOBOARD_BUILD_DIR overrides)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${EGOBOARD_BUILD_DIR:-${ROOT_DIR}/build}"

if [[ ! -x "${BUILD_DIR}/egoboard" ]]; then
    echo "check-x11: SKIP — ${BUILD_DIR}/egoboard is not built"
    exit 0
fi
if ! command -v Xvfb >/dev/null 2>&1 || ! command -v xvfb-run >/dev/null 2>&1; then
    echo "check-x11: SKIP — Xvfb/xvfb-run not installed"
    exit 0
fi

WM_NOTE="xfwm4"
if ! command -v xfwm4 >/dev/null 2>&1; then
    WM_NOTE="none (source tracking rows will report no active window)"
fi
echo "check-x11: Xvfb + ${WM_NOTE}; build ${BUILD_DIR}"

export EGOBOARD_BUILD_DIR="${BUILD_DIR}"
xvfb-run -a -s "-screen 0 1280x800x24" bash -c '
set -euo pipefail
if command -v xfwm4 >/dev/null 2>&1; then
    # --replace --compositor=off is what actually claims the EWMH root window
    # on a bare Xvfb; a plain --daemon start stays inert here.
    xfwm4 --replace --compositor=off --sm-client-disable >/dev/null 2>&1 &
    for _ in $(seq 1 20); do
        if xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q "window id"; then
            break
        fi
        sleep 0.2
    done
    export EGOBOARD_EXPECT_X11_WM=1
fi
export QT_QPA_PLATFORM=xcb
"${EGOBOARD_BUILD_DIR}/egoboard" --smoke
ctest --test-dir "${EGOBOARD_BUILD_DIR}" --output-on-failure \
    -R "tst_x11|tst_autopaster|tst_clipboardwatcher|tst_datacontrol|tst_preview|tst_settings|tst_uidesign"
ctest --test-dir "${EGOBOARD_BUILD_DIR}" --output-on-failure -R "tst_storage|tst_backupservice"
'
