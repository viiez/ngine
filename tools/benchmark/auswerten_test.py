#!/usr/bin/env python3
"""Tests für auswerten.py: python3 tools/benchmark/auswerten_test.py"""

import json
import tempfile
import unittest
from pathlib import Path

import auswerten


def run(p50: float, slowest: list[dict], camera: str = "a") -> dict:
    return {"summary": {"p50_ms": p50, "max_ms": max(frame["ms"] for frame in slowest)},
            "camera_hash": camera, "gpu_memory_bytes": 2**30, "slowest_frames": slowest,
            "main_thread_ms": [1.0, 3.0, 9.0], "gpu_median_ms": {"Vorwärts": 4.0, "Nebel": 1.0},
            "cpu_median_ms": {"world::update": 0.5}}


def scene(p50: float, *runs: dict) -> dict:
    values = {"fps": 1000.0 / p50, "low_1_fps": 90.0, "p50_ms": p50, "p99_ms": p50 + 1.0}
    return {"scene": "tal", "runs": list(runs), "load_ms": 2500.0,
            "metrics": {name: {"value": value, "spread": 0.5} for name, value in values.items()}}


def report(*scenes: dict) -> dict:
    return {"engine_version": "0.1.0 (abc)", "preset": "1080p Hoch", "score": 1000.0,
            "settings": {"assets_from_source": 0}, "scenes": list(scenes),
            "hardware": {"cpu": {"model": "CPU"}, "os": "Windows",
                         "gpu": {"name": "GPU", "driver": "1"}}}


NORMAL = {"frame": 5, "ms": 12.0}
SPIKE = {"frame": 7, "ms": 40.0, "cpu_ms": {"world::update": 28.0},
         "gpu_ms": {"Vorwärts": 4.2, "Nebel": 6.0}}


class Auswertung(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, name: str, content: dict | str) -> None:
        text = content if isinstance(content, str) else json.dumps(content)
        (self.folder / name).write_text(text, encoding="utf-8")

    def test_ziele_und_vergleiche(self) -> None:
        self.write("03-vorheizen.json", report(scene(99.0, run(99.0, [NORMAL]))))
        self.write("04-1080p-hoch-a.json", report(scene(10.0, run(10.0, [NORMAL]))))
        self.write("05-1080p-hoch-b.json", report(scene(7.5, run(7.5, [NORMAL]))))
        text = auswerten.evaluate(self.folder)
        self.assertNotIn("vorheizen", text)
        # Im Mittel 10 ms und 1 % Low 90 verfehlen ihr Ziel, Hauptthread 3 ms und 12 ms halten es.
        self.assertIn("| 04-1080p-hoch-a, tal | 100,0 | **10,00** | 0,5 % | **90,0** | 11,00 | 12,0 "
                      "| 3,00 | 1,00 | 2,5 | 1000 |", text)
        self.assertIn("| Hoch zweimal gleich, tal | 10,00 | 7,50 | -25,0 % |", text)

    def test_ausreisser_mit_ursache(self) -> None:
        self.write("14-flug.json", report(scene(10.0, run(10.0, [SPIKE, NORMAL]))))
        text = auswerten.evaluate(self.folder)
        self.assertIn("| world::update | 1 | 40,0 |", text)
        self.assertIn("| 14-flug, tal | 1 | 7 | 40,0 | world::update +27,5, Nebel +5,0 |", text)

    def test_nennt_ungueltige_messungen(self) -> None:
        broken = report(scene(10.0, run(10.0, [NORMAL]), run(10.0, [NORMAL], camera="b")))
        broken["settings"]["assets_from_source"] = 3
        self.write("04-1080p-hoch-a.json", broken)
        text = auswerten.evaluate(self.folder)
        self.assertIn("3 Assets aus den Quellen", text)
        self.assertIn("verschiedene Frames", text)

    def test_last_und_karte_je_schritt(self) -> None:
        self.write("01-server.json", report())
        self.write("01-server.md", "## Stresstest: Server (bots)\n\n17 ms reichen. Ziel: 64.\n\n| x |\n")
        self.write("schritte.csv", "schritt;beginn;ende;rueckgabe\n"
                   "01-server;2026-12-24 12:00:00;2026-12-24 12:01:00;0\n")
        self.write("gpu.csv", "timestamp, pstate, clocks.current.graphics [MHz], temperature.gpu, "
                   "power.draw [W], memory.used [MiB]\n"
                   "2026/12/24 12:00:10.100, P2, 1800 MHz, 60, 100.00 W, 500 MiB\n"
                   "2026/12/24 12:00:11.100, P2, 1700 MHz, 70, 200.00 W, 700 MiB\n"
                   "2026/12/24 12:05:00.100, P8, 210 MHz, 40, 20.00 W, 300 MiB\n2026/12/")
        text = auswerten.evaluate(self.folder)
        self.assertIn("- **Server:** 17 ms reichen. Ziel: 64.", text)
        self.assertIn("| 01-server | 1,0 | 1750 | 65 | 150 | 600 | 0 |", text)


if __name__ == "__main__":
    unittest.main()
