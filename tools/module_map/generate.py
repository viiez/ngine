#!/usr/bin/env python3
"""Erzeugt die Landkarte der Engine (R7.1) in docs/modules/README.md.

Liest die CMake-Dateien unter engine/ und apps/ (Aufrufe von target_link_libraries mit
ngine::<system>), zählt Zeilen C++, Slang und C# je Modul, die Testfälle (TEST_CASE) unter
tests/<system>/ und sucht die größte Datei. Das Ergebnis ersetzt den Teil zwischen den Marken
<!-- module-map:begin --> und <!-- module-map:end -->; der Text darum bleibt.

Aufruf aus der Wurzel des Repositorys:  python3 tools/module_map/generate.py
Mit --check ändert das Skript nichts und endet mit Fehler, wenn die Landkarte veraltet ist.
Mit --structure prüft es nur die Struktur (so in der CI: Zahlen veralten mit jedem Commit, die
Struktur soll es nicht): Jedes Modul unter engine/ steht in MODULES und hat eine Seite unter
docs/modules/, kein Modul benutzt eines aus einer höheren Schicht, und die Importe im Code passen zu
den Angaben in CMake (ADR 0064).
"""

import glob
import graphlib
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DOC = os.path.join(ROOT, "docs", "modules", "README.md")
BEGIN = "<!-- module-map:begin -->"
END = "<!-- module-map:end -->"

# Aufgabe in einem Satz und Schicht laut docs/architecture.md; jedes Modul hat eine Seite docs/modules/<name>.md.
MODULES = {
    "core": ("Zahlentypen, Log, Prüfungen, Version, Ereignisse", "Core"),
    "math": ("Vektoren, Matrizen, Quaternionen, 64-Bit-Lagen", "Core"),
    "memory": ("Pool für Objekte, Verbuchung von Speicher je Kategorie", "Core"),
    "jobs": ("Job-System mit Work-Stealing, `TaskGraph`, `parallel_for`", "Core"),
    "profile": ("Profiling-Zonen und GPU-Zeitleisten (Tracy), CPU-Zeit je Abschnitt und Bildzeiten für den Benchmark", "Core"),
    "reflect": ("Typinformationen und Registry der Komponenten", "Core"),
    "serialize": ("JSON und Binärformat, auch für reflektierte Typen", "Core"),
    "filesystem": ("Dateien atomar lesen und schreiben, Benutzerordner", "Plattform und RHI"),
    "platform": ("Fenster und Ereignisse (SDL3), Prozesse, Angaben zur Hardware", "Plattform und RHI"),
    "input": ("Eingabe als Aktionen", "Plattform und RHI"),
    "rhi": ("Schnittstelle zur GPU, Vulkan-Backend als `ngine::rhi_vulkan`", "Plattform und RHI"),
    "shaders": ("Eingebaute Slang-Shader als SPIR-V", "Plattform und RHI"),
    "shader_compiler": ("Slang zur Laufzeit (Hot Reload)", "Plattform und RHI"),
    "asset": ("Asset-IDs, Laden von glTF und Texturen, Ressourcen-Manager", "Daten"),
    "meshlet": ("Meshlets ohne GPU", "Daten"),
    "voxel": ("Dichtefeld, Surface Nets, Generator, LOD (ohne GPU)", "Daten"),
    "world": ("ECS (flecs), Hierarchie, Systeme, Spielschleife", "Welt"),
    "terrain": ("Voxel-Terrain als Komponente: Streaming, Deltas, Materialien, Vegetation", "Welt"),
    "scene": ("Was eine Szene zeigt (Kamera, Lichter, Tageszeit), Szenen und Prefabs als Datei", "Welt"),
    "animation": ("Skelette, Clips, Automat, Skinning", "Laufzeit"),
    "audio": ("Eigener Mixer, Klänge im Raum (miniaudio)", "Laufzeit"),
    "net": ("Transport über UDP (GameNetworkingSockets)", "Laufzeit"),
    "physics": ("Physik mit Jolt", "Laufzeit"),
    "render": ("Render-Graph und alle Pässe des Renderers", "Laufzeit"),
    "replication": ("Schnappschüsse, Vorhersage, Terrain übers Netz", "Laufzeit"),
    "script": ("C# über hostfxr, Bindungen, Skriptsystem", "Spielrahmen"),
    "game": ("Rahmen für ein Spiel ohne GPU: Spielwelt, Spielfigur, Server, Client, Vorhersage", "Spielrahmen"),
    "cook": ("Kochen von Modellen und Texturen (Asset-Pipeline)", "Werkzeuge"),
    "edit": ("Editor-Logik ohne UI: Dokument, Verlauf, Befehle", "Werkzeuge"),
    "editor_ui": ("Editor-UI über Dear ImGui", "Werkzeuge"),
}
APPS = {
    "benchmark": ("Benchmark `ngine_benchmark`: Szenen, Vorgaben, Läufe, Bericht, Vergleich", "benchmark"),
    "common": ("Gemeinsamer Code der Anwendungen: Inhalt der Sandbox, Szene mit Renderer, Bots", "app"),
    "cook": ("Kommandozeile `ngine_cook`", None),
    "editor": ("Editor", None),
    "sandbox": ("Testanwendung", None),
}
# Von unten nach oben (ADR 0064).
LAYERS = ["Core", "Plattform und RHI", "Daten", "Welt", "Laufzeit", "Spielrahmen", "Werkzeuge"]
# Fast jedes Modul nutzt sie; im Graphen und in der Spalte der Abhängigkeiten nicht gezeigt.
EVERYWHERE = ("core", "profile")


def read(path):
    with open(path, encoding="utf-8", errors="ignore") as f:
        return f.read()


def line_count(files):
    return sum(len(read(f).splitlines()) for f in files)


def link_calls(text):
    for m in re.finditer(r"target_link_libraries\s*\(", text):
        i = j = m.end()
        depth = 1
        while depth:
            depth += {"(": 1, ")": -1}.get(text[j], 0)
            j += 1
        yield text[i : j - 1]


def links_in(directory):
    """Module aus target_link_libraries aller Ziele in einem Ordner, mit Sichtbarkeit."""
    result = {}
    own = os.path.basename(directory)
    for cm in glob.glob(os.path.join(directory, "**", "CMakeLists.txt"), recursive=True):
        for call in link_calls(re.sub(r"#.*", "", read(cm))):
            visibility = "PRIVATE"
            for token in call.split()[1:]:
                if token in ("PUBLIC", "PRIVATE", "INTERFACE"):
                    visibility = token
                    continue
                m = re.match(r"ngine::([a-z_]+)$", token)
                if m and m.group(1) != own and result.get(m.group(1)) != "PUBLIC":
                    result[m.group(1)] = visibility
    return result


def imports_in(directory):
    """Module, die der Code eines Ordners importiert oder deren Header er einbindet -> erste Datei dazu."""
    result = {}
    own = os.path.basename(directory)
    pattern = r"^\s*(?:(?:export\s+)?import\s+ngine\.|#\s*include\s+<ngine/)([a-z_]+)"
    for f in sorted(sources(directory)):
        for name in re.findall(pattern, read(f), re.M):
            if name != own:
                result.setdefault(name, os.path.relpath(f, ROOT))
    return result


def sources(directory):
    return [
        f
        for pattern in ("*.cpp", "*.cppm", "*.hpp")
        for f in glob.glob(os.path.join(directory, "**", pattern), recursive=True)
    ]


def tests_in(name):
    files = glob.glob(os.path.join(ROOT, "tests", name, "**", "*.cpp"), recursive=True)
    return sum(len(re.findall(r"^\s*TEST_CASE\(", read(f), re.M)) for f in files)


def number(n):
    return f"{n:,}".replace(",", "\u202f") if n >= 1000 else str(n)


def largest(files, base):
    size, path = max(((len(read(f).splitlines()), f) for f in files), default=(0, ""))
    return f"`{os.path.relpath(path, base)}` ({number(size)})" if path else "–"


def generate():
    links = {n: links_in(os.path.join(ROOT, "engine", n)) for n in MODULES}
    used_by = {n: 0 for n in MODULES}
    for n in MODULES:
        for d in links[n]:
            if d in used_by:
                used_by[d] += 1

    rows = []
    for n, (task, layer) in MODULES.items():
        directory = os.path.join(ROOT, "engine", n)
        files = sources(directory)
        slang = line_count(glob.glob(os.path.join(directory, "**", "*.slang"), recursive=True))
        cs = line_count(glob.glob(os.path.join(directory, "**", "*.cs"), recursive=True))
        rows.append((line_count(files), n, task, layer, files, slang, cs, directory))
    rows.sort(key=lambda r: (-r[0], r[1]))

    out = []
    total_cpp = total_slang = total_cs = total_tests = 0
    out.append("### Module der Engine")
    out.append("")
    out.append(
        "| Modul | Aufgabe | Schicht | Hängt ab von | Genutzt von | C++ (Dateien) | Slang / C# | Tests | Größte Datei |"
    )
    out.append("| --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    for cpp, n, task, layer, files, slang, cs, directory in rows:
        d = links[n]
        shown = [x for x in d if x not in EVERYWHERE]
        dep_text = ", ".join(f"`{x}`" + ("¹" if d[x] == "PRIVATE" else "") for x in shown) or "–"
        other = " / ".join(x for x in (number(slang) if slang else "", f"{number(cs)} C#" if cs else "") if x)
        tests = tests_in(n)
        total_cpp += cpp
        total_slang += slang
        total_cs += cs
        total_tests += tests
        out.append(
            f"| [`ngine.{n}`]({n}.md) | {task} | {layer} | {dep_text} | {used_by[n]} | {number(cpp)} ({len(files)}) "
            f"| {other or '–'} | {tests} | {largest(files, directory)} |"
        )
    out.append("")
    out.append(
        "¹ nur privat gebunden (nicht Teil der Schnittstelle). „Genutzt von“ zählt Module der Engine, "
        "nicht die Apps. `core` und `profile` nutzt fast jedes Modul; sie fehlen in der Spalte."
    )
    out.append("")
    out.append("### Apps")
    out.append("")
    out.append("| Ordner | Aufgabe | C++ (Dateien) | C# | Tests | Größte Datei |")
    out.append("| --- | --- | --- | --- | --- | --- |")
    for n, (task, test_dir) in APPS.items():
        directory = os.path.join(ROOT, "apps", n)
        files = sources(directory)
        cpp = line_count(files)
        cs = line_count(glob.glob(os.path.join(directory, "**", "*.cs"), recursive=True))
        tests = tests_in(test_dir) if test_dir else 0
        total_cpp += cpp
        total_cs += cs
        total_tests += tests
        out.append(
            f"| [`apps/{n}`](apps.md) | {task} | {number(cpp)} ({len(files)}) | {number(cs) if cs else '–'} | {tests} "
            f"| {largest(files, directory)} |"
        )
    out.append("")
    all_tests = sum(
        len(re.findall(r"^\s*TEST_CASE\(", read(f), re.M))
        for f in glob.glob(os.path.join(ROOT, "tests", "**", "*.cpp"), recursive=True)
    )
    out.append(
        f"**Summe:** {number(total_cpp)} Zeilen C++, {number(total_slang)} Zeilen Slang, "
        f"{number(total_cs)} Zeilen C#, {number(all_tests)} Testfälle."
    )
    out.append("")

    all_files = sources(os.path.join(ROOT, "engine")) + sources(os.path.join(ROOT, "apps"))
    biggest = sorted(((len(read(f).splitlines()), os.path.relpath(f, ROOT)) for f in all_files), reverse=True)[:10]
    out.append("### Größte Dateien")
    out.append("")
    out.append("| Datei | Zeilen |")
    out.append("| --- | --- |")
    for size, path in biggest:
        out.append(f"| `{path}` | {number(size)} |")
    out.append("")

    out.append("### Abhängigkeiten")
    out.append("")
    out.append(
        "Direkte Abhängigkeiten aus CMake, ohne `core` und `profile`. Die Gruppen sind die Schichten "
        "aus der [Architektur](../architecture.md#schichten), von unten nach oben. Ein roter Pfeil "
        "zeigt von einer niedrigeren Schicht auf eine höhere; die CI lässt keinen zu."
    )
    out.append("")
    out.append("```mermaid")
    out.append("flowchart BT")
    rank = {layer: i for i, layer in enumerate(LAYERS)}
    for layer in LAYERS:
        out.append(f'    subgraph {layer.replace(" ", "_")}["{layer}"]')
        for n, (_, l) in sorted(MODULES.items()):
            if l == layer and n not in EVERYWHERE:
                out.append(f"        {n}")
        out.append("    end")
    edges = []
    for n in sorted(MODULES):
        if n in EVERYWHERE:
            continue
        for d in sorted(links[n]):
            if d in EVERYWHERE or d not in MODULES:
                continue
            edges.append((n, d, rank[MODULES[d][1]] > rank[MODULES[n][1]]))
    for n, d, _ in edges:
        out.append(f"    {n} --> {d}")
    upward = [i for i, (_, _, up) in enumerate(edges) if up]
    if upward:
        out.append(f"    linkStyle {','.join(map(str, upward))} stroke:#d33,stroke-width:2px")
    out.append("```")
    out.append("")
    if upward:
        out.append(
            "Nach oben zeigen: "
            + ", ".join(f"`{edges[i][0]}` → `{edges[i][1]}`" for i in upward)
            + "."
        )
        out.append("")
    return "\n".join(out)


# Ordner unter engine/, die kein Modul sind: Objektdatei ohne Schnittstelle (ADR 0067).
NOT_MODULES = {"cpu_check"}


def structure_errors():
    """Module unter engine/ ohne Eintrag in MODULES und Module ohne Seite unter docs/modules/."""
    errors = []
    found = sorted(
        os.path.basename(os.path.dirname(cm))
        for cm in glob.glob(os.path.join(ROOT, "engine", "*", "CMakeLists.txt"))
    )
    errors += [f"engine/{n}/ is missing in MODULES in tools/module_map/generate.py" for n in found
               if n not in MODULES and n not in NOT_MODULES]
    pages = list(MODULES) + ["apps"]
    errors += [
        f"Page docs/modules/{p}.md is missing"
        for p in pages
        if not os.path.exists(os.path.join(os.path.dirname(DOC), f"{p}.md"))
    ]
    return errors


def dependency_errors(links, imports, layer_of):
    """Pfeile nach oben, Zyklen und Unterschiede zwischen Importen und CMake.

    links: Modul -> Module aus CMake, imports: Modul -> {Modul: Datei}, layer_of: Modul -> Schicht.
    """
    errors = []
    rank = {layer: i for i, layer in enumerate(LAYERS)}
    graph = {n: set(links[n]) | set(imports[n]) for n in layer_of}
    for n in sorted(graph):
        cmake = f"engine/{n}/CMakeLists.txt"
        for d in sorted(graph[n]):
            where = imports[n].get(d, cmake)
            if d not in layer_of:
                errors.append(f"{where}: ngine.{d} is not a module of the engine")
            elif rank[layer_of[d]] > rank[layer_of[n]]:
                errors.append(f"{where}: {n} ({layer_of[n]}) must not use {d} from the higher layer {layer_of[d]}")
            elif d not in links[n]:
                errors.append(f"{where}: imports ngine.{d}, but {cmake} does not link ngine::{d}")
            elif d not in imports[n]:
                errors.append(f"{cmake}: links ngine::{d}, but nothing in engine/{n}/ imports ngine.{d}")
    try:
        graphlib.TopologicalSorter(graph).prepare()
    except graphlib.CycleError as error:
        errors.append("Modules depend on each other: " + " -> ".join(reversed(error.args[1])))
    return errors


def main():
    folders = {n: os.path.join(ROOT, "engine", n) for n in MODULES}
    errors = structure_errors() + dependency_errors(
        {n: links_in(folder) for n, folder in folders.items()},
        {n: imports_in(folder) for n, folder in folders.items()},
        {n: layer for n, (_, layer) in MODULES.items()},
    )
    for error in errors:
        print(error)
    if errors:
        return 1
    if "--structure" in sys.argv[1:]:
        return 0
    text = read(DOC)
    start = text.index(BEGIN) + len(BEGIN)
    end = text.index(END)
    updated = text[:start] + "\n" + generate() + "\n" + text[end:]
    if "--check" in sys.argv[1:]:
        if updated != text:
            print("docs/modules/README.md is outdated: python3 tools/module_map/generate.py")
            return 1
        return 0
    with open(DOC, "w", encoding="utf-8") as f:
        f.write(updated)
    return 0


if __name__ == "__main__":
    sys.exit(main())
