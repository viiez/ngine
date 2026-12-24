# Module

Landkarte der Engine: welche Module es gibt, wofür sie da sind, wovon sie abhängen, wie groß sie
sind und wie viele Tests sie haben. Sie entstand in [R7.1](../iterations/R7.1-bestandsaufnahme-werkzeuge-ci.md)
als Ausgangspunkt für das Review in R7. Wie die Schichten gedacht sind, steht in der
[Architektur](../architecture.md); hier steht, wie der Code heute aussieht.

Die Tabellen und der Graph zwischen den Marken sind erzeugt, nicht von Hand gepflegt. Nach einer
Änderung an Modulen, Abhängigkeiten oder Tests neu erzeugen:

```sh
python3 tools/landkarte/erzeugen.py
```

<!-- landkarte:anfang -->
### Module der Engine

| Modul | Aufgabe | Schicht | Hängt ab von | Genutzt von | C++ (Dateien) | Slang / C# | Tests | Größte Datei |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [`ngine.render`](render.md) | Render-Graph und alle Pässe des Renderers | Laufzeit | `math`, `rhi`, `reflect`, `world`, `asset`, `meshlet`, `animation`, `shaders`¹, `filesystem`¹ | 1 | 17 471 (63) | – | 168 | `renderer_detail.cppm` (1 590) |
| [`ngine.world`](world.md) | ECS (flecs), Szene, Hierarchie, Terrain-Streaming, Prefabs | Welt | `math`, `reflect`, `jobs`, `serialize`, `voxel`, `filesystem`¹, `memory`¹ | 8 | 5 710 (22) | – | 62 | `prefab.cpp` (948) |
| [`ngine.voxel`](voxel.md) | Dichtefeld, Surface Nets, Generator, LOD (ohne GPU) | Welt | `math`, `meshlet`, `jobs` | 1 | 5 586 (23) | – | 49 | `surface_nets.cpp` (940) |
| [`ngine.rhi`](rhi.md) | Schnittstelle zur GPU, Vulkan-Backend als `ngine::rhi_vulkan` | Plattform und RHI | – | 4 | 5 172 (19) | – | 29 | `vulkan/device.cpp` (769) |
| [`ngine.replication`](replication.md) | Schnappschüsse, Vorhersage, Terrain übers Netz | Laufzeit | `math`, `reflect`, `world`, `net`, `input`, `serialize` | 0 | 3 950 (16) | – | 31 | `terrain.cpp` (567) |
| [`ngine.script`](script.md) | C# über hostfxr, Bindungen, Skriptsystem | Welt | `reflect`, `world`, `input`, `physics`, `math`, `audio`, `animation`, `serialize`¹, `filesystem`¹, `platform`¹ | 0 | 3 711 (17) | 2 478 C# | 16 | `runtime.cpp` (799) |
| [`ngine.asset`](asset.md) | Asset-IDs, Laden von glTF und Texturen, Ressourcen-Manager | Ressourcen | `math`, `meshlet`, `jobs`, `filesystem`¹, `serialize`¹ | 4 | 3 684 (17) | – | 24 | `gltf_fastgltf.cpp` (842) |
| [`ngine.physics`](physics.md) | Physik mit Jolt | Laufzeit | `math`, `reflect`, `jobs`, `world` | 1 | 3 522 (9) | – | 27 | `jolt.cppm` (885) |
| [`ngine.edit`](edit.md) | Editor-Logik ohne UI: Dokument, Verlauf, Befehle | Werkzeuge | `math`, `reflect`, `world`, `serialize`¹ | 0 | 2 947 (16) | – | 37 | `commands.cpp` (648) |
| [`ngine.audio`](audio.md) | Eigener Mixer, Klänge im Raum (miniaudio) | Laufzeit | `math`, `reflect`, `asset`, `world`, `filesystem`¹, `serialize`¹ | 1 | 2 871 (23) | – | 22 | `mixer.cpp` (454) |
| [`ngine.editor_ui`](editor_ui.md) | Editor-UI über Dear ImGui | Werkzeuge | `rhi`, `render`, `shaders`¹ | 0 | 1 955 (11) | – | 9 | `widgets.cpp` (574) |
| [`ngine.animation`](animation.md) | Skelette, Clips, Automat, Skinning | Laufzeit | `math`, `reflect`, `jobs`, `asset`, `world`, `filesystem`¹, `serialize`¹ | 2 | 1 786 (11) | – | 9 | `system.cpp` (378) |
| [`ngine.platform`](platform.md) | Fenster und Ereignisse (SDL3), Prozesse, Angaben zur Hardware | Plattform und RHI | – | 2 | 1 397 (11) | – | 5 | `window_sdl.cpp` (426) |
| [`ngine.serialize`](serialize.md) | JSON und Binärformat, auch für reflektierte Typen | Core | `reflect` | 8 | 1 381 (8) | – | 19 | `json_parse.cpp` (371) |
| [`ngine.math`](math.md) | Vektoren, Matrizen, Quaternionen, 64-Bit-Lagen | Core | – | 12 | 943 (8) | – | 15 | `vector.cppm` (274) |
| [`ngine.cook`](cook.md) | Kochen von Modellen und Texturen (Asset-Pipeline) | Werkzeuge | `asset`, `jobs`, `math`¹, `meshlet`¹, `filesystem`¹, `world`¹ | 0 | 872 (5) | – | 11 | `cooker.cpp` (374) |
| [`ngine.core`](core.md) | Zahlentypen, Log, Prüfungen, Version, Ereignisse | Core | – | 26 | 818 (11) | – | 14 | `log.cpp` (216) |
| [`ngine.input`](input.md) | Eingabe als Aktionen | Plattform und RHI | `platform`, `reflect`, `filesystem`¹, `serialize`¹ | 2 | 789 (3) | – | 9 | `actions.cpp` (554) |
| [`ngine.jobs`](jobs.md) | Job-System mit Work-Stealing, `TaskGraph`, `parallel_for` | Core | `memory`¹ | 6 | 785 (7) | – | 15 | `system.cpp` (265) |
| [`ngine.reflect`](reflect.md) | Typinformationen und Registry der Komponenten | Core | – | 10 | 740 (4) | – | 8 | `registry.cpp` (267) |
| [`ngine.shaders`](shaders.md) | Eingebaute Slang-Shader als SPIR-V | Plattform und RHI | `rhi` | 2 | 677 (1) | 7 440 | 0 | `shaders.cppm` (677) |
| [`ngine.filesystem`](filesystem.md) | Dateien atomar lesen und schreiben, Benutzerordner | Plattform und RHI | – | 9 | 659 (7) | – | 13 | `filesystem.cpp` (319) |
| [`ngine.memory`](memory.md) | Allokatoren mit Budget (`std::pmr`) | Core | – | 2 | 612 (10) | – | 12 | `pool.cppm` (106) |
| [`ngine.profile`](profile.md) | Profiling-Zonen und GPU-Zeitleisten (Tracy), CPU-Zeit je Abschnitt und Bildzeiten für den Benchmark | Core | – | 13 | 553 (8) | – | 11 | `sections.cpp` (107) |
| [`ngine.net`](net.md) | Transport über UDP (GameNetworkingSockets) | Laufzeit | – | 1 | 499 (2) | – | 4 | `transport_gns.cpp` (377) |
| [`ngine.meshlet`](meshlet.md) | Meshlets ohne GPU | Ressourcen | `math` | 4 | 361 (2) | – | 6 | `meshlet.cpp` (281) |
| [`ngine.shader_compiler`](shader_compiler.md) | Slang zur Laufzeit (Hot Reload) | Plattform und RHI | `rhi`, `filesystem`¹ | 0 | 187 (2) | – | 3 | `compiler.cpp` (144) |

¹ nur privat gebunden (nicht Teil der Schnittstelle). „Genutzt von“ zählt Module der Engine, nicht die Apps. `core` und `profile` nutzt fast jedes Modul; sie fehlen in der Spalte.

### Apps

| Ordner | Aufgabe | C++ (Dateien) | C# | Tests | Größte Datei |
| --- | --- | --- | --- | --- | --- |
| [`apps/benchmark`](apps.md) | Benchmark `ngine_benchmark`: Szenen, Vorgaben, Läufe, Bericht, Vergleich | 5 799 (25) | – | 50 | `report.cppm` (1 073) |
| [`apps/common`](apps.md) | Gemeinsamer Code von Sandbox und Editor (Spielwelt, Server, Client, Figur) | 5 730 (22) | – | 22 | `model_scene.cppm` (968) |
| [`apps/cook`](apps.md) | Kommandozeile `ngine_cook` | 83 (1) | – | 0 | `main.cpp` (83) |
| [`apps/editor`](apps.md) | Editor | 4 459 (16) | – | 0 | `main.cpp` (994) |
| [`apps/sandbox`](apps.md) | Testanwendung | 3 551 (13) | 48 | 0 | `playground.cppm` (555) |

**Summe:** 89 260 Zeilen C++, 7 440 Zeilen Slang, 2 526 Zeilen C#, 700 Testfälle.

### Größte Dateien

| Datei | Zeilen |
| --- | --- |
| `engine/render/renderer_detail.cppm` | 1 590 |
| `engine/render/renderer.cpp` | 1 120 |
| `apps/benchmark/report.cppm` | 1 073 |
| `apps/editor/main.cpp` | 994 |
| `apps/common/model_scene.cppm` | 968 |
| `engine/world/prefab.cpp` | 948 |
| `engine/voxel/surface_nets.cpp` | 940 |
| `engine/physics/jolt.cppm` | 885 |
| `engine/physics/jolt_world.cpp` | 863 |
| `engine/asset/gltf_fastgltf.cpp` | 842 |

### Abhängigkeiten

Direkte Abhängigkeiten aus CMake, ohne `core` und `profile`. Die Gruppen sind die Schichten aus der [Architektur](../architecture.md#schichten), von unten nach oben, aber mit Core ganz unten, wie der Code es zeigt (siehe Auffälligkeit 1). Rote Pfeile zeigen von einer niedrigeren Schicht auf eine höhere.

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
    subgraph Ressourcen["Ressourcen"]
        asset
        meshlet
    end
    subgraph Laufzeit["Laufzeit"]
        animation
        audio
        net
        physics
        render
        replication
    end
    subgraph Welt["Welt"]
        script
        voxel
        world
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
    cook --> world
    edit --> math
    edit --> reflect
    edit --> serialize
    edit --> world
    editor_ui --> render
    editor_ui --> rhi
    editor_ui --> shaders
    input --> filesystem
    input --> platform
    input --> reflect
    input --> serialize
    jobs --> memory
    meshlet --> math
    physics --> jobs
    physics --> math
    physics --> reflect
    physics --> world
    render --> animation
    render --> asset
    render --> filesystem
    render --> math
    render --> meshlet
    render --> reflect
    render --> rhi
    render --> shaders
    render --> world
    replication --> input
    replication --> math
    replication --> net
    replication --> reflect
    replication --> serialize
    replication --> world
    script --> animation
    script --> audio
    script --> filesystem
    script --> input
    script --> math
    script --> physics
    script --> platform
    script --> reflect
    script --> serialize
    script --> world
    serialize --> reflect
    shader_compiler --> filesystem
    shader_compiler --> rhi
    shaders --> rhi
    voxel --> jobs
    voxel --> math
    voxel --> meshlet
    world --> filesystem
    world --> jobs
    world --> math
    world --> memory
    world --> reflect
    world --> serialize
    world --> voxel
    linkStyle 6,17,40,49,55 stroke:#d33,stroke-width:2px
```

Nach oben zeigen: `animation` → `world`, `audio` → `world`, `physics` → `world`, `render` → `world`, `replication` → `world`.

<!-- landkarte:ende -->

## Auffälligkeiten

Erste Beobachtungen aus der Landkarte, noch ohne Bewertung. Das Architektur-Review in
[R7.3](../iterations/R7-review-und-evaluation.md#aufteilung) nimmt sie auf.

1. **Schichtenbild und Code passen nicht zusammen.** Laut Architektur liegt die Plattform unter
   Core; im Code hängen `platform`, `filesystem`, `rhi` und `input` an `core`, `reflect` und
   `serialize`, Core ist also die unterste Schicht. Und fünf Laufzeit-Systeme (`render`, `physics`,
   `audio`, `animation`, `replication`) hängen an `world`, das laut Bild eine Schicht höher liegt:
   Das ECS ist in Wahrheit Grundlage der Laufzeit, während `world` zugleich Szene, Prefabs und
   das Streaming des Terrains (über `voxel`) enthält.
2. **Der Renderer ist ein Fünftel der Engine:** rund 17 400 Zeilen C++ in 63 Dateien, dazu fast
   alle 7 400 Zeilen Slang in `ngine.shaders`, und die beiden größten Dateien.
3. **Engine-Code in den Apps:** `apps/common` hat rund 5 500 Zeilen mit dem Server
   (`game_server`), dem Client (`net_client`), der Vorhersage und der Spielfigur. Das sind
   Bausteine, die ein Spiel braucht, nicht nur Sandbox und Editor.
4. **Wenige Tests im Verhältnis zur Größe:** `net` (4 Testfälle, getestet vor allem über
   `replication` und `apps/common`), `platform` und `profile` (je einer), `shaders` (keiner),
   `animation` (9 für rund 1 800 Zeilen). Wie viel Code die Tests wirklich ausführen, zeigt erst
   die Abdeckung mit llvm-cov (Schritt 5 von R7.1).
5. **Kleinigkeiten:** Die Sandbox bindet `editor_ui`; `voxel` nutzt in der Engine nur `world`,
   die Apps importieren es aber direkt; der Generator der Bindungen für C# (`ngine_bindgen`)
   hängt am Renderer.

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
kommt zusätzlich in `MODULES` in `tools/landkarte/erzeugen.py`, das sonst mit einer Meldung abbricht.
