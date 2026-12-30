# Architektur

NGine ist in Schichten gebaut. Jede Schicht darf nur Schichten unter sich benutzen, nie umgekehrt.
Jedes System ist ein C++-Modul (`ngine.<system>`) mit eigenem CMake-Ziel (`ngine::<system>`).

## Schichten

```mermaid
flowchart TB
    Apps["Anwendungen<br/>Spiel, Sandbox, Editor, Benchmark, Kochen"]
    Tools["Werkzeuge<br/>edit, editor_ui, cook"]
    Frame["Spielrahmen<br/>script, game"]
    Runtime["Laufzeit<br/>render, physics, audio, animation, net, replication"]
    World["Welt<br/>world (ECS), terrain, scene"]
    Data["Daten<br/>meshlet, asset, voxel"]
    Plat["Plattform und RHI<br/>platform, input, filesystem, rhi, shaders, shader_compiler"]
    Core["Core<br/>core, math, memory, jobs, profile, reflect, serialize"]
    Apps --> Tools --> Frame --> Runtime --> World --> Data --> Plat --> Core
```

Die Pfeile zeigen „darf benutzen“, auch über mehrere Schichten hinweg. Innerhalb einer Schicht sind
Importe ohne Zyklus erlaubt, z. B. `replication` → `net` oder `scene` → `terrain` → `world`
([ADR 0064](adr/0064-layers-and-module-cut.md)).

**Stand:** Das Bild ist das Ziel aus [R7.3](iterations/R7.3-architecture-review.md#zielbild), und die Module stehen
seit dem Umzug so im Code.

## Module

Jedes System hat eine eigene Seite unter [`docs/modules/`](modules/README.md) mit Aufgabe,
Schnittstelle, Abhängigkeiten, Threading, Fallstricken, Entwurf im Detail und Verlauf. Die
[Landkarte](modules/README.md) daneben ist aus dem Code erzeugt: Größe, Tests und die Abhängigkeiten,
wie sie heute sind.

| Schicht | Module |
| --- | --- |
| Anwendungen | [Sandbox, Editor, `ngine_cook`, Benchmark und gemeinsamer Code](modules/apps.md) |
| Werkzeuge | [`ngine.edit`](modules/edit.md), [`ngine.editor_ui`](modules/editor_ui.md), [`ngine.cook`](modules/cook.md) |
| Spielrahmen | [`ngine.script`](modules/script.md), [`ngine.game`](modules/game.md): Spielwelt, Server, Client, Vorhersage, Spielfigur, ohne Renderer |
| Laufzeit | [`ngine.render`](modules/render.md), [`ngine.physics`](modules/physics.md), [`ngine.audio`](modules/audio.md), [`ngine.animation`](modules/animation.md), [`ngine.net`](modules/net.md), [`ngine.replication`](modules/replication.md) |
| Welt | [`ngine.world`](modules/world.md): ECS, Transforms, Simulation; [`ngine.terrain`](modules/terrain.md): Terrain, Vegetation; [`ngine.scene`](modules/scene.md): Szenen, Prefabs und was sie zeigen (Netze, Lichter, Partikel, Tageszeit) |
| Daten | [`ngine.asset`](modules/asset.md), [`ngine.meshlet`](modules/meshlet.md), [`ngine.voxel`](modules/voxel.md) |
| Plattform und RHI | [`ngine.platform`](modules/platform.md), [`ngine.input`](modules/input.md), [`ngine.filesystem`](modules/filesystem.md), [`ngine.rhi`](modules/rhi.md), [`ngine.shaders`](modules/shaders.md), [`ngine.shader_compiler`](modules/shader_compiler.md) |
| Core | [`ngine.core`](modules/core.md), [`ngine.math`](modules/math.md), [`ngine.memory`](modules/memory.md), [`ngine.jobs`](modules/jobs.md), [`ngine.profile`](modules/profile.md), [`ngine.reflect`](modules/reflect.md), [`ngine.serialize`](modules/serialize.md) |

Plattform und RHI kennen sich nicht. Sandbox und Editor verbinden sie: Sie übergeben der RHI eine
`SurfaceDesc`, deren Funktionen das Fenster bereitstellt ([ADR 0013](adr/0013-rhi-design.md)).
Ebenso kennen sich Plattform und Editor-UI nicht; der Editor übersetzt Ereignisse des Fensters in
Eingaben der UI (`apps/editor/input.cppm`).

## Regeln

- **Abhängigkeiten nur nach unten.** Ein Modul darf kein Modul einer höheren Schicht importieren, und
  `target_link_libraries` nennt genau die Module, die der Code importiert. Die CI prüft beides mit
  `python3 tools/module_map/generate.py --structure`.
- **Fremdbibliotheken nur in Adaptern** ([ADR 0009](adr/0009-third-party-behind-interfaces.md)). Ein
  Adapter bindet die Bibliothek im globalen Modulfragment ein und exportiert nur Engine-Typen.
- **Headless zuerst.** Alles unterhalb des Renderings muss ohne Fenster und GPU laufen, weil der
  dedizierte Server so startet ([ADR 0007](adr/0007-server-authoritative-multiplayer.md)).
- **Daten im ECS.** Spielzustand lebt in ECS-Komponenten, damit Speichern, Netzwerk und Editor ihn
  einheitlich behandeln ([ADR 0003](adr/0003-ecs-flecs.md)).
- **Plattformcode nur in der Plattformschicht.** Keine `#ifdef _WIN32` außerhalb von Adaptern.
- **Große Module teilen.** Was nur das Modul selbst braucht, steht in internen Partitionen
  (`module ngine.<system>:<teil>;` ohne `export`). CMake führt sie in einem privaten
  `CXX_MODULES`-File-Set; außerhalb des Moduls sind sie unsichtbar. Eine Datei soll eine Aufgabe haben.
- **Fehler sichtbar machen.** An Grenzen zu Dateien, Netz und GPU geben Funktionen `std::expected` mit
  einem Text zurück, und der Aufrufer behandelt oder meldet ihn. Fehler im Programm fängt `verify()`.
- **Ein Wert, eine Stelle.** Jede Einstellung steht in einem Struct, feste Grenzen in einer Konstante, die
  auch der Shader bekommt.

## Ein Bild und seine Threads

```mermaid
flowchart LR
    in["Eingaben,<br/>Netz empfangen"] --> fixed["Feste Schritte (60 Hz)<br/>Skripte, Steuerung,<br/>Physik"]
    fixed --> frame["Systeme je Bild<br/>Skripte, Animation"]
    frame --> tf["Lagen<br/>Interpolation,<br/>update_transforms()"]
    tf --> terrain["Terrain<br/>Streaming"]
    terrain --> out["Zeichnen, Klang<br/>bzw. Schnappschuss"]
```

- **Der Hauptthread besitzt** Welt, GPU-Gerät, Ressourcen und Transport. Teure Schleifen verteilt er auf Jobs
  und wartet, bevor es weitergeht. Kein Job hält eine Referenz in die Welt über das Ende seiner Phase hinaus.
- **Hintergrundarbeit** (Meshing, Laden, Backen) läuft in Jobs mit eigener Schlange und liefert ein fertiges
  Ergebnis, das der Hauptthread übernimmt. Kein Bild wartet darauf
  ([ADR 0066](adr/0066-background-jobs.md)). Wartet ein Bild oder Tick doch darauf, etwa der
  dedizierte Server aufs Terrain, ist es Arbeit am Bild.
- **Simulation und Zeichnen gehören zum selben Bild.** Beides gleichzeitig zu rechnen, kostet ein Bild Latenz
  und eine Kopie der Welt; bei 1,1 ms auf dem Hauptthread gibt es dafür keinen Anlass.
- **Unverändertes kostet nichts.** Die Welt sagt je Tabelle, was sich geändert hat; Renderer, Physik und
  Replikation rechnen nur damit (kommt ab R7.5).
- **Speicher:** Die Zahl der Anforderungen auf dem Heap je Bild wächst nicht mit der Zahl der Entities.
- **Vorhersage:** Was der Client vorhersagt, steht einmal in C++ und läuft auf Server und Client gleich; C#
  stellt es ein ([ADR 0065](adr/0065-predicted-actions-in-cpp.md), kommt mit R7.10).

## Qualitätsziele

Woran wir Entwurf und Umbauten messen. Leistung gilt auf dem Referenz-PC (RTX 3060 Ti, i7-11700F, 16 GB) im
Release-Build; Ist-Werte vom 25.12.2026 (`66c4e4a`, [R7.2](iterations/R7.2-benchmark.md)). Bei drei Werten:
Höhle, Nacht, Tal.

| ID | Szenario | Ziel | Ist | Weg |
| --- | --- | --- | --- | --- |
| Q1 | Benchmark, 1080p High | Mittel unter 8 ms, 1 % Low über 100 FPS | 11,8 / 12,4 / 10,4 ms; 70 / 68 / 82 FPS | R7.6 |
| Q2 | Benchmark, 1080p Ultra | 1 % Low mindestens 60 FPS | 45 / 46 / 52 FPS | R7.6 |
| Q3 | Benchmark, 1440p High hochskaliert | Mittel unter 8 ms | 10,7 / 11,2 / 9,6 ms | R7.6 |
| Q4 | Benchmark, Hauptthread | unter 4 ms, kein Bild über 33 ms | 1,1 ms; längstes Bild 21,7 ms | erreicht |
| Q5 | Spielen als Host mit Skripten, Klang und Netz | Hauptthread unter 4 ms | auf dem Referenz-PC noch nicht gemessen; [Notebook](iterations/R7.3-architecture-review.md#umzug): Median 2,9 bis 3,3 ms, 99 % unter 6,2 bis 8,0 ms | R7.9 |
| Q6 | Je eine Last: 100 000 Objekte; 5 000 bewegte Körper; 500 Figuren; 60 Eingriffe ins Terrain je Sekunde; 1 024 Lichter | Bild unter 16,6 ms, Hauptthread unter 4 ms | 16,4 / 14,9; 14,9 / 14,9; 10,8 / 6,3; 11,2 / 5,6; bis 256 Lichter 7,4 / 0,7 ms | R7.5 bis R7.8 |
| Q7 | 75 000 Bäume und Büsche im Bild | Bild unter 16,6 ms | 29,6 ms | R7.6 |
| Q8 | 4 km Sichtweite | Bild unter 8 ms | 6,3 ms | erreicht |
| Q9 | Server mit 64 Spielern | 99 % der Ticks unter 16,7 ms, keiner über 33 ms | 25,6 ms; längster 59 ms | R7.7 |
| Q10 | Szene aus dem Cache laden | unter 3 s | 2,3 s | erreicht |
| Q11 | Neues Spiel mit Fenster, Host und Client | Start und Ablauf unter 200 Zeilen, nichts aus der Sandbox | Rahmen in `ngine.game`, Inhalt kommt als `GameContent`; Zeilen noch nicht gezählt | Prototyp |
| Q12 | Neue Eigenschaft der Bewegung, z. B. langsamer unter Last | Änderung nur in C#, höchstens eine Korrektur der Vorhersage je Änderung | Tempo so möglich, Graben nicht | R7.10 |
| Q13 | Änderung an der Schnittstelle der Szenen | unter 200 Übersetzungseinheiten neu | 191 von 531 | erreicht |
| Q14 | Defekte Datei in einem Spielstand | Alles andere bleibt erhalten, auch nach dem Speichern | erfüllt für Terrain (Test zu F1); Spielstände gibt es noch nicht | erreicht, dann mit TD-121 |
| Q15 | Beitritt an einer beliebig umgegrabenen Stelle | Spieler steht nach höchstens 10 s in der Welt | hängt nicht mehr (Test zu F2); rund 2 MB/s, gerechnet. Zeit nicht gemessen | R7.10 |

## Verzeichnisse

| Pfad | Inhalt |
| --- | --- |
| `engine/<system>/` | Ein Engine-System |
| `engine/cpu_check/` | Prüfung der CPU vor allem anderen, kein Modul ([ADR 0067](adr/0067-x86-64-v3-baseline.md)) |
| `apps/sandbox/` | Testanwendung, an der jede Iteration sichtbar wird ([Anwendungen](modules/apps.md)) |
| `apps/editor/` | Editor ab R2.1 ([Anwendungen](modules/apps.md)) |
| `apps/common/` | Gemeinsamer Code von Sandbox, Editor und Benchmark: Inhalt der Sandbox, Szene mit Renderer, Bots, Kommandozeile ([Anwendungen](modules/apps.md)) |
| `apps/cook/` | Werkzeug `ngine_cook` zum Kochen der Assets |
| `apps/benchmark/` | Benchmark `ngine_benchmark` und Mikrobenchmarks `ngine_bench` als eigenständige Programme, Bibliothek `ngine_benchmark_core` ohne GPU ([Anwendungen](modules/apps.md)) |
| `tests/<system>/` | Catch2-Tests, gespiegelt zur Engine |
| `cmake/` | Gemeinsame CMake-Funktionen |
| `tools/` | Hilfsprogramme, z. B. `tools/module_map/generate.py` für die [Landkarte](modules/README.md) |
| `docs/` | Diese Dokumentation, eine Seite je Modul unter `docs/modules/` |

## Kamerarelatives Zeichnen

Weltpositionen sind 64 Bit ([ADR 0012](adr/0012-64bit-world-coordinates.md)); die GPU rechnet in
32 Bit. Die Grenze liegt in `math::Affine::relative_to(kamera)`: Die Differenz zwischen Objekt und
Kamera entsteht in 64 Bit, erst das kleine Ergebnis wird gerundet. Die Blickmatrix enthält nur die
Drehung der Kamera.

```mermaid
flowchart LR
    t["Transform<br/>DVec3, Quat, Vec3"] --> u["update_transforms()"]
    u --> w["WorldTransform<br/>Mat3 + DVec3"]
    w --> r["relative_to(Kamera)<br/>Differenz in 64 Bit"]
    cam["Kamera<br/>DVec3, Quat"] --> r
    r --> m["Mat4 in 32 Bit<br/>für die GPU"]
```
