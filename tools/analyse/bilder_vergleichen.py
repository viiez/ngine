#!/usr/bin/env python3
"""Vergleicht zwei gleich große PPM-Bilder der Sandbox Byte für Byte (CI).

    python3 tools/analyse/bilder_vergleichen.py <a.ppm> <b.ppm> --abweichend <anteil> --stark <anteil>

Endet mit 1, wenn mehr als --abweichend aller Bytes verschieden sind oder mehr als --stark um mehr
als 8 Stufen. Leichte Abweichungen kommen aus Rundung, und die TAA trägt sie in die Nachbarpixel;
ein Fehler im Bild zeigt sich an stark abweichenden Bytes.
"""

import argparse
import sys
from pathlib import Path

STRONG = 8


def main() -> int:
    parser = argparse.ArgumentParser(description="Zwei PPM-Bilder vergleichen")
    parser.add_argument("a", type=Path)
    parser.add_argument("b", type=Path)
    parser.add_argument("--abweichend", type=float, required=True)
    parser.add_argument("--stark", type=float, required=True)
    options = parser.parse_args()
    a, b = options.a.read_bytes(), options.b.read_bytes()
    if len(a) != len(b):
        print(f"{options.a.name} und {options.b.name} sind verschieden groß")
        return 1
    changed = sum(x != y for x, y in zip(a, b)) / len(a)
    strong = sum(abs(x - y) > STRONG for x, y in zip(a, b)) / len(a)
    print(f"{options.a.name} gegen {options.b.name}: {changed:.2%} der Bytes verschieden (Grenze "
          f"{options.abweichend:.2%}), {strong:.3%} stark (Grenze {options.stark:.3%})")
    return 0 if changed <= options.abweichend and strong <= options.stark else 1


if __name__ == "__main__":
    sys.exit(main())
