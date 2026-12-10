# 0056: Dauerhafte Instanzen mit Anker, Durchsichtiges im GPU-getriebenen Weg und Qualitätsstufen

- **Status:** angenommen
- **Datum:** 2026-12-10

## Kontext

Seit R3.5 baut der Renderer Instanzpuffer und Gruppen der Meshlets in jedem Frame neu auf der CPU
und schreibt sie ganz in den Puffer des Frames ([ADR 0043](0043-gpu-driven-meshlets.md)). Auf dem
Flug über 4 km kostet das im Median rund 0,09 ms und im 99. Perzentil der Pässe rund 0,9 ms
(TD-46). Die Vegetation aus R6.5 bringt hunderttausende Instanzen, die TLAS aus R6.6 braucht feste
Plätze. Durchsichtige Netze zeichnete die CPU einzeln, sortiert nach der Mitte des ganzen Meshes,
ohne Prüfung auf der GPU und ohne Schatten (TD-43). Der Benchmark in R7 braucht vergleichbare
Einstellungen des Renderers.

Der Plan von R6 schlug vor, Änderungen über die Änderungserkennung der Welt zu sammeln, sie in einem
Compute-Pass in einen Puffer im GPU-Speicher zu kopieren und die Lage als Gitterzelle und Versatz
zu speichern.

## Entscheidung

- **Dauerhafte Instanztabelle** (`render::InstanceTable`, Partition `:instances`): ein fester Platz
  je Schlüssel (`InstanceKey`: Besitzer, Teil, Detail; Teilnetz eines `MeshRenderer` oder Chunk
  eines Terrains). Der Renderer setzt in jedem Frame alle sichtbaren Kandidaten wie bisher; die
  Tabelle vergleicht die Daten mit dem letzten Stand und merkt nur Unterschiede. Was in einem Frame
  nicht gesetzt wurde, fällt am Ende weg. Freie Plätze werden kleinste zuerst vergeben, damit die
  Reihenfolge nicht vom Verlauf abhängt.
- **Nur Änderungen schreiben, je Frame im Flug:** Die Instanzpuffer bleiben `CpuWrite`, einer je
  Frame im Flug. Jeder Platz führt eine eigene Liste der Änderungen seit seiner letzten Nutzung und
  schreibt nur diese, in Läufen aufeinanderfolgender Plätze. Ein neuer oder vergrößerter Puffer
  schreibt alles.
- **Gruppen nur bei neuer Struktur:** Die Tabelle zählt Strukturänderungen (neuer oder entfernter
  Platz, andere Kategorie, anderer Block, andere Zahl der Meshlets). Nur dann entstehen Gruppen und
  Bereiche neu; ein Puffer der Gruppen wird nur geschrieben, wenn sein Stand veraltet ist.
- **Lage relativ zu einem Anker** statt Gitterzelle und Versatz: Instanzen speichern ihre Matrix
  relativ zu einem Anker in `f64`, der der Kamera in Sprüngen folgt (neu, sobald die Kamera mehr
  als 1 024 m entfernt ist, gerastert auf 64 m). `GpuFrame::anchor_offset` (Anker minus Kamera)
  addiert der Shader in `load_instance()`; danach rechnet alles kamerarelativ wie bisher
  ([ADR 0012](0012-64bit-world-coordinates.md)). Springt der Anker, ändern sich alle Instanzen
  einmal.
- **Durchsichtiges im GPU-getriebenen Weg:** Zwei neue Kategorien (`Blend`, `BlendDoubleSided`).
  Jede durchsichtige Instanz hat einen eigenen Bereich. Geprüft wird sie wie alle anderen
  (Stumpf, Kegel, Hi-Z beider Phasen), gezeichnet nach allem Undurchsichtigen in der Reihenfolge
  der CPU: je Teilnetz nach dem Abstand der Mitte seiner Hülle, von hinten nach vorn, mit allem,
  was Phase 1 und Phase 2 übrig ließen. Schatten werfen durchsichtige Netze über die Pipeline mit
  Alpha-Maske, die Auswahl zählt sie wie Undurchsichtiges.
- **Qualitätsstufen** (`render::Quality`, `RenderSettings`, Partition `:settings`): Niedrig,
  Mittel, Hoch (Vorgabe), Ultra als Vorgabe einzelner Werte (heute Schatten, ihre Auflösung von
  1 024 bis 4 096 und die Prüfung auf Verdeckung). `Renderer::apply_settings()` setzt sie; jede
  Iteration von R6 ergänzt ihre Werte. Die Sandbox nimmt `--quality`.

## Konsequenzen

- Ruhende Szenen schreiben fast nichts pro Bild; die Statistik zeigt `instances_changed`,
  `instance_writes` und `groups_rebuilt`.
- Die CPU vergleicht weiter jede Instanz in jedem Frame (rund 144 Bytes je Instanz). Bei
  hunderttausenden Instanzen der Vegetation (R6.5) reicht das nicht: Dort kommen Instanzen pro Chunk
  als Block, und nur Blöcke werden verglichen.
- Durchsichtiges kostet je Teilnetz einen Draw-Aufruf pro Phase; Sortieren innerhalb eines
  Teilnetzes gibt es weiter nicht (ordnungsunabhängige Transparenz bleibt eine spätere Prüfung).
- Der Anker ist nicht die Kamera: Wer `GpuInstance` liest, muss `anchor_offset` addieren.

## Erwogene Alternativen

- **Änderungserkennung der Welt und Kopie im Compute-Pass (Plan):** Änderungen kommen nicht nur aus
  der Welt (Materialien, Netze, die nachladen, Skinning, Terrain-Netze); ein Vergleich am Ende ist
  einfacher und immer richtig. Bei der heutigen Zahl der Instanzen ist das Schreiben weniger
  Änderungen in einen Puffer je Frame im Flug billiger als ein Pass mit Barrieren.
- **Gitterzelle und Versatz je Instanz:** braucht im Shader eine Rechnung je Instanz mit der Zelle
  der Kamera; ein Anker für alle löst dasselbe Problem mit einem Wert pro Frame.
- **Ordnungsunabhängige Transparenz (gewichtetes Mischen):** keine Sortierung nötig, aber falsche
  Farben bei starker Deckung und ein weiteres Ziel; für wenige durchsichtige Netze nicht nötig.
