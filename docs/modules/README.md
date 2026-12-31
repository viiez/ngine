# Module

Landkarte der Engine: welche Module es gibt, wofür sie da sind, wovon sie abhängen, wie groß sie
sind und wie viele Tests sie haben. Sie entstand in [R7.1](../iterations/R7.1-inventory-tools-ci.md)
als Ausgangspunkt für das Review in R7. Wie die Schichten gedacht sind, steht in der
[Architektur](../architecture.md); hier steht, wie der Code heute aussieht.

Die Tabellen und der Graph zwischen den Marken sind erzeugt, nicht von Hand gepflegt. Nach einer
Änderung an Modulen, Abhängigkeiten oder Tests neu erzeugen:

```sh
python3 tools/module_map/generate.py
```

<!-- module-map:begin -->
### Module der Engine

| Modul | Aufgabe | Schicht | Hängt ab von | Genutzt von | C++ (Dateien) | Slang / C# | Tests | Größte Datei |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [`ngine.render`](render.md) | Render-Graph und alle Pässe des Renderers | Laufzeit | `math`, `rhi`, `reflect`, `world`, `terrain`, `scene`, `asset`, `meshlet`, `animation`, `jobs`¹, `shaders`¹, `filesystem`¹, `voxel`¹ | 1 | 16 507 (62) | – | 160 | `renderer_detail.cppm` (1 591) |
| [`ngine.voxel`](voxel.md) | Dichtefeld, Surface Nets, Generator, LOD (ohne GPU) | Daten | `math`, `meshlet`, `jobs` | 4 | 5 608 (23) | – | 49 | `surface_nets.cpp` (940) |
| [`ngine.rhi`](rhi.md) | Schnittstelle zur GPU, Vulkan-Backend als `ngine::rhi_vulkan` | Plattform und RHI | – | 4 | 5 198 (19) | – | 29 | `vulkan/device.cpp` (797) |
| [`ngine.replication`](replication.md) | Schnappschüsse, Vorhersage, Terrain übers Netz | Laufzeit | `math`, `reflect`, `world`, `terrain`, `net`, `input`, `serialize` | 1 | 3 934 (16) | – | 33 | `terrain.cpp` (566) |
| [`ngine.asset`](asset.md) | Asset-IDs, Laden von glTF und Texturen, Ressourcen-Manager | Daten | `math`, `meshlet`, `jobs`, `filesystem`¹, `serialize`¹ | 6 | 3 750 (17) | – | 26 | `gltf_fastgltf.cpp` (860) |
| [`ngine.script`](script.md) | C# über hostfxr, Bindungen, Skriptsystem | Spielrahmen | `reflect`, `world`, `terrain`, `input`, `physics`, `math`, `audio`, `animation`, `scene`¹, `serialize`¹, `filesystem`¹, `platform`¹, `voxel`¹ | 1 | 3 715 (17) | 2 511 C# | 17 | `runtime.cpp` (797) |
| [`ngine.game`](game.md) | Rahmen für ein Spiel ohne GPU: Spielwelt, Spielfigur, Server, Client, Vorhersage | Spielrahmen | `math`, `reflect`, `jobs`, `filesystem`, `input`, `asset`, `voxel`, `world`, `terrain`, `scene`, `physics`, `audio`, `animation`, `net`, `replication`, `script` | 0 | 3 688 (29) | – | 19 | `prediction.cpp` (419) |
| [`ngine.physics`](physics.md) | Physik mit Jolt | Laufzeit | `math`, `reflect`, `jobs`, `world`, `terrain` | 2 | 3 534 (9) | – | 28 | `jolt.cppm` (891) |
| [`ngine.edit`](edit.md) | Editor-Logik ohne UI: Dokument, Verlauf, Befehle | Werkzeuge | `math`, `reflect`, `world`, `terrain`, `scene`, `serialize`¹ | 0 | 2 965 (16) | – | 41 | `commands.cpp` (654) |
| [`ngine.scene`](scene.md) | Was eine Szene zeigt (Kamera, Lichter, Tageszeit), Szenen und Prefabs als Datei | Welt | `math`, `reflect`, `serialize`, `asset`, `world`, `terrain`¹, `filesystem`¹ | 4 | 2 905 (9) | – | 29 | `prefab.cpp` (928) |
| [`ngine.audio`](audio.md) | Eigener Mixer, Klänge im Raum (miniaudio) | Laufzeit | `math`, `reflect`, `asset`, `world`, `filesystem`¹, `serialize`¹ | 2 | 2 882 (23) | – | 22 | `mixer.cpp` (454) |
| [`ngine.world`](world.md) | ECS (flecs), Hierarchie, Systeme, Spielschleife | Welt | `math`, `reflect`, `jobs`, `memory`¹ | 10 | 2 292 (12) | – | 34 | `world.cpp` (704) |
| [`ngine.editor_ui`](editor_ui.md) | Editor-UI über Dear ImGui | Werkzeuge | `rhi`, `render`, `shaders`¹ | 0 | 1 953 (11) | – | 9 | `widgets.cpp` (574) |
| [`ngine.animation`](animation.md) | Skelette, Clips, Automat, Skinning | Laufzeit | `math`, `reflect`, `jobs`, `asset`, `world`, `filesystem`¹, `serialize`¹ | 3 | 1 788 (11) | – | 9 | `system.cpp` (378) |
| [`ngine.terrain`](terrain.md) | Voxel-Terrain als Komponente: Streaming, Deltas, Materialien, Vegetation | Welt | `math`, `reflect`, `jobs`, `voxel`, `world`, `filesystem`¹, `serialize`¹ | 8 | 1 642 (7) | – | 11 | `component.cpp` (734) |
| [`ngine.platform`](platform.md) | Fenster und Ereignisse (SDL3), Prozesse, Angaben zur Hardware | Plattform und RHI | – | 2 | 1 478 (11) | – | 11 | `window_sdl.cpp` (425) |
| [`ngine.serialize`](serialize.md) | JSON und Binärformat, auch für reflektierte Typen | Core | `reflect` | 9 | 1 378 (8) | – | 19 | `json_parse.cpp` (371) |
| [`ngine.core`](core.md) | Zahlentypen, Log, Prüfungen, Version, Ereignisse | Core | – | 29 | 1 116 (15) | – | 29 | `log.cpp` (234) |
| [`ngine.jobs`](jobs.md) | Job-System mit Work-Stealing, `TaskGraph`, `parallel_for` | Core | `memory`¹ | 9 | 1 050 (7) | – | 26 | `system.cpp` (448) |
| [`ngine.math`](math.md) | Vektoren, Matrizen, Quaternionen, 64-Bit-Lagen | Core | – | 15 | 1 004 (8) | – | 20 | `vector.cppm` (274) |
| [`ngine.cook`](cook.md) | Kochen von Modellen und Texturen (Asset-Pipeline) | Werkzeuge | `asset`, `jobs`, `math`¹, `meshlet`¹, `filesystem`¹, `terrain`¹ | 0 | 890 (5) | – | 13 | `cooker.cpp` (391) |
| [`ngine.input`](input.md) | Eingabe als Aktionen | Plattform und RHI | `platform`, `reflect`, `filesystem`¹, `serialize`¹ | 3 | 873 (3) | – | 15 | `actions.cpp` (609) |
| [`ngine.filesystem`](filesystem.md) | Dateien atomar lesen und schreiben, Benutzerordner | Plattform und RHI | – | 11 | 829 (7) | – | 20 | `filesystem.cpp` (385) |
| [`ngine.reflect`](reflect.md) | Typinformationen und Registry der Komponenten | Core | – | 13 | 760 (4) | – | 9 | `registry.cpp` (276) |
| [`ngine.shaders`](shaders.md) | Eingebaute Slang-Shader als SPIR-V | Plattform und RHI | `rhi` | 2 | 677 (1) | 7 440 | 0 | `shaders.cppm` (677) |
| [`ngine.profile`](profile.md) | Profiling-Zonen und GPU-Zeitleisten (Tracy), CPU-Zeit je Abschnitt und Bildzeiten für den Benchmark | Core | – | 15 | 582 (8) | – | 12 | `sections.cpp` (121) |
| [`ngine.net`](net.md) | Transport über UDP (GameNetworkingSockets) | Laufzeit | – | 2 | 527 (2) | – | 4 | `transport_gns.cpp` (402) |
| [`ngine.meshlet`](meshlet.md) | Meshlets ohne GPU | Daten | `math` | 4 | 361 (2) | – | 6 | `meshlet.cpp` (281) |
| [`ngine.memory`](memory.md) | Pool für Objekte, Verbuchung von Speicher je Kategorie | Core | – | 2 | 321 (6) | – | 5 | `pool.cppm` (106) |
| [`ngine.shader_compiler`](shader_compiler.md) | Slang zur Laufzeit (Hot Reload) | Plattform und RHI | `rhi`, `filesystem`¹ | 0 | 184 (2) | – | 3 | `compiler.cpp` (144) |

¹ nur privat gebunden (nicht Teil der Schnittstelle). „Genutzt von“ zählt Module der Engine, nicht die Apps. `core` und `profile` nutzt fast jedes Modul; sie fehlen in der Spalte.

### Apps

| Ordner | Aufgabe | C++ (Dateien) | C# | Tests | Größte Datei |
| --- | --- | --- | --- | --- | --- |
| [`apps/benchmark`](apps.md) | Benchmark `ngine_benchmark`: Szenen, Vorgaben, Läufe, Bericht, Vergleich | 6 558 (28) | – | 51 | `report.cppm` (1 113) |
| [`apps/common`](apps.md) | Gemeinsamer Code der Anwendungen: Inhalt der Sandbox, Szene mit Renderer, Bots | 2 713 (11) | – | 12 | `model_scene.cppm` (973) |
| [`apps/cook`](apps.md) | Kommandozeile `ngine_cook` | 84 (1) | – | 0 | `main.cpp` (84) |
| [`apps/editor`](apps.md) | Editor | 4 421 (16) | – | 0 | `main.cpp` (983) |
| [`apps/sandbox`](apps.md) | Testanwendung | 3 451 (13) | 48 | 0 | `options.cppm` (525) |

**Summe:** 91 618 Zeilen C++, 7 440 Zeilen Slang, 2 559 Zeilen C#, 771 Testfälle.

### Größte Dateien

| Datei | Zeilen |
| --- | --- |
| `engine/render/renderer_detail.cppm` | 1 591 |
| `engine/render/renderer.cpp` | 1 120 |
| `apps/benchmark/report.cppm` | 1 113 |
| `apps/editor/main.cpp` | 983 |
| `apps/common/model_scene.cppm` | 973 |
| `engine/voxel/surface_nets.cpp` | 940 |
| `engine/scene/prefab.cpp` | 928 |
| `engine/physics/jolt.cppm` | 891 |
| `engine/physics/jolt_world.cpp` | 865 |
| `engine/asset/gltf_fastgltf.cpp` | 860 |

### Abhängigkeiten

Direkte Abhängigkeiten aus CMake, ohne `core` und `profile`. Die Gruppen sind die Schichten aus der [Architektur](../architecture.md#schichten), von unten nach oben. Ein roter Pfeil zeigt von einer niedrigeren Schicht auf eine höhere; die CI lässt keinen zu.

```mermaid
flowchart BT
    subgraph Core["Core"]
        jobs
        math
        memory
        reflect
        serialize
    end
    subgraph Plattform_und_RHI["Plattform und RHI"]
        filesystem
        input
        platform
        rhi
        shader_compiler
        shaders
    end
    subgraph Daten["Daten"]
        asset
        meshlet
        voxel
    end
    subgraph Welt["Welt"]
        scene
        terrain
        world
    end
    subgraph Laufzeit["Laufzeit"]
        animation
        audio
        net
        physics
        render
        replication
    end
    subgraph Spielrahmen["Spielrahmen"]
        game
        script
    end
    subgraph Werkzeuge["Werkzeuge"]
        cook
        edit
        editor_ui
    end
    animation --> asset
    animation --> filesystem
    animation --> jobs
    animation --> math
    animation --> reflect
    animation --> serialize
    animation --> world
    asset --> filesystem
    asset --> jobs
    asset --> math
    asset --> meshlet
    asset --> serialize
    audio --> asset
    audio --> filesystem
    audio --> math
    audio --> reflect
    audio --> serialize
    audio --> world
    cook --> asset
    cook --> filesystem
    cook --> jobs
    cook --> math
    cook --> meshlet
    cook --> terrain
    edit --> math
    edit --> reflect
    edit --> scene
    edit --> serialize
    edit --> terrain
    edit --> world
    editor_ui --> render
    editor_ui --> rhi
    editor_ui --> shaders
    game --> animation
    game --> asset
    game --> audio
    game --> filesystem
    game --> input
    game --> jobs
    game --> math
    game --> net
    game --> physics
    game --> reflect
    game --> replication
    game --> scene
    game --> script
    game --> terrain
    game --> voxel
    game --> world
    input --> filesystem
    input --> platform
    input --> reflect
    input --> serialize
    jobs --> memory
    meshlet --> math
    physics --> jobs
    physics --> math
    physics --> reflect
    physics --> terrain
    physics --> world
    render --> animation
    render --> asset
    render --> filesystem
    render --> jobs
    render --> math
    render --> meshlet
    render --> reflect
    render --> rhi
    render --> scene
    render --> shaders
    render --> terrain
    render --> voxel
    render --> world
    replication --> input
    replication --> math
    replication --> net
    replication --> reflect
    replication --> serialize
    replication --> terrain
    replication --> world
    scene --> asset
    scene --> filesystem
    scene --> math
    scene --> reflect
    scene --> serialize
    scene --> terrain
    scene --> world
    script --> animation
    script --> audio
    script --> filesystem
    script --> input
    script --> math
    script --> physics
    script --> platform
    script --> reflect
    script --> scene
    script --> serialize
    script --> terrain
    script --> voxel
    script --> world
    serialize --> reflect
    shader_compiler --> filesystem
    shader_compiler --> rhi
    shaders --> rhi
    terrain --> filesystem
    terrain --> jobs
    terrain --> math
    terrain --> reflect
    terrain --> serialize
    terrain --> voxel
    terrain --> world
    voxel --> jobs
    voxel --> math
    voxel --> meshlet
    world --> jobs
    world --> math
    world --> memory
    world --> reflect
```

<!-- module-map:end -->

## Auffälligkeiten

Beobachtungen aus der Landkarte (R7.1) und was das Architektur-Review in
[R7.3](../iterations/R7.3-architecture-review.md) daraus gemacht hat:

1. **Fünf Laufzeit-Systeme hängen an `world`** (`render`, `physics`, `audio`, `animation`, `replication`),
   denn das ECS ist die Grundlage der Laufzeit. Das Bild der Schichten zeigt das seit R7.3 so. Szenen,
   Prefabs und Terrain standen auch in `world`; seit dem Umzug sind sie eigene Module
   ([ADR 0064](../adr/0064-layers-and-module-cut.md)).
2. **Der Renderer ist ein Fünftel der Engine:** rund 17 500 Zeilen C++ in 63 Dateien, dazu fast
   alle 7 400 Zeilen Slang in `ngine.shaders`, und die beiden größten Dateien. Ob sich R7.6 deshalb
   teilt, entscheidet ihr Plan.
3. **Engine-Code in den Apps:** `apps/common` hatte rund 5 800 Zeilen, darunter Server, Client, Vorhersage und
   Spielfigur, also Bausteine, die jedes Spiel braucht. Sie stehen seit dem Umzug in
   [`ngine.game`](game.md); geblieben sind der Inhalt der Sandbox und die Szene mit Renderer.
4. **Wenige Tests im Verhältnis zur Größe:** `net` (4 Testfälle, getestet vor allem über
   `replication` und `game`), `platform` (5), `shaders` (keiner), `animation` (9 für rund
   1 800 Zeilen). Wie viel Code die Tests wirklich ausführen, zeigt die
   Abdeckung mit llvm-cov ([R7.1](../iterations/R7.1-inventory-tools-ci.md)).
5. **Kleinigkeiten:** Die Sandbox bindet `editor_ui`; `voxel` nutzt in der Engine nur `world`,
   die Apps importieren es aber direkt. Der Generator der Bindungen für C# (`ngine_bindgen`)
   hing am Renderer; das ist mit dem Umzug gelöst.

## Seiten je Modul

Jedes Modul hat eine Seite `docs/modules/<system>.md` (in den Tabellen oben verlinkt), die
Anwendungen eine gemeinsame ([apps.md](apps.md)). Jede Seite hat denselben Aufbau:

- **Aufgabe:** wofür das Modul da ist, mit den ADRs dazu.
- **Schnittstelle:** die exportierten Partitionen und ihre wichtigsten Typen.
- **Abhängigkeiten** und **Threading:** wovon es abhängt und von welchen Threads es benutzt werden darf.
- **Fallstricke:** was beim Ändern leicht schiefgeht.
- **Tests:** wo sie liegen und wie viele es sind.
- **Im Detail** (wo vorhanden): Abläufe und Entwurf, früher in der Architektur.
- **Verlauf:** was in welcher Iteration dazukam.

Wer eine Schnittstelle ändert oder ein Modul anlegt, ändert die Seite im selben PR; ein neues Modul
kommt zusätzlich in `MODULES` in `tools/module_map/generate.py`, das sonst mit einer Meldung abbricht.
`target_link_libraries` nennt genau die Module, die der Code importiert, und keines aus einer höheren Schicht.
Das prüft die CI mit demselben Werkzeug (`--structure`).
