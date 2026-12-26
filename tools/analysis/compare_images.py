#!/usr/bin/env python3
"""Vergleicht zwei gleich große PPM-Bilder der Sandbox Byte für Byte (CI).

    python3 tools/analysis/compare_images.py <a.ppm> <b.ppm> --differing <anteil> --strong <anteil>

Endet mit 1, wenn mehr als --differing aller Bytes verschieden sind oder mehr als --strong um mehr
als 8 Stufen. Leichte Abweichungen kommen aus Rundung, und die TAA trägt sie in die Nachbarpixel;
ein Fehler im Bild zeigt sich an stark abweichenden Bytes. Über einer Grenze steht im Log auch, wie
groß die Abweichungen sind und wo im Bild sie liegen: Das Log reicht dann, um die Ursache zu suchen.
"""

import argparse
import sys
from pathlib import Path

STRONG = 8
# Felder der Karte.
COLUMNS = 16
ROWS = 9


def read_ppm(path: Path) -> tuple[int, int, bytes]:
    """Breite, Höhe und Bytes eines PPM, wie die Sandbox es schreibt (Kopf aus drei Zeilen)."""
    magic, size, highest, pixels = path.read_bytes().split(b"\n", 3)
    if magic != b"P6" or highest != b"255":
        raise SystemExit(f"{path.name} is not a PPM with 8 bits per color")
    width, height = map(int, size.split())
    return width, height, pixels


def describe(a: bytes, b: bytes, width: int, height: int) -> str:
    """Größe der Abweichungen und Anteil der starken je Feld des Bilds."""
    lines = [f"On average {sum(b) / len(b) - sum(a) / len(a):+.2f} levels brighter (second image)."]
    counts = [0] * 256
    fields = [[0] * COLUMNS for _ in range(ROWS)]
    for i, (x, y) in enumerate(zip(a, b)):
        difference = abs(x - y)
        counts[difference] += 1
        if difference > STRONG:
            row, column = divmod(i // 3, width)
            fields[row * ROWS // height][column * COLUMNS // width] += 1
    steps = ((1, 1), (2, 2), (3, 4), (5, 8), (9, 16), (17, 32), (33, 255))
    lines.append("Bytes by difference: " + ", ".join(
        f"{low}{f' to {high}' if high > low else ''}: {sum(counts[low:high + 1]) / len(a):.2%}"
        for low, high in steps))
    lines.append("Strongly differing bytes per tile in per mille of the tile (starting at the top left):")
    size = len(a) / (COLUMNS * ROWS)
    lines += [" ".join(f"{1000 * count / size:4.0f}" for count in row) for row in fields]
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Compare two PPM images")
    parser.add_argument("a", type=Path)
    parser.add_argument("b", type=Path)
    parser.add_argument("--differing", type=float, required=True)
    parser.add_argument("--strong", type=float, required=True)
    options = parser.parse_args()
    width, height, a = read_ppm(options.a)
    other_width, other_height, b = read_ppm(options.b)
    if (width, height) != (other_width, other_height) or len(a) != len(b):
        print(f"{options.a.name} and {options.b.name} differ in size")
        return 1
    changed = sum(x != y for x, y in zip(a, b)) / len(a)
    strong = sum(abs(x - y) > STRONG for x, y in zip(a, b)) / len(a)
    print(f"{options.a.name} versus {options.b.name}: {changed:.2%} of the bytes differ (limit "
          f"{options.differing:.2%}), {strong:.3%} strongly (limit {options.strong:.3%})")
    if changed <= options.differing and strong <= options.strong:
        return 0
    print(describe(a, b, width, height))
    return 1


if __name__ == "__main__":
    sys.exit(main())
