#!/usr/bin/env bash
# clang-tidy über den Code der Engine und der Anwendungen (R7.1), Regeln in .clang-tidy.
#
#   tools/analysis/clang_tidy.sh <Build-Ordner> [Datei mit Pfaden]
#
# Ohne Liste prüft es alle Dateien unter engine/ und apps/ aus compile_commands.json, mit Liste
# (ein Pfad je Zeile, relativ zur Wurzel, z. B. aus git diff --name-only) nur die .cpp und .cppm
# daraus. Der Build muss vorher gelaufen sein: clang-tidy liest die übersetzten Module (BMI) aus
# dem Build-Ordner. Wie viele Dateien zugleich laufen, entscheidet clang_tidy_run.py nach dem
# Speicher. Schreibt <Build-Ordner>/clang-tidy.log, die Funde ohne Doppelte nach
# <Build-Ordner>/clang-tidy-findings.txt und eine Zusammenfassung je Prüfung (in der CI auch in die
# Zusammenfassung des Laufs). Funde sind kein Fehler; endet mit 1, wenn eine Datei nicht geprüft
# werden konnte, weil clang-tidy abgebrochen wurde. Dateien, bei denen eine einzelne Prüfung wegen
# eines Fehlers in clang-tidy fehlt (TD-106), stehen in der Ausgabe und zählen als unvollständig.
set -euo pipefail

build=$(cd "${1:?Build folder is missing}" && pwd)
list=${2:-}
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"

paths=()
if [ -n "$list" ]; then
    while IFS= read -r file; do
        case "$file" in
        engine/*.cpp | engine/*.cppm | apps/*.cpp | apps/*.cppm)
            [ -f "$file" ] && paths+=("$root/$file")
            ;;
        esac
    done < "$list"
    if [ "${#paths[@]}" -eq 0 ]; then
        echo "No changed C++ files under engine/ or apps/."
        exit 0
    fi
    # Der Build der CI hat z. B. keine Sandbox und keinen Editor: sagen, was ungeprüft bleibt.
    for path in "${paths[@]}"; do
        grep -qF "\"$path\"" "$build/compile_commands.json" ||
            echo "Not in this build, unchecked: ${path#"$root"/}"
    done
else
    paths=("$root/engine" "$root/apps")
fi

log="$build/clang-tidy.log"
findings="$build/clang-tidy-findings.txt"
start=$(date +%s)
status=0
python3 "$root/tools/analysis/clang_tidy_run.py" "$build" "$log" "${paths[@]}" || status=$?
seconds=$(( $(date +%s) - start ))

# Funde in Headern erscheinen je Übersetzungseinheit einmal: nur eindeutige Zeilen zählen.
grep -E '^/.+:[0-9]+:[0-9]+: warning: .+ \[[a-zA-Z0-9.,-]+\]$' "$log" | sort -u > "$findings" || true
errors=$(grep -cE '^/.+:[0-9]+:[0-9]+: error: ' "$log" || true)
total=$(wc -l < "$findings")
checked=$(grep -c '^== /' "$log" || true)
aborted=$(grep -c '^Aborted with Signal ' "$log" || true)
incomplete=$(grep -cE '^Repeated without [a-z0-9.-]+: ' "$log" || true)

report() {
    echo "### clang-tidy"
    echo
    echo "$checked files, $seconds s, $total findings, $errors compile errors, $aborted aborted, $incomplete incomplete (TD-106)."
    echo
    if [ "$total" -gt 0 ]; then
        echo "| Check | Findings |"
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
    echo "Findings (at most 400):"
    sed "s|^$root/||" "$findings" | head -n 400
fi
if [ "$errors" -gt 0 ]; then
    echo
    echo "First compile errors:"
    grep -E '^/.+:[0-9]+:[0-9]+: error: ' "$log" | sort -u | head -n 20
fi
exit "$status"
