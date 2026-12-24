#!/usr/bin/env python3
"""Trend der Messungen ohne GPU über die Nächte (R7.2): Server und Mikrobenchmarks.

    python3 tools/benchmark/trend.py <verlauf.jsonl> --server <bericht.json> --micro <bericht.json>
                                     [--commit <sha>] [--zeit <ISO 8601>] [--speichern]

Vergleicht die Berichte von ngine_benchmark --server und ngine_bench mit den letzten Läufen auf
demselben CPU-Modell und schreibt eine Tabelle als Markdown nach stdout. Der Verlauf hat eine
Zeile JSON je Lauf; --speichern hängt diesen an.

Die Runner der CI sind verschieden schnell und schwanken: Verglichen wird deshalb nur mit
demselben CPU-Modell und mit dem Median der letzten WINDOW Läufe. Ein Hinweis (::warning:: für
GitHub) kommt erst, wenn ein Wert um mehr als THRESHOLD über dem Median liegt und zugleich über
dem höchsten Wert dieser Läufe. Ein Hinweis bricht nichts ab: Verbindlich ist die Messung auf dem
Referenz-PC.
"""

import argparse
import json
import statistics
import sys
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path

# Läufe auf demselben CPU-Modell, mit denen verglichen wird, und wie viele es mindestens braucht.
WINDOW = 7
MINIMUM = 3
THRESHOLD = 0.25
# Läufe, die der Verlauf behält: gut ein Jahr.
KEEP = 400
# Kennzahlen je Stufe eines Servers. Das Maximum schwankt zu stark für einen Trend.
SERVER_METRICS = ("p50_ms", "p99_ms")


@dataclass
class Row:
    name: str
    value: float
    # Median und Höchstwert der Läufe davor; None, solange es zu wenige gibt.
    median: float | None
    highest: float | None

    @property
    def change(self) -> float | None:
        """Relative Änderung gegen den Median; größer heißt langsamer oder mehr Daten."""
        return self.value / self.median - 1.0 if self.median else None

    @property
    def slower(self) -> bool:
        change = self.change
        return change is not None and change > THRESHOLD and self.value > self.highest


def server_values(report: dict) -> dict[str, float]:
    """Kennzahlen je Server und Stufe; überall ist weniger besser."""
    values = {}
    for server in report["stress"]:
        for stage in server["stages"]:
            name = f"{server['name']}, {stage['load']:.0f} Spieler"
            for metric in SERVER_METRICS:
                values[f"{name}: {metric}"] = stage["metrics"][metric]["value"]
            rates = [run["net"]["to_player_bytes_per_second"] / 1024 for run in stage["runs"]]
            values[f"{name}: KiB/s je Spieler"] = statistics.median(rates)
    return values


def micro_values(report: dict) -> dict[str, float]:
    """Mittlere Zeit je Mikrobenchmark in µs."""
    return {f"{result['group']}: {result['name']} (µs)": result["mean_ns"] / 1000
            for result in report["results"]}


def read_history(path: Path) -> list[dict]:
    if not path.exists():
        return []
    return [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines() if line]


def compare(history: list[dict], cpu: str, values: dict[str, float]) -> list[Row]:
    """Stellt values den letzten Läufen auf cpu gegenüber (neueste stehen hinten im Verlauf)."""
    window = [entry for entry in history if entry["cpu"] == cpu][-WINDOW:]
    rows = []
    for name, value in values.items():
        before = [entry["werte"][name] for entry in window if name in entry["werte"]]
        known = len(before) >= MINIMUM
        rows.append(Row(name, value, statistics.median(before) if known else None,
                        max(before) if known else None))
    return rows


def markdown(rows: list[Row], cpu: str, runs: int) -> str:
    lines = ["### Trend ohne GPU", "",
             f"{cpu}, Vergleich mit dem Median der letzten {min(runs, WINDOW)} Läufe auf diesem "
             f"CPU-Modell (ab {MINIMUM}); Hinweis über {THRESHOLD:.0%}.", "",
             "| Messung | Wert | Median | Änderung |", "| --- | ---: | ---: | ---: |"]
    for row in rows:
        median = f"{row.median:.3g}" if row.median is not None else "–"
        change = f"{row.change:+.0%}" if row.change is not None else "–"
        mark = " ⚠️" if row.slower else ""
        lines.append(f"| {row.name} | {row.value:.3g} | {median} | {change}{mark} |")
    return "\n".join(lines) + "\n"


def main(arguments: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Trend der Messungen ohne GPU")
    parser.add_argument("verlauf", type=Path)
    parser.add_argument("--server", type=Path, required=True)
    parser.add_argument("--micro", type=Path, required=True)
    parser.add_argument("--commit", default="unbekannt")
    parser.add_argument("--zeit", default=None)
    parser.add_argument("--speichern", action="store_true")
    options = parser.parse_args(arguments)

    server = json.loads(options.server.read_text(encoding="utf-8"))
    micro = json.loads(options.micro.read_text(encoding="utf-8"))
    cpu = server["hardware"]["cpu"]["model"]
    values = server_values(server) | micro_values(micro)
    history = read_history(options.verlauf)
    rows = compare(history, cpu, values)
    print(markdown(rows, cpu, sum(entry["cpu"] == cpu for entry in history)))
    for row in rows:
        if row.slower:
            # Nach stderr: stdout ist die Tabelle für die Zusammenfassung des Laufs.
            print(f"::warning title=Trend::{row.name}: {row.value:.3g} statt {row.median:.3g} "
                  f"({row.change:+.0%})", file=sys.stderr)
    if options.speichern:
        time = options.zeit or datetime.now(timezone.utc).isoformat(timespec="seconds")
        history.append({"zeit": time, "commit": options.commit, "cpu": cpu, "werte": values})
        options.verlauf.parent.mkdir(parents=True, exist_ok=True)
        options.verlauf.write_text(
            "".join(json.dumps(entry, ensure_ascii=False) + "\n" for entry in history[-KEEP:]),
            encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
