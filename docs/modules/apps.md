# Anwendungen (`apps/`)

**Aufgabe:** Die ausführbaren Programme und der Code, den sie teilen. Sie setzen die Module zu einer
Spielwelt zusammen. Den Rahmen dafür (Spielwelt, Server, Client, Spielfigur) gibt [`ngine.game`](game.md).

| Ordner | Ziel | Inhalt |
| --- | --- | --- |
| `apps/common` | `ngine_app_common`, Module `app.*` | Inhalt der Sandbox als `GameContent` (`app.playground`), Szene mit Renderer, Audio und Kamera über einer Spielwelt (`app.model_scene`), Bots als simulierte Spieler (`app.bots`), Debug-Linien der Kollisionsformen (`app.collider_debug`), Belegung der Eingaben, Kommandozeile, Pfade, Start der Skripte |
| `apps/sandbox` | `ngine_sandbox`, Module `sandbox.*` | Testanwendung jeder Iteration: Fenster oder `--headless`, Spielplatz (`--playground`), Server und Client (`--server`, `--client`, `--host`), Demos (`--scene-demo`, `--script-demo`, `--jobs-demo`, `--net-demo`), Bild als Datei (`--image`), Stufen (`--quality`, `--baseline`, viele `--no-…`) |
| `apps/editor` | `ngine_editor`, Module `editor.*` | Editor mit Panels (Szene, Inspektor, Assets, Terrain, Rendering, Audio, Animation, Skripte), Play-in-Editor (`--play`, `--host-play`) |
| `apps/cook` | `ngine_cook_tool` (Programm `ngine_cook`) | Kommandozeile zum Kochen der Assets ([ADR 0036](../adr/0036-cooked-assets-ktx2-cache.md)) |
| `apps/benchmark` | `ngine_benchmark` und `ngine_bench`, Bibliothek `ngine_benchmark_core` mit den Modulen `benchmark.*` | Benchmark als eigenständiges Programm (TOOL-09, R7.2): fliegt Szenen aus `assets/benchmark/scenes/` mit fester Kamera ab und misst je Frame. Die Bibliothek braucht weder GPU noch Fenster: Regeln für Läufe und Auswertung (`benchmark.rules`), Bericht als JSON und Markdown samt Punktzahl (`benchmark.report`), Vergleich zweier Berichte (`benchmark.compare`), Kameraflug (`benchmark.path`), Szenen und Vorgaben als Daten (`benchmark.scene`, `benchmark.presets`), Stresstests als Daten samt Auswertung (`benchmark.stress`), Server als Daten (`benchmark.server`), Bericht der Mikrobenchmarks (`benchmark.micro`), Ablauf und Zeitgeber (`benchmark.schedule`), Messung je Frame (`benchmark.record`). Das Programm selbst: Welt der Szene (`benchmark.scene_world`), Lasten der Stresstests (`benchmark.workload`), Anzeige im Fenster (`benchmark.display`), die Läufe einer Szene (`benchmark.runner`), Server mit Bots (`benchmark.server_run`). `ngine_bench` (`micro/`) misst einzelne Funktionen der CPU mit Catch2 |

**Abhängigkeiten:** `apps/common` bindet `game` und fast alle Module darunter, dazu `render`; Sandbox und Editor darüber, der Editor
zusätzlich `edit` und `editor_ui`.

**Threading:** Hauptthread mit Vorrang vor den Workern (`platform::prioritize_this_thread()`) und der Spielschleife (feste Schritte für die Simulation,
[ADR 0044](../adr/0044-game-loop-phases-fixed-step-commands.md)); Systeme der Welt laufen im
`JobSystem`. Der Transport von Server und Client gehört dem Hauptthread; beim Listen-Server
verbindet sich der Host über eine Verbindung im Speicher wie jeder andere Client
([ADR 0055](../adr/0055-listen-server-script-worlds-net-events.md)).

**Fallstricke**

- Die Simulation gehört in `game::GameWorld`, nicht in `ModelScene`: Nur so rechnen Server, Start ohne Fenster,
  Sandbox und Editor dieselbe Welt. Was nur zur Sandbox gehört, steht in `app.playground`.
- `ngine_benchmark` lädt Modelle und Texturen gekocht aus `assets/.cache`, wie ein fertiges Spiel.
  Fehlt dort etwas oder ist es veraltet, kommt es aus der Quelle: Texturen liegen dann
  unkomprimiert im Speicher (viermal so groß wie BC7), und der Bericht nennt die Zahl
  (`assets_from_source`). Vor einer Messung aus einem eigenen Build also `ngine_cook` ausführen.
- `ngine_benchmark` rendert immer in die Auflösung der Vorgabe in ein eigenes Bild; das Fenster
  zeigt es nur verkleinert. Die Fenstergröße misst also nicht mit, die Anzeige kostet einen kleinen
  UI-Pass.
- Mit fester Zeitbasis (Vorgabe) wartet der Benchmark jeden Frame auf das Terrain, damit jeder
  Rechner dieselben Frames zeichnet; das Warten steht getrennt im Bericht (`terrain_wait_ms`,
  `terrain_wait_frames`). Aus der Bildzeit fällt nur, was die GPU deshalb stillstand
  (`frame_time()`). Kopien vor dem ersten Pass eines Frames mit Warten zählen dabei als Stillstand.
  In Echtzeit (`--realtime`) wartet er nicht, die Läufe zeichnen dann verschiedene Frames.
- Die Bildzeit steht auf der Uhr der GPU, nicht der CPU. Eine Messung auf der CPU mit abgezogenem
  Warten ist falsch: Entweder zeichnet die GPU in der abgezogenen Zeit weiter, oder das Warten auf
  sie verdoppelt einen Frame und verkürzt den nächsten
  ([R7.2](../iterations/R7.2-benchmark.md)). Ohne Zeitstempel der GPU misst der Benchmark nicht.
- Der Takt der GPU sinkt mit der Temperatur: Auf der RTX 3060 Ti sind kalte Läufe bis 5 % schneller als
  warme, und die ersten zwei Minuten Last gehören noch dazu. Verglichen wird deshalb nur mit gleicher
  Reihenfolge der Szenen und warmer Karte (`--warmup 120`).
- Die Zeit des Hauptthreads (`main_thread_ms`) ist die Dauer des Frames auf der CPU ohne das Warten
  auf einen freien Platz der GPU (`Device::begin_frame()`) und auf das Terrain. Warten auf eigene
  Jobs zählt mit: Der Hauptthread ist dann belegt.
- Ein Stresstest darf nichts messen, was er selbst aufbaut: `Workload::begin_run()` läuft vor dem
  Einschwingen, und das dauert an, solange der Renderer noch Terrain oder BLAS hochlädt (höchstens
  300 Frames).
- Die niedrigen Stufen bei Objekten und Pflanzen messen die Kosten leerer Plätze der höchsten Stufe mit,
  weil sie nach dem Aufwärmen bleiben (TD-108).
- Der Server-Benchmark misst nur `ServerSession::frame()`; die Bots rechnen vorher auf demselben
  Thread. Brauchen Server und Bots zusammen länger als 1/60 s, vergeht im Spiel weniger Zeit als auf
  der Uhr: Die Zeit je Tick bleibt richtig, die Bandbreite je Sekunde fällt zu niedrig aus. Der
  Bericht nennt den Anteil dieser Ticks (`late`).
- Eingaben zuerst: Jedes Bild schließt die Aktionen ab (`end_frame()`), gibt sie an Figur und Skripte
  (`ModelScene::control()`) und rechnet dann die Spielschleife. Andersherum wirkt jede Taste ein Bild
  später.
- Die Sandbox bindet `editor_ui`, obwohl sie kein Editor ist (Auffälligkeit 5 der Landkarte).

**Tests:** `tests/app/` (11 Testfälle, `[app]`: Spielplatz, Bots, Kommandozeile, freie Kamera), `tests/benchmark/` (50 Testfälle, `[benchmark]`: Regeln, Kennzahlen
und Punktzahl gegen Hand-Werte, Bericht hin und zurück über JSON, Vergleich ohne und mit bekannter
Änderung, Kameraflug, Szenen, Stresstests, Server und Vorgaben samt den mitgelieferten, Ablauf,
Messung je Frame, Bericht der Mikrobenchmarks; ein Wächter prüft am Generator, dass kein Kameraflug durch Fels geht). Sandbox und Editor prüft die CI durch Starten (ohne Fenster, über
Xvfb und lavapipe).

## Im Detail

### Benchmark (R7.2)

`ngine_benchmark` ist ein eigenständiges Programm wie die Benchmarks von Unigine: eine Vorgabe
wählen, die Szenen laufen nacheinander, am Ende stehen Bericht und Punktzahl.

```sh
ngine_benchmark --list                                  # Vorgaben, Szenen und Stresstests
ngine_benchmark --preset "1440p Ultra"                  # alle Szenen, Bericht benchmark.json
ngine_benchmark --width 2560 --height 1080 --quality high --scenes valley,night --markdown bericht.md
ngine_benchmark --headless --realtime --detail          # ohne Fenster, Echtzeit, CPU und GPU je Teil
ngine_benchmark --stress all --warmup 120              # alle Stresstests, ohne Szenen
ngine_benchmark --stress lights,bodies --scenes night # zwei Stresstests und eine Szene
ngine_benchmark --server all                           # Server mit 16, 32 und 64 Bots, ohne GPU
ngine_benchmark --host all --detail                    # Spielen als Host mit Skripten, Klang und Bots
ngine_benchmark --compare vorher.json nachher.json      # Rückgabe 1, wenn schlechter
ngine_bench --json bericht.json                         # alle Mikrobenchmarks
ngine_bench "[voxel]" --benchmark-samples 20            # Auswahl und Proben wie bei Catch2
```

```mermaid
flowchart LR
    V[presets.json] --> M[main]
    S[scenes/*.json] --> M
    T[stress/*.json] --> M
    N[server/*.json] --> M
    G[host/*.json] --> M
    M -->|je Szene oder Stresstest| E[run_scene: SceneSubject]
    M -->|je Host| H[run_host: Listen-Server, Client, Skripte, Klang, Bots]
    E --> R[run_subject]
    H --> R
    M -->|je Server| X[run_server: ServerSession und Bots über UDP]
    X --> B
    E --> W[SceneWorld: Welt, Terrain, Kamera, Renderer]
    E -->|nur Stresstest| L[Workload: Last je Stufe]
    R --> P[RunSchedule: Aufwärmen, Läufe]
    R --> C[RunRecorder: Bildzeit, Abschnitte, GPU-Passes, Speicher]
    C --> B[Report: JSON, Markdown, Punktzahl]
```

- **Vorgaben** (`assets/benchmark/presets.json`): 720p Low, 1080p High (Vorgabe), 1440p
  Ultra, 4K und 8K Upscaled (halbe Auflösung der Szene, hochskaliert). `--width`, `--height`,
  `--quality` und `--scene-scale` ändern eine Vorgabe; der Bericht nennt sie dann „Custom“.
- **Szene** (`ngine.benchmark-scene`, Version 1): Titel, `heights` (`ground`: Höhen der Kamera
  über dem Boden des Generators, `absolute`: Weltkoordinaten), `world` (eine Szene im Format
  `ngine.scene` mit Terrain, Himmel und Lichtern, aber ohne Kamera), `edits` (Kugeln oder Stollen
  aus Kugeln, die Fels entfernen oder hinzufügen, vor dem ersten Frame angewandt) und `path`
  (Stützpunkte mit Zeit, Auge und Ziel, Zeiten ab 0 aufsteigend). Eine neue Szene ist eine neue
  Datei; das Programm findet sie selbst.
- **Kameraflug:** Catmull-Rom mit den Zeiten als Knoten (Barry-Goldman), Lage und Blickziel
  getrennt, in `f64` ohne FMA, damit alle Plattformen dieselben Kameras rechnen. Die Prüfsumme der
  Kamera (FNV-1a über die Bits) steht je Lauf im Bericht; gleiche Prüfsumme heißt: dieselben
  Kameras in derselben Reihenfolge.
- **Zeitgeber** (`TimeBase`): fest 1/60 s je Frame (Vorgabe, `--step` ändert den Schritt, für
  kurze Läufe in der CI) oder Echtzeit. Aufwärmen zählt Sekunden auf der Uhr und fliegt die Szene
  dabei in Schleife. Vor jedem Lauf steht die Kamera 30 Frames ungemessen am Anfang
  (Einschwingen, `--settle`), sonst wäre der Sprung vom Ende zum Anfang der längste Frame jedes
  Laufs; lädt der Renderer dann noch hoch, bis zu zehnmal so lang.
- **Messung je Frame** in vorab reservierte Puffer: Bildzeit (`frame_time()`: vom Ende des vorigen
  Frames auf der GPU bis zum Ende dieses, ohne Stillstand durch Warten aufs Terrain; Zeitstempel
  über `render::GpuProfiler::frame_span()`), Grafikspeicher. Mit `--detail` dazu CPU-Zeit je
  Abschnitt (`ngine.profile:sections`) und GPU-Zeit je Pass (`pass_times()`). Zeiten der GPU kommen
  einige Frames später an, deshalb zeichnet der Lauf am Ende weiter, bis alle da sind.
  Arbeitsspeicher (`platform::process_memory()`) je Lauf.
- **Anforderungen auf dem Heap** (R7.4): `heap_counter.cpp` ersetzt `operator new`, nur in `ngine_benchmark`, und
  zählt je Thread. Der Bericht nennt die Zahl je Frame über alle Threads samt flecs (`allocations`), mit `--detail`
  auch den Median je Abschnitt (`section_allocations_median`, ohne flecs). Nicht gezählt ist `malloc()` in
  C-Bibliotheken, Jolt und DLLs; mit einem Sanitizer zählt nur flecs. Null ist kein Ziel;
  die Zahl soll nur nicht mit den Entities wachsen ([Architektur](../architecture.md)).
- **Stresstests** (`assets/benchmark/stress/`): eine Szene mit dem Zusatz `stress`, die eine Last in
  Stufen steigert. Der Bericht zeigt je Stufe Bildzeit (Median, p99, längster Frame), Hauptthread,
  GPU-Zeit, den teuersten Pass und Abschnitt, was von der Last ankam, und bis zu welcher Last das
  Budget reicht (zwischen den Stufen geradlinig): im Median, bei Graben und Flug im längsten Frame,
  denn dort geht es um Ruckler (die Tabelle nennt deshalb auch den teuersten Abschnitt im längsten
  Frame). `--compare` vergleicht sie Stufe für Stufe; zur Punktzahl zählen sie nicht.

  | Test (`kind`) | Last | Aufbau |
  | --- | --- | --- |
  | `objects` | stehende Kisten und Kugeln | jede eine eigene Entity mit Schatten, Raster mit 1 m Abstand |
  | `lights` | Punktlichter ohne Schatten | nachts, 4 m Abstand, 8 m Reichweite: rund zwölf Lichter je Fleck Boden, bei jeder Stufe gleich viele |
  | `plants` | Faktor auf die Zahl der Bäume und Büsche (engeres Raster je Art) | Hügel mit 2 km Sicht; das Ziel zählt die Pflanzen im Bild, als Netz und als Impostor |
  | `view` | Sichtweite in Metern | dieselben Hügel |
  | `bodies` | fallende Kisten und Kugeln | Physik wie in der Spielwelt, zehn Lagen über dem Boden |
  | `figures` | animierte Figuren | Puppe der Spielfigur, Stehen, Gehen und Laufen gemischt |
  | `digging` | Eingriffe ins Terrain je Sekunde | Kugeln von 2 m Radius nahe der Kamera, in Echtzeit; die Kamera bleibt unter 2 m Weg, damit kein Terrain nachlädt |
  | `flight` | Geschwindigkeit der Kamera in m/s | Terrain lädt in Echtzeit nach |

  Felder von `stress`: `kind`, `stages` (Lasten, steigend, höchstens 16), `goal` (Ziel, 0: keins),
  `budget_ms` (Vorgabe 8), `seconds` (gemessene Zeit je Lauf, Vorgabe 5), `spacing` (Abstand im
  Raster). Aufgewärmt wird mit der höchsten Stufe. Graben und Flug folgen immer der Uhr, denn sie
  messen gerade das Umbauen und Nachladen. Der Flug nennt dazu, wie weit das Terrain höchstens
  hinter der Kamera zurücklag (`voxel::StreamStats::lag`). Bis 2 m sind normal, erst dann wählt der
  `Streamer` neu; das Hochladen der Netze zur GPU steckt nicht darin. Eine neue Art von Last ist
  eine Klasse in `benchmark.workload` und ein Eintrag in `benchmark.stress`; andere Stufen brauchen
  nur eine Datei. `--stages <n>` misst nur die ersten Stufen, `--seconds <s>` kürzt die Läufe (beides
  für die CI, auch beim Server).
- **Fallstricke der Stresstests:** Pflanzen in einem Chunk an der Grenze zwischen Netz und Impostor
  zählen doppelt, weil der Renderer Impostors je Chunk zählt. Beim Flug kommt eine schnellere Stufe
  in derselben Zeit weiter und sieht anderes Terrain; ihre Mediane sind deshalb nur zwischen zwei
  Berichten vergleichbar, nicht zwischen den Stufen.
- **Server** (`assets/benchmark/server/`, `ngine.benchmark-server`, Version 1): Titel, `scene` (eine
  Szene aus `assets/`) und `stress` mit der Last `players`. Der Server rechnet wie
  `ngine_sandbox --server`, die Spieler sind Bots (`app.bots`) über UDP im selben Prozess, nur auf
  localhost offen (`net::ListenOn::Localhost`); sie laufen dieselbe Spur, versetzt. Eine Stufe lässt
  neue Spieler dazukommen. Der Bericht nennt je Stufe die Zeit je Tick (Median, p99, längster), den
  teuersten Abschnitt im Median und im längsten Tick, wie viele Figuren sich bewegt haben, und die
  Bandbreite je Spieler laut Transport (mit Köpfen und Verschlüsselung; Mittel und höchste Sekunde).
  Das Budget sind 16,67 ms im längsten Tick. Braucht weder GPU noch Fenster und läuft vor den Szenen.
- **Grenzen des Server-Benchmarks:** ohne Skripte (er soll überall gleich laufen, auch ohne .NET), die Bots graben
  und werfen nicht, und alle Spieler sind beieinander: Jeder bekommt jeden, das ist für die
  Replikation der teuerste Fall. Was verteilte Spieler an Terrain kosten, misst er nicht.
- **Spielen als Host** (`assets/benchmark/host/`, Format wie beim Server mit der Last `hosting`): das
  ganze Bild eines Spiels, wie es der Host sieht. Listen-Server und Client mit Vorhersage laufen in
  einem Prozess, C#-Skripte in beiden Welten, Klang mischt das Null-Gerät im Takt der Uhr, gezeichnet
  wird der Spielplatz. Die Last ist die Zahl der Spieler samt Host: Seine Figur läuft die feste Spur der
  Bots, die übrigen sind Bots über UDP. Deren Zeit zählt nicht zum Bild (`outside_frame()`), und die Uhr
  des Spiels steht so lange. Maßgeblich für Q5 ist das 99. Perzentil des Hauptthreads: Nur in
  jedem zweiten bis fünften Bild ist ein fester Schritt fällig, der Median zeigt ihn nicht.
- **Grenzen beim Host:** Niemand gräbt oder wirft. Ohne .NET-SDK misst er ohne Skripte und heißt im
  Bericht `host-playground-without-scripts`, damit ein Vergleich beides nicht verwechselt.
- **Mikrobenchmarks** (`ngine_bench`, `apps/benchmark/micro/`): einzelne Funktionen der CPU mit
  Catch2, Größen nach den Zielen von R7 (100 000 Entities und Instanzen, 64 Spieler; bei den Lichtern
  die 256, die der Renderer höchstens nimmt).

  | Datei | Misst |
  | --- | --- |
  | `world_bench.cpp` | `Entity::get<T>()`, `Query::each()`, Anlegen und Löschen, `update_transforms()` in Ruhe, zu 1 % und ganz bewegt |
  | `jobs_bench.cpp` | ein Job, `parallel_for`, `TaskGraph`, alles mit leeren Jobs |
  | `voxel_bench.cpp` | `Generator::fill()`, `Mesher`, `LodMesher`, `place_plants()` an der Oberfläche, `select_lod()` für 4 km |
  | `render_bench.cpp` | Tabelle der Instanzen, Lichter sammeln, Schattenlichter im Sichtstumpf wählen. Objekte, Meshlets und Lichter je Zelle sortiert die GPU aus, das misst `ngine_benchmark` |
  | `serialize_bench.cpp` | JSON lesen und schreiben, Szenen als JSON und binär |
  | `replication_bench.cpp` | Welt lesen, Deltas für 64 Clients kodieren, Delta anwenden |

  Kein Teil von `ctest`, damit PRs nicht warten. `--json` und `--markdown` schreiben einen Bericht
  mit Rechner und Commit (`ngine.bench`, Version 1), denn der JSON-Reporter von Catch2 lässt
  Benchmarks aus. Eine neue Messung ist ein `BENCHMARK` in der passenden Datei, mit `REQUIRE` davor
  oder danach, dass die Arbeit wirklich anfiel. Werte zählen nur aus einem Release-Build.
- **Stufen der GPU:** `--baseline` ohne Mesh Shader und Raytracing, `--no-mesh-shaders` und
  `--no-raytracing` nur ohne eines davon: zum Vergleichen, was eine Stufe kostet, und zum Eingrenzen
  von Fehlern.
- **Rückgabe:** 0 gut, 1 schlechter (nur `--compare`), 2 Fehler (auch Fehler der Validation mit
  `--validation`).
- **Paket:** ein Ordner mit beiden Programmen, `assets/` samt gekochtem Cache, `dotnet/` für die Skripte,
  `README.txt` und den Lizenzen der Fremdbibliotheken; unter Windows dazu die DLLs und die Laufzeit von
  MSVC. Er braucht keine Entwicklungsumgebung; nur für die Skripte beim Host muss das .NET-SDK da sein. Die CI legt ihn als Artefakt `ngine-benchmark-linux`
  (ab Ubuntu 24.04) und `ngine-benchmark-windows` ab, gebaut mit eigenen Presets ohne Tracy. Selbst
  bauen (Windows entsprechend mit `windows-msvc-benchmark`):

  ```sh
  cmake --preset linux-clang-benchmark
  cmake --build --preset linux-clang-benchmark
  ./build/linux-clang-benchmark/apps/cook/ngine_cook
  cmake --install build/linux-clang-benchmark --component benchmark --prefix paket --strip
  ```

- **Messung auf dem Referenz-PC:** `measure_reference.ps1` (`tools/benchmark/`, im Paket für Windows)
  misst Server, Mikrobenchmarks, alle Vorgaben, Stresstests und das Spielen als Host nacheinander, knapp zwei Stunden ohne
  Eingaben (`-Only "03*,04*"` nur einzelne Schritte). Reihenfolge und Aufwärmen stehen fest, weil der Takt der Karte mit der Temperatur um 5 %
  fällt: zwei Minuten vorheizen, dann 20 s vor jeder Vorgabe. Es zeichnet Takt, Temperatur, Leistung
  und Speicher der Karte jede Sekunde auf (`gpu.csv`, nur mit `nvidia-smi`), macht nach einem Fehler mit
  dem nächsten Schritt weiter und packt am Ende oder nach Strg+C alles in `measurement-<Datum>.zip`.
  `tools/benchmark/evaluate.py <Ordner>` macht daraus Tabellen in Markdown: Szenen gegen die Ziele von
  R7, gleiche Messungen untereinander, Pässe und Abschnitte je Szene, Ausreißer mit ihrer Ursache und
  den Takt der Karte je Schritt.
- **Trend:** Nachts misst die CI Server (drei Läufe je Stufe) und Mikrobenchmarks aus dem Paket.
  `tools/benchmark/trend.py` vergleicht mit dem Median der letzten sieben Nächte auf demselben
  CPU-Modell und hinterlässt einen Hinweis, wenn ein Wert über 25 % darüber und über allen diesen
  Nächten liegt; er bricht nichts ab. Tabelle in der Zusammenfassung des Laufs, Verlauf als Artefakt
  `benchmark-trend`. Pull Requests vergleichen mit demselben Verlauf, ändern ihn aber nicht.

## Verlauf

Aus der früheren Tabelle der Verzeichnisse in der Architektur:

- `apps/sandbox/`: Testanwendung, an der jede Iteration sichtbar wird; seit R6.1 Schalter in `sandbox.options` (über `app::CommandLine`), Modus mit Fenster in `sandbox.windowed`, `main.cpp` wählt nur den Modus.
- `apps/common/`: Bis R7.3 stand hier auch der Rahmen für Spiele (Spielwelt R5.1, Spielfigur R4.3, Vorhersage R5.3, Client R5.2, Server und Listen-Server R5.5), seitdem [`ngine.game`](game.md). Geblieben sind der Inhalt der Sandbox (`app.playground`; bis R7.3 mit den Formen der Physik in `app.physics`), die Szene mit Renderer, Audio und Kamera (`app.model_scene`, seit R6.1 mit den Partitionen `:camera` und `:content`), Lesen der Kommandozeile (`app.command_line`, R6.1), Start der Laufzeit für Skripte (`app.scripting`, R4.4) und die Belegung der Eingaben.
