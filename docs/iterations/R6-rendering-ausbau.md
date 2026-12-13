# R6: Rendering-Ausbau

- **Phase:** Konstruktion
- **Status:** in Arbeit (Plan abgestimmt mit dem Merge von #66)
- **Pull Requests:** #66 (Plan), #67 ([R6.1](R6.1-instanzen-und-aufraeumen.md)), #69 ([R6.2](R6.2-bildaufbau.md)), #70 ([R6.3](R6.3-lichter-im-dunkeln.md)), #71 ([R6.4](R6.4-himmel-tag-nacht-und-nebel.md)), #72 ([R6.5](R6.5-vegetation-und-wind.md)), #73 ([R6.6](R6.6-raytracing-und-globale-beleuchtung.md))

R6 ist der sechste Reifegrad der Konstruktion. Ursprünglich sollte er nach dem Review der Engine
kommen; nach dem Abschluss von R5 hat viiez ihn vorgezogen, damit das Review (R7) den umgebauten
Renderer prüft und sein Benchmark nicht gleich veraltet ([Roadmap](../roadmap.md)). Wie R1 bis R5
ist R6 zu groß für eine Iteration; wir teilen ihn in sechs Iterationen, jede mit eigenem Dokument,
eigenem PR und eigener Abnahme auf dem PC. Dieses Dokument hält den Plan für den ganzen Reifegrad
und am Ende sein Review.

## Plan

**Ziel:** Aus einer gut beleuchteten Testwelt wird eine Welt mit Stimmung. Die Sonne wandert über
einen physikalisch berechneten Himmel, der Abend färbt das Licht, die Nacht ist wirklich dunkel,
und Nebel zieht durch die Täler. Taschenlampe, Laterne und Fackeln werfen Schatten und streuen ihr
Licht im Nebel; Gras und Bäume wachsen auf dem Terrain und bewegen sich im Wind. Wo die GPU
Raytracing kann, kommen weiche Schatten, Verdeckung und indirektes Licht dazu, etwa in einer
gegrabenen Höhle; ohne Raytracing bleibt alles lauffähig mit einfacheren Verfahren. Das Bild ist
geglättet, und jeder Effekt hat eine Qualitätsstufe, damit die Engine auch auf integrierter Grafik
läuft. Der Renderer hält dafür seine Instanzen dauerhaft auf der GPU, statt sie jedes Bild neu zu
schreiben.

**Features:** REND-11 (Bloom, Belichtung, Farbkorrektur), REND-12, REND-14, REND-17 (neu:
Kantenglättung und Qualitätsstufen), NAT-01 bis NAT-05. Schulden mit Frist R6: TD-24, TD-25,
TD-43, TD-46 und TD-67. Dazu das Teilen großer Dateien, die R6 anfasst (aus dem Review von R5).

### Aufteilung

```mermaid
flowchart LR
    r61["R6.1<br/>Instanzen auf der GPU<br/>und Aufräumen"] --> r62["R6.2<br/>Bildaufbau"]
    r61 --> r63["R6.3<br/>Lichter im Dunkeln"]
    r62 --> r64["R6.4<br/>Himmel, Tag-Nacht<br/>und Nebel"]
    r63 --> r64
    r61 --> r65["R6.5<br/>Vegetation und Wind"]
    r64 --> r65
    r64 --> r66["R6.6<br/>Raytracing und<br/>globale Beleuchtung"]
    r65 --> r66
```

| Iteration | Inhalt | Features und Schulden | Abnahme |
| --- | --- | --- | --- |
| R6.1 Instanzen auf der GPU und Aufräumen | Instanzen leben dauerhaft im GPU-Speicher; geschrieben werden nur neue, entfernte und bewegte, die Lage als Gitterzelle und Versatz ([ADR 0012](../adr/0012-64bit-world-coordinates.md)). Gruppen der Meshlets entstehen nur neu, wenn Netze dazukommen oder wegfallen. Durchsichtige Netze laufen über denselben Weg: Prüfung auf der GPU, Sortieren je Teilnetz, Schatten mit Alpha-Maske. Qualitätsstufen (Niedrig, Mittel, Hoch, Ultra) als Einstellungen des Renderers, die jede spätere Iteration erweitert. `game_server.cppm`, `main.cpp` der Sandbox und `model_scene.cppm` werden geteilt, ohne Verhalten zu ändern. Messlauf im Release-Build auf dem PC als Ausgangswert für R6 | TD-46, TD-43, REND-17 (Stufen) | Auf dem Flug über 4 km fällt die CPU-Zeit für Instanzen und Gruppen deutlich unter die heutigen 0,09 ms im Median und 0,9 ms im 99. Perzentil; bei 2 000 ruhenden Körpern schreibt der Renderer fast nichts pro Bild (Statistik). Durchsichtige Netze werden auf der GPU aussortiert und werfen Schatten. Messwerte im Release-Build auf dem PC stehen im Dokument. Alle Tests und Prüfsummen unverändert grün |
| R6.2 Bildaufbau | Bewegungsvektoren für Kamera, bewegte und verformte Netze und Terrain; temporale Kantenglättung (TAA) mit Begrenzung auf die Nachbarschaft und Nachschärfen. Bloom aus einer Kette verkleinerter Bilder, automatische Belichtung aus einem Histogramm mit Grenzen pro Szene, Farbkorrektur über eine 3D-Tabelle. Fenster „Rendering“ im Editor mit Stufen und Reglern | REND-17 (TAA), REND-11 | Kanten flimmern beim Flug nicht mehr, Figuren und Kisten ziehen keine Schlieren (Sichtprüfung); Bloom an der Laterne; die Belichtung folgt beim Gang in eine Grube, ohne die Nacht hell zu rechnen; TAA abschaltbar; Kosten je Pass gemessen |
| R6.3 Lichter im Dunkeln | Clustered Shading: Lichter per Compute in Zellen des Sichtstumpfs (Froxel), pro Pixel nur die Lichter der Zelle. Schatten für ausgewählte Spot- und Punktlichter in einem Atlas mit Budget und Vorrang nach Nähe und Größe auf dem Bild. Taschenlampe der Spielfigur als Spotlicht mit Schatten, ein- und ausschaltbar über eine Aktion und repliziert. Flackern der Laterne als Darstellung auf dem Client | TD-24, TD-25, TD-67 | 256 Lichter auf dem Spielplatz kosten im Vorwärts-Pass höchstens so viel wie heute 32 (Messung vorher und nachher); Taschenlampe und Laterne werfen Schatten von Kisten und Figuren; zwei Clients sehen die Taschenlampe des anderen und dasselbe Flackern, ohne dass der Server die Intensität jedes Bild schickt |
| R6.4 Himmel, Tag-Nacht und Nebel | Atmosphäre mit Tabellen für Durchlässigkeit, Mehrfachstreuung und Himmel sowie Luftperspektive für ferne Flächen. Sonne und Mond nach Tageszeit, Sterne, Umgebungslicht aus dem Himmel statt fester Himmel- und Bodenfarbe. Tageszeit als globale Komponente, die der Server vorgibt und repliziert. Volumetrischer Nebel in einem Froxel-Gitter (dasselbe wie für die Lichter): Dichte aus Höhe und Rauschen, Streuung von Sonne mit Kaskaden und von Lichtern mit ihren Schatten, über Bilder geglättet; Durchsichtiges liest den Nebel mit | NAT-04, NAT-03, NAT-05 | Ein Tag im Zeitraffer ohne Sprünge in Licht und Belichtung; Nebel im Tal am Morgen; nachts ist die Taschenlampe als Lichtkegel im Nebel zu sehen; Server und zwei Clients haben dieselbe Tageszeit; auf Stufe Niedrig läuft der Nebel mit gröberem Gitter |
| R6.5 Vegetation und Wind | Gras, Büsche und Bäume, verteilt je Chunk nach Material, Neigung und Seed in Jobs; Graben entfernt Pflanzen, wo das Terrain wegfällt. Zeichnen als GPU-getriebene Instanzen mit Meshlets, Ausblenden in der Ferne, Schatten nur in der Nähe. Wind als Feld aus Richtung, Stärke und Böen im Shader. Stämme der Bäume als Kollision in den Chunks der Stufe 0 auf Server und Client, aus derselben Verteilung | NAT-01, NAT-02 | Wiese mit Gras und Wald auf dem Spielplatz, flüssig auf dem Flug über 4 km; die Figur läuft durchs Gras und stößt an Stämme; eine Grube nimmt die Pflanzen mit, bei beiden Clients; Verteilung auf Linux und Windows bitgleich (Prüfsumme) |
| R6.6 Raytracing und globale Beleuchtung | Beschleunigungsstrukturen in der RHI (BLAS je Mesh und je Chunk in der Nähe, TLAS pro Bild aus den Instanzen auf der GPU), Bau mit Budget pro Bild. Mit Ray Queries: weiche Schatten der Sonne, Verdeckung (AO) und indirektes Licht über ein Gitter aus Probes um die Kamera, über Bilder gefiltert. Ohne Raytracing: Schattenkarten, Verdeckung im Bildraum und Umgebungslicht aus dem Himmel | REND-14, REND-12 | Auf dem PC: weiche Schatten, Licht aus einer Öffnung fällt in eine gegrabene Höhle und hellt sie indirekt auf; Umschalten mit `--baseline` zeigt den Rückfall; ein frisch gegrabener Chunk bekommt seine Struktur ohne Ruckler; Kosten je Pass gemessen |

Nicht in R6, damit der Reifegrad in überschaubarer Zeit fertig wird:

- **Benchmark:** Er ist die erste Iteration von R7 und baut auf den Qualitätsstufen und Messläufen
  aus R6 auf. R6 misst je Iteration mit `--flight` und dem Spielplatz.
- **Hochskalieren** (FSR, DLSS, XeSS) und dynamische Auflösung: TAA ist die Grundlage dafür;
  der Zeitpunkt hängt an den Messungen im Review.
- **Wetter, Wolken und Wasser** (NAT-06, NAT-07): Der Himmel bekommt in R6 keine volumetrischen
  Wolken; Regen und Wasser kommen mit dem Spiel.
- **Raytracing-Pipelines, Spiegelungen und Pfadverfolgung:** R6 nutzt nur Ray Queries in Compute-
  und Fragment-Shadern. Spiegelungen bleiben beim Umgebungslicht aus dem Himmel.
- **Bäume fällen und Pflanzen sammeln:** Vegetation ist in R6 Darstellung plus Kollision der Stämme;
  Gameplay damit kommt mit dem Prototyp.
- **Spiel-UI** (UI-01, UI-02): Das Review entscheidet über die Bibliothek.

### Entwurf

```mermaid
flowchart TB
    subgraph frame["Ein Bild im Render-Graph"]
        inst["Instanzen auf der GPU<br/>(nur Änderungen)"] --> cull["Prüfung: Stumpf, Kegel, Hi-Z"]
        cull --> shadows["Schatten: Kaskaden<br/>und Atlas lokaler Lichter"]
        cull --> depth["Tiefe und<br/>Bewegungsvektoren"]
        depth --> froxel["Froxel-Gitter:<br/>Lichter und Nebel"]
        tlas["TLAS (nur mit Raytracing)"] --> gi["Probes, AO,<br/>weiche Schatten"]
        sky["Atmosphäre:<br/>Tabellen und Himmel"] --> froxel
        shadows --> fwd["Vorwärts-Pass<br/>(undurchsichtig, Vegetation)"]
        froxel --> fwd
        gi --> fwd
        sky --> fwd
        fwd --> trans["Durchsichtiges<br/>mit Nebel"]
        trans --> taa["TAA"]
        taa --> post["Bloom, Belichtung,<br/>Farbkorrektur, Tone Mapping"]
    end
    settings["RenderSettings<br/>(Qualitätsstufe)"] -.-> frame
    tod["Tageszeit<br/>(global, vom Server)"] -.-> sky
```

- **Instanzen auf der GPU (TD-46):** Der Renderer hält pro `MeshRenderer`, Teilnetz und Chunk
  einen festen Platz im Instanzpuffer. Neue, entfernte und bewegte Instanzen sammelt er über die
  Änderungserkennung der Welt und schreibt nur sie, als Liste kleiner Kopien in einem Compute-Pass.
  Die Lage steht als Gitterzelle und Versatz in `f32`, der Shader rechnet relativ zur Kamera wie
  heute. Das ergänzt [ADR 0043](../adr/0043-gpu-driven-meshlets.md) und ist Voraussetzung für die
  Vegetation (hunderttausende Instanzen) und die TLAS in R6.6.
- **Qualitätsstufen:** Eine Struktur `RenderSettings` mit Stufe und einzelnen Werten
  (Schattenauflösung, Zahl der Schatten im Atlas, Gitter des Nebels, Dichte der Vegetation,
  Raytracing an oder aus). Stufen sind Vorgaben, einzelne Werte lassen sich überschreiben. Die
  Sandbox nimmt `--quality`, der Editor zeigt sie im Fenster „Rendering“. Der Benchmark in R7
  läuft über dieselben Stufen.
- **Ein Froxel-Gitter für Lichter und Nebel:** Clustered Shading und volumetrischer Nebel teilen
  sich die Einteilung des Sichtstumpfs (z. B. 160 × 90 × 64 Zellen auf Hoch, exponentiell in der
  Tiefe). R6.3 legt das Gitter für die Lichter an, R6.4 schreibt den Nebel hinein. Das ergänzt
  [ADR 0028](../adr/0028-lights-cascaded-shadows.md).
- **Schattenatlas:** Eine Tiefentextur (Vorschlag 4096², Stufe Niedrig 2048²) mit Kacheln für
  Spotlichter und sechs Kacheln je Punktlicht. Welche Lichter Schatten bekommen, entscheidet eine
  Flagge am Licht (`casts_shadows`) und das Budget der Stufe, sortiert nach Nähe und Größe auf dem
  Bild. Die Taschenlampe hat immer Vorrang.
- **Atmosphäre:** Nach Hillaire (2020): kleine Tabellen für Durchlässigkeit und Mehrfachstreuung
  (nur neu, wenn sich die Atmosphäre ändert), die Himmelsansicht pro Bild in geringer Auflösung,
  Luftperspektive als kleines 3D-Gitter. Aus der Himmelsansicht entsteht das Umgebungslicht
  (sphärische Harmonische), das `Lighting::sky_color` und `ground_color` ersetzt.
- **Tageszeit:** Eine globale Komponente `TimeOfDay` (Uhrzeit, Tempo, Tag im Jahr) und eine
  Komponente `Atmosphere` für Parameter der Luft und des Nebels, beide reflektiert, in der Szene
  gespeichert und im Inspector bearbeitbar. Der Server rechnet die Uhr im festen Schritt und
  repliziert `TimeOfDay` wie die übrigen globalen Komponenten; Clients glätten. Sonne und Mond
  folgen daraus als `DirectionalLight`. Skripte lesen die Uhrzeit (z. B. für Laternen, die abends
  angehen).
- **Vegetation:** Die Verteilung rechnet pro Chunk der Stufe 0 bis 2 aus Seed, Material, Neigung
  und Dichtefeld, nach den Regeln für Bitgleichheit aus
  [ADR 0039](../adr/0039-deterministic-noise-rule-generator.md), damit Server und Client dieselben
  Stämme haben, ohne sie zu übertragen. Pflanzenarten stehen in einem Asset (Modelle, Dichte,
  Materialien des Terrains, Wind), wie die Materialtabelle des Terrains. Gras ist ein eigener,
  sehr einfacher Weg (Halme aus wenigen Dreiecken, im Shader erzeugt), Büsche und Bäume sind
  Instanzen mit Meshlets. Die Modelle sind freie Assets (CC0) mit `.meta`-Datei.
- **Raytracing in der RHI:** Neue Typen für Beschleunigungsstrukturen und Ray Queries hinter der
  RHI; Bau und Verdichten der BLAS in einem Pass des Graphen mit Budget. Terrain nur in der Nähe
  (Stufe 0 und 1), Figuren mit verformten Eckpunkten aus dem Skinning-Pass. Probes nach dem Muster
  von DDGI: ein Gitter in Kaskaden um die Kamera, wenige Strahlen pro Probe und Bild, Bestrahlung
  und Abstand in kleinen Texturen.
- **Server ohne GPU bleibt:** Vom Rendering-Ausbau rechnet der Server nur Tageszeit und
  Kollision der Stämme. Alles andere steht im Renderer und in `ModelScene`.
- **Große Dateien zuerst teilen:** R6 fasst drei der größten Dateien an. `game_server.cppm`
  (rund 770 Zeilen, vier Klassen) bekommt die Tageszeit und die Taschenlampe im Netz,
  `main.cpp` der Sandbox (rund 950 Zeilen, über 30 Schalter) neue Schalter für Stufen und Demos,
  `model_scene.cppm` (rund 1 140 Zeilen) Tageszeit, Taschenlampe, Vegetation und Einstellungen.
  R6.1 teilt sie, bevor sie weiter wachsen: `game_server.cppm` in eine Datei je Klasse
  (`GameServer`, `ServerSession`, `ListenServer`) und die Bindung der Skripte; `main.cpp` in das
  Lesen der Schalter (eigene Partition mit Tests) und eine Tabelle der Modi; `model_scene.cppm` in
  Zusammenbau, Laden der Szene und Steuerung der Kamera. Rein mechanisch, ohne neues Verhalten.
- Voraussichtliche ADRs: Instanzen dauerhaft auf der GPU und Qualitätsstufen (R6.1, ergänzt ADR
  0043), TAA und Nachbearbeitung (R6.2), Froxel-Gitter und Schattenatlas (R6.3, ergänzt ADR 0028),
  Atmosphäre, Tageszeit und Nebel (R6.4), Vegetation mit deterministischer Verteilung (R6.5),
  Raytracing in der RHI und globale Beleuchtung (R6.6).

### Leitlinien für alle sechs Iterationen

- **Jeder Effekt hat einen Rückfall und einen Schalter:** Er läuft auf dem Pfad mit Mesh Shadern
  und auf dem mit indirekten Draws, ist in den Qualitätsstufen eingeordnet und lässt sich einzeln
  abschalten. `--baseline` und `disabled_features` prüfen den Rückfall in der CI.
- **Messen in jeder Iteration:** GPU-Zeit je Pass (`GpuProfiler`) und CPU-Zeit des Renderers im
  Release-Build auf dem PC, mit `--flight` und dem Spielplatz bei fester Tageszeit und fester
  Stufe; die Werte stehen im Iterationsdokument und zeigen vorher und nachher.
- **Parameter sind Komponenten oder Einstellungen,** reflektiert, in der Szene gespeichert und im
  Editor bearbeitbar; was das Spiel beeinflusst (Tageszeit, Taschenlampe an), wird repliziert.
- **Tests ohne GPU, wo es geht:** Atmosphäre, Sonnenstand, Froxel-Einteilung, Budget des Atlas,
  Verteilung der Vegetation und Auswahl der BLAS sind reine Rechnungen mit Tests. Mit GPU prüfen
  Tests über lavapipe, dass die Pässe laufen und die Validation Layers schweigen; die CI speichert
  Bilder des Spielplatzes zu festen Tageszeiten.
- **Shader bleiben Slang** mit Hot Reload; neue Pässe hängen sich in den Render-Graph ein, nicht
  daneben.
- **Die Nacht ist ein Spielelement:** Belichtung, Umgebungslicht und Nebel werden so begrenzt, dass
  Dunkelheit dunkel bleibt; die Grenzen stehen in der Szene.

**Risiken:**

- **Umfang:** Sechs Iterationen mit großen Effekten. Gegenmittel: Raytracing und GI kommen zuletzt
  und sind eine optionale Stufe; wenn die Zeit knapp wird, endet R6.6 mit Schatten und Verdeckung
  per Ray Query, und die Probes kommen als Schuld mit Frist.
- **Schlieren durch TAA:** Bewegte Figuren, Gras im Wind und durchsichtige Flächen verschmieren.
  Gegenmittel: Bewegungsvektoren auch für Skinning und Wind, Begrenzung auf die Farben der
  Nachbarschaft, Maske für Durchsichtiges, TAA abschaltbar.
- **Kosten auf der Intel-UHD:** Nebel, Atlas und Vegetation sind teuer. Gegenmittel: Stufe Niedrig
  mit grobem Gitter, kleinem Atlas und dünner Vegetation; Messung auf dem Notebook in jeder
  Iteration, in der ein teurer Pass dazukommt.
- **Zwei Pfade mal Raytracing:** Mesh Shader oder indirekt, Raytracing oder nicht: die Zahl der
  Kombinationen wächst. Gegenmittel: Raytracing berührt nur eigene Pässe (Schatten, AO, Probes) und
  ersetzt deren Ergebnis; die Geometriepfade bleiben dieselben.
- **BLAS des Terrains:** Streaming und Graben ändern ständig Chunks. Gegenmittel: nur Stufen 0 und
  1, Budget pro Bild, alte Struktur bleibt bis zur neuen; Messung beim Dauergraben.
- **Raytracing in der CI:** lavapipe kann Ray Queries erst ab Mesa 24.1. Gegenmittel: Version der
  CI prüfen; fehlt die Stufe, testet die CI den Rückfall und der PC den Pfad mit Raytracing.
- **Bitgleiche Vegetation:** Die Verteilung muss auf Clang und MSVC gleich rechnen, damit Server und
  Client dieselben Stämme haben. Gegenmittel: dieselben Regeln wie der Generator (nur `f64` mit
  Grundrechenarten und `sqrt`), Prüfsumme in den Tests.
- **Durchsichtiges auf der GPU:** Sortieren je Teilnetz reicht für Fenster und Glas, nicht für
  sich schneidende Flächen. Gegenmittel: ordnungsunabhängige Transparenz bleibt ein späterer
  Schritt, wenn das Spiel sie braucht.

**Abnahme:** die Abnahmen der sechs Iterationen, dazu am Ende ein Review des ganzen Reifegrads mit
Architektur-Review und einem Szenario auf dem PC: Der Spielplatz startet am späten Nachmittag als
Listen-Server, ein zweiter Client tritt bei. Im Zeitraffer geht die Sonne unter, der Himmel färbt
sich, Nebel steigt im Tal auf, und Gras und Bäume bewegen sich im Wind. Nachts ist es dunkel; beide
Spieler schalten ihre Taschenlampen ein, die Kegel sind im Nebel zu sehen und werfen Schatten von
Bäumen und Kisten, die Laterne flackert bei beiden gleich. Ein Spieler gräbt eine Höhle, die
Pflanzen darüber verschwinden, und am Morgen fällt Licht indirekt hinein (mit Raytracing). Dasselbe
mit `--baseline` und auf Stufe Niedrig läuft ohne Fehler; auf dem Notebook ist Stufe Niedrig
spielbar. Messungen im Release-Build auf dem PC für alle vier Stufen.

### Zur Abstimmung

1. **Sechs Iterationen in dieser Reihenfolge:** erst das Fundament (Instanzen auf der GPU,
   Stufen, Aufräumen), dann Bildaufbau und Lichter, darauf Himmel und Nebel, dann Vegetation,
   zuletzt Raytracing und GI. Raytracing ist das größte technische Risiko, aber eine optionale
   Stufe, die der Prototyp nicht braucht; am Ende lässt es sich kürzen, ohne etwas zu blockieren.
   Alternative: Raytracing direkt nach R6.1, damit das Risiko früh geklärt ist.
2. **Große Dateien in R6.1 teilen:** `game_server.cppm`, `main.cpp` der Sandbox und
   `model_scene.cppm`, weil R6 alle drei anfasst. Rein mechanisch; das Review in R7 prüft die
   Struktur danach im Ganzen. Alternative: nur die beiden Dateien aus dem Review von R5 und
   `model_scene.cppm` dem Review überlassen.
3. **Qualitätsstufen ab R6.1** (Niedrig, Mittel, Hoch, Ultra), jede Iteration ordnet ihre Effekte
   ein. Der Benchmark in R7 nutzt sie wie die Stufen bei Unigine.
4. **TAA als Kantenglättung** (neu REND-17), statt FXAA oder SMAA. Nebel, Gras und Raytracing
   brauchen ohnehin das Glätten über Bilder, und TAA ist die Grundlage für späteres Hochskalieren.
   Alternative: SMAA, billiger und ohne Schlieren, aber ohne Hilfe für Nebel und Raytracing.
5. **Ein Froxel-Gitter für Lichter und Nebel,** Schatten lokaler Lichter in einem Atlas mit Budget
   (Vorschlag auf Hoch: 8 Spotlichter und 2 Punktlichter mit Schatten gleichzeitig), die
   Taschenlampe mit Vorrang. TD-67 (Laterne) kommt in dieselbe Iteration, weil Licht und Netz dort
   zusammenkommen.
6. **Atmosphäre nach Hillaire, Tageszeit vom Server:** `TimeOfDay` als replizierte globale
   Komponente, das Umgebungslicht aus dem Himmel ersetzt die festen Farben in `Lighting`.
7. **Vegetation mit deterministischer Verteilung:** Server und Client rechnen dieselben Pflanzen
   aus Seed und Terrain, Stämme haben Kollision, nichts geht übers Netz. Alternative: Vegetation nur
   als Darstellung ohne Kollision; einfacher, aber man läuft durch Bäume.
8. **Globale Beleuchtung über Probes mit Ray Queries,** ohne Raytracing Umgebungslicht aus dem
   Himmel und Verdeckung im Bildraum. Nur Ray Queries, keine Raytracing-Pipelines. Alternative:
   Radiance Cascades im Bildraum, die ohne Raytracing laufen, aber nur sehen, was auf dem Bild ist.
9. **Budget:** Stufe Hoch unter 8 ms GPU pro Bild auf der RTX 3060 Ti in 1920 × 1080 (Auflösung
   des Monitors am PC) auf dem Flug und dem Spielplatz; Stufe Niedrig mit mindestens 30 Bildern pro
   Sekunde auf der Intel-UHD in 1280 × 720.
10. **Schulden:** TD-24, TD-25, TD-43, TD-46 und TD-67 werden in R6 abgebaut. TD-44 (Hi-Z für
    Schatten) und TD-62 (Hülle der Figuren) bleiben „bei Bedarf“; zeigen die Messungen von R6
    sie, kommen sie in die Iteration, in der sie auffallen.

**Ergebnis der Abstimmung** (viiez, 10.12.2026): Alle zehn Punkte passen wie vorgeschlagen. Der
Monitor am PC hat 1920 × 1080; das Budget gilt für diese Auflösung.
