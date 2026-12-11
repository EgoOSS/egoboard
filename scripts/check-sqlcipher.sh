#!/usr/bin/env bash
# Static audit for the SQLCipher boundary (P5-14, AGENT.md §2.1): a build without
# EGOBOARD_HAVE_SQLCIPHER must not link KWallet or reach a rekey path that
# claims to work. The wallet API lives in EncryptionManager only, every use is
# inside an EGOBOARD_HAVE_SQLCIPHER guard with its own fallback, and the core
# library stays free of the build flag.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
WALLET_OWNER="src/app/EncryptionManager.cpp"

failures=0

report() { # rel line reason
    echo "FAIL $1:$2: $3"
    failures=$((failures + 1))
}

# 1. Only EncryptionManager talks to the wallet.
while IFS= read -r entry; do
    [ -z "${entry}" ] && continue
    file="${entry%%:*}"
    rest="${entry#*:}"
    line="${rest%%:*}"
    rel="${file#"${ROOT_DIR}/"}"
    if [ "${rel}" != "${WALLET_OWNER}" ]; then
        report "${rel}" "${line}" "KWallet access outside ${WALLET_OWNER}"
    fi
done < <(grep -rnE 'KWallet::|#include <KWallet>' "${ROOT_DIR}/src" --include='*.cpp' --include='*.h' || true)

# 2. Inside EncryptionManager, every wallet use sits in an #ifdef
#    EGOBOARD_HAVE_SQLCIPHER block (an #else branch is the off-build fallback).
owner="${ROOT_DIR}/${WALLET_OWNER}"
if [ ! -f "${owner}" ]; then
    echo "check-sqlcipher: FAIL — ${WALLET_OWNER} is missing"
    exit 1
fi
guarded=$(awk '
    /^[[:space:]]*#[[:space:]]*ifdef[[:space:]]+EGOBOARD_HAVE_SQLCIPHER/ { depth++; next }
    /^[[:space:]]*#[[:space:]]*ifndef[[:space:]]+EGOBOARD_HAVE_SQLCIPHER/ { depth++; next }
    /^[[:space:]]*#[[:space:]]*else/ { if (depth > 0) { depth--; next } }
    /^[[:space:]]*#[[:space:]]*endif/ { if (depth > 0) depth--; next }
    /KWallet::|#include <KWallet>/ { if (depth == 0) print NR }
' "${owner}")
while IFS= read -r line; do
    [ -z "${line}" ] && continue
    report "${WALLET_OWNER}" "${line}" "wallet use outside an EGOBOARD_HAVE_SQLCIPHER guard"
done <<< "${guarded}"

# 3. Each guarded region that returns a status has an #else fallback, so the
#    off-build cannot fall through into wallet code by accident.
ifdefs=$(grep -cE '^[[:space:]]*#[[:space:]]*ifdef[[:space:]]+EGOBOARD_HAVE_SQLCIPHER' "${owner}" || true)
elses=$(grep -cE '^[[:space:]]*#[[:space:]]*else' "${owner}" || true)
# The include guard has no fallback, every other one does.
if [ "${elses}" -lt $((ifdefs - 1)) ]; then
    report "${WALLET_OWNER}" "0" "${ifdefs} SQLCipher guards but only ${elses} #else fallbacks"
fi

# 4. The build flag stays out of the GUI-free core library.
while IFS= read -r entry; do
    [ -z "${entry}" ] && continue
    file="${entry%%:*}"
    rest="${entry#*:}"
    report "${file#"${ROOT_DIR}/"}" "${rest%%:*}" "EGOBOARD_HAVE_SQLCIPHER reached src/core"
done < <(grep -rn 'EGOBOARD_HAVE_SQLCIPHER' "${ROOT_DIR}/src/core" --include='*.cpp' --include='*.h' || true)

# 5. CMake links the wallet only under the SQLCipher switch.
cmake_link_sites=$(grep -n 'KF6::Wallet' "${ROOT_DIR}/CMakeLists.txt" || true)
wallet_guard_line=$(grep -n 'if(EGOBOARD_HAVE_SQLCIPHER)' "${ROOT_DIR}/CMakeLists.txt" | head -1 | cut -d: -f1 || true)
wallet_guard_end=$(awk -v start="${wallet_guard_line:-0}" 'NR > start && /^endif\(\)/ { print NR; exit }' "${ROOT_DIR}/CMakeLists.txt" || true)
while IFS= read -r entry; do
    [ -z "${entry}" ] && continue
    line="${entry%%:*}"
    if [ -z "${wallet_guard_line}" ] || [ "${line}" -lt "${wallet_guard_line}" ] \
        || { [ -n "${wallet_guard_end}" ] && [ "${line}" -gt "${wallet_guard_end}" ]; }; then
        report "CMakeLists.txt" "${line}" "KF6::Wallet linked outside the EGOBOARD_HAVE_SQLCIPHER block"
    fi
done <<< "${cmake_link_sites}"

if [ "${failures}" -ne 0 ]; then
    echo "check-sqlcipher: FAIL — ${failures} SQLCipher boundary violation(s)"
    exit 1
fi

echo "check-sqlcipher: PASS — wallet isolated to EncryptionManager, ${ifdefs} guards with fallbacks, core flag-free, wallet link guarded"
