#!/usr/bin/env python3
"""Tests für bilder_vergleichen.py, ohne Bilder der Engine (CI, Schritt „Werkzeuge testen“)."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOL = Path(__file__).with_name("bilder_vergleichen.py")
WIDTH, HEIGHT = 32, 18


class Bildvergleich(unittest.TestCase):
    def setUp(self) -> None:
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)

    def write(self, name: str, pixels: bytes, width: int = WIDTH) -> str:
        path = Path(self.folder.name) / name
        height = len(pixels) // 3 // width
        path.write_bytes(f"P6\n{width} {height}\n255\n".encode() + pixels)
        return str(path)

    def compare(self, a: str, b: str, changed: float, strong: float) -> tuple[int, str]:
        run = subprocess.run([sys.executable, str(TOOL), a, b, "--abweichend", str(changed),
                              "--stark", str(strong)], capture_output=True, text=True, check=False)
        return run.returncode, run.stdout

    def test_gleiche_bilder(self) -> None:
        # Beginnt mit einem Zeilenumbruch: Der Kopf darf keine Bytes des Bilds schlucken.
        pixels = bytes([10, 32, 9] * WIDTH * HEIGHT)
        code, out = self.compare(self.write("a.ppm", pixels), self.write("b.ppm", pixels), 0, 0)
        self.assertEqual(code, 0, out)
        self.assertEqual(out.count("\n"), 1)

    def test_starke_abweichung_steht_in_der_karte(self) -> None:
        pixels = bytearray([100] * WIDTH * HEIGHT * 3)
        a = self.write("a.ppm", bytes(pixels))
        pixels[-6:] = [150] * 6
        code, out = self.compare(a, self.write("b.ppm", bytes(pixels)), 0.5, 0.001)
        self.assertEqual(code, 1, out)
        # Die beiden letzten Pixel füllen die untere Hälfte des Felds unten rechts.
        self.assertEqual([int(field) for field in out.splitlines()[-1].split()], [0] * 15 + [500])
        self.assertIn("33 bis 255: 0.35%", out)

    def test_leichte_abweichung_zaehlt_eigens(self) -> None:
        pixels = bytes([100] * WIDTH * HEIGHT * 3)
        a, b = self.write("a.ppm", pixels), self.write("b.ppm", bytes(x + 1 for x in pixels))
        self.assertEqual(self.compare(a, b, 1, 0)[0], 0)
        self.assertEqual(self.compare(a, b, 0.99, 0)[0], 1)

    def test_verschiedene_groesse(self) -> None:
        pixels = bytes(WIDTH * HEIGHT * 3)
        a, b = self.write("a.ppm", pixels), self.write("b.ppm", pixels, width=WIDTH // 2)
        self.assertEqual(self.compare(a, b, 1, 1)[0], 1)


if __name__ == "__main__":
    unittest.main()
