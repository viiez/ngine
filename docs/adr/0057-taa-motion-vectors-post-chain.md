# 0057: TAA mit Bewegungsvektoren im Vorwärts-Pass und Nachbearbeitung als Kette von Compute-Pässen

- **Status:** angenommen
- **Datum:** 2026-12-10

## Kontext

Bis R6.1 zeichnet der Renderer ohne Kantenglättung: Kanten und feine Geometrie des Terrains
flimmern beim Flug, Glanzpunkte springen von Pixel zu Pixel. Die Belichtung ist ein fester Faktor
der Kamera; in einer Grube wird es schwarz, und Licht von Laternen strahlt nicht. Der Plan von R6
wählt TAA als Kantenglättung (REND-17), weil Nebel (R6.4), Gras (R6.5) und Raytracing (R6.6) über
Bilder geglättet werden und Hochskalieren später auf denselben Daten aufbaut. Bloom, automatische
Belichtung und Farbkorrektur sind der Rest von REND-11.

Offen waren: woher die Bewegung je Pixel kommt (eigener Pass oder im Vorwärts-Pass), wie der
Renderer die Lage des letzten Frames für Instanzen, verformte Netze und Terrain kennt, wo die
Nachbearbeitung läuft und wo ihre Einstellungen stehen.

## Entscheidung

- **Bewegung als zweites Farbziel des Vorwärts-Passes** (`RG16Float`, Bewegung in
  Texturkoordinaten vom letzten zum jetzigen Frame). Die RHI kann dafür ein zweites Ziel
  (`RenderingDesc::second_color`, `GraphicsPipelineDesc::second_color_format` und
  `second_color_write`). Durchsichtiges und Debug-Linien mischen nur ihre Farbe und schreiben keine
  Bewegung; dafür ist `independentBlend` nun Pflicht der GPU (alle Desktop-GPUs und lavapipe können
  es). Der Himmel schreibt keine Bewegung; die TAA rechnet seine Lage im letzten Frame aus den
  Matrizen.
- **Lage des letzten Frames je Instanz:** `GpuInstance` wächst von 144 auf 192 Bytes um
  `previous_vertices` und `previous_model` (Matrix des letzten Frames relativ zum Anker dieses
  Frames). `set_instance()` übernimmt die Matrix aus der Instanztabelle, bevor es sie überschreibt.
  Verformte Netze bekommen einen Ausgabebereich mehr als Frames im Flug; der Bereich des letzten
  Frames ist `previous_vertices`. Terrain bewegt sich nicht, nur Kamera und Anker.
- **Jitter in der Matrix:** Halton 2/3 mit acht Schritten, aufgeschlagen auf `view_projection`
  (auch für Prüfen und Hi-Z). `GpuFrame` (624 Bytes) trägt die Matrix des letzten Frames ohne
  Jitter, die Umkehrung dieses Frames, den Versatz der Kamera und beide Jitter; die Bewegung zieht
  den Jitter ab.
- **TAA als Compute-Pass** mit zwei dauerhaften Verläufen (`RGBA16Float`, abwechselnd gelesen und
  geschrieben): Bewegung des nächsten Pixels der 3 × 3 Nachbarn, Verlauf über Catmull-Rom, auf die
  Streuung der Nachbarn in YCoCg geschnitten (1,25 σ), 10 % neues Bild, gewichtet nach Helligkeit.
  Nachschärfen im Tone Mapping.
- **Bloom ohne Schwelle** aus einer Kette halb so großer Bilder (13 Abtastungen, auf der ersten
  Stufe nach Karis gewichtet), zurück mit einem Zeltfilter; das Tone Mapping mischt einen kleinen
  Anteil dazu.
- **Automatische Belichtung ganz auf der GPU:** Histogramm (256 Fächer in log2) und Anpassung in
  einem Puffer, den das Tone Mapping liest; kein Rücklesen zur CPU. Ziel ist eine mittlere
  Helligkeit, abgestimmt auf die Tageslicht-Szenen bis R6.1, begrenzt in Blendenstufen pro Szene.
- **Farbkorrektur über eine Tabelle** (32³) nach dem Tone Mapping, auf der CPU aus den Reglern
  gerechnet und als Streifen in einer 2D-Textur hochgeladen (die RHI hat keine 3D-Texturen).
- **Einstellungen an zwei Orten:** `PostProcess` ist eine Komponente der Kamera (Grenzen der
  Belichtung, Bloom, Farbkorrektur), wird mit der Szene gespeichert und im Inspector bearbeitet.
  Was die Hardware kostet (TAA, Nachschärfen, Stufen des Bloom, Belichtung an), steht im `Renderer`
  und in den Qualitätsstufen.

## Alternativen

- **FXAA oder SMAA:** billig und ohne Bewegung, glätten aber nur Kanten im Bild, nicht das
  Flimmern von Glanzpunkten und feiner Geometrie, und helfen Nebel und Raytracing nicht.
- **MSAA:** teuer mit vielen Meshlets und Mesh Shadern, glättet nur Geometrie-Kanten.
- **Eigener Pass für die Bewegung:** zeichnet alle Geometrie ein zweites Mal; das zweite Ziel im
  Vorwärts-Pass kostet nur Bandbreite.
- **Matrix des letzten Frames auf der CPU je Entity merken:** braucht eine eigene Tabelle neben der
  `InstanceTable`; dort steht die alte Matrix ohnehin.
- **Belichtung zur CPU zurücklesen:** wäre im Editor sichtbar, kostet aber Frames Verzögerung und
  Synchronisation; die GPU braucht den Wert selbst im selben Frame.
- **Einstellungen nur im Renderer:** Grenzen der Belichtung gehören zur Szene (Höhle, Nacht), nicht
  zur Hardware.
- **FSR, DLSS oder XeSS:** kommen frühestens nach R6; die TAA liefert schon Bewegung und Jitter.

## Konsequenzen

- Jede Pipeline des Vorwärts-Passes hat zwei Farbziele; neue Shader des Vorwärts-Passes geben
  `ForwardOutput` mit Farbe und Bewegung zurück (`motion_of()` in `driven.slang`).
- Pipelines mit gemischter Farbe schreiben keine Bewegung: Bewegtes Glas kann im Verlauf leicht
  verschmieren (TD-71).
- Werte über dem Bereich von `RGBA16Float` und NaN würden sich über TAA und Bloom ausbreiten. Die
  Vorwärts-Shader begrenzen auf 60 000 und machen NaN zu 0, TAA und Bloom verwerfen NaN.
- Shader dürfen in kurzen Verzweigungen keine ungültigen Zeiger oder Indizes lesen: lavapipe
  rechnet beide Seiten. Das Tone Mapping bekommt deshalb immer gültige Werte und Schalter.
- Abtastungen mit Ableitungen in Verzweigungen, die nicht alle Pixel eines 2 × 2-Blocks nehmen,
  brauchen vorgegebene Ableitungen (`sample_texture_grad()`); das Terrain tat das seit R3.2 nicht.
- `GpuInstance` ist um ein Drittel größer; der Vergleich je Instanz (TD-70) wird entsprechend teurer.
