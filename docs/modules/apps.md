# Anwendungen (`apps/`)

**Aufgabe:** Die ausführbaren Programme und der Code, den sie teilen. Sie setzen die Module zu einer
Spielwelt zusammen; Engine-Logik, die mehr als eine Anwendung braucht, liegt heute in `apps/common`.

| Ordner | Ziel | Inhalt |
| --- | --- | --- |
| `apps/common` | `ngine_app_common`, Module `app.*` | Spielwelt ohne GPU (`app.game_world`), Standardszene mit Renderer, Audio und Kamera (`app.model_scene`), Server mit Spielwelt (`app.game_server` mit `:listen`, `:players`, `:session`, `:shared`), Client (`app.net_client`), Bots als simulierte Spieler (`app.bots`), Vorhersage (`app.prediction`), Spielfigur (`app.player`), Inhalt der Sandbox (`app.playground`), Formen für die Physik (`app.model_shapes`), Prefabs, Materialtabelle des Terrains, Pflanzenarten, Eingabebelegung, Kommandozeile, Pfade |
| `apps/sandbox` | `ngine_sandbox`, Module `sandbox.*` | Testanwendung jeder Iteration: Fenster oder `--headless`, Spielplatz (`--playground`), Server und Client (`--server`, `--client`, `--host`), Demos (`--scene-demo`, `--script-demo`, `--jobs-demo`, `--net-demo`), Bild als Datei (`--image`), Stufen (`--quality`, `--baseline`, viele `--no-…`) |
| `apps/editor` | `ngine_editor`, Module `editor.*` | Editor mit Panels (Szene, Inspektor, Assets, Terrain, Rendering, Audio, Animation, Skripte), Play-in-Editor (`--play`, `--host-play`) |
| `apps/cook` | `ngine_cook_tool` (Programm `ngine_cook`) | Kommandozeile zum Kochen der Assets ([ADR 0036](../adr/0036-cooked-assets-ktx2-cache.md)) |
| `apps/benchmark` | `ngine_benchmark` und `ngine_bench`, Bibliothek `ngine_benchmark_core` mit den Modulen `benchmark.*` | Benchmark als eigenständiges Programm (TOOL-09, R7.2): fliegt Szenen aus `assets/benchmark/scenes/` mit fester Kamera ab und misst je Frame. Die Bibliothek braucht weder GPU noch Fenster: Regeln für Läufe und Auswertung (`benchmark.rules`), Bericht als JSON und Markdown samt Punktzahl (`benchmark.report`), Vergleich zweier Berichte (`benchmark.compare`), Kameraflug (`benchmark.path`), Szenen und Vorgaben als Daten (`benchmark.scene`, `benchmark.presets`), Stresstests als Daten samt Auswertung (`benchmark.stress`), Server als Daten (`benchmark.server`), Bericht der Mikrobenchmarks (`benchmark.micro`), Ablauf und Zeitgeber (`benchmark.schedule`), Messung je Frame (`benchmark.record`). Das Programm selbst: Welt der Szene (`benchmark.scene_world`), Lasten der Stresstests (`benchmark.workload`), Anzeige im Fenster (`benchmark.display`), die Läufe einer Szene (`benchmark.runner`), Server mit Bots (`benchmark.server_run`). `ngine_bench` (`micro/`) misst einzelne Funktionen der CPU mit Catch2 |

**Abhängigkeiten:** `apps/common` bindet fast alle Laufzeit-Module (`render`, `physics`, `voxel`,
`script`, `audio`, `animation`, `net`, `replication` …); Sandbox und Editor darüber, der Editor
zusätzlich `edit` und `editor_ui`.

**Threading:** Hauptthread mit der Spielschleife (feste Schritte für die Simulation,
[ADR 0044](../adr/0044-game-loop-phases-fixed-step-commands.md)); Systeme der Welt laufen im
`JobSystem`. Der Transport von Server und Client gehört dem Hauptthread; beim Listen-Server
verbindet sich der Host über eine Verbindung im Speicher wie jeder andere Client
([ADR 0055](../adr/0055-listen-server-script-worlds-net-events.md)).

**Fallstricke**

- `app.game_world` rechnet ohne Fenster und GPU; der dedizierte Server, `--headless --playground`,
  Sandbox und Editor nutzen sie, damit alle dieselbe Welt auf demselben Weg rechnen. Änderungen an
  der Simulation gehören dorthin, nicht in `ModelScene`.
- Spielwelt, Server und Client kennen keinen Inhalt. Eigene Komponenten und Systeme, die Spielfigur und eigene
  Aktionen auf dem Server (Werfen) kommen als `app::GameContent` herein: für Sandbox, Editor und Benchmark aus
  `sandbox_content()`. Server und Clients brauchen denselben Inhalt, sonst passt das Schema nicht. Ohne eigene
  Figur bekommen Spieler eine Kapsel ohne Körper (`create_figure()`).
- Server und Clients brauchen dieselben Aktionen in derselben Reihenfolge, die Tasten dürfen abweichen.
  Der Server bekommt sie bei `ServerSession::create()` aus der Belegung des Projekts
  (`InputBindings::load()`); Befehle mit anderen Aktionen lehnt er ab und meldet das einmal je Client.
  Wer im laufenden Spiel eine Aktion ergänzt, startet den Server neu.
- Rund 5 500 Zeilen in `apps/common` sind Engine-Code ohne eigenes Modul unter `engine/`
  (Auffälligkeit 3 der [Landkarte](README.md)); R7.3 entscheidet, was davon in die Engine wandert.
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

**Tests:** `tests/app/` (27 Testfälle: Spielwelt, Vorhersage, Terrain und Tageszeit übers Netz,
Listen-Server, Bots, Kommandozeile), `tests/benchmark/` (50 Testfälle, `[benchmark]`: Regeln, Kennzahlen
und Punktzahl gegen Hand-Werte, Bericht hin und zurück über JSON, Vergleich ohne und mit bekannter
Änderung, Kameraflug, Szenen, Stresstests, Server und Vorgaben samt den mitgelieferten, Ablauf,
Messung je Frame, Bericht der Mikrobenchmarks; ein Wächter prüft am Generator, dass kein Kameraflug durch Fels geht). Sandbox und Editor prüft die CI durch Starten (ohne Fenster, über
Xvfb und lavapipe).

## Im Detail

### Dedizierter Server (R5.1)

Der Server (`ngine_sandbox --server`, seit R5.5 `app::GameServer` in `apps/common/game_server.cppm`) rechnet über
`app::GameWorld` dieselbe Welt wie Sandbox und Editor, nur ohne Renderer und Audio
([ADR 0051](../adr/0051-game-world-dedicated-server.md)).

```mermaid
sequenceDiagram
    participant C as Client
    participant S as GameServer
    participant G as GameWorld
    C->>S: connect
    S->>G: Figur der Szene oder spawn_figure() des Spiels
    S->>G: bind_player(Figur, Aktionen des Clients)
    S->>C: Welcome, dann Possess (zuverlässig): Kennung der Figur
    loop jedes Bild des Clients
        C->>S: Actions (unzuverlässig): Hash der Belegung, Wert und Flanken jeder Aktion
    end
    loop jeder feste Schritt (60 Hz)
        S->>S: Aktionen übernehmen (ActionState::apply), Flanken einmal
        S->>G: steer_players(), update(1/60)
        S->>C: Snapshot alle zwei Schritte (30 Hz)
    end
```

- **Fester Takt:** Ein Bild des Servers ist genau ein fester Schritt; die Uhr (`TickClock`)
  bestimmt nur den Beginn des nächsten, hinkt der Server hinterher, holt er ohne Pause auf. So ist
  der Lauf ohne Clients bitgleich zu `--headless --playground` (`--track` und Prüfsumme der Lagen).
- **Eingabe pro Figur:** Jede Figur hat ein eigenes `ActionState`. Skripte bekommen die Entity,
  deren Skript läuft (`Host.Current` in C#), `Input` liest die für sie gebundenen Aktionen
  (`ScriptSystem::bind_input()`), sonst die allgemeinen. Figuren ohne Skript steuert
  `GameWorld::steer_players()` in C++.
- **Figuren:** Der erste Client bekommt die Figur der Szene, weitere eine neue auf einem Kreis um den
  Startpunkt (`GameContent::spawn_figure`, in der Sandbox aus `prefabs/player.prefab`); geht ein Client,
  verschwindet seine neue Figur, die der Szene bleibt stehen.
- Der Server meldet alle 300 Schritte Spieler, Entities, Körper und Rechenzeit pro Schritt und am
  Ende die Prüfsumme der Lagen.

### Listen-Server und Skripte im Netz (R5.5)

Ein Spieler hostet und spielt mit: Server und Client laufen im selben Prozess
([ADR 0055](../adr/0055-listen-server-script-worlds-net-events.md)).

```mermaid
flowchart LR
    subgraph host["Ein Prozess: Sandbox --host oder Editor"]
        subgraph ls["app::ListenServer"]
            sw["GameWorld (Server)<br/>Skript-Domäne: Server"]
            ss["ServerSession<br/>GameServer, replication::Server"]
        end
        subgraph cl["Client des Hosts"]
            nc["app::NetClient<br/>Spiegel, Terrain, Ereignisse"]
            cw["ModelScene bzw. Welt des Dokuments<br/>Skript-Domäne: Client"]
        end
        rt["eine ScriptRuntime"]
        jobs["ein JobSystem"]
        sw --- ss
        ss <-->|"Paar im Speicher<br/>(CreateSocketPair)"| nc
        nc --> cw
        sw -.- rt
        cw -.- rt
        sw -.- jobs
        cw -.- jobs
    end
    other["ngine_sandbox --client"] <-->|"UDP"| ss
```

- **`app::ServerSession`:** Transport, `replication::Server` und `app::GameServer`; `frame()`
  verarbeitet Nachrichten und Befehle, rechnet einen festen Schritt und schickt mit 30 Hz
  Schnappschüsse. Dedizierter Server, Listen-Server und Tests nutzen sie.
- **`app::ListenServer`:** eigene `GameWorld` (gefüllt von `load`, z. B. mit Spielplatz, Szene oder
  Sicherung des Editors), Session und `transport()` für `NetClient::connect_local()`; `advance(dt)` rechnet
  pro Bild des Hosts bis zu vier Server-Bilder.
- **Skript-Domänen:** `ScriptRuntime::create_domain(role)` und `select_domain()`; jedes
  `ScriptSystem` wählt vor jedem Aufruf in .NET seine Domäne. Rollen: `Local` alle Klassen,
  `Server` Klassen ohne `[Client]`, `Client` Klassen mit `[Client]` oder `[Everywhere]`. Bauen und
  Hot Reload einmal pro Prozess für alle Domänen.
- **Felder im Netz:** Der Server schreibt die Felder vor jedem Schnappschuss in die Komponenten
  (`store_fields`), der Client sichert sie vor einem Schnappschuss und liest sie danach zurück.
- **Ereignisse:** `Net.Broadcast()`/`Net.Send()` auf dem Server werden zur Nachricht `Event`
  (zuverlässig, an Clients, für die die Entity relevant ist, bzw. an den Besitzer),
  `Audio.Play` zur Nachricht `Sound` (unzuverlässig, Hörweite 50 m). `NetClient::deliver()` stellt
  beide zu, wenn `Mirror::render_tick()` ihren Tick erreicht: Ereignisse als `OnNetEvent` an die
  Skripte der Entity, Klänge an das `AudioSystem`.
- **Editor:** `editor::ListenPlay` legt den `ListenServer` aus `SceneDocument::copy_play_backup()`
  an, leert die Welt des Dokuments (`clear_while_playing()`) und verbindet sie als Spiegel; ein
  zweites, gesperrtes `SceneDocument` über der Server-Welt zeigt Szenenbaum und Inspector auf
  Wunsch dort. Beim Stoppen stellt `end_play()` die Welt bitgenau wieder her.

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
    M -->|je Szene oder Stresstest| R[run_scene]
    M -->|je Server| X[run_server: ServerSession und Bots über UDP]
    X --> B
    R --> W[SceneWorld: Welt, Terrain, Kamera, Renderer]
    R -->|nur Stresstest| L[Workload: Last je Stufe]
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
- **Grenzen des Server-Benchmarks:** ohne Skripte (das Paket soll ohne .NET laufen), die Bots graben
  und werfen nicht, und alle Spieler sind beieinander: Jeder bekommt jeden, das ist für die
  Replikation der teuerste Fall. Was verteilte Spieler an Terrain kosten, misst er nicht.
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
- **Paket:** ein Ordner mit beiden Programmen, `assets/` samt gekochtem Cache, `README.txt` und
  den Lizenzen der Fremdbibliotheken; unter Windows dazu die DLLs und die Laufzeit von MSVC. Er
  braucht weder Entwicklungsumgebung noch .NET. Die CI legt ihn als Artefakt `ngine-benchmark-linux`
  (ab Ubuntu 24.04) und `ngine-benchmark-windows` ab, gebaut mit eigenen Presets ohne Tracy. Selbst
  bauen (Windows entsprechend mit `windows-msvc-benchmark`):

  ```sh
  cmake --preset linux-clang-benchmark
  cmake --build --preset linux-clang-benchmark
  ./build/linux-clang-benchmark/apps/cook/ngine_cook
  cmake --install build/linux-clang-benchmark --component benchmark --prefix paket --strip
  ```

- **Messung auf dem Referenz-PC:** `measure_reference.ps1` (`tools/benchmark/`, im Paket für Windows)
  misst Server, Mikrobenchmarks, alle Vorgaben und Stresstests nacheinander, knapp zwei Stunden ohne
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
- `apps/common/`: Gemeinsamer Code von Sandbox und Editor: Zusammenbau der Simulation ohne GPU (`app.game_world`, R5.1, auch für `--headless` und Server), Standardszene mit Renderer, Audio und Kamera darüber (`app.model_scene`, seit R6.1 mit den Partitionen `:camera` für `FreeCamera` und `:content` für den Zusammenbau der Standardszene), Spielplatz und übriger Inhalt der Sandbox (`app.playground`; bis R7.3 mit Formen und Debug-Linien der Physik in `app.physics`, heute `app.model_shapes` und `app.collider_debug`), Spielfigur mit Steuerung, Kamera und Graben (`app.player`, R4.3; seit R6.3 mit der Komponente `Flashlight` und `aim_flashlights()`), Vorhersage der eigenen Figur als Client (`app.prediction`, R5.3), Server als Baustein (`app.game_server`: `GameServer`, `ServerSession`, `ListenServer`, R5.5; seit R6.1 je Klasse eine Partition `:players`, `:session`, `:listen` und `:shared` für Typen und Skripte der Clients), Lesen der Kommandozeile (`app.command_line`, R6.1) und Client mit Spiegel, Terrain, Ereignissen und Client-Skripten (`app.net_client`, R5.5), Materialtabelle des Terrains mit Hot Reload (`app.terrain_materials`, R4.3), Tabelle der Pflanzen mit Hot Reload (`app.vegetation`, R6.5), Staubwolken beim Graben (`app.dust`, R6.8), Start der Laufzeit für Skripte (`app.scripting`, R4.4), Prefabs, Eingabe.
