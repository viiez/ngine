# Roadmap

Die Roadmap ordnet die Arbeit in die Phasen des [Prozesses](process.md). Sie ist ein Plan, kein
Versprechen: Nach jeder Iteration prüfen wir sie und schieben Iterationen, wenn sich Erkenntnisse ändern.

**Aktuell:** Die Phase Ausarbeitung ist abgeschlossen (A1 bis A4, Durchstiche D1 bis D3). In der
Konstruktion ist der erste Reifegrad [R1](iterations/R1-rendering-basics.md)
(Rendering-Grundlagen) mit seinen Iterationen
[R1.1](iterations/R1.1-math-and-transforms.md) (Mathematik und Transforms),
[R1.2](iterations/R1.2-render-graph-bindless-gpu-memory.md) (Render-Graph, Bindless,
GPU-Speicher), [R1.3](iterations/R1.3-meshes-materials-camera.md) (Meshes, Materialien, Kamera)
und [R1.4](iterations/R1.4-light-and-shadows.md) (Licht und Schatten) abgeschlossen. Ebenso
ist [R2](iterations/R2-world-and-editor.md) (Welt und Editor) abgeschlossen; seine fünf Iterationen
[R2.1](iterations/R2.1-editor-shell-and-viewport.md) (Editor-Gerüst und Viewport),
[R2.2](iterations/R2.2-scene-tree-inspector-undo.md) (Szenenbaum, Inspector, Undo),
[R2.3](iterations/R2.3-gizmos-and-play-mode.md) (Gizmos und Spielen im Editor),
[R2.4](iterations/R2.4-asset-ids-resources-hot-reload.md) (Asset-IDs, Ressourcen, Hot Reload) und
[R2.5](iterations/R2.5-cooking-ktx2-prefabs.md) (Kochen, KTX2, Prefabs) sind abgeschlossen, das
Review des Reifegrads ebenfalls. Danach kam [R3](iterations/R3-voxel-terrain.md)
(Voxel-Terrain); seine fünf Iterationen [R3.1](iterations/R3.1-chunks-and-meshing.md) (Chunks und
Meshing in Jobs), [R3.2](iterations/R3.2-procedural-world-and-materials.md) (Prozedurale Welt
und Materialien), [R3.3](iterations/R3.3-streaming-and-lod.md) (Streaming und LOD),
[R3.4](iterations/R3.4-deltas-and-voxel-tools.md) (Deltas und Voxel-Werkzeuge) und
[R3.5](iterations/R3.5-gpu-driven-drawing.md) (GPU-getriebenes Zeichnen) sind
abgeschlossen, das Review des Reifegrads ebenfalls. Danach kam
[R4](iterations/R4-gameplay-systems.md) (Gameplay-Systeme) mit sechs Iterationen; abgeschlossen sind
[R4.1](iterations/R4.1-game-loop-and-input.md) (Spielschleife und Eingabe),
[R4.2](iterations/R4.2-physics-with-jolt.md) (Physik mit Jolt),
[R4.3](iterations/R4.3-terrain-collision-and-player.md) (Terrain-Kollision und Spielfigur),
[R4.4](iterations/R4.4-csharp-scripting.md) (C#-Scripting),
[R4.5](iterations/R4.5-audio.md) (Audio) und
[R4.6](iterations/R4.6-animation.md) (Animation), das Review des Reifegrads ebenfalls. Danach
kam [R5](iterations/R5-multiplayer.md) (Multiplayer); seine fünf Iterationen
[R5.1](iterations/R5.1-server-with-game-world.md) (Server mit Spielwelt),
[R5.2](iterations/R5.2-replication.md) (Replikation),
[R5.3](iterations/R5.3-prediction.md) (Vorhersage der Spielfigur),
[R5.4](iterations/R5.4-terrain-over-network.md) (Terrain übers Netz) und
[R5.5](iterations/R5.5-listen-server-and-networked-scripts.md) (Listen-Server und Skripte im Netz)
sind abgeschlossen, das Review des Reifegrads ebenfalls.
[R6](iterations/R6-rendering-expansion.md) (Rendering-Ausbau) ist mit acht Iterationen abgeschlossen;
nach einem Vergleich mit aktuellen Engines kamen R6.7 (Ruhiges Bild und Auflösung) und R6.8 (Feuer,
Spuren und Kamera) dazu (19.12.2026). Das Szenario und die Messung aller Stufen hat viiez am
20.12.2026 abgenommen. Jetzt folgt als eigener Reifegrad [R7](iterations/R7-review-and-evaluation.md)
das Review und die Evaluation der ganzen Engine, bevor die Übergabe mit dem Spiel-Prototyp beginnt;
sein Plan ist abgestimmt (20. und 21.12.2026). R7.1 (Bestandsaufnahme, Werkzeuge und CI), R7.2 (Benchmark)
und R7.3 (Architektur-Review und Zielbild) sind abgeschlossen; der
[Ist-Stand](iterations/R7.2-benchmark.md#review) auf dem Referenz-PC liegt auf Hoch um 2,4 bis 4,4 ms über
dem Ziel von 8 ms. Seit dem [Umzug](iterations/R7.3-architecture-review.md#umzug) stehen die Module nach
[ADR 0064](adr/0064-layers-and-module-cut.md); R7.4 (Fundament) ist abgeschlossen, als Nächstes folgt R7.5.

## Phasen und Iterationen

```mermaid
flowchart TB
    subgraph K["Konzeption"]
        K1["K1 Vision, Entscheidungen, Werkzeuge ✓"]
    end
    subgraph A["Ausarbeitung: Architektur-Baseline"]
        A1["A1 Projektgerüst ✓"] --> A2["A2 Fenster und Vulkan-Dreieck ✓"]
        A2 --> A3["A3 Job-System und Speicher ✓"]
        A3 --> A4["A4 ECS und Reflection ✓"]
        A2 --> D1["D1 Durchstich Voxel-Meshing ✓"]
        A4 --> D2["D2 Durchstich C#-Hosting ✓"]
        A4 --> D3["D3 Durchstich Netzwerk ✓"]
    end
    subgraph B["Konstruktion: Reifegrade"]
        R1["R1 Rendering-Grundlagen ✓"] --> R2["R2 Welt und Editor ✓"]
        R2 --> R3["R3 Voxel-Terrain ✓"]
        R3 --> R4["R4 Gameplay-Systeme ✓"]
        R4 --> R5["R5 Multiplayer ✓"]
        R5 --> R6["R6 Rendering-Ausbau"]
        R6 --> R7["R7 Review und Evaluation der Engine"]
    end
    subgraph U["Übergabe"]
        P1["P1 Spiel-Prototyp"]
    end
    K --> A --> B --> U
```

## Ausarbeitung im Detail

Ziel der Ausarbeitung ist eine **ausführbare Architektur**: Jedes Kernsystem existiert als dünne,
getestete Schicht, und die drei größten Risiken sind durch Durchstiche geklärt.

| Iteration | Ziel | Abnahme |
| --- | --- | --- |
| A1 Projektgerüst | CMake, Module, Core mit Logging, CI | Erledigt, siehe [Iteration A1](iterations/A1-project-skeleton.md) |
| A2 Fenster und Vulkan-Dreieck | SDL3-Fenster, Vulkan 1.4 über volk und VMA, erste RHI-Schnittstelle | Erledigt, siehe [Iteration A2](iterations/A2-window-and-triangle.md) |
| A3 Job-System und Speicher | Task-System mit Abhängigkeiten, Frame- und Pool-Allokatoren, Tracy | Erledigt, siehe [Iteration A3](iterations/A3-jobs-and-memory.md) |
| A4 ECS und Reflection | flecs hinter `World`/`Entity`, Reflection-Grundlage, Dateisystem, Szene speichern | Erledigt, siehe [Iteration A4](iterations/A4-ecs-and-reflection.md) |
| D1 Durchstich Voxel-Meshing | Ein Chunk mit Dichtefeld, Surface Nets, gerendert | Erledigt, siehe [Durchstich D1](iterations/D1-voxel-meshing.md) |
| D2 Durchstich C#-Hosting | .NET über hostfxr starten, C#-Methode aus C++ aufrufen und zurück | Erledigt, siehe [Durchstich D2](iterations/D2-csharp-hosting.md) |
| D3 Durchstich Netzwerk | Headless-Server und Client über GameNetworkingSockets, eine Komponente wird zum Client repliziert | Erledigt, siehe [Durchstich D3](iterations/D3-networking.md) |

Die Durchstiche sind bewusst klein und dürfen Wegwerf-Code enthalten. Ihr Ergebnis ist vor allem
Wissen: ein ADR oder eine Anpassung der Architektur.

## Konstruktion: Reifegrade

| Reifegrad | Inhalt |
| --- | --- |
| R1 Rendering-Grundlagen | Render-Graph, Bindless, Meshes aus glTF, PBR-Materialien, Kamera, Licht und Schatten; Mathematik, 64-Bit-Positionen und Transform-Propagation. Iterationen R1.1 Mathematik und Transforms, R1.2 Render-Graph, Bindless, GPU-Speicher, R1.3 Meshes, Materialien, Kamera, R1.4 Licht und Schatten ([Plan](iterations/R1-rendering-basics.md)) |
| R2 Welt und Editor | Szenenbaum, Inspector, Viewport, Spielen im Editor, Asset-Pipeline. Iterationen R2.1 Editor-Gerüst und Viewport, R2.2 Szenenbaum, Inspector, Undo, R2.3 Gizmos und Spielen im Editor, R2.4 Asset-IDs, Ressourcen, Hot Reload, R2.5 Kochen, KTX2, Prefabs ([Plan](iterations/R2-world-and-editor.md)) |
| R3 Voxel-Terrain | Chunks, LOD, Streaming, prozedurale Grundwelt, Änderungen als Deltas; dazu Mesh Shader und GPU-Culling aus R1. Iterationen R3.1 Chunks und Meshing in Jobs, R3.2 Prozedurale Welt und Materialien, R3.3 Streaming und LOD, R3.4 Deltas und Voxel-Werkzeuge, R3.5 GPU-getriebenes Zeichnen ([Plan](iterations/R3-voxel-terrain.md)) |
| R4 Gameplay-Systeme | Spielschleife mit festem Zeitschritt, Physik (Jolt) mit Kollision des Terrains und Spielfigur, C#-Scripting vollständig, Audio, Animation. Iterationen R4.1 Spielschleife und Eingabe, R4.2 Physik mit Jolt, R4.3 Terrain-Kollision und Spielfigur, R4.4 C#-Scripting, R4.5 Audio, R4.6 Animation ([Plan](iterations/R4-gameplay-systems.md)) |
| R5 Multiplayer | Listen- und dedizierter Server, Replikation, Vorhersage, Voxel-Deltas übers Netz. Iterationen R5.1 Server mit Spielwelt, R5.2 Replikation, R5.3 Vorhersage der Spielfigur, R5.4 Terrain übers Netz, R5.5 Listen-Server und Skripte im Netz ([Plan](iterations/R5-multiplayer.md), abgeschlossen) |
| R6 Rendering-Ausbau | Instanzen dauerhaft auf der GPU (TD-46), Durchsichtiges auf der GPU (TD-43), Qualitätsstufen, Kantenglättung (TAA) und Nachbearbeitung, Clustered Shading und Schatten für Punkt- und Spotlichter (TD-24, TD-25) mit Taschenlampe, Himmel und Atmosphäre, Tag-Nacht und volumetrischer Nebel (NAT-03 bis NAT-05), Vegetation und Wind (NAT-01, NAT-02), Raytracing und globale Beleuchtung (REND-14, REND-12). Iterationen R6.1 Instanzen auf der GPU und Aufräumen, R6.2 Bildaufbau, R6.3 Lichter im Dunkeln, R6.4 Himmel, Tag-Nacht und Nebel, R6.5 Vegetation und Wind, R6.6 Raytracing und globale Beleuchtung, R6.7 Ruhiges Bild und Auflösung (Denoiser, Hochskalieren, Impostors), R6.8 Feuer, Spuren und Kamera (Partikel, Decals, Lichtmasken, Kameraeffekte) ([Plan](iterations/R6-rendering-expansion.md)) |
| R7 Review und Evaluation der Engine | Großes Review am Ende der Konstruktion, bevor der Spiel-Prototyp auf der Engine aufbaut (siehe [unten](#r7-review-und-evaluation-der-engine)). Iterationen R7.1 Bestandsaufnahme, Werkzeuge und CI, R7.2 Benchmark, R7.3 Architektur-Review und Zielbild, R7.4 bis R7.11 Design-Review je Themenbereich, R7.12 Fazit ([Plan](iterations/R7-review-and-evaluation.md), abgestimmt) |

**Raytracing** (REND-14) stand ursprünglich in R2 und kommt mit dem Rendering-Ausbau in R6. So hat
viiez es im Review von R3 entschieden: Die GPU ist nach den Messungen nicht der Engpass, und für
den Prototyp sind Physik, Scripting und Multiplayer dringender.

**R6 vor dem Review:** Ursprünglich sollte das Review direkt nach R5 kommen und der
Rendering-Ausbau danach. Nach dem Abschluss von R5 hat viiez die Reihenfolge getauscht
(10.12.2026): R6 baut den Renderer um (TD-46), ein Review davor würde genau den Teil prüfen, der
sich danach am stärksten ändert. Ein Benchmark misst vor allem das Rendering, Messwerte vor R6 wären
schnell veraltet. Und das Review samt Refactoring direkt vor der Übergabe bringt die Engine in den
Zustand, auf dem das Spiel aufbaut. Große Dateien, die R6 anfasst, teilt R6 selbst, statt sie bis
zum Review weiter wachsen zu lassen (siehe Plan von R6).

**R6.7 und R6.8:** Nach R6.6 hat viiez R6 um zwei Iterationen verlängert (19.12.2026), statt einen
eigenen Reifegrad vor dem Review einzuschieben. Ein Vergleich mit Unreal, Unity, UNIGINE,
Enshrouded und Minecraft zeigte, dass NGine vor allem alltägliche Effekte fehlen (Partikel, Decals,
Lichtmasken, Kameraeffekte, Hochskalieren). Sie ändern den Renderer und damit den Benchmark, also
kommen sie vor R7. Wasser, Wolken und Wetter, Spiel-UI, Navigation sowie Hall und Verdeckung im
Klang plant das Fazit von R7 (siehe [Erweiterung im Plan von R6](iterations/R6-rendering-expansion.md#erweiterung-um-r67-und-r68)).
Wasser bekommt nach dem Wunsch von viiez einen eigenen Reifegrad nach dem Review, weil es
(Oberfläche, Spiegelungen, Strömung im veränderbaren Terrain, Physik) komplexer ist als ein Effekt.

### R7 Review und Evaluation der Engine

R7 ist das größere Review am Ende der Phase Konstruktion ([Prozess](process.md#architektur-review))
und führt zum Meilenstein M3. viiez und Claude treten einen Schritt zurück und prüfen die ganze
Engine. Was viiez sich dafür vorstellt:

- **Struktur:** Die gesamte Struktur der Engine reviewen und für jeden gefundenen Mangel ein
  Refactoring planen (Abhängigkeiten, Schnittstellen, Verantwortungen, Größe von Dateien und
  Klassen).
- **Klassen- und Modulstruktur sauber halten:** Module, Partitionen und Klassen haben eine klare
  Aufgabe und passen zur [Architektur](architecture.md); wo nicht, kommt ein Umbau in den Plan.
- **Eigener Benchmark:** Ein reproduzierbarer Benchmark ähnlich den Benchmarks von Unigine
  (Superposition, Valley): feste Szenen mit Kameraflug, wählbare Qualitätsstufen und Auflösung,
  Ergebnis mit Bildern pro Sekunde (Mittel, Minimum, Perzentile), Zeiten von CPU und GPU je System
  und Pass und einer Punktzahl, als Bericht in einer Datei zum Vergleichen.
- **Vorschläge zur Leistung:** Konkrete, gemessene Vorschläge sammeln, wie sich die Leistung
  verbessern lässt, jeweils mit erwartetem Gewinn und Aufwand.
- **Schritt für Schritt statt Big Bang:** Ein Modul oder Subsystem pro Iteration, im Detail und
  strukturiert, jeweils mit Befunden, Refactoring-Plan und Vorschlägen zur Leistung. Kein Review
  der ganzen Engine auf einmal.

Ursprünglicher Vorschlag für den Ablauf. Am 20.12.2026 haben viiez und Claude die Reihenfolge
abgestimmt: zuerst eine kurze Bestandsaufnahme mit Werkzeugen und schnellerer CI, dann der
Benchmark, dann das Architektur-Review mit Zielbild, danach die Design-Reviews und das Fazit. Dazu
kamen als Ziele Spitzenleistung auf dem Niveau großer Engines (Stand der Technik, SIMD) und eine
aktuelle Doku je Modul mit `CLAUDE.md` als Index. Der verbindliche Plan steht in
[R7](iterations/R7-review-and-evaluation.md).

1. **R7.1 Benchmark** zuerst, damit jedes spätere Refactoring und jede Optimierung einen Vergleich
   vorher und nachher hat. Er baut auf den Qualitätsstufen und Messläufen aus R6 auf (Tag, Nacht
   und Flug auf allen vier Stufen, Review von R6). Erster Fall für ihn: Stufe Hoch liegt auf dem
   Spielplatz über dem Budget von 8 ms und soll in R7 optimiert werden (TD-102).
2. **Danach je ein Subsystem pro Iteration,** in einer Reihenfolge, die der Plan von R7 festlegt,
   zum Beispiel: Core, Jobs und Speicher; Welt, ECS, Reflection und Serialisierung; RHI und
   Renderer; Voxel-Terrain; Physik, Animation und Audio; Scripting; Netz und Replikation; Apps und
   Editor. Jede Iteration liefert Befunde, einen Refactoring-Plan und gemessene Vorschläge; kleine
   Umbauten setzen wir gleich um, große kommen als Schulden mit Frist ins Register.
   **Wasser im Voxel-Terrain vorbereiten** (Wunsch von viiez, 19.12.2026): Die Iteration zum
   Voxel-Terrain legt fest, wie Wasser in den Daten eines Samples (z. B. Füllstand neben Dichte
   und Material), in den Deltas, in den Regionen-Dateien und in der Übertragung übers Netz Platz
   findet, und hält das als ADR fest. Umgesetzt wird Wasser erst im eigenen Reifegrad nach dem
   Review (NAT-07); so muss das Format dann nicht noch einmal umgebaut werden.
3. **Fazit:** Was vor dem Prototyp umgebaut sein muss, was warten kann, und die Entscheidungen, die
   bis dahin offen sind (z. B. die Bibliothek der Spiel-UI, UI-01).

Details zu jedem Feature stehen im [Feature-Katalog](features.md).
