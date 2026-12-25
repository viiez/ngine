#!/usr/bin/env bash
# Startet alle Fuzzing-Ziele (R7.1) parallel für eine feste Zeit.
#
#   tools/fuzz/run.sh <Build-Ordner> <Sekunden> [Arbeitsordner]
#
# Der Build-Ordner kommt vom Preset linux-clang-asan (NGINE_BUILD_FUZZERS=ON). Im Arbeitsordner
# (Standard: <Build-Ordner>/fuzz) liegen je Ziel Startwerte (seeds/), der wachsende Korpus
# (corpus/) und Funde (findings/). Endet mit Fehler, wenn ein Ziel etwas gefunden hat.
set -euo pipefail

build=${1:?Build folder is missing}
seconds=${2:?Seconds are missing}
work=${3:-$build/fuzz}
root=$(cd "$(dirname "$0")/../.." && pwd)
targets=(net serialize assets)

# Wie ctest (Preset linux-clang-asan): Unterdrückungen nur für Fehler in Fremdbibliotheken (R7.1).
export ASAN_OPTIONS="suppressions=$root/cmake/asan.supp${ASAN_OPTIONS:+:$ASAN_OPTIONS}"
export LSAN_OPTIONS="suppressions=$root/cmake/lsan.supp${LSAN_OPTIONS:+:$LSAN_OPTIONS}"
export UBSAN_OPTIONS="print_stacktrace=1${UBSAN_OPTIONS:+:$UBSAN_OPTIONS}"

mkdir -p "$work/findings"
pids=()
for target in "${targets[@]}"; do
    binary="$build/tests/fuzz/ngine_fuzz_$target"
    seeds="$work/seeds/$target"
    corpus="$work/corpus/$target"
    rm -rf "$seeds"
    mkdir -p "$seeds" "$corpus"
    # Startwerte passen immer zum aktuellen Format: Das Ziel schreibt sie selbst.
    NGINE_FUZZ_SEEDS="$seeds" NGINE_FUZZ_ASSETS="$root/assets" "$binary"
    # Neue Eingaben landen im ersten Ordner (corpus), Startwerte und frühere Funde
    # (tests/fuzz/regression/<ziel>) werden nur gelesen.
    inputs=("$corpus" "$seeds")
    regression="$root/tests/fuzz/regression/$target"
    [ -d "$regression" ] && inputs+=("$regression")
    "$binary" "${inputs[@]}" \
        -max_total_time="$seconds" -timeout=10 -rss_limit_mb=2048 -max_len=65536 \
        -print_final_stats=1 -artifact_prefix="$work/findings/$target-" \
        > "$work/$target.log" 2>&1 &
    pids+=("$!")
done

failed=0
for i in "${!targets[@]}"; do
    target=${targets[$i]}
    if wait "${pids[$i]}"; then
        echo "Fuzzing $target: nothing found"
        tail -n 12 "$work/$target.log"
    else
        echo "Fuzzing $target: finding, see $work/findings/"
        tail -n 80 "$work/$target.log"
        # Funde auch im Log, falls das Artefakt nicht erreichbar ist: als neue Datei unter
        # tests/fuzz/regression/<ziel>/ ablegen, dann läuft sie mit ctest als Regressionstest.
        for finding in "$work/findings/$target-"*; do
            [ -f "$finding" ] || continue
            echo "Finding $(basename "$finding") as Base64:"
            base64 -w 0 "$finding"
            echo
        done
        failed=1
    fi
done
exit "$failed"
