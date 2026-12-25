#!/usr/bin/env python3
"""Funde von clang-tidy in geänderten Zeilen (R7.1).

    python3 tools/analysis/new_findings.py <findings.txt> <basis> [<stand>]

Liest die Funde, die tools/analysis/clang_tidy.sh gesammelt hat (eine Zeile je Fund:
`pfad:zeile:spalte: warning: text [prüfung]`, Pfad absolut oder relativ zur Wurzel), und die
Zeilen, die `git diff -U0 <basis> <stand>` neu hinzufügt (Stand ohne Angabe: HEAD). Gibt die Funde
in diesen Zeilen aus und endet mit 1, wenn es welche gibt. So bricht ein neuer Fund den PR, die
Funde im Bestand (TD-105) nicht.
"""

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FINDING = re.compile(r"^(?P<path>.+?):(?P<line>\d+):(?P<column>\d+): warning: (?P<text>.+)$")
HUNK = re.compile(r"^@@ -\d+(?:,\d+)? \+(?P<start>\d+)(?:,(?P<count>\d+))? @@")


def added_lines(diff: str) -> dict[str, set[int]]:
    """Neue Zeilen je Datei (Pfad relativ zur Wurzel) aus der Ausgabe von git diff -U0."""
    lines: dict[str, set[int]] = {}
    current = None
    for row in diff.splitlines():
        if row.startswith("+++ "):
            target = row[4:]
            current = target[2:] if target.startswith("b/") else None
            continue
        match = HUNK.match(row)
        if match and current is not None:
            start = int(match["start"])
            count = int(match["count"]) if match["count"] is not None else 1
            lines.setdefault(current, set()).update(range(start, start + count))
    return lines


def relative(path: str) -> str:
    """Pfad relativ zur Wurzel des Repositorys, wo er darunter liegt."""
    candidate = Path(path)
    if candidate.is_absolute():
        try:
            return candidate.resolve().relative_to(ROOT).as_posix()
        except ValueError:
            return path
    return candidate.as_posix()


def new_findings(findings: list[str], changed: dict[str, set[int]]) -> list[str]:
    """Die Funde, deren Zeile in changed steht, mit Pfad relativ zur Wurzel."""
    result = []
    for finding in findings:
        match = FINDING.match(finding.strip())
        if not match:
            continue
        path = relative(match["path"])
        if int(match["line"]) in changed.get(path, set()):
            result.append(f"{path}:{match['line']}:{match['column']}: warning: {match['text']}")
    return result


def main() -> int:
    if len(sys.argv) not in (3, 4):
        print(__doc__.strip(), file=sys.stderr)
        return 2
    findings_path, base = Path(sys.argv[1]), sys.argv[2]
    head = sys.argv[3] if len(sys.argv) == 4 else "HEAD"
    findings = findings_path.read_text(encoding="utf-8").splitlines() if findings_path.exists() else []
    diff = subprocess.run(
        ["git", "diff", "-U0", "--no-color", "--no-ext-diff", base, head, "--", "engine", "apps"],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    found = new_findings(findings, added_lines(diff))
    if not found:
        print(f"clang-tidy: no finding in changed lines ({len(findings)} existing ones in the files).")
        return 0
    count = "1 finding" if len(found) == 1 else f"{len(found)} findings"
    print(f"clang-tidy: {count} in changed lines. Fix them or, for a false positive,")
    print("mark the line with NOLINTNEXTLINE(check) and a reason in the comment:")
    for line in found:
        print(line)
    return 1


if __name__ == "__main__":
    sys.exit(main())
