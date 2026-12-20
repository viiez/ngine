# 0063: GPU-Partikel nach der Zeit der Welt, Decals in den Froxel-Zellen, Lichtmasken und Kameraeffekte

- **Status:** angenommen
- **Datum:** 2026-12-19

Ergänzt [ADR 0057](0057-taa-motion-vectors-post-chain.md) (Nachbearbeitung und `PostProcess`),
[ADR 0058](0058-froxel-grid-shadow-atlas.md) (Froxel-Gitter und Lichter) und
[ADR 0059](0059-atmosphere-time-of-day-volumetric-fog.md) (Nebel).

## Kontext

R6.8 bringt die sichtbaren Effekte für die Stimmung: Feuer, Funken, Rauch und Staub, Blut und
Spuren auf Kisten und Terrain, eine Taschenlampe mit Muster und Kameraeffekte, die ein Skript bei
Gefahr aufdrehen kann. Die Engine zeichnet vorwärts mit Froxel-Zellen (kein G-Buffer), alle
Pässe hängen im Render-Graph, und was das Spiel beeinflusst, wird repliziert. Zwei Clients sollen
dasselbe Feuer sehen, ohne dass der Server Partikel schickt.

Offen waren: wo Partikel leben und wer sie erzeugt (CPU oder GPU, je Emitter oder gemeinsam), wie
sie sortiert, beleuchtet und gegen Geometrie gezeichnet werden; wie Decals ohne G-Buffer auf Netze
und Terrain kommen; wo die Maske eines Lichts steht und wie IES-Profile in die Engine kommen; wo im
Bildaufbau die Kameraeffekte laufen.

## Entscheidung

- **Emitter als Komponente, Partikel nur auf der GPU:** `ParticleEmitter` (reflektiert,
  repliziert) beschreibt Form (Glut, Flamme, Rauch, Funke, Staub), Rate, Ausbruch, Lebensdauer,
  Bewegung (Kegel, Schwerkraft, Luftwiderstand, Anteil des Winds der Welt, Unruhe), Größe, Farbe und
  Deckung über das Leben, Selbstleuchten, additiv oder nicht, Abstand für weiches Ausblenden und ein
  Licht. Ein Puffer mit festem Budget (`particle_budget`, Stufen 4 096 bis 32 768) hält alle
  Partikel. Jeder Emitter bekommt einen festen Bereich (`ParticleAllocator`, erst passend, freie
  Bereiche verschmelzen) mit Platz für eine Lebensdauer seiner Rate und schreibt neue Partikel reihum
  hinein; er behält ihn, solange es ihn gibt. Höchstens 64 Emitter, die nächsten zuerst, und
  höchstens ein Viertel des Budgets je Emitter.
- **Zeitplan nach der Zeit der Welt:** Wie viele Partikel ein Emitter bis zur Zeit t erzeugt hat,
  ist `floor(rate · t)`; jedes Partikel hat damit eine Nummer, und Ort, Richtung, Lebensdauer und
  Größe kommen aus einem Hash von Seed des Emitters (aus seiner Lage beim ersten Sehen und der Form)
  und Nummer. Clients bekommen die Zeit des Servers (`Renderer::world_time`), also erzeugen alle
  dieselben Partikel zur selben Zeit. Repliziert wird nur der Emitter.
- **Ein Bild in sechs Schritten:** „Partikel (Simulation)“ leert 1 024 Fächer der Tiefe
  (logarithmisch, das fernste zuerst), simuliert je Emitter einen Dispatch (neue Partikel anlegen,
  bewegen, altern) und rechnet das Licht je Partikel: Sonne mit Kaskaden, Lichter seiner Zelle mit
  Maske und Schatten, Himmel als sphärische Harmonische, dazu Luftperspektive und Nebel bis zur
  Kamera. Lebende Partikel zählen ihr Fach; ein Thread bildet die Anfänge der Fächer und den
  indirekten Befehl, ein Dispatch sortiert die Liste nach Fächern (Counting Sort). „Partikel“
  zeichnet sie nach dem Vorwärts-Pass in das HDR-Ziel mit einem Draw (indirekt, vier Ecken je
  Partikel zur Kamera, Funken entlang ihrer Bewegung gestreckt).
- **Weich und ohne Tiefentest der Pipeline:** Das Fragment liest die Tiefe der Szene selbst,
  verwirft verdeckte Stellen und blendet vor Flächen auf `soft_distance` aus. Eine Pipeline mit
  vormultipliziertem Alpha (`BlendMode::Premultiplied`) zeichnet additive (Alpha 0) und deckende
  Partikel in derselben Reihenfolge von hinten nach vorn.
- **Flipbooks aus dem Code:** Ein Atlas mit 4 × 4 Bildern je Form entsteht beim ersten Emitter auf
  der CPU (Rauschen, keine Dateien); das Bild wechselt über das Leben eines Partikels.
- **Licht von Feuer und Glut:** Ein Emitter mit `light_intensity` ist zusätzlich ein flackerndes
  Punktlicht ohne Schatten an seiner Lage (wie die Laterne aus R6.3, Flackern aus der Zeit der Welt).
- **Decals als Boxen in den Zellen:** `Decal` (reflektiert, repliziert) ist eine Box mit Form aus
  einem eingebauten Atlas (Blut, Tropfen, Fußabdruck, Zeichen, Brandfleck), Farbe, Deckung,
  Roughness und Drehung; sie projiziert entlang ihrer −y-Achse. Höchstens 64 je Bild (die nächsten
  im Sichtfeld). Der Pass der Zellen schreibt nach den Masken der Lichter zwei Wörter je Zelle für
  die Decals; Vorwärts- und Terrain-Shader mischen in jedem Pixel die Decals seiner Zelle in
  Grundfarbe und Roughness vor dem Licht, ausgeblendet nach der Neigung der Fläche und zum Rand der
  Tiefe der Box. Pflanzen (Wind, Ausblenden), verformte Figuren und Durchsichtiges bekommen keine.
- **Lichtmasken am Licht:** `SpotLight::cookie` wählt eine eingebaute Maske (Taschenlampe, Fenster,
  Blätter), `cookie_texture` eine eigene Textur, `ies` (Spot- und Punktlichter) ein Lichtprofil.
  Der bindlose Index steht in den freien w-Komponenten von Richtung und Spot im Licht (Bits eines
  `u32`, ohne Maske `0xFFFFFFFF`); der Vorwärts-Pass, das Terrain, die Partikel und der Nebel
  multiplizieren damit. IES-Dateien (LM-63, Typ C) lädt ein eigener Loader des `ResourceManager`
  und backt sie zu einer Textur von 16 × 64 Texeln (horizontaler mal vertikaler Winkel).
- **Kameraeffekte in der Kette der Nachbearbeitung:** `PostProcess` an der Kamera bekommt Fokus,
  Tiefenschärfe, Bewegungsunschärfe, Vignette, Filmkorn, chromatische Aberration und
  Linsenschmutz. Tiefenschärfe (Proben auf einer Spirale, nach Gustafsson) und Bewegungsunschärfe
  (Proben entlang der Bewegungsvektoren, der Himmel aus den Matrizen) sind Compute-Pässe nach dem
  TAA in der Größe des Ziels, vor Bloom und Belichtung. Aberration, Linsenschmutz, Vignette und Korn
  rechnet der Tone-Mapping-Pass ohne eigenen Pass. Linsenreflexe (auf Wunsch während R6.8
  ergänzt) sind ein Lens Flare im Bildraum nach dem Vorbild des bildbasierten Lens Flare in
  Unreal und des Screen Space Lens Flare in Unitys HDRP: ein Compute-Pass liest die Stufe des
  Bloom in einem Viertel der Größe, nimmt nur, was nach der Belichtung über einer Schwelle (12)
  liegt, begrenzt die Helligkeit darüber (2) und nimmt ihr die halbe Sättigung. Die Geister sind
  um die Bildmitte skalierte Kopien davon (Faktoren −1, −1,6, −2,7, 1,8 und 3,5, ohne Umbruch am
  Rand), dazu ein schwacher Ring mit leichtem Farbversatz; das Tone Mapping addiert sie (heller
  auf dem Linsenschmutz). Weil jeder Geist um mindestens den Faktor 1 vergrößert, bleibt er so groß
  wie die Quelle oder größer und damit schwächer als sie; ein Feuer dicht vor der Kamera wird zum
  Schleier statt zu großen farbigen Flecken (die erste Fassung nach Chapman mit Umbruch tat das). Kein Verdeckungstest
  und keine Sprites je Lichtquelle: Jede helle Stelle im Bild wirft Reflexe, auch Feuer und Lampen.
  Skripte setzen die Felder wie jede Komponente.
- **Schalter und Stufen:** `particles`, `particle_budget`, `soft_particles`, `decals`,
  `light_masks`, `camera_effects`, `dof_samples` und `motion_blur_samples` im Renderer und in den
  Qualitätsstufen; eingebaute Texturen entstehen erst, wenn ein Effekt sie braucht.

## Konsequenzen

- Partikel kosten keinen Verkehr im Netz und sehen auf allen Clients gleich aus; ein Client, der
  später dazukommt, sieht nach einer Lebensdauer dasselbe Feuer. Bewegung je Bild hängt aber an der
  Länge des Bilds, über Minuten können sich Rauchfahnen leicht unterscheiden.
- Partikel schreiben weder Tiefe noch Bewegungsvektoren: Das TAA verwischt schnelle Funken etwas,
  die Tiefenschärfe sieht die Fläche dahinter. Sie werfen keinen Schatten und stoßen nirgends an.
- Das Licht je Partikel statt je Pixel ist billig, aber grob: Ein großes Rauchpartikel am Rand eines
  Lichtkegels ist ganz hell oder ganz dunkel.
- Decals ändern nur Grundfarbe und Roughness (keine Normalen) und brauchen keinen eigenen Pass. Mehr
  als 64 Decals im Bild fallen weg, die fernsten zuerst; Pflanzen und verformte Figuren bleiben
  sauber.
- Der Render-Graph bekommt zwei Pässe für Partikel und bis zu zwei für die Kamera; ohne Emitter,
  Decals oder Effekte kosten sie nichts.
- `ngine_render` hängt an `ngine_filesystem` (Lesen der IES-Dateien).

## Erwogene Alternativen

- **Partikel auf der CPU oder je Partikel repliziert:** Tausende Partikel im Hauptthread oder im
  Netz kosten viel; was das Spiel braucht, ist der Emitter. Die GPU-Simulation ist billig und nach
  der Zeit der Welt auf allen Clients gleich.
- **Gemeinsamer Pool mit Freiliste und Atomics:** Weniger Verschnitt, aber die Plätze eines
  Partikels hingen von der Reihenfolge der Threads ab, und Emitter kämen sich in die Quere. Feste
  Bereiche je Emitter sind einfach und deterministisch.
- **Bitonisches Sortieren je Partikel:** Genau, aber log²(n) Pässe; 1 024 Fächer der Tiefe reichen
  für Rauch und Feuer und kosten vier Dispatches.
- **Ordnungsunabhängige Transparenz (gewichtet):** Kein Sortieren, aber falsche Farben bei dichtem
  Rauch vor Feuer; vielleicht später für Glas.
- **Decals als eigener Pass in einen G-Buffer (deferred):** Die Engine zeichnet vorwärts; ein
  G-Buffer nur für Decals hätte alle Pfade (Mesh Shader, indirekt, Terrain) verdoppelt.
- **Decals als Netze auf der Fläche:** Brauchen das Netz darunter auf der CPU und passen nicht auf
  gegrabenes Terrain.
- **IES beim Kochen:** So geplant; ein Loader zur Laufzeit ist einfacher und reicht, solange es
  wenige Profile gibt. Das Kochen kann später dieselbe Funktion `bake_ies()` nutzen.
- **Kameraeffekte vor dem TAA:** Das TAA würde Korn und Unschärfe glätten und das Rauschen der
  Proben über Bilder mitteln, aber der Verlauf verschmierte die Unschärfe beim Fokuswechsel.
  Nach dem TAA arbeiten sie auf dem ruhigen Bild in der Größe des Ziels.
