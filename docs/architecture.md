# Architektur

NGine ist in Schichten gebaut. Jede Schicht darf nur Schichten unter sich benutzen, nie umgekehrt.
Jedes System ist ein C++-Modul (`ngine.<system>`) mit eigenem CMake-Ziel (`ngine::<system>`).

## Schichten

```mermaid
flowchart TB
    Game["Spiel<br/>Gameplay-Code in C++ und C#"]
    Tools["Werkzeuge<br/>Editor, Asset-Pipeline"]
    World["Welt<br/>ECS, Szene, Voxel-Terrain, Scripting"]
    Runtime["Laufzeit-Systeme<br/>Rendering, Physik, Audio, Animation, Netzwerk"]
    Res["Ressourcen<br/>Ressourcen-Manager, Streaming"]
    Core["Core<br/>Typen, Log, Speicher, Jobs, Reflection"]
    Plat["Plattform und RHI<br/>Fenster, Eingabe, Dateien, Vulkan"]
    Game --> Tools --> World --> Runtime --> Res --> Core --> Plat
```

Die Pfeile zeigen „darf benutzen“. Die Werkzeuge stehen über der Welt, weil der Editor die Welt
bearbeitet; das Spiel nutzt die Werkzeuge nur im Editor-Build.

## Module

Jedes System hat eine eigene Seite unter [`docs/modules/`](modules/README.md) mit Aufgabe,
Schnittstelle, Abhängigkeiten, Threading, Fallstricken, Entwurf im Detail und Verlauf. Die
[Landkarte](modules/README.md) daneben ist aus dem Code erzeugt: Größe, Tests und die Abhängigkeiten,
wie sie heute sind.

| Schicht | Module |
| --- | --- |
| Werkzeuge | [`ngine.edit`](modules/edit.md), [`ngine.editor_ui`](modules/editor_ui.md), [`ngine.cook`](modules/cook.md) |
| Welt | [`ngine.world`](modules/world.md), [`ngine.voxel`](modules/voxel.md), [`ngine.script`](modules/script.md) |
| Laufzeit-Systeme | [`ngine.render`](modules/render.md), [`ngine.physics`](modules/physics.md), [`ngine.audio`](modules/audio.md), [`ngine.animation`](modules/animation.md), [`ngine.net`](modules/net.md), [`ngine.replication`](modules/replication.md) |
| Ressourcen | [`ngine.asset`](modules/asset.md), [`ngine.meshlet`](modules/meshlet.md) |
| Core | [`ngine.core`](modules/core.md), [`ngine.math`](modules/math.md), [`ngine.memory`](modules/memory.md), [`ngine.jobs`](modules/jobs.md), [`ngine.profile`](modules/profile.md), [`ngine.reflect`](modules/reflect.md), [`ngine.serialize`](modules/serialize.md) |
| Plattform und RHI | [`ngine.platform`](modules/platform.md), [`ngine.input`](modules/input.md), [`ngine.filesystem`](modules/filesystem.md), [`ngine.rhi`](modules/rhi.md), [`ngine.shaders`](modules/shaders.md), [`ngine.shader_compiler`](modules/shader_compiler.md) |
| Anwendungen | [Sandbox, Editor, `ngine_cook` und gemeinsamer Code](modules/apps.md) |

Der Code weicht heute an einigen Stellen vom Bild der Schichten ab: Core liegt ganz unten, und
Laufzeit-Systeme wie Renderer, Physik und Animation hängen an der Welt (Auffälligkeiten der
[Landkarte](modules/README.md#auffälligkeiten)). Ob sich der Code oder das Bild ändert, entscheidet
das Architektur-Review in R7.3.

Plattform und RHI kennen sich nicht. Sandbox und Editor verbinden sie: Sie übergeben der RHI eine
`SurfaceDesc`, deren Funktionen das Fenster bereitstellt ([ADR 0013](adr/0013-rhi-design.md)).
Ebenso kennen sich Plattform und Editor-UI nicht; der Editor übersetzt Ereignisse des Fensters in
Eingaben der UI (`apps/editor/input.cppm`).

## Regeln

- **Abhängigkeiten nur nach unten.** Ein Modul darf kein Modul einer höheren Schicht importieren.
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

## Verzeichnisse

| Pfad | Inhalt |
| --- | --- |
| `engine/<system>/` | Ein Engine-System |
| `apps/sandbox/` | Testanwendung, an der jede Iteration sichtbar wird ([Anwendungen](modules/apps.md)) |
| `apps/editor/` | Editor ab R2.1 ([Anwendungen](modules/apps.md)) |
| `apps/common/` | Gemeinsamer Code von Sandbox, Editor und Server: Spielwelt ohne GPU (`app.game_world`), Standardszene, Server und Client, Vorhersage, Spielfigur ([Anwendungen](modules/apps.md)) |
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
