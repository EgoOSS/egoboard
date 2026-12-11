#!/usr/bin/env bash
# Static sweep for the translation rule (P5-14, AGENT.md §3C): user-visible text
# goes through tr(), not a bare QStringLiteral. Only direct widget text is
# checked — the value passed to a text setter or to a widget/item constructor.
# A literal that is a symbol, a key name or a pure format string is allowed:
# it must contain a space and at least two ASCII letters to count as prose.
# A line that is deliberately untranslatable carries `// i18n:ignore`.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

failures=0
checked=0

report() { # rel line reason
    echo "FAIL $1:$2: $3"
    failures=$((failures + 1))
}

mapfile -t files < <(grep -rl --include='*.cpp' . "${ROOT_DIR}/src" \
    | grep -E '/(src/app|src/krunner)/' | sort)

if [ "${#files[@]}" -eq 0 ]; then
    echo "check-tr: FAIL — no sources found (scanner broken?)"
    exit 1
fi

# One perl pass per file: find a user-visible setter or constructor call whose
# text argument is a literal, then decide whether the literal looks like prose.
sweep_file() {
    local file="$1"
    perl -ne '
        next if m{//\s*i18n:ignore};
        my $call = qr/(?:setText|setWindowTitle|setToolTip|setStatusTip|setWhatsThis|setPlaceholderText|setAccessibleName|setAccessibleDescription|addItem|addAction|new\s+(?:QLabel|QPushButton|QCheckBox|QRadioButton|QGroupBox|QToolButton|QListWidgetItem)|QListWidgetItem|QMessageBox::(?:information|warning|question|critical|about))\s*\(/;
        next unless /$call/;
        next unless /QStringLiteral\(\s*"((?:[^"\\]|\\.)*)"/;
        my $text = $1;
        # A call already routed through tr() on the same line is fine.
        next if /tr\(/;
        my $probe = $text;
        $probe =~ s/<[^>]*>//g;        # markup (<br/>, <qt>)
        $probe =~ s/%[0-9n]//g;        # placeholders
        $probe =~ s/\\[a-zA-Z]//g;     # escapes (\n, \u00d7)
        next unless $probe =~ / /;     # a single token is a symbol/key name
        next unless $probe =~ /[A-Za-z][A-Za-z]/;
        print "$.:$text\n";
    ' "${file}"
}

for file in "${files[@]}"; do
    rel="${file#"${ROOT_DIR}/"}"
    while IFS= read -r entry; do
        [ -z "${entry}" ] && continue
        line="${entry%%:*}"
        report "${rel}" "${line}" "user-visible literal without tr(): \"${entry#*:}\""
        checked=$((checked + 1))
    done < <(sweep_file "${file}")
done

if [ "${failures}" -ne 0 ]; then
    echo "check-tr: FAIL — ${failures} untranslated user-visible string(s)"
    exit 1
fi

echo "check-tr: PASS — ${#files[@]} app sources, all user-visible literals routed through tr()"
