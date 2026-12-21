#!/usr/bin/env bash
# clang-tidy über den Code der Engine und der Anwendungen (R7.1), Regeln in .clang-tidy.
#
#   tools/analyse/clang_tidy.sh <Build-Ordner> [Datei mit Pfaden]
#
# Ohne Liste prüft es alle Dateien unter engine/ und apps/ aus compile_commands.json, mit Liste
# (ein Pfad je Zeile, relativ zur Wurzel, z. B. aus git diff --name-only) nur die .cpp und .cppm
# daraus. Der Build muss vorher gelaufen sein: clang-tidy liest die übersetzten Module (BMI) aus
# dem Build-Ordner. Schreibt <Build-Ordner>/clang-tidy.log, die Funde ohne Doppelte nach
# <Build-Ordner>/clang-tidy-funde.txt und eine Zusammenfassung je Prüfung (in der CI auch in die
# Zusammenfassung des Laufs). Funde brechen den Lauf nicht ab.
set -euo pipefail

build=$(cd "${1:?Build-Ordner fehlt}" && pwd)
list=${2:-}
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"

patterns=()
if [ -n "$list" ]; then
    while IFS= read -r file; do
        case "$file" in
        engine/*.cpp | engine/*.cppm | apps/*.cpp | apps/*.cppm)
            [ -f "$file" ] && patterns+=("$root/$file")
            ;;
        esac
    done < "$list"
    if [ "${#patterns[@]}" -eq 0 ]; then
        echo "Keine geänderten C++-Dateien unter engine/ oder apps/."
        exit 0
    fi
else
    patterns=("^$root/(engine|apps)/")
fi

log="$build/clang-tidy.log"
findings="$build/clang-tidy-funde.txt"
start=$(date +%s)
run-clang-tidy-20 -p "$build" -quiet -j "$(nproc)" -clang-tidy-binary clang-tidy-20 \
    "${patterns[@]}" > "$log" 2>&1 || true
seconds=$(( $(date +%s) - start ))

# Funde in Headern erscheinen je Übersetzungseinheit einmal: nur eindeutige Zeilen zählen.
grep -E '^/.+:[0-9]+:[0-9]+: warning: .+ \[[a-zA-Z0-9.,-]+\]$' "$log" | sort -u > "$findings" || true
errors=$(grep -cE '^/.+:[0-9]+:[0-9]+: error: ' "$log" || true)
total=$(wc -l < "$findings")

report() {
    echo "### clang-tidy"
    echo
    echo "${#patterns[@]} Muster, $seconds s, $total Funde, $errors Fehler beim Übersetzen."
    echo
    if [ "$total" -gt 0 ]; then
        echo "| Prüfung | Funde |"
        echo "| --- | --- |"
        sed -E 's/.*\[([^]]+)\]$/\1/' "$findings" | sort | uniq -c | sort -rn |
            awk '{ printf "| `%s` | %s |\n", $2, $1 }'
    fi
}
report
[ -n "${GITHUB_STEP_SUMMARY:-}" ] && report >> "$GITHUB_STEP_SUMMARY"
# Die Funde selbst ins Log (nicht in die Zusammenfassung): Das Artefakt mit dem ganzen Log ist nicht
# überall erreichbar.
if [ "$total" -gt 0 ]; then
    echo
    echo "Funde (höchstens 400):"
    sed "s|^$root/||" "$findings" | head -n 400
fi
if [ "$errors" -gt 0 ]; then
    echo
    echo "Erste Fehler beim Übersetzen:"
    grep -E '^/.+:[0-9]+:[0-9]+: error: ' "$log" | sort -u | head -n 20
fi
exit 0
