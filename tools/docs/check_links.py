#!/usr/bin/env python3
"""Prüft relative Links in der Markdown-Doku (R7.1): Jede Datei, auf die ein Link zeigt, muss es geben.

Geprüft werden docs/**/*.md, CLAUDE.md und README.md. Links ins Netz und Anker innerhalb einer
Seite bleiben ungeprüft, Codeblöcke werden übersprungen.

Aufruf aus der Wurzel des Repositorys:  python3 tools/docs/check_links.py
"""

import glob
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def files():
    return sorted(glob.glob(os.path.join(ROOT, "docs", "**", "*.md"), recursive=True)) + [
        os.path.join(ROOT, name) for name in ("CLAUDE.md", "README.md")
    ]


def broken_links(path):
    with open(path, encoding="utf-8") as f:
        text = re.sub(r"```.*?```", "", f.read(), flags=re.S)
    for m in re.finditer(r"\]\(([^)\s]+)\)", text):
        target = m.group(1)
        if re.match(r"(https?|mailto):|#", target):
            continue
        resolved = os.path.normpath(os.path.join(os.path.dirname(path), target.split("#")[0]))
        if not os.path.exists(resolved):
            yield target


def main():
    errors = 0
    for path in files():
        for target in broken_links(path):
            print(f"{os.path.relpath(path, ROOT)}: link without a target: {target}")
            errors += 1
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
