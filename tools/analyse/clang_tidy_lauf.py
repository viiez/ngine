#!/usr/bin/env python3
"""Führt clang-tidy über viele Dateien aus, so viele zugleich, wie in den Speicher passen (R7.2).

    python3 tools/analyse/clang_tidy_lauf.py <Build-Ordner> <Log> <Pfad>...

Prüft jede Datei aus compile_commands.json, die einer der Pfade ist oder darunter liegt, und
schreibt die Ausgaben nach <Log>. Endet mit 1, wenn eine Datei nicht geprüft werden konnte (etwa
weil der Speicher ausging): Sonst sähe sie aus wie eine ohne Funde. Stürzt clang-tidy in einer
Prüfung mit bekanntem Fehler ab (KNOWN_CRASHES), läuft die Datei ohne diese Prüfung noch einmal und
steht als unvollständig geprüft in der Ausgabe.

Warum nicht run-clang-tidy: Es startet immer gleich viele Prüfungen. clang-tidy 20 geht bei jeder
Datei auch durch alle importierten Module; eine Datei der Anwendungen braucht so bis 8 GB, eine
aus engine/core unter 1 GB. Vier große zugleich haben den Rechner der CI (16 GB) beendet. Der Bedarf
folgt der Größe der importierten Module, deshalb lässt er sich vorher schätzen.
"""

import json
import os
import re
import subprocess
import sys
from concurrent.futures import FIRST_COMPLETED, Future, ThreadPoolExecutor, wait
from dataclasses import dataclass, field
from pathlib import Path

# Anteil des freien Speichers, den alle Prüfungen zusammen nach Schätzung belegen dürfen.
SHARE = 0.9
# Schätzung des Bedarfs, gemessen in R7.2, Schritt 4: fester Teil und Vielfaches der Module.
BASE_BYTES = 0.5e9
BYTES_PER_MODULE_BYTE = 4.2
# Prüfungen, in denen clang-tidy 20 selbst abstürzt (TD-106). bugprone-unchecked-optional-access:
# Bindet eine Datei einen Header direkt ein und kommt er auch über ein importiertes Modul, dann
# stürzt die Prüfung bei Funktionen des Moduls ab, die einen Typ daraus mit geschachtelten Klammern
# anlegen (vk.hpp, Jolt). Jeder andere Absturz bleibt ein Fehler, damit ihn jemand ansieht.
KNOWN_CRASHES = {"bugprone-unchecked-optional-access"}


@dataclass
class Result:
    """Dateien, die nicht oder nicht mit allen Prüfungen durchliefen, je mit Grund."""

    aborted: dict[str, str] = field(default_factory=dict)
    incomplete: dict[str, str] = field(default_factory=dict)


def estimated_bytes(build: Path, output: str) -> float:
    """Bedarf einer Prüfung nach der Größe der Module (BMI), die die Datei importiert."""
    modmap = build / f"{output}.modmap"
    if not modmap.is_file():
        return BASE_BYTES
    names = re.findall(r"-fmodule-file=[^=\s]+=([^\s\"]+)", modmap.read_text())
    modules = [build / name for name in names]
    size = sum(module.stat().st_size for module in modules if module.is_file())
    return BASE_BYTES + BYTES_PER_MODULE_BYTE * size


def available_bytes() -> float:
    meminfo = Path("/proc/meminfo").read_text()
    return int(re.search(r"^MemAvailable:\s+(\d+) kB", meminfo, re.MULTILINE)[1]) * 1024


def selected_files(build: Path, paths: list[Path]) -> dict[str, float]:
    """Dateien unter den Pfaden mit geschätztem Bedarf, die größten zuerst."""
    needs = {}
    for command in json.loads((build / "compile_commands.json").read_text()):
        file = Path(command["file"])
        if any(file.is_relative_to(path) for path in paths):
            needs[str(file)] = estimated_bytes(build, command["output"])
    return dict(sorted(needs.items(), key=lambda item: -item[1]))


def tidy(build: Path, file: str, *options: str) -> subprocess.CompletedProcess:
    return subprocess.run(["clang-tidy-20", f"-p={build}", "-quiet", *options, file],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def crashed_check(output: bytes) -> str | None:
    """Die Prüfung, in der clang-tidy abstürzte. Bei einem Kill von außen steht dort nichts."""
    match = re.search(rb"^\d+\.\s+ASTMatcher: Processing '([^']+)'", output, re.MULTILINE)
    return match[1].decode() if match else None


def check(build: Path, file: str, result: Result) -> bytes:
    """Prüft eine Datei, trägt Abbrüche in result ein und gibt die Ausgabe zurück."""
    process = tidy(build, file)
    if process.returncode >= 0:
        return process.stdout

    crash = crashed_check(process.stdout)
    output = process.stdout
    if crash in KNOWN_CRASHES:
        process = tidy(build, file, f"--checks=-{crash}")
        output += b"\n" + process.stdout
        if process.returncode >= 0:
            result.incomplete[file] = crash
            return output + f"\nOhne {crash} wiederholt: {file}\n".encode()
        crash = crashed_check(process.stdout)

    result.aborted[file] = f"Signal {-process.returncode}" + (f" in {crash}" if crash else "")
    return output + f"\nAbgebrochen mit {result.aborted[file]}: {file}\n".encode()


def run(build: Path, log_path: Path, needs: dict[str, float]) -> Result:
    """Prüft alle Dateien."""
    budget = SHARE * available_bytes()
    threads = os.cpu_count() or 1
    waiting = list(needs)
    running: dict[Future, str] = {}
    result = Result()
    with log_path.open("wb") as log, ThreadPoolExecutor(threads) as pool:
        while waiting or running:
            free = budget - sum(needs[file] for file in running.values())
            # Die größte Datei, die noch passt. Läuft nichts, dann die größte überhaupt.
            fitting = (file for file in waiting if needs[file] <= free or not running)
            file = next(fitting, None) if len(running) < threads else None
            if file is not None:
                waiting.remove(file)
                running[pool.submit(check, build, file, result)] = file
                continue

            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for future in done:
                file = running.pop(future)
                log.write(f"== {file}\n".encode() + future.result())
    return result


def main() -> int:
    if len(sys.argv) < 4:
        print(__doc__, file=sys.stderr)
        return 2
    build = Path(sys.argv[1]).resolve()
    needs = selected_files(build, [Path(path).resolve() for path in sys.argv[3:]])
    print(f"clang-tidy: {len(needs)} Dateien, größter geschätzter Bedarf "
          f"{max(needs.values(), default=0) / 1e9:.1f} GB, frei {available_bytes() / 1e9:.1f} GB")
    result = run(build, Path(sys.argv[2]), needs)
    for file, crash in result.incomplete.items():
        print(f"clang-tidy: ohne {crash} geprüft, dort stürzt es ab (TD-106): {file}")
    for file, reason in result.aborted.items():
        print(f"clang-tidy abgebrochen, nicht geprüft ({reason}): {file}")
    return 1 if result.aborted else 0


if __name__ == "__main__":
    sys.exit(main())
