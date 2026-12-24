#!/usr/bin/env python3
"""Tests für trend.py: python3 tools/benchmark/trend_test.py"""

import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path

import trend


def entry(value: float, cpu: str = "CPU A", name: str = "a") -> dict:
    return {"zeit": "", "commit": "", "cpu": cpu, "werte": {name: value}}


def only_row(history: list[dict], value: float, cpu: str = "CPU A") -> trend.Row:
    rows = trend.compare(history, cpu, {"a": value})
    assert len(rows) == 1
    return rows[0]


class CompareTest(unittest.TestCase):
    def test_needs_three_runs_on_the_same_cpu(self):
        history = [entry(1.0), entry(1.0), entry(1.0, cpu="CPU B")]
        row = only_row(history, 10.0)
        self.assertIsNone(row.change)
        self.assertFalse(row.slower)

    def test_warns_above_threshold_and_all_previous_runs(self):
        history = [entry(value) for value in (1.0, 1.1, 0.9)]
        self.assertTrue(only_row(history, 1.3).slower)
        self.assertAlmostEqual(only_row(history, 1.3).change, 0.3)
        # Genau an der Schwelle und schneller: kein Hinweis.
        self.assertFalse(only_row(history, 1.25).slower)
        self.assertFalse(only_row(history, 0.5).slower)

    def test_no_warning_within_the_noise_of_previous_runs(self):
        history = [entry(value) for value in (1.0, 1.0, 1.0, 1.6)]
        self.assertFalse(only_row(history, 1.5).slower)
        self.assertTrue(only_row(history, 1.7).slower)

    def test_compares_with_the_latest_runs_only(self):
        history = [entry(100.0)] * 5 + [entry(1.0)] * trend.WINDOW
        self.assertEqual(only_row(history, 1.0).median, 1.0)

    def test_new_measurements_have_no_history(self):
        history = [entry(1.0, name="alt")] * 5
        self.assertIsNone(only_row(history, 1.0).median)


class ReportTest(unittest.TestCase):
    SERVER = {
        "hardware": {"cpu": {"model": "CPU A"}},
        "stress": [{
            "name": "server-spielplatz",
            "stages": [{
                "load": 16.0,
                "metrics": {"p50_ms": {"value": 2.0, "spread": 0.1},
                            "p99_ms": {"value": 9.0, "spread": 0.1}},
                "runs": [{"net": {"to_player_bytes_per_second": rate * 1024.0}}
                         for rate in (10, 30, 20)],
            }],
        }],
    }
    MICRO = {"results": [{"group": "Jobs", "name": "leer", "mean_ns": 1500.0}]}

    def run_trend(self, folder: Path, server: dict, *arguments: str) -> tuple[str, str]:
        (folder / "server.json").write_text(json.dumps(server), encoding="utf-8")
        (folder / "micro.json").write_text(json.dumps(self.MICRO), encoding="utf-8")
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = trend.main([str(folder / "verlauf" / "trend.jsonl"),
                               "--server", str(folder / "server.json"),
                               "--micro", str(folder / "micro.json"), *arguments])
        self.assertEqual(code, 0)
        return out.getvalue(), err.getvalue()

    def test_values_of_both_reports(self):
        self.assertEqual(trend.server_values(self.SERVER), {
            "server-spielplatz, 16 Spieler: p50_ms": 2.0,
            "server-spielplatz, 16 Spieler: p99_ms": 9.0,
            "server-spielplatz, 16 Spieler: KiB/s je Spieler": 20.0,
        })
        self.assertEqual(trend.micro_values(self.MICRO), {"Jobs: leer (µs)": 1.5})

    def test_history_grows_only_when_saving(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            history = folder / "verlauf" / "trend.jsonl"
            self.run_trend(folder, self.SERVER)
            self.assertFalse(history.exists())
            for _ in range(3):
                self.run_trend(folder, self.SERVER, "--speichern", "--commit", "abc")
            entries = trend.read_history(history)
            self.assertEqual(len(entries), 3)
            self.assertEqual(entries[0]["commit"], "abc")

            slow = json.loads(json.dumps(self.SERVER))
            slow["stress"][0]["stages"][0]["metrics"]["p99_ms"]["value"] = 18.0
            out, err = self.run_trend(folder, slow)
            self.assertIn("| server-spielplatz, 16 Spieler: p99_ms | 18 | 9 | +100% ⚠️ |", out)
            self.assertEqual(err.count("::warning"), 1)


if __name__ == "__main__":
    unittest.main()
