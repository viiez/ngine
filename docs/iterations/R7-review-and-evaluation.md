# R7: Review und Evaluation der Engine

- **Phase:** Konstruktion
- **Status:** in Arbeit (Plan abgestimmt: Reihenfolge am 20.12.2026, alle Punkte im Interview am
  21.12.2026)
- **Pull Requests:** #79 (Plan), [R7.1](R7.1-inventory-tools-ci.md), [R7.2](R7.2-benchmark.md),
  [R7.3](R7.3-architecture-review.md)

R7 ist der letzte Reifegrad der Konstruktion und führt zum Meilenstein M3. Die Engine ist in R1 bis
R6 schnell gewachsen (rund 83 000 Zeilen C++ in Engine und Apps mit 27 Systemen unter `engine/`,
dazu rund 8 200 Zeilen Slang); bevor der Spiel-Prototyp auf ihr aufbaut, treten viiez und Claude
einen Schritt zurück. R7 prüft die ganze Engine, misst sie mit einem eigenen Benchmark, räumt sie
auf und richtet sie auf ein neues Ziel aus: Leistung auf dem Niveau großer Engines.
Dieses Dokument hält den Plan für den ganzen Reifegrad und am Ende sein Review. Wie bisher bekommt
jede Iteration ein eigenes Dokument, einen eigenen PR und eine eigene Abnahme.

## Plan

**Ziel:** Am Ende von R7 kennen wir die Engine im Ganzen und im Detail und haben sie aufgeräumt.
Ein reproduzierbarer Benchmark fordert sie und zeigt jede Änderung als Vorher und Nachher. Jeder
Themenbereich ist geprüft: Struktur, Schnittstellen, Bugs, Engpässe und der Stand der Technik, mit
gemessenen Vorschlägen zur Leistung. Die Doku beschreibt jedes Modul so, wie es wirklich ist, und
`CLAUDE.md` ist ein schlanker Index mit Konventionen. Die CI gibt schnell Rückmeldung. Vision,
Zielbild und Roadmap sind an die Befunde angepasst, und klar ist, was vor dem Prototyp umgebaut sein
muss und was warten kann.

**Wünsche von viiez** (20.12.2026):

- **Architektur-Review (Big Picture) und Design-Review je Themenbereich:** Die Engine ist schnell
  gewachsen und muss aufgeräumt werden. Dazu gehört, Bugs und mögliche Engpässe der Leistung zu
  finden.
- **Doku:** Die Module aktuell dokumentieren, `CLAUDE.md` als Index mit Konventionen, damit Claude
  effizient arbeiten kann.
- **Benchmarks nach dem Vorbild von UNIGINE,** die die Engine fordern. Sie sind der Baustein für
  jede Optimierung.
- **Stand der Technik:** Prüfen, mit welchen Algorithmen, Datenstrukturen und Techniken (SSE, AVX
  usw.) wir Spitzenleistung erreichen. Neues Ziel: mit den großen Engines mithalten.
- **Zielbild anpassen** nach den Befunden und den daraus abgeleiteten Maßnahmen.
- **CI optimieren:** Sie läuft sehr lange (siehe [Ausgangslage der CI](#ausgangslage-der-ci)).
- **Referenz-Hardware:** Die RTX 3060 Ti bleibt Referenz; viiez prüft, ob eine zweite GPU zum
  Testen bereitsteht.
- **Vermerkt für später:** Konfigurierbare Einstellungen der Engine in einer Datei, die externe
  Werkzeuge wie die NVIDIA App optimieren können (PLAT-07, das Fazit ordnet sie ein).
- **Vermerkt für später:** Informationen zur Hardware zur Laufzeit (über Vulkan) und daraus eigene
  empfohlene Einstellungen (PLAT-08, das Fazit ordnet sie ein).

**Features und Schulden:** TOOL-09 (Benchmark), TOOL-10 (schnelle CI, neu), TOOL-11 (Sanitizer und
statische Analyse, neu), dazu die Schulden mit Frist R7: TD-95, TD-96, TD-98, TD-101, TD-102 und
TD-103.

### Aufteilung

Grundsatz aus der [Roadmap](../roadmap.md#r7-review-und-evaluation-der-engine): Schritt für Schritt
statt Big Bang, ein Themenbereich pro Iteration. Erst schaffen wir die Grundlagen (Überblick,
Werkzeuge, Messung), dann das Bild des Ganzen, dann die Details, zuletzt das Fazit.

```mermaid
flowchart LR
    r71["R7.1<br/>Bestandsaufnahme,<br/>Werkzeuge und CI"] --> r72["R7.2<br/>Benchmark"]
    r72 --> r73["R7.3<br/>Architektur-Review<br/>und Zielbild"]
    r73 --> move["Umzug<br/>der Module"]
    move --> det["R7.4 bis R7.11<br/>Design-Review<br/>je Themenbereich"]
    det --> r712["R7.12<br/>Fazit"]
```

| Iteration | Inhalt | Module | Schulden |
| --- | --- | --- | --- |
| R7.1 Bestandsaufnahme, Werkzeuge und CI | Landkarte der Engine (Module, Abhängigkeitsgraph, Zeilen, Tests und Abdeckung je Modul). `CLAUDE.md` als schlanker Index mit Konventionen und Verweisen in `docs/`. Werkzeuge, die Fehler automatisch finden: AddressSanitizer und UndefinedBehaviorSanitizer neben ThreadSanitizer, clang-tidy, Abdeckung der Tests; ihre Funde ergeben die erste Liste der Befunde. CI deutlich schneller | alle (Überblick), CI, `cmake/` | TD-06 (prüfen) |
| R7.2 Benchmark | Benchmark nach dem Vorbild von UNIGINE Superposition und Valley: feste Szenen mit Kameraflug, Stufen und Auflösung wählbar, Bilder pro Sekunde (Mittel, Minimum, Perzentile), CPU- und GPU-Zeit je System und Pass, Punktzahl, Bericht als Datei. Dazu Stressszenen über den Bedarf des Spielplatzes hinaus und Mikrobenchmarks der CPU-Systeme, die in der CI laufen können. Nimmt die Läufe aus dem Review von R6 auf | `apps/`, `ngine.profile`, Tests | TD-96 (Ursache messen) |
| R7.3 Architektur-Review und Zielbild | Das Ganze: Schichten und Abhängigkeiten, Verantwortungen der Module, Ablauf eines Bildes und Threading-Modell, Speicher, Fehlerbehandlung, Konfiguration. Übergreifende Entscheidungen zur Leistung (datenorientiertes Design, SIMD und Befehlssätze). Messbare Leistungsziele und Entwurf des Zielbilds, an dem sich die Detail-Reviews ausrichten | alle (Struktur) | – |
| R7.4 Fundament | Core, Jobs, Speicher, Mathematik (SIMD), Profiling, Plattform, Dateisystem, Eingabe | `core`, `jobs`, `memory`, `math`, `profile`, `platform`, `filesystem`, `input` | TD-116, TD-118, TD-119 |
| R7.5 Welt und Daten | ECS, Reflection, Serialisierung, Assets und Kochen, Prefabs | `world`, `scene`, `reflect`, `serialize`, `asset`, `cook` | TD-29, TD-114 |
| R7.6 RHI und Renderer | Größter Brocken (rund 17 400 Zeilen C++ und 8 200 Zeilen Slang); wird bei Bedarf geteilt, z. B. RHI und Render-Graph, dann die Pässe. Stufe Hoch zurück ins Budget | `rhi`, `render`, `meshlet`, `shaders`, `shader_compiler` | TD-81, TD-95, TD-98, TD-101, TD-102, TD-108, TD-109, TD-120, TD-122 |
| R7.7 Voxel-Terrain | Chunks, Meshing, Streaming, LOD, Deltas, Generator. Wasser in den Daten vorbereiten (ADR, siehe Roadmap) | `voxel`, `terrain` | TD-117, TD-122 |
| R7.8 Physik, Animation, Audio | Adapter für Jolt, Terrain-Kollision, Spielfigur, Animation, Mixer | `physics`, `animation`, `audio` | TD-48 (mit der SIMD-Entscheidung), TD-110, TD-122 |
| R7.9 Scripting | Hosting von .NET, Bindungen, Aufrufkosten zwischen C++ und C# | `script` | – |
| R7.10 Netz und Spielrahmen | Transport, Replikation, Vorhersage, Terrain übers Netz, Bandbreite; Spielwelt, Server, Client und Spielfigur | `net`, `replication`, `game` | TD-103, TD-112, TD-113, TD-115 |
| R7.11 Apps und Editor | Sandbox, Editor, gemeinsamer Code der Apps, Logik ohne UI | `apps/`, `edit`, `editor_ui` | TD-123 |
| R7.12 Fazit | Zielbild, Vision, Roadmap und Feature-Katalog anpassen; was vor dem Prototyp umgebaut sein muss und was warten kann; offene Entscheidungen (z. B. Bibliothek der Spiel-UI, UI-01); Planung von Wasser, Wolken und Wetter, Spiel-UI, Navigation und Klang; Einordnung von PLAT-07 und PLAT-08 | – | – |

Zwischen R7.2 und R7.3 wird Englisch zur Fachsprache im ganzen Code (TD-107, viiez, 24.12.2026), in
zwei PRs ohne andere Änderungen: erst Namen (Dateien, Assets, Skripte, Schalter), dann Texte (Log,
Fehlermeldungen, Oberfläche, CI). Reviews und Messungen nutzen so von Anfang an die endgültigen Namen;
der Benchmark vergleicht Berichte über die Namen der Szenen.

Reihenfolge der Detail-Reviews: von unten nach oben in den Schichten, damit Umbauten im Fundament
(z. B. SIMD in der Mathematik) den Modulen darüber zugutekommen, bevor wir diese prüfen. Der
Renderer kommt früh, weil dort das größte Problem der Leistung liegt (TD-102). Welche Befunde und
Qualitätsziele zu welcher Iteration gehören, steht im
[Zuschnitt aus R7.3](R7.3-architecture-review.md#zuschnitt-von-r74-bis-r711).

**Umzug der Module** (viiez, 25.12.2026): Vor R7.4 ziehen Module in sieben PRs an ihren neuen Platz
([U1 bis U7](R7.3-architecture-review.md#umzug), [ADR 0064](../adr/0064-layers-and-module-cut.md)), damit die
Reviews schon den neuen Zuschnitt prüfen. In dieser Zeit ändert kein anderer Thread Code.

**Warum nicht strikt der Benchmark zuerst,** wie in der Roadmap vorgeschlagen: Die Bestandsaufnahme
ist klein, macht jeden späteren Schritt schneller (Landkarte, Index in `CLAUDE.md`, schnelle CI) und
liefert über die Sanitizer eine erste Liste von Bugs, ohne dass wir den Code von Hand lesen. Der
Benchmark folgt direkt danach und steht vor jedem Umbau und jeder Optimierung.

**Warum das Big Picture vor den Details:** Die Detail-Reviews sollen sich am Zielbild ausrichten.
Umgekehrt würden wir Module einzeln polieren, die das Zielbild danach anders schneidet.

### Parallel arbeiten in R7

Wunsch von viiez, 25.12.2026; die Regeln stehen im [Prozess](../process.md#parallel-arbeiten). Lesen
und Bewerten geht überall gleichzeitig, denn jedes Review schreibt nur sein eigenes Dokument. Beim
Umbau zählt, welche Bereiche sich Dateien teilen. R7.3 hat die Wellen bestätigt und den Umzug ergänzt:

| Welle | Gleichzeitig | Warum |
| --- | --- | --- |
| 1 | Englische Namen (TD-107), daneben Plan und Interview von R7.3 | Die Umbenennung berührt fast alles, der Plan nur sein Dokument |
| 2 | Englische Texte (TD-107), daneben das Review von R7.3 | Texte ändern Zeilen, aber keine Namen, auf die sich Befunde beziehen |
| Umzug | Fehler F5 bis F8, dann der Umzug der Module (U1 bis U7), allein | Er berührt Importe in fast allen Dateien |
| 3 | Umbau des Fundaments (R7.4), daneben die Reviews der übrigen Bereiche | Alle anderen Bereiche importieren das Fundament |
| 4 | Umbau von Welt und Daten (R7.5), daneben Messungen und Pläne für den Renderer | Fast alle Bereiche hängen an der Welt; in 17 von 41 Commits änderte sich der Renderer mit |
| 5 | Renderer (R7.6), Voxel-Terrain (R7.7) und Physik, Animation, Audio (R7.8) | Am wenigsten gemeinsam: Voxel und Physik 2 von 24 Commits, Renderer und Physik 5 von 27, Renderer und Voxel 9 von 24. Das Format der Eckpunkte des Terrains gehört zum Renderer |
| 6 | Netz (R7.10) und Scripting (R7.9) nacheinander, neben dem, was aus Welle 5 noch läuft | 9 von 20 Commits änderten beide |
| 7 | Apps und Editor (R7.11), dann das Fazit (R7.12) | Die Anwendungen nutzen alle Module |

Gezählt sind die 289 Commits auf `main` seit dem 7.11.2026: Commits, die beide Bereiche ändern, von
allen Commits des kleineren Bereichs. Die Commits brachten meist Features quer durch die Schichten;
ein Umbau bleibt eher in seinem Bereich.

### Ausgangslage der CI

Letzter Lauf auf `main` (`566ed13`, 20.12.2026): rund 92 Minuten bis grün. Die drei Jobs laufen
parallel; die Dauer bestimmt der längste.

| Job | Dauer | Größte Schritte |
| --- | --- | --- |
| Linux (Clang 20, ThreadSanitizer) | 92 min | ThreadSanitizer 85 min (fünf Durchläufe der Tests; in früheren Läufen bis 125 min), Bauen 5 min |
| Windows (MSVC) | 75 min | Konfigurieren 40 min (vcpkg baut, obwohl der Cache bei anderen Läufen trifft), Testen 19 min, Bauen 7 min |
| Linux (Clang 20) | 71 min | Bilder und Fensterläufe über lavapipe und Xvfb 14 + 15 + 13 min, Testen 11 min, Bauen 10 min |

Ansätze für R7.1 (Auswahl in der Detailplanung):

- **Doku-PRs ohne Bauen:** Änderungen nur unter `docs/` brauchen keinen Bau (Filter auf Pfade), nur
  eine Prüfung der Doku (TOOL-05).
- **ThreadSanitizer:** ein Durchlauf pro PR, fünf Durchläufe nachts oder auf `main`; Build mit
  Optimierung (`-O1`), Tests aufteilen und parallel.
- **Windows:** klären, warum vcpkg beim Konfigurieren baut (Schlüssel des Caches, Binär-Cache von
  vcpkg), Tests parallel.
- **Linux:** Fensterläufe und Bilder im Release-Build statt im Debug-Build, in einem eigenen Job
  parallel zu den Tests, Tests mit `ctest -j`.
- **Bauen:** Cache für Kompilate prüfen (ccache oder sccache mit C++-Modulen), eigenes Image mit
  Werkzeugen (TD-06).

### Leitlinien für alle Iterationen

- **Ingenieursmäßige Softwareentwicklung** (Grundsatz von viiez für Claude und alle Agenten,
  21.12.2026): Ziele und Anforderungen messbar, bevor gebaut wird; Entscheidungen belegt durch
  Messung, Quelle oder Begründung, schwer umkehrbare als ADR; Entwurf vor Umsetzung; jede Änderung
  verifiziert und nachvollziehbar von Befund über Maßnahme bis Nachweis (Test oder Messung). Der
  Grundsatz steht auch in `CLAUDE.md`.
- **Prinzipien des Entwurfs SOLID, DRY und KISS** (Wunsch von viiez, 22.12.2026): Das
  Architektur-Review (R7.3) und jedes Design-Review prüfen den Code dagegen, mit Augenmaß wie in
  den [Grundsätzen](../process.md#grundsätze) beschrieben (in heißen Pfaden geht datenorientierter
  Entwurf vor). Verstöße sind Befunde der Art Struktur; der Agent für Software-Architektur prüft
  sie ausdrücklich. Damit der Abbau nachweisbar ist, legt R7.3 für DRY einen Messwert fest (Anteil
  doppelten Codes mit einem Werkzeug, z. B. PMD CPD) und hält den Ausgangswert fest.
- **Spezialisierte Agenten im Review** (Wunsch von viiez, 21.12.2026): Jedes Review setzt
  spezialisierte Agenten ein, die den Code aus ihrer Sicht prüfen, z. B. Experte für Game Engines,
  Sicherheit (vor allem Netzwerk), Algorithmen und Datenstrukturen, Software-Architektur und
  Engineering. Ihre Vorschläge fließen an der passenden Stelle in die Befunde und den Plan zur
  Verbesserung ein; die Rollen legt die Abstimmung fest. Jeder Agent bekommt die
  Fachbegriffe (Anker) seiner Rolle aus dem [Werkzeugkasten](../review-methods.md) mit (viiez,
  25.12.2026).
- **Messen vor Optimieren:** Jede Optimierung hat einen Messwert vorher und nachher aus dem
  Benchmark oder einem Mikrobenchmark, im Release-Build auf der Referenz (RTX 3060 Ti, 1920 × 1080).
  Ohne Messung kein Umbau aus Gründen der Leistung.
- **Refactoring ändert kein Verhalten:** Tests, Prüfsummen (Generator, Vegetation) und Bilder der
  CI bleiben gleich. Was Verhalten ändert, ist ein eigener, benannter Schritt.
- **Befunde mit Schwere und Art:** Jedes Review hält seine Befunde in einer Tabelle fest (Art: Bug,
  Struktur, Leistung, Doku; Schwere; Maßnahme). Kleine Umbauten setzen wir gleich um, große kommen
  mit Frist ins [Schuldenregister](../tech-debt.md).
- **Stand der Technik mit Quellen:** Vorschläge nennen Verfahren, Quelle (Vortrag, Paper, Engine)
  und den erwarteten Gewinn und Aufwand.
- **Doku im selben PR:** Jede Iteration bringt die Doku ihrer Module auf den Stand des Codes.
- **Auch drastische Schritte sind erlaubt** (viiez, 25.12.2026), z. B. eine Bibliothek durch eigenen Code
  ersetzen. Wer sie vorschlägt oder gefragt wird, antwortet ehrlich: Messung, Aufwand, was dagegen spricht und
  wann wir neu entscheiden. Erstes Beispiel:
  [Physik in R7.3](R7.3-architecture-review.md#physik-jolt-behalten-wechseln-oder-selbst-bauen).
- **Bugs zuerst mit Test:** Ein gefundener Bug bekommt einen Test, der ihn zeigt, und dann die
  Korrektur.

**Risiken:**

- **Umfang:** Zwölf Iterationen über die ganze Engine. Gegenmittel: feste Reihenfolge, je
  Iteration ein Themenbereich, große Umbauten als Schulden mit Frist statt sofort.
- **Refactoring bricht Verhalten:** Gegenmittel: Tests, Prüfsummen und Bilder als Netz, Benchmark
  vorher und nachher, kleine Schritte.
- **Optimierung ohne Ende:** Gegenmittel: messbare Ziele aus R7.3; was das Ziel erreicht, ist fertig.
- **Nur eine Referenz-GPU:** Ergebnisse können für NVIDIA passen und auf AMD oder Intel nicht.
  Gegenmittel: zweite GPU, wenn verfügbar; lavapipe in der CI prüft nur Korrektheit.

**Ergebnis am Ende von R7** (viiez, 21.12.2026): ein angepasstes Zielbild und ein konkreter Plan
für Refactoring und Verbesserung der Engine.

**Abnahme:** die Abnahmen der Iterationen, dazu am Ende ein Review des ganzen Reifegrads mit dem
Benchmark auf allen Stufen (vorher, also Stand R6, und nachher) und dem Szenario aus R6 ohne
Fehler.

### Zur Abstimmung

Wir sind die Punkte am 21.12.2026 in einem Interview einzeln durchgegangen; jeder hat hier sein
Ergebnis.

1. **Reihenfolge der Aufgaben:** Bestandsaufnahme, Werkzeuge und CI; Benchmark;
   Architektur-Review und Zielbild; Design-Reviews von unten nach oben; Fazit. **Ergebnis**
   (viiez, 20.12.2026): passt, dazu die Optimierung der CI und die Einstellungen für externe
   Werkzeuge als Vermerk. Den ganzen Ablauf hat viiez am 21.12.2026 bestätigt.
2. **R7.1 im Detail:** Inhalt der Landkarte, Form der Doku je Modul (z. B. eigene Seiten unter
   `docs/modules/` statt eines großen `architecture.md`), Aufbau von `CLAUDE.md` als Index, Auswahl
   der Werkzeuge, Ziel für die Dauer der CI.
   **Ergebnis** (viiez, 21.12.2026, Interview Block A und B, alles wie vorgeschlagen):
   - **Agenten im Review:** sieben Rollen: Game Engine, Sicherheit (Fokus Netz), Algorithmen und
     Datenstrukturen, Software-Architektur und Engineering, GPU und Grafik, Low-Level-Leistung
     (Cache, SIMD, Speicherlayout), Nebenläufigkeit. Je Themenbereich die passenden, Architektur
     und Algorithmen immer. Claude führt die Ergebnisse zusammen, prüft jeden Befund am Code und
     verwirft Unbelegtes mit Begründung.
   - **Doku je Modul** als eigene Seite unter `docs/modules/<system>.md` (Aufgabe, Schnittstelle,
     Abhängigkeiten, Threading, Fallstricke); `architecture.md` wird zum Überblick.
   - **`CLAUDE.md` als Index** mit höchstens rund 120 Zeilen: Bauen, Konventionen in Kurzform,
     Karte der Module mit Links; Details stehen in `docs/`.
   - **Werkzeuge:** ASan und UBSan als gemeinsames Preset, clang-tidy mit den Gruppen bugprone,
     performance und concurrency, Abdeckung mit llvm-cov nachts.
   - **CI:** Ein PR ist in unter 30 Minuten grün; ThreadSanitizer einmal pro PR und fünfmal
     nachts; PRs nur mit Doku ohne Bauen.
3. **Benchmark im Detail:** Szenen und Flüge, Stressszenen, Punktzahl, Format des Berichts,
   Mikrobenchmarks (Catch2 oder eigene Bibliothek), Regressionen in der CI.
   **Ergebnis** (viiez, 21.12.2026, Interview Block C, wie vorgeschlagen):
   - **Eigene App `ngine_benchmark`** mit Vorgaben wie bei Superposition („1080p Hoch“, „1440p
     Ultra“, „4K Hochskaliert“) und freier Wahl von Stufe und Auflösung. Sie ersetzt die
     Voxel-Demo der Sandbox (`--voxel-demo`, `--flight`): Was taugt, übernimmt der Benchmark,
     der Rest fällt weg, ebenso die Schritte der CI dazu.
   - **Drei deterministische Szenen** mit Kameraflug, je rund 60 Sekunden: Tal am Tag, Nacht im
     Nebel, Höhle mit Raytracing und indirektem Licht.
   - **Stresstests** je Grenze (Physikkörper, Figuren, Lichter, Dauergraben, Sichtweite) und ein
     **Server-Benchmark ohne GPU** mit simulierten Spielern, der in der CI läuft.
   - **Bericht** als JSON und als Zusammenfassung: Hardware und Treiber, Commit, Einstellungen,
     Bilder pro Sekunde (Mittel, 1 %- und 0,1 %-Low), Perzentile der Bildzeit, GPU je Pass, CPU je
     System, VRAM und RAM; `--compare` für zwei Berichte mit Schwelle gegen Rauschen.
   - **Punktzahl** aus dem geometrischen Mittel der Bilder pro Sekunde über die Szenen, vergleichbar
     bei gleicher Version des Benchmarks.
   - **Mikrobenchmarks** mit Catch2 `BENCHMARK`; in der CI als Trend und grober Wächter, verbindlich
     auf dem PC.
4. **Messbare Leistungsziele:** Was „mithalten mit großen Engines“ für NGine heißt (Bildzeit je
   Stufe und Auflösung, Sichtweite, Zahl der Objekte, Lichter und Figuren, Ladezeiten).
   **Ergebnis** (viiez, 21.12.2026, Interview Block D, wie vorgeschlagen; erster Wurf, der
   [Ist-Stand](R7.2-benchmark.md#review) steht in R7.2, R7.3 schärft nach):
   - **Referenz-PC:** RTX 3060 Ti, Intel Core i7-11700F (8 Kerne, 16 Threads, AVX2 und AVX-512),
     16 GB DDR4.
   - **GPU, 1920 × 1080, alle drei Szenen:** Hoch im Mittel unter 8 ms und 1 %-Low über 100 Bilder
     pro Sekunde; Ultra mindestens 60 Bilder pro Sekunde auch im 1 %-Low; 2560 × 1440 auf Hoch mit
     Hochskalieren unter 8 ms.
   - **CPU:** Simulation und Vorbereitung des Renderers zusammen unter 4 ms pro Bild auf dem
     Hauptthread, kein Bild über 33 ms in den Szenen.
   - **Skalierung:** 1 Mio. Pflanzen und 100 000 Objekte sichtbar, 1 024 Lichter, 500 animierte
     Figuren, 5 000 bewegte Physikkörper, Sichtweite 4 km, 64 Spieler auf einem Server, Spielplatz
     aus dem Cache in unter 3 Sekunden geladen.
   - **Nachgeschärft in R7.3** (viiez, 25.12.2026): 75 000 statt 1 Mio. Pflanzen im Bild, und unter jeder Last
     einzeln 60 Bilder pro Sekunde und höchstens 4 ms auf dem Hauptthread. Es gelten die Qualitätsziele Q1 bis
     Q15 in der [Architektur](../architecture.md#qualitätsziele).
   - **Vergleich mit großen Engines** über veröffentlichte Kosten je Technik statt eines Nachbaus
     der Szenen in Unreal oder Unity.
   - **Techniken anderer Engines:** Der Agent für Game Engines prüft, mit welchen Techniken große
     Engines ihre Leistung erreichen, und ob wir sie sinnvoll übernehmen können. Verfahren nach
     dem Stand der Technik haben Vorrang.
5. **SIMD und Befehlssätze:** Mindest-Befehlssatz (z. B. x86-64-v2 oder v3 mit AVX2) oder Auswahl
   zur Laufzeit, eigene Mathematik oder Bibliothek, Zusammenhang mit TD-48 (Jolt).
   **Ergebnis** (viiez, 21.12.2026, Interview Block E, wie vorgeschlagen):
   - **Mindest-Befehlssatz x86-64-v3** (AVX2, FMA, BMI2) für die ganze Engine, fest beim Bauen.
     AVX-512 nur gezielt mit Auswahl zur Laufzeit, wenn eine Messung es rechtfertigt. Umsetzung mit
     Messung vorher und nachher und ADR in R7.4.
   - **Bitgleichheit:** Generator und Vegetation bleiben bei `-ffp-contract=off`, die Prüfsummen
     wachen weiter. Jolt bekommt dieselben Schalter (TD-48).
   - **Eigene dünne SIMD-Schicht** in `ngine.math` (Typen für 4 und 8 Lanes über Intrinsics) statt
     einer Bibliothek wie Highway, die vieles über Makros steuert.
   - **Stand nach R7.4:** Befehlssatz und SIMD-Schicht kommen erst mit dem ersten Code, der davon messbar schneller wird
     ([SIMD-Schicht](R7.4-foundation.md#zur-abstimmung), [Befehlssatz](R7.4-foundation.md#befehlssatz-x86-64-v3)).
   - **Struct of Arrays in heißen Pfaden** (Transforms, Culling, Animation, Abgleich mit der Physik),
     geprüft je Modul vom Agenten für Low-Level-Leistung.
6. **Umgang mit Befunden:** was sofort umgebaut wird, was als Schuld mit Frist kommt, was bis
   nach dem Prototyp wartet.
   **Ergebnis** (viiez, 21.12.2026, Interview Block F, wie vorgeschlagen):
   - **In der Iteration selbst:** Bugs (zuerst mit Test), kleine Umbauten bis etwa einen Tag, Doku.
     Größeres kommt in den Plan für Refactoring und Verbesserung am Ende von R7.
   - **Umsetzung des großen Plans nach R7** in eigenen Reifegraden vor dem Prototyp. Ausnahme: TD-102
     (Stufe Hoch über Budget) bleibt als erster Fall für den Benchmark in R7.6.
   - **Jeder Befund** hat Art, Schwere (kritisch, hoch, mittel, niedrig), Aufwand (S, M, L) und bei
     Leistung den erwarteten Gewinn in ms. Kritische Befunde zur Sicherheit beheben wir sofort.
     Was offen bleibt, kommt ins Schuldenregister; der Plan am Ende verweist darauf.
7. **Zusätzliche Prüfungen:** Fuzzing für Serialisierung und Netzpakete, Lade- und Bauzeiten,
   zweite GPU (viiez prüft die Verfügbarkeit).
   **Ergebnis** (viiez, 21.12.2026, Interview Block G, wie vorgeschlagen):
   - **Fuzzing mit libFuzzer** für Netzpakete, Serialisierung und das Laden von Assets; die Ziele
     legt R7.1 an, ausgewertet wird in den jeweiligen Iterationen.
   - **Lade- und Bauzeiten** als Ausgangswert in R7.1 (Bauzeit je Modul, Start bis erstes Bild).
   - **Zweite GPU** optional: Steht sie bereit, misst R7.2 dort mit.
8. **Einstellungen für externe Werkzeuge und eigene Empfehlungen** (PLAT-07, PLAT-08): nur
   vermerkt; das Fazit ordnet sie ein. **Ergebnis:** so vermerkt (viiez, 20.12.2026).
