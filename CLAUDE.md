# NGine

NGine (Arbeitstitel) ist eine 3D-Engine in C++23 mit Vulkan, glattem Voxel-Terrain, C#-Scripting,
eigenem Editor und Multiplayer. Lernprojekt und Grundlage für ein Survival-RPG mit Horror-Elementen.
Diese Datei ist der Index: Arbeitsweise, Bauen, Regeln in Kurzform, wo was steht. Verbindlich ist
[`docs/`](docs/README.md).

## Arbeitsweise

Wir arbeiten nach den Prinzipien der ingenieursmäßigen Softwareentwicklung, auch alle Agenten:
Anforderungen und Ziele messbar festlegen, bevor gebaut wird; Entscheidungen mit Messung, Quelle
oder Begründung belegen und schwer umkehrbare als ADR festhalten; Entwurf vor Umsetzung, mit klaren
Verantwortungen, schmalen Schnittstellen und geringer Kopplung; jede Änderung verifizieren (Tests,
Messung vorher und nachher) und nachvollziehbar machen (Befund, Maßnahme, Nachweis). SOLID, DRY und
KISS mit Augenmaß: als Mittel für änderbaren, prüfbaren Code, in heißen Pfaden gehen Datenlayout und
Messung vor ([process.md](docs/process.md#grundsätze)).

## Wo was steht

| Frage | Ort |
| --- | --- |
| Ziel, aktueller Stand, nächste Iteration | [vision.md](docs/vision.md), [roadmap.md](docs/roadmap.md), [iterations/](docs/iterations/README.md) |
| Ablauf einer Iteration, Definition of Done | [process.md](docs/process.md) |
| Werkzeugkasten für Reviews und Refactoring; wer einen Agenten startet, gibt ihm die Anker seiner Rolle mit | [review-methods.md](docs/review-methods.md) |
| Features mit ID und Status, bekannte Schulden | [features.md](docs/features.md), [tech-debt.md](docs/tech-debt.md) |
| Schichten, Regeln, Verzeichnisse | [architecture.md](docs/architecture.md) |
| Ein Modul im Detail (Schnittstelle, Threading, Fallstricke, Entwurf) | `docs/modules/<system>.md`, Landkarte in [modules/README.md](docs/modules/README.md) |
| Warum etwas so ist | [ADRs](docs/adr/README.md) |
| Fremdbibliotheken, Einrichten der Rechner | [third-party.md](docs/third-party.md), [setup.md](docs/setup.md) |

## Karte der Module

Von unten nach oben. Jeder Name ist das Modul `ngine.<name>` in `engine/<name>/` (CMake-Ziel
`ngine_<name>`, Alias `ngine::<name>`, ruft `ngine_set_compiler_options()` aus `cmake/` auf) mit
Tests in `tests/<name>/` (Catch2) und Seite `docs/modules/<name>.md`.

- **Core:** `core`, `math`, `memory`, `jobs`, `profile`, `reflect`, `serialize`
- **Plattform und RHI:** `platform`, `input`, `filesystem`, `rhi` (Backend `rhi_vulkan`), `shaders`,
  `shader_compiler`
- **Daten:** `asset`, `meshlet`, `voxel`
- **Welt:** `world`, `terrain`, `scene`
- **Laufzeit:** `render`, `physics`, `audio`, `animation`, `net`, `replication`
- **Spielrahmen:** `script`, `game` (Spielwelt ohne GPU, Server, Client, Spielfigur)
- **Werkzeuge:** `edit`, `editor_ui`, `cook`
- **Anwendungen** ([apps.md](docs/modules/apps.md)): `apps/sandbox`, `apps/editor`, `apps/cook`,
  `apps/benchmark`, `apps/common` (Inhalt der Sandbox, Szene mit Renderer, gemeinsam für alle)

## Dokumentation (Docs as Code)

- Doku ändert sich im selben PR wie der Code. Iterationen nach [process.md](docs/process.md) mit
  Plan und Review unter `docs/iterations/`. Laufen mehrere Threads gleichzeitig, gelten die
  [Regeln dafür](docs/process.md#parallel-arbeiten): eigenes Gebiet, zentrale Listen erst im letzten PR.
- Feature fertig oder neu → Status und ID in [features.md](docs/features.md).
- Geänderte Schnittstelle → Seite des Moduls; neues Modul auch in
  [architecture.md](docs/architecture.md) und `MODULES` in `tools/module_map/generate.py`.
  Landkarte neu erzeugen: `python3 tools/module_map/generate.py`.
- Neue oder ersetzte Bibliothek → [third-party.md](docs/third-party.md).
- Schwer umkehrbare Entscheidung → neues ADR (Vorlage `docs/adr/template.md`) und Eintrag in der
  Liste.
- Diagramme als Mermaid. Vor dem PR: `python3 tools/docs/check_links.py`.

## Bauen und testen

Voraussetzungen: CMake 3.28 oder neuer, Ninja, `VCPKG_ROOT` zeigt auf vcpkg (Version wie
`builtin-baseline` in `vcpkg.json`). Apt-Pakete stehen in der README, alles Weitere in
[setup.md](docs/setup.md).

- Linux: Baseline Ubuntu 24.04, alles aus dessen Paketquellen (ADR 0017): Clang 20 (`clang-tools-20`
  für `clang-scan-deps`, `libstdc++-14-dev`), CMake 3.28. Clang 18 kann `std::expected` aus
  libstdc++ nicht übersetzen. Code darf nichts brauchen, was diese Baseline nicht kann. Die CI baut
  zusätzlich mit dem neuesten stabilen Clang (Release, mit Tests) als Frühwarnung.
- Windows: MSVC (Visual Studio 2022 oder neuer) aus einer Developer-Konsole. GCC geht nur mit angepasstem
  Port von Jolt (ADR 0067).
- Alles baut mit x86-64-v3 (AVX2). Ein neues Programm ruft in seinem CMakeLists.txt
  `ngine_check_cpu_at_start()` auf, damit es auf einer alten CPU mit einer Meldung endet.

```sh
cmake --preset linux-clang-debug        # bzw. windows-msvc-debug
cmake --build --preset linux-clang-debug
ctest --preset linux-clang-debug --parallel 4
./build/linux-clang-debug/apps/sandbox/ngine_sandbox --headless
```

- Benchmark: `ngine_benchmark` aus `linux-clang-release` bzw. `windows-msvc-release` (`--list`,
  `--preset "1080p High"`, `--compare vorher.json nachher.json`); Szenen und Vorgaben in
  `assets/benchmark/`. Server mit Bots: `--server all`; Spielen als Host mit Skripten: `--host all`;
  einzelne CPU-Funktionen: `ngine_bench` (Catch2, nicht in `ctest`). Vorher `ngine_cook` ausführen. Paket ohne Entwicklungsumgebung:
  Presets `linux-clang-benchmark` und `windows-msvc-benchmark` oder Artefakt der CI. Einzelheiten in
  [apps.md](docs/modules/apps.md#benchmark-r72).
- ThreadSanitizer: Preset `linux-clang-tsan`, Tests
  `[jobs],[memory],[profile],[world],[terrain],[scene],[voxel],[physics],[audio],[animation],[asset]~[gpu],[cook],[game]~[net]`.
- AddressSanitizer und UBSan: Preset `linux-clang-asan` (Tests ohne GPU), auf demselben Build
  Fuzzing (`tools/fuzz/run.sh`) und clang-tidy (`tools/analysis/clang_tidy.sh`; ein Fund in
  einer geänderten Zeile bricht den PR, Fehlalarm mit `NOLINTNEXTLINE(prüfung)` und Grund);
  Abdeckung mit Preset `linux-clang-coverage`. Befehle in [setup.md](docs/setup.md).
- `[net]` nur über localhost mit zufälligen Ports. `[gpu]` in der CI über lavapipe, ohne
  Vulkan-Treiber übersprungen.
- Vulkan: Pflicht 1.3 mit Bindless; Mesh Shader und Raytracing sind optionale Stufen
  (`Capabilities::features`). Wer eine Stufe nutzt, baut einen Rückfallpfad und testet ihn mit
  `disabled_features` bzw. `ngine_sandbox --baseline`.
- `NGINE_WITH_WINDOW=OFF` baut ohne SDL3. C# braucht das .NET-SDK 10 (`dotnet-sdk-10.0`); ohne
  SDK schaltet sich `NGINE_WITH_DOTNET` ab und `[script]` wird übersprungen (in der CI mit
  `NGINE_REQUIRE_DOTNET` nicht).
- Shader sind Slang und werden beim Bauen mit `slangc` zu SPIR-V (`ngine_compile_shader()` in
  `cmake/NgineShaders.cmake`).

## Konventionen

- C++23, eigener Code als C++-Module: `ngine.<system>`, Partitionen `ngine.<system>:<teil>`; die
  primäre Schnittstelle exportiert alle Partitionen, interne Partitionen ohne `export`.
- Header nur im globalen Modulfragment (`module;` …). Kein `import std;`, bis alle Zielcompiler es
  zuverlässig können. Schwere Header (z. B. `<mutex>`, `<thread>`) nicht in Schnittstellen viel
  importierter Module, sondern hinter einem Pimpl: MSVC bricht sonst beim Import ab (R2.1).
- Eigene Header nur, wo Module nicht reichen: `<ngine/profile.hpp>` mit den Profiling-Makros
  (ADR 0016) und im Vulkan-Backend `vk.hpp` mit den Includes von volk und VMA. Beide ohne Code.
- Komponenten sind Structs, in der Reflection registriert (`types.add<T>("T").field(...)`,
  ADR 0018). Systeme ändern nur ihre Komponenten; Strukturänderungen kommen nach `Schedule::run()`.
- Fremdbibliotheken nur hinter einer Engine-Schnittstelle, im Adapter; sonst kennt sie kein Code.
- Aktuelle Versionen von Werkzeugen und Bibliotheken (Compiler, CMake, vcpkg-Baseline, GitHub
  Actions), wenn nichts dagegen spricht; Gründe für ältere Versionen ins ADR.
- Linux ist Hauptplattform, Windows baut immer mit. Plattformcode nur in Plattform-Adaptern.
- Namen: Typen `PascalCase`, Funktionen, Variablen und Konstanten `snake_case`, Namespaces klein
  (`ngine::log`). Zahlentypen aus `ngine.core:types` (`u32`, `f32`, …).
- Fachsprache im Code ist Englisch: Bezeichner, Dateien, Ordner, Assets, Schalter und ihre Werte, Log
  und Fehlermeldungen, Testnamen, Oberfläche, CI. Deutsch sind `docs/`, Commits und PRs; Kommentare in
  einer der beiden Sprachen.
- Arbeit, auf die kein Bild wartet, startet `run_background()` statt `run()` (ADR 0066), in Stücken von
  wenigen Millisekunden. Objekte, die einem Thread gehören, prüfen das mit `ThreadOwner`.
- Keine nackten `new`/`delete`; Besitz über `std::unique_ptr`/`std::shared_ptr` oder Handles.
- Keine Warnungen (CI mit `NGINE_WARNINGS_AS_ERRORS=ON`). Formatierung mit `.clang-format`.
- Testnamen (`TEST_CASE`) nur ASCII: ctest gibt sie unter Windows sonst falsch kodiert weiter.
- Rauschen und Generator in `ngine.voxel` sind bitgleich auf allen Plattformen (ADR 0039): nur
  `f64` mit `+ − × ÷` und `sqrt`, keine anderen Funktionen aus `<cmath>`, keine FMA. Ändert sich
  das Ergebnis absichtlich, ändert sich die Prüfsumme in `tests/voxel/generator_tests.cpp` mit.
- Jede Änderung mit Tests, soweit ohne GPU testbar. Die Engine startet ohne Fenster und GPU
  (`--headless`), weil der dedizierte Server so läuft.
- `assets/`: jede Quelle mit `.meta`-Datei (Asset-ID, ADR 0033); sie gehört ins Repository und
  wandert beim Verschieben mit.
