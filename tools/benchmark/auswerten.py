#!/usr/bin/env python3
"""Wertet eine Messung von referenz_messen.ps1 aus (R7.2): Tabellen für das Review als Markdown.

    python3 tools/benchmark/auswerten.py <Ordner messung-…>

Stellt gegenüber, was über mehrere Berichte verteilt ist: Szenen und Vorgaben mit den Zielen für die
Bildzeit, gleiche Messungen untereinander, Pässe und Abschnitte je Szene, Ausreißer mit ihrer
Ursache und den Takt der Karte je Schritt. Kurven der Stresstests und des Servers stehen fertig in
deren eigenen Berichten (.md); von dort kommt nur, welche Last das Budget trägt.
"""

import csv
import json
import re
import statistics
import sys
from collections import defaultdict
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

# Ziele für 1080p Hoch auf dem Referenz-PC (docs/iterations/R7-review-und-evaluation.md).
GOAL_FRAME_MS = 8.0
GOAL_LOW_FPS = 100.0
GOAL_MAIN_THREAD_MS = 4.0
GOAL_LONGEST_MS = 33.0
# Ausreißer: länger als ein Bild bei 60 Hz und als das Doppelte des Medians seines Laufs (TD-96).
OUTLIER_MS = 1000.0 / 60.0
OUTLIER_FACTOR = 2.0
# Zeilen je Tabelle von Pässen, Abschnitten und einzelnen Ausreißern.
TOP = 12


@dataclass
class Outlier:
    where: str
    run: int
    frame: int
    ms: float
    # Abschnitte und Pässe mit dem größten Mehraufwand gegen ihren Median: Name → ms darüber.
    cause: list[tuple[str, float]]


def table(header: list[str], rows: list[list[str]]) -> str:
    """Tabelle in Markdown, erste Spalte links, alle anderen rechts."""
    lines = ["| " + " | ".join(header) + " |",
             "| --- |" + " ---: |" * (len(header) - 1)]
    lines += ["| " + " | ".join(row) + " |" for row in rows]
    return "\n".join(lines) + "\n"


def number(value: float | None, digits: int = 1) -> str:
    return "–" if value is None else f"{value:.{digits}f}".replace(".", ",")


def checked(value: float | None, good: bool, digits: int = 1) -> str:
    """Wert fett, wenn er sein Ziel verfehlt."""
    text = number(value, digits)
    return text if value is None or good else f"**{text}**"


def load_reports(folder: Path) -> dict[str, dict]:
    """Berichte von ngine_benchmark je Schritt; Mikrobenchmarks haben kein preset."""
    reports = {}
    for path in sorted(folder.glob("*.json")):
        report = json.loads(path.read_text(encoding="utf-8"))
        if "preset" in report:
            reports[path.stem] = report
    return reports


def measured(report: dict) -> list[dict]:
    """Szenen und Stufen der Stresstests und des Servers."""
    stages = [stage for stress in report.get("stress", []) for stage in stress["stages"]]
    return report["scenes"] + stages


def mean_ms(scene: dict) -> float:
    return 1000.0 / scene["metrics"]["fps"]["value"]


def over_runs(scene: dict, key: str) -> float | None:
    """Median über die Läufe vom Median je Lauf, z. B. von main_thread_ms."""
    medians = [statistics.median(run[key]) for run in scene["runs"] if run.get(key)]
    return statistics.median(medians) if medians else None


def breakdown(scene: dict, key: str) -> dict[str, float]:
    """Median je Pass (key „gpu“) oder Abschnitt („cpu“) über die Läufe."""
    values = defaultdict(list)
    for run in scene["runs"]:
        for name, ms in run.get(f"{key}_median_ms", {}).items():
            values[name].append(ms)
    return {name: statistics.median(times) for name, times in values.items()}


def machine(reports: dict[str, dict]) -> str:
    texts = set()
    for report in reports.values():
        hardware, gpu = report["hardware"], report["hardware"]["gpu"]
        texts.add(f"{report['engine_version']}, {hardware['cpu']['model']}, "
                  f"{gpu['name'] or 'ohne GPU'}, Treiber {gpu['driver'] or '–'}, {hardware['os']}")
    lines = [f"- {text}" for text in sorted(texts)]
    for step, report in reports.items():
        if uncooked := report["settings"].get("assets_from_source", 0):
            lines.append(f"- **{step}: {uncooked} Assets aus den Quellen statt gekocht**")
        lines += [f"- **{step}, {scene['scene']}: Läufe zeichneten verschiedene Frames**"
                  for scene in measured(report)
                  if len({run["camera_hash"] for run in scene["runs"]}) > 1]
    return "\n".join(lines) + "\n"


def scenes(reports: dict[str, dict]) -> str:
    rows = []
    for step, report in reports.items():
        for scene in report["scenes"]:
            metrics = {name: entry["value"] for name, entry in scene["metrics"].items()}
            fps = scene["metrics"]["fps"]
            main_thread = over_runs(scene, "main_thread_ms")
            memory = max(run["gpu_memory_bytes"] for run in scene["runs"]) / 2**30
            longest = max(run["summary"]["max_ms"] for run in scene["runs"])
            rows.append([
                f"{step}, {scene['scene']}",
                number(fps["value"]),
                checked(mean_ms(scene), mean_ms(scene) <= GOAL_FRAME_MS, 2),
                number(100.0 * fps["spread"] / fps["value"]) + " %",
                checked(metrics["low_1_fps"], metrics["low_1_fps"] >= GOAL_LOW_FPS),
                number(metrics["p99_ms"], 2),
                checked(longest, longest <= GOAL_LONGEST_MS),
                checked(main_thread, (main_thread or 0.0) <= GOAL_MAIN_THREAD_MS, 2),
                number(memory, 2),
                number(scene["load_ms"] / 1000.0),
                number(report["score"], 0),
            ])
    return table(["Schritt, Szene", "Bilder/s", "Mittel (ms)", "Streuung", "1 % Low", "p99 (ms)",
                  "längster (ms)", "Hauptthread (ms)", "VRAM (GiB)", "Laden (s)", "Punkte"], rows)


def differences(reports: dict[str, dict], pairs: list[tuple[str, str, str]]) -> str:
    """Mittlere Bildzeit zweier Schritte je Szene."""
    rows = []
    for before, after, question in pairs:
        if before not in reports or after not in reports:
            continue
        old = {scene["scene"]: mean_ms(scene) for scene in reports[before]["scenes"]}
        for scene in reports[after]["scenes"]:
            if (first := old.get(scene["scene"])) is None:
                continue
            second = mean_ms(scene)
            rows.append([f"{question}, {scene['scene']}", number(first, 2), number(second, 2),
                         f"{100.0 * (second / first - 1.0):+.1f}".replace(".", ",") + " %"])
    return table(["Vergleich, Szene", "vorher (ms)", "nachher (ms)", "Änderung"], rows)


def costs(report: dict, key: str) -> str:
    """Die teuersten Pässe oder Abschnitte eines Schritts, je Szene in ms."""
    columns = [(scene["scene"], breakdown(scene, key)) for scene in report["scenes"]]
    names = {name for _, times in columns for name in times}
    ranked = sorted(names, key=lambda name: -max(times.get(name, 0.0) for _, times in columns))
    rows = [[name] + [number(times.get(name), 2) for _, times in columns] for name in ranked[:TOP]]
    return table(["Median (ms)"] + [scene for scene, _ in columns], rows)


def excess(times: dict[str, float], medians: dict[str, float]) -> list[tuple[str, float]]:
    over = [(name, ms - medians.get(name, 0.0)) for name, ms in times.items()]
    return sorted((entry for entry in over if entry[1] > 0.5), key=lambda entry: -entry[1])[:3]


def outliers(reports: dict[str, dict]) -> list[Outlier]:
    """Die langsamsten Frames je Lauf (höchstens zehn), die als Ausreißer zählen."""
    found = []
    for step, report in reports.items():
        for scene in measured(report):
            for index, run in enumerate(scene["runs"], start=1):
                limit = max(OUTLIER_MS, OUTLIER_FACTOR * run["summary"]["p50_ms"])
                for frame in run["slowest_frames"]:
                    if frame["ms"] > limit:
                        cause = excess(frame.get("cpu_ms", {}), run.get("cpu_median_ms", {}))
                        cause += excess(frame.get("gpu_ms", {}), run.get("gpu_median_ms", {}))
                        found.append(Outlier(f"{step}, {scene['scene']}", index, frame["frame"],
                                             frame["ms"], cause))
    return sorted(found, key=lambda outlier: -outlier.ms)


def outlier_tables(found: list[Outlier]) -> str:
    if not found:
        return "Keine.\n"
    causes = defaultdict(list)
    for outlier in found:
        name = max(outlier.cause, key=lambda entry: entry[1])[0] if outlier.cause else "unbekannt"
        causes[name].append(outlier.ms)
    summary = table(["Größter Mehraufwand", "Frames", "längster (ms)"],
                    [[name, str(len(times)), number(max(times))]
                     for name, times in sorted(causes.items(), key=lambda item: -len(item[1]))])
    longest = table(["Schritt, Szene", "Lauf", "Frame", "Dauer (ms)", "Mehraufwand (ms)"],
                    [[outlier.where, str(outlier.run), str(outlier.frame), number(outlier.ms),
                      ", ".join(f"{name} +{number(ms)}" for name, ms in outlier.cause) or "–"]
                     for outlier in found[:TOP]])
    return f"Frames: {len(found)} (höchstens zehn je Lauf).\n\n{summary}\n{longest}"


def held_loads(folder: Path) -> str:
    """Je Stresstest und Server der Satz aus seinem Bericht, welche Last das Budget trägt."""
    lines = []
    for path in sorted(folder.glob("*.md")):
        text = path.read_text(encoding="utf-8")
        lines += [f"- **{title}:** {sentence}" for title, sentence in
                  re.findall(r"^## Stresstest: (.+) \([^)]*\)\n\n(.+)$", text, re.MULTILINE)]
    return "\n".join(lines or ["Nicht gemessen."]) + "\n"


def gpu_by_step(folder: Path) -> str:
    """Mittel von Takt, Temperatur, Leistung und Speicher der Karte je Schritt."""
    if not (folder / "gpu.csv").is_file() or not (folder / "schritte.csv").is_file():
        return "Nicht aufgezeichnet.\n"
    samples = []
    with (folder / "gpu.csv").open(encoding="utf-8", errors="replace") as file:
        reader = csv.reader(file)
        columns = [name.strip().split(" [")[0] for name in next(reader)]
        for row in reader:
            sample = dict(zip(columns, (cell.strip() for cell in row)))
            try:
                time = datetime.strptime(sample["timestamp"].split(".")[0], "%Y/%m/%d %H:%M:%S")
                samples.append((time, [float(sample[name].split()[0]) for name in (
                    "clocks.current.graphics", "temperature.gpu", "power.draw", "memory.used")]))
            except (KeyError, ValueError, IndexError):
                continue  # Letzte Zeile halb geschrieben oder „[N/A]“.
    rows = []
    with (folder / "schritte.csv").open(encoding="ascii") as file:
        for step in csv.DictReader(file, delimiter=";"):
            begin, end = (datetime.fromisoformat(step[key]) for key in ("beginn", "ende"))
            values = [value for time, value in samples if begin <= time <= end]
            means = [statistics.fmean(column) for column in zip(*values)] or [None] * 4
            rows.append([step["schritt"], number((end - begin).total_seconds() / 60.0)]
                        + [number(mean, 0) for mean in means] + [step["rueckgabe"]])
    return table(["Schritt", "Minuten", "Takt (MHz)", "Temperatur (°C)", "Leistung (W)",
                  "Speicher (MiB)", "Rückgabe"], rows)


PAIRS = [
    ("04-1080p-hoch-a", "05-1080p-hoch-b", "Hoch zweimal gleich"),
    ("05-1080p-hoch-b", "06-1080p-hoch-detail", "Hoch ohne und mit --detail"),
    ("06-1080p-hoch-detail", "07-1080p-mittel", "Hoch gegen Mittel"),
    ("06-1080p-hoch-detail", "08-1080p-ohne-raytracing", "Hoch mit und ohne Raytracing"),
]


def evaluate(folder: Path) -> str:
    reports = load_reports(folder)
    # Das Vorheizen zählt nicht, eine Probe vorab auch nicht.
    reports = {step: report for step, report in reports.items()
               if not step.endswith(("-vorheizen", "-probe"))}
    if not reports:
        raise SystemExit(f"{folder}: keine Berichte von ngine_benchmark")
    parts = [("Rechner", machine(reports)),
             (f"Szenen (Ziele für 1080p Hoch: im Mittel unter {GOAL_FRAME_MS:.0f} ms, 1 % Low über "
              f"{GOAL_LOW_FPS:.0f}, Hauptthread unter {GOAL_MAIN_THREAD_MS:.0f} ms, kein Frame über "
              f"{GOAL_LONGEST_MS:.0f} ms; verfehlt: fett)", scenes(reports)),
             ("Vergleiche", differences(reports, PAIRS))]
    for step, report in reports.items():
        if any(breakdown(scene, "gpu") for scene in report["scenes"]):
            parts += [(f"Pässe der GPU, {step}", costs(report, "gpu")),
                      (f"Abschnitte der CPU, {step}", costs(report, "cpu"))]
    parts += [("Last im Budget", held_loads(folder)),
              (f"Ausreißer (über {OUTLIER_MS:.1f} ms und dem Doppelten des Medians)".replace(
                  ".", ","), outlier_tables(outliers(reports))),
              ("Karte je Schritt", gpu_by_step(folder))]
    return "\n".join(f"## {title}\n\n{text}" for title, text in parts)


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    print(evaluate(Path(sys.argv[1])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
