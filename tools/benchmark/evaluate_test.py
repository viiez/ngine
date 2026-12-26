#!/usr/bin/env python3
"""Tests für evaluate.py: python3 tools/benchmark/evaluate_test.py"""

import json
import tempfile
import unittest
from pathlib import Path

import evaluate


def run(p50: float, slowest: list[dict], camera: str = "a") -> dict:
    return {"summary": {"p50_ms": p50, "max_ms": max(frame["ms"] for frame in slowest)},
            "camera_hash": camera, "gpu_memory_bytes": 2**30, "slowest_frames": slowest,
            "main_thread_ms": [1.0, 3.0, 9.0], "gpu_median_ms": {"Forward": 4.0, "Fog": 1.0},
            "cpu_median_ms": {"world::update": 0.5}}


def scene(p50: float, *runs: dict) -> dict:
    values = {"fps": 1000.0 / p50, "low_1_fps": 90.0, "p50_ms": p50, "p99_ms": p50 + 1.0}
    return {"scene": "valley", "runs": list(runs), "load_ms": 2500.0,
            "metrics": {name: {"value": value, "spread": 0.5} for name, value in values.items()}}


def report(*scenes: dict) -> dict:
    return {"engine_version": "0.1.0 (abc)", "preset": "1080p High", "score": 1000.0,
            "settings": {"assets_from_source": 0}, "scenes": list(scenes),
            "hardware": {"cpu": {"model": "CPU"}, "os": "Windows",
                         "gpu": {"name": "GPU", "driver": "1"}}}


NORMAL = {"frame": 5, "ms": 12.0}
SPIKE = {"frame": 7, "ms": 40.0, "cpu_ms": {"world::update": 28.0},
         "gpu_ms": {"Forward": 4.2, "Fog": 6.0}}


class EvaluateTest(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, name: str, content: dict | str) -> None:
        text = content if isinstance(content, str) else json.dumps(content)
        (self.folder / name).write_text(text, encoding="utf-8")

    def test_goals_and_comparisons(self) -> None:
        self.write("03-preheat.json", report(scene(99.0, run(99.0, [NORMAL]))))
        self.write("04-1080p-high-a.json", report(scene(10.0, run(10.0, [NORMAL]))))
        self.write("05-1080p-high-b.json", report(scene(7.5, run(7.5, [NORMAL]))))
        text = evaluate.evaluate(self.folder)
        self.assertNotIn("preheat", text)
        # Im Mittel 10 ms und 1 % Low 90 verfehlen ihr Ziel, Hauptthread 3 ms und 12 ms halten es.
        self.assertIn("| 04-1080p-high-a, valley | 100.0 | **10.00** | 0.5 % | **90.0** | 11.00 | 12.0 "
                      "| 3.00 | 1.00 | 2.5 | 1000 |", text)
        self.assertIn("| High, same twice, valley | 10.00 | 7.50 | -25.0 % |", text)

    def test_outliers_with_cause(self) -> None:
        self.write("14-flight.json", report(scene(10.0, run(10.0, [SPIKE, NORMAL]))))
        text = evaluate.evaluate(self.folder)
        self.assertIn("| world::update | 1 | 40.0 |", text)
        self.assertIn("| 14-flight, valley | 1 | 7 | 40.0 | world::update +27.5, Fog +5.0 |", text)

    def test_names_invalid_measurements(self) -> None:
        broken = report(scene(10.0, run(10.0, [NORMAL]), run(10.0, [NORMAL], camera="b")))
        broken["settings"]["assets_from_source"] = 3
        self.write("04-1080p-high-a.json", broken)
        text = evaluate.evaluate(self.folder)
        self.assertIn("3 assets from their sources", text)
        self.assertIn("different frames", text)

    def test_load_and_gpu_per_step(self) -> None:
        self.write("01-server.json", report())
        self.write("01-server.md", "## Stress test: Server (bots)\n\n17 ms is enough. Target: 64.\n\n| x |\n")
        self.write("steps.csv", "step;begin;end;exit_code\n"
                   "01-server;2026-12-24 12:00:00;2026-12-24 12:01:00;0\n")
        self.write("gpu.csv", "timestamp, pstate, clocks.current.graphics [MHz], temperature.gpu, "
                   "power.draw [W], memory.used [MiB]\n"
                   "2026/12/24 12:00:10.100, P2, 1800 MHz, 60, 100.00 W, 500 MiB\n"
                   "2026/12/24 12:00:11.100, P2, 1700 MHz, 70, 200.00 W, 700 MiB\n"
                   "2026/12/24 12:05:00.100, P8, 210 MHz, 40, 20.00 W, 300 MiB\n2026/12/")
        text = evaluate.evaluate(self.folder)
        self.assertIn("- **Server:** 17 ms is enough. Target: 64.", text)
        self.assertIn("| 01-server | 1.0 | 1750 | 65 | 150 | 600 | 0 |", text)


if __name__ == "__main__":
    unittest.main()
