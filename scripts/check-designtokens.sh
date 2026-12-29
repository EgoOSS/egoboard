#!/usr/bin/env bash
# Static sweep for the DesignTokens rule (P5-14): the presentation layer paints
# with the shared tokens in src/app/ui/DesignTokens.h, never with hardcoded
# spacing, fixed pixel sizes or literal colors. Scope is src/app/ui only — the
# core library has no widgets, and theme/text code legitimately derives colors
# from the palette. Zeros are layout resets and are allowed.
#
# The sweep is line based: keep a call's argument list on one line so a
# literal cannot hide on a continuation line.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
UI_DIR="${ROOT_DIR}/src/app/ui"

failures=0
checked=0

report() { # rel line reason
    echo "FAIL $1:$2: $3"
    failures=$((failures + 1))
}

mapfile -t files < <(find "${UI_DIR}" -maxdepth 1 -type f \
    \( -name '*.cpp' -o -name '*.h' \) ! -name 'DesignTokens.h' | sort)

if [ "${#files[@]}" -eq 0 ]; then
    echo "check-designtokens: FAIL — no UI sources found (scanner broken?)"
    exit 1
fi

for file in "${files[@]}"; do
    rel="${file#"${ROOT_DIR}/"}"

    # 1. Spacing literals: setContentsMargins()/setSpacing() take token values.
    while IFS= read -r entry; do
        [ -z "${entry}" ] && continue
        line="${entry%%:*}"
        text="${entry#*:}"
        # Zeros are layout resets, not design values: drop them before the test.
        tail="${text##*(}"
        tail="${tail//0/}"
        if [[ "${tail}" == *[0-9]* ]]; then
            report "${rel}" "${line}" "hardcoded spacing/inset: ${text%%,*}"
        fi
        checked=$((checked + 1))
    done < <(grep -nE 'set(ContentsMargins|Spacing)\(' "${file}" | grep -v ':[[:space:]]*//' || true)

    # 2. Literal colors: hex strings, numeric QColor() and Qt:: named colors.
    while IFS= read -r entry; do
        [ -z "${entry}" ] && continue
        report "${rel}" "${entry%%:*}" "hardcoded color: ${entry#*:}"
    done < <(grep -nE '#[0-9a-fA-F]{6}\b|QColor\(\s*(QStringLiteral|QString\()?\s*["#]|QColor\(\s*0x|QColor\(\s*Qt::' "${file}" \
        | grep -v ':[[:space:]]*//' || true)

    # 3. Literal rgb()/rgba() channels inside a style sheet.
    while IFS= read -r entry; do
        [ -z "${entry}" ] && continue
        report "${rel}" "${entry%%:*}" "hardcoded style-sheet color: ${entry#*:}"
    done < <(grep -nE 'rgba?\(\s*[0-9]' "${file}" | grep -v ':[[:space:]]*//' || true)

    # 4. Fixed pixel sizes: they break HiDPI/fractional scaling (G10).
    while IFS= read -r entry; do
        [ -z "${entry}" ] && continue
        report "${rel}" "${entry%%:*}" "fixed pixel size: ${entry#*:}"
    done < <(grep -nE 'setFixed(Width|Height|Size)\(\s*[1-9][0-9]*' "${file}" | grep -v ':[[:space:]]*//' || true)

    # 5. Stylesheet padding literals: call sites interpolate DesignTokens.
    # `padding: 0` is a layout reset. Continuation lines hide values from this
    # line-based scan, so keep each padding declaration on one line.
    while IFS= read -r entry; do
        [ -z "${entry}" ] && continue
        report "${rel}" "${entry%%:*}" "hardcoded stylesheet padding: ${entry#*:}"
    done < <(grep -nE 'padding:[[:space:]]*[1-9]|padding:[[:space:]]*0[[:space:]]+[1-9]' "${file}" \
        | grep -v ':[[:space:]]*//' || true)
done

if [ "${failures}" -ne 0 ]; then
    echo "check-designtokens: FAIL — ${failures} hardcoded value(s) across ${#files[@]} UI files"
    exit 1
fi

echo "check-designtokens: PASS — ${#files[@]} UI files, ${checked} spacing calls on tokens, no literal colors or fixed pixel sizes"
