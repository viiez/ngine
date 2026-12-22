#!/usr/bin/env python3
"""Abdeckung je Modul aus dem Export von llvm-cov (R7.1).

    llvm-cov-20 export -summary-only -instr-profile=ngine.profdata <Programm> > abdeckung.json
    python3 tools/analyse/abdeckung.py abdeckung.json

Gibt eine Tabelle in Markdown aus: je Modul unter engine/ (und je Ordner unter apps/) die
abgedeckten Zeilen und Funktionen. Dateien außerhalb von engine/ und apps/ (Tests, vcpkg) zählen
nicht.
"""

import json
import re
import sys


def module_of(path):
    m = re.search(r"/engine/([a-z_]+)/", path)
    if m:
        return f"ngine.{m.group(1)}"
    m = re.search(r"/apps/([a-z_]+)/", path)
    if m:
        return f"apps/{m.group(1)}"
    return None


def percent(covered, count):
    return f"{100.0 * covered / count:.1f} %" if count else "–"


def main():
    with open(sys.argv[1], encoding="utf-8") as f:
        export = json.load(f)
    modules = {}
    for data in export["data"]:
        for file in data["files"]:
            module = module_of(file["filename"])
            if module is None:
                continue
            entry = modules.setdefault(module, {"lines": [0, 0], "functions": [0, 0]})
            for kind in ("lines", "functions"):
                entry[kind][0] += file["summary"][kind]["covered"]
                entry[kind][1] += file["summary"][kind]["count"]

    print("| Modul | Zeilen | Abgedeckt | Funktionen abgedeckt |")
    print("| --- | --- | --- | --- |")
    total = {"lines": [0, 0], "functions": [0, 0]}
    for module in sorted(modules):
        entry = modules[module]
        for kind in total:
            total[kind][0] += entry[kind][0]
            total[kind][1] += entry[kind][1]
        print(
            f"| `{module}` | {entry['lines'][1]} | {percent(*entry['lines'])} "
            f"| {percent(*entry['functions'])} |"
        )
    print(
        f"| **Gesamt** | {total['lines'][1]} | {percent(*total['lines'])} "
        f"| {percent(*total['functions'])} |"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
