#!/usr/bin/env python3
"""Bauzeit je Modul aus dem Log von Ninja (R7.1, Ausgangswerte).

    python3 tools/analysis/ninja_times.py build/linux-clang-debug/.ninja_log

Gibt Markdown aus: Dauer des Baus (erster Start bis letztes Ende), Summe der Schritte je Modul unter
engine/ (bzw. Ordner unter apps/, tests/) und die langsamsten Dateien. Die Summe je Modul ist
Rechenzeit über alle Kerne, nicht Wartezeit.
"""

import re
import sys
from collections import defaultdict


def entries(path):
    """Letzter Eintrag je Ausgabe: (Start, Ende, Ausgabe) in Millisekunden."""
    latest = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("#"):
                continue
            parts = line.rstrip("\n").split("\t")
            if len(parts) < 4:
                continue
            start, end, output = int(parts[0]), int(parts[1]), parts[3].replace("\\", "/")
            latest[output] = (start, end, output)
    return list(latest.values())


def group_of(output):
    m = re.search(r"(?:^|/)engine/([a-z_]+)/", output)
    if m:
        return f"ngine.{m.group(1)}"
    m = re.search(r"(?:^|/)(apps|tests)/([a-z_]+)/", output)
    if m:
        return f"{m.group(1)}/{m.group(2)}"
    if re.search(r"(?:^|/)tests/", output):
        return "tests"
    return "Sonstiges"


def seconds(ms):
    return f"{ms / 1000:.1f} s"


def main():
    rows = entries(sys.argv[1])
    if not rows:
        print("Leeres Log.")
        return 0
    wall = max(e for _, e, _ in rows) - min(s for s, _, _ in rows)
    total = sum(e - s for s, e, _ in rows)
    groups = defaultdict(int)
    for s, e, output in rows:
        groups[group_of(output)] += e - s

    print(f"Bau: {seconds(wall)} Wartezeit, {seconds(total)} Rechenzeit, {len(rows)} Schritte.")
    print()
    print("| Teil | Rechenzeit | Anteil |")
    print("| --- | --- | --- |")
    for group, ms in sorted(groups.items(), key=lambda item: -item[1]):
        print(f"| `{group}` | {seconds(ms)} | {100.0 * ms / total:.1f} % |")
    print()
    print("| Langsamste Schritte | Dauer |")
    print("| --- | --- |")
    for s, e, output in sorted(rows, key=lambda r: r[0] - r[1])[:15]:
        print(f"| `{output}` | {seconds(e - s)} |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
