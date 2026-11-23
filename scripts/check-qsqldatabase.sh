#!/usr/bin/env bash
# Static audit for the AGENT.md database-handle rule: every local QSqlDatabase
# handle must be reset (`handle = QSqlDatabase();`) before its connection is
# removed with QSqlDatabase::removeDatabase(), and every addDatabase() must
# pair with a removeDatabase() in the same file. Run from the scripted gate
# (scripts/test.sh); exits non-zero on any violation.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

LOOKBACK=8 # max lines between the handle reset and the removeDatabase() call

failures=0
checked=0

mapfile -t files < <(grep -rl 'QSqlDatabase::removeDatabase' \
    "${ROOT_DIR}/src" "${ROOT_DIR}/tests" --include='*.cpp' --include='*.h' | sort)

if [ "${#files[@]}" -eq 0 ]; then
    echo "check-qsqldatabase: FAIL — no removeDatabase sites found (scanner broken?)"
    exit 1
fi

for file in "${files[@]}"; do
    rel="${file#"${ROOT_DIR}/"}"
    adds=$(grep -c 'QSqlDatabase::addDatabase' "${file}" || true)
    removes=$(grep -c 'QSqlDatabase::removeDatabase' "${file}" || true)

    if [ "${adds}" -ne "${removes}" ]; then
        echo "FAIL ${rel}: add/remove pairing ${adds} addDatabase vs ${removes} removeDatabase"
        failures=$((failures + 1))
    fi

    while read -r line; do
        checked=$((checked + 1))
        start=$((line - LOOKBACK))
        [ "${start}" -lt 1 ] && start=1
        if ! sed -n "${start},${line}p" "${file}" \
            | grep -qE '=[[:space:]]*QSqlDatabase\(\)'; then
            echo "FAIL ${rel}:${line}: removeDatabase without a preceding handle reset"
            failures=$((failures + 1))
        fi
    done < <(grep -n 'QSqlDatabase::removeDatabase' "${file}" | cut -d: -f1)
done

if [ "${failures}" -ne 0 ]; then
    echo "check-qsqldatabase: FAIL — ${failures} violation(s) across ${checked} removeDatabase sites"
    exit 1
fi

echo "check-qsqldatabase: PASS — ${#files[@]} files paired, ${checked} removeDatabase sites reset-before-remove"