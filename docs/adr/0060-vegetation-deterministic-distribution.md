# 0060: Vegetation mit deterministischer Verteilung, Gras im Shader und Wind als Feld

- **Status:** angenommen
- **Datum:** 2026-12-12

Ergänzt [ADR 0039](0039-deterministic-noise-rule-generator.md) (bitgleicher Generator),
[ADR 0043](0043-gpu-driven-meshlets.md) (GPU-getriebenes Zeichnen),
[ADR 0046](0046-terrain-collision-character-virtual.md) (Kollision des Terrains je Chunk) und
[ADR 0059](0059-atmosphere-time-of-day-volumetric-fog.md) (Wind des Nebels).

## Kontext

Bis R6.4 ist das Terrain kahl. Für das Survival-Spiel braucht es Wiesen und Wald: viele Pflanzen,
die in der Ferne ausblenden, sich im Wind bewegen und, wo es Bäume sind, die Figur aufhalten. Das
Terrain lässt sich abgraben, und im Netz müssen Server und alle Clients dieselben Stämme haben,
sonst läuft die Figur auf dem Client durch einen Baum, an dem sie auf dem Server hängen bleibt.

Offen waren: ob Pflanzen als Entities, als übertragene Liste oder als Rechnung aus der Welt
entstehen; wo die Verteilung läuft und wie sie beim Graben nachzieht; wie Gras mit Hunderttausenden
Halmen gezeichnet wird; woher der Wind kommt und wie er mit dem Wind des Nebels zusammengeht; wie
die Stämme in die Physik kommen; und woher die Formen der Pflanzen kommen.

## Entscheidung

- **Verteilung als reine Funktion der Samples:** `voxel::place_plants()` rechnet die Pflanzen eines
  Chunks aus den Samples des Chunks und seiner Nachbarn in +x, +y und +z derselben Stufe, dem
  Startwert und den Regeln der Arten. Kandidaten liegen in einem Raster je Art (eine Stelle je
  Zelle aus einem Hash der Zelle); ein Kandidat wächst, wenn sein Zufallswert unter Dichte mal
  Dichtefeld (Gruppen für Wald) liegt, eine Oberfläche nach oben in seiner Säule das Material der
  Art hat und die Neigung passt, und er nicht in der Lichtung liegt. Gerechnet wird nach den Regeln
  von ADR 0039 (nur `f64` mit Grundrechenarten und `sqrt`, ohne FMA): Linux und Windows haben
  dieselben Bits, eine Prüfsumme im Test hält das fest. Nichts davon geht übers Netz.
- **In der Welt je Chunk:** `update_terrains()` rechnet die Pflanzen jedes Chunks bis Stufe 2 in
  Jobs (`TerrainData::plants`), wenn sein Netz neu entsteht, also auch nach dem Graben und wenn
  ein Nachbar dazukommt. Ändern sich Tabelle, Startwert oder `Vegetation`, entstehen alle neu.
  Jede Liste trägt eine Version wie die Netze.
- **Arten als Asset:** Die Tabelle der Arten ist eine JSON-Datei (`terrain/standard.vegetation`,
  `AssetType::Vegetation`) wie die Materialtabelle des Terrains, mit Hot Reload. Die Komponente
  `Vegetation` am Terrain schaltet ein, setzt Dichte, Startwert und eine Lichtung; sie ist
  repliziert und gespeichert. Die Tabelle selbst wird nicht übertragen; Server und Clients lesen
  dieselbe Datei.
- **Formen eingebaut, Modell optional:** Busch, Laubbaum und Nadelbaum baut der Renderer aus
  Kugeln, Röhren und Kegeln (`build_plant_model()`), Stamm und Krone als zwei Teilnetze mit eigenen
  Materialien. Eine Art kann statt der Form ein Modell (Asset-Kennung eines glTF) nennen.
- **Bäume und Büsche als Instanzen:** Jede Pflanze ist eine Instanz im GPU-getriebenen Weg (ADR
  0043/0056) mit den Meshlets ihrer Form, über alle Stufen und beide Pfade (Mesh Shader und
  indirekte Draws). Neu in der Instanz: `instance_wind` (Biegung im Vertex- bzw. Mesh-Shader,
  Kugel der Meshlets um den Ausschlag größer) und `instance_fade` (Ausblenden vor dem Ende der
  Weite, im Shader durch ein Muster ausgeschnitten). Schatten werfen nur Pflanzen in der Nähe
  (`vegetation_shadows`). Die Weite und der Anteil der Pflanzen (über den Zufallswert `rank`)
  hängen an der Qualitätsstufe.
- **Gras im Vertex-Shader:** Gras hat keine Instanzen. Je Chunk der Stufen 0 und 1 in der Nähe
  zeichnet ein Draw ohne Indexpuffer je Dreieck des Netzes und Platz einen Halm aus drei Dreiecken.
  Ein Hash aus Chunk, Dreieck und Platz wählt die Stelle; ob der Halm wächst, entscheiden das
  Gewicht der Gras-Materialien an den Eckpunkten, die Neigung und der Abstand. Die Zahl der Plätze
  je Dreieck sinkt mit dem Abstand des Chunks. Gras liegt im Pass „Gras“ nach dem Vorwärts-Pass.
- **Wind als Feld:** Die globale Komponente `Wind` (Richtung, Stärke, Anteil und Größe der Böen)
  ist repliziert und gespeichert. Die Böen sind Rauschen, das mit dem Wind zieht; Ort und Zeit der
  Welt bestimmen es, die CPU rechnet nur den Versatz je Frame (`wind_frame()`), der Shader die
  Biegung (`wind.slang`). Bewegungsvektoren nehmen den Wind des letzten Frames. Der Nebel zieht mit
  diesem Wind statt mit `Atmosphere::fog_wind`, wenn es einen gibt.
- **Stämme in der Physik:** Arten mit `trunk_radius` bekommen in den Chunks der Stufe 0 eine Kapsel
  je Stamm. Die Form des Chunks ist dann ein `StaticCompoundShape` aus Netz und Kapseln; sie
  entsteht in den Jobs der Terrain-Kollision aus denselben Listen der Welt, auf Server und Client.
- **Schalter und Rückfall:** `Renderer::vegetation`, `grass`, `wind` mit Weiten und Dichten in
  `RenderSettings`; Sandbox `--no-vegetation`, `--no-grass`, `--no-wind`, `--wind <m/s>`. Ohne
  `Vegetation` wächst nichts, ohne `Wind` steht alles still.

## Konsequenzen

- Pflanzen kosten keine Bandbreite und keine Entities; der Server hat sie ohne GPU, weil sie nur
  aus den Samples folgen. Graben nimmt sie auf allen Rechnern mit, sobald das Netz neu entsteht.
- Die Verteilung hängt an den Regeln von ADR 0039. Ändert sie sich absichtlich, ändert sich die
  Prüfsumme in `tests/voxel/vegetation_tests.cpp` mit.
- Am Rand zu einer anderen Stufe fehlt der Nachbar derselben Stufe; Kandidaten, die ihn brauchen,
  fallen weg, bis der Nachbar da ist. Das ist auf allen Rechnern gleich und für die Kollision
  (Stufe 0 um die Figur) ohne Folgen.
- Alle Pflanzen sind Instanzen mit voller Form, ohne eigene LOD-Stufen oder Impostors; die Weite
  der Vegetation (Vorgabe 250 m) begrenzt die Zahl. Die Lage wird je Frame gesetzt.
- Server und Clients brauchen dieselbe Datei der Arten. Eine andere Datei auf einem Client ergibt
  andere Stämme; die Tabelle ins Netz zu nehmen ist eine spätere Entscheidung.
- Gras wirft keinen Schatten und steht nicht im Puffer der Kennungen (Auswahl im Editor).

## Erwogene Alternativen

- **Pflanzen als Entities, repliziert:** zehntausende Entities je Quadratkilometer, Bandbreite für
  etwas, das jeder Rechner selbst rechnen kann. Für Pflanzen mit Zustand (gefällte Bäume) kommt
  später eine Liste von Ausnahmen dazu.
- **Verteilung auf der GPU:** schneller, aber der Server hat keine GPU und braucht die Stämme.
- **Gras als Instanzen oder in einem Compute-Pass mit Puffer:** Instanzen sind für Halme zu viele;
  ein Compute-Pass bräuchte Puffer je Chunk und eine Verwaltung. Halme im Vertex-Shader aus dem
  Netz brauchen nichts davon.
- **Modelle als CC0-Assets mit `.meta`:** vorgesehen im Plan. Ohne Netzzugang zu Quellen solcher
  Modelle und mit Blick auf die Größe des Repositorys sind die Formen eingebaut; ein Modell lässt
  sich je Art eintragen.
- **Wind nur aus Sinuswellen:** ohne Böen, die ziehen, wirkt er mechanisch. Rauschen mit
  periodischem Versatz hält die Werte in `f32` und das Bild mit `--far` gleich.
