# 0059: Atmosphäre aus Tabellen, Tageszeit vom Server und Nebel im Froxel-Gitter

- **Status:** angenommen, ergänzt durch [ADR 0060](0060-vegetation-deterministic-distribution.md) (der Nebel zieht mit `Wind`, wenn es einen gibt)
- **Datum:** 2026-12-11

Ergänzt [ADR 0028](0028-lights-cascaded-shadows.md) (Sonne als `DirectionalLight`, Umgebungslicht
aus `Lighting`) und [ADR 0058](0058-froxel-grid-shadow-atlas.md) (Froxel-Gitter der Lichter).

## Kontext

Bis R6.3 ist der Himmel eine feste Farbe (`Lighting::sky_color`), das Umgebungslicht ein Verlauf
zwischen zwei festen Farben, und die Sonne steht, wo die Szene sie hingestellt hat. Für das
Survival-Spiel mit Horror braucht es einen Tag, der vergeht: Dämmerung, Nacht, die wirklich dunkel
ist, und Nebel, in dem die Taschenlampe einen Kegel zieht. Im Netz müssen alle dieselbe Uhrzeit
sehen, und der Server hat keine GPU.

Offen waren: wie der Himmel gerechnet wird (analytisches Modell, vorberechnete Tabellen,
Marching pro Pixel), wo die Uhr läuft und wie Clients sie bekommen, wie Sonne und Mond in die
bestehende Beleuchtung kommen, woher das Umgebungslicht kommt, und wie Nebel mit Schatten und
lokalen Lichtern zusammengeht.

## Entscheidung

- **Atmosphäre nach Hillaire (2020)** mit vier Tabellen, alle als Compute-Passes in
  `atmosphere.slang`: Durchlässigkeit (256 × 64) und Mehrfachstreuung (32 × 32, ψ_ms = L₂ / (1 −
  f_ms)) nur neu, wenn sich die Werte der Luft ändern; Himmelsansicht (192 × 108, Azimut absolut,
  Höhe nichtlinear um den Horizont) und Luftperspektive (32³ bis 32 km, Streuung und
  Durchlässigkeit) in jedem Bild. Einheiten wie bei Hillaire (km, Koeffizienten je Mm in der
  Komponente). Ein Pass „Himmel“ zeichnet vor dem Vorwärts-Pass den Himmel aus der Tabelle mit
  Sonnen- und Mondscheibe und Sternen ins HDR-Ziel; der Vorwärts-Pass lädt statt zu löschen.
- **Umgebungslicht aus dem Himmel:** Ein Compute-Pass faltet die Himmelsansicht in neun
  Koeffizienten sphärischer Harmonischer (Grad 2), `shade()` liest daraus die Bestrahlung
  (Ramamoorthi und Hanrahan) plus ein Mindestlicht aus der Szene (`Atmosphere::min_ambient`).
  `Lighting::sky_color` und `ground_color` gelten nur noch für Welten ohne Himmel.
- **Komponenten:** `TimeOfDay` (Uhrzeit in `f64`, Tempo, Tag im Jahr, Breite, Nordrichtung) und
  `Atmosphere` (Luft, Sonne und Mond, Sterne, Mindestlicht, Nebel) sind reflektiert, repliziert,
  global, in der Szene gespeichert und im Inspector bearbeitbar. `Celestial` macht ein
  `DirectionalLight` zu Sonne oder Mond; `apply_time_of_day()` setzt Richtung, Farbe, Stärke und
  `active` aus Uhr und Durchlässigkeit, auf jedem Rechner. Sonne und Mond sind nie zugleich aktiv,
  der Wechsel liegt bei null Licht: Die Schatten der Kaskaden springen nicht.
- **Uhr auf dem Server:** `GameWorld` zählt die Uhr im festen Schritt (System „Tageszeit“). Clients
  zählen nicht (`set_clock(false)`); `TimeOfDayFollower` nimmt jeden neuen Stand des Spiegels mit
  dem Tick seines Schnappschusses und rechnet im Takt der gezeichneten Zeit
  (`Mirror::render_tick()`) mit dem Tempo weiter. So läuft die Uhr der Clients glatt und liegt so
  weit hinter dem Server wie alles andere, was sie zeichnen.
- **Nebel in einem eigenen Froxel-Gitter:** gleiche Art Zellen wie die Lichter (`ClusterGrid`,
  exponentiell in der Tiefe), aber feiner im Bild und nur bis `Atmosphere::fog_distance` (Vorgabe
  160 × 90 × 64 von 1 bis 300 m, je Stufe von 80 × 45 × 32 bis 240 × 135 × 96). Pass „Nebel
  streuen“ rechnet je Zelle Dichte (Höhe, Morgennebel, Schwaden aus Rauschen mit Wind), Licht der
  Sonne oder des Mondes mit den Kaskaden, lokale Lichter aus der Bitmaske ihrer Lichterzelle mit
  Schatten aus dem Atlas, Umgebungslicht, Phase nach Henyey-Greenstein, mit Jitter in der Tiefe.
  Pass „Nebel glätten“ mischt 90 % aus dem letzten Bild (Reprojektion), begrenzt auf die Spanne
  der Nachbarzellen dieses Bilds (3 × 3 im Bild, davor und dahinter), damit bewegte Lichter keine
  Schlieren ziehen. Pass „Nebel integrieren“ läuft je Spalte von vorn nach hinten
  (energieerhaltend nach Hillaire 2015). Hinter dem Gitter rechnet der Shader
  die Höhenformel geschlossen weiter. Vorwärts- und Terrain-Pass, auch Durchsichtiges, lesen
  Luftperspektive und Nebel über `apply_atmosphere()`.
- **3D-Texturen in der RHI:** `TextureDesc::depth` > 0 legt eine 3D-Textur an (eine Stufe, nur
  Lesen und Storage). Bindlos liegen sie auf denselben Bindungen wie die 2D-Texturen
  (`Texture3D` und `RWTexture3D` über dieselben Indizes).
- **Schalter und Rückfall:** `Renderer::sky`, `fog`, `fog_temporal`, `fog_local_lights`,
  `fog_cells`; Sandbox `--no-sky`, `--no-fog`, `--time`, `--timelapse`. Alle Pässe sind Compute oder
  Vollbild-Dreiecke und laufen auf beiden Pfaden (Mesh Shader und indirekte Draws) gleich.

## Konsequenzen

- Ein Tag im Zeitraffer ändert Licht, Himmel und Umgebungslicht stetig; die Belichtung folgt mit
  ihren Grenzen aus `PostProcess`, die Nacht bleibt dunkel.
- Server ohne GPU rechnen nur Uhr und Richtung von Sonne und Mond; die Clients bekommen
  `TimeOfDay` mit jedem Schnappschuss, in dem sie sich geändert hat (bei laufender Uhr jeden).
  Sonne und Mond gehen weiter als `DirectionalLight` mit, werden auf dem Client aber aus der
  geglätteten Uhr neu gerechnet.
- Der Nebel kostet je Zelle eine Abfrage der Kaskaden und die Lichter ihrer Zelle; das Gitter je
  Stufe hält das in Grenzen. Der Verlauf über Bilder glättet das Rauschen des Jitters; was sich
  schnell ändert, begrenzt die Nachbarschaft, nur am Rand eines geschwenkten Kegels bleibt für ein
  paar Bilder ein Saum von einer Zelle.
- Welten ohne `TimeOfDay` und `Atmosphere` zeichnen wie vor R6.4 (Standardszene, Tests mit festen
  Farben).
- Das Rauschen der Schwaden wiederholt sich alle 256 Schwaden (`fog_noise_size` × 256 m), damit
  der Versatz in `f32` passt; weit vom Ursprung bleibt es glatt.
- Keine Mondphasen, keine Wolken, kein Regen; der Mond leuchtet als schwache, bläuliche Sonne.

## Erwogene Alternativen

- **Analytischer Himmel (Preetham, Hosek-Wilkie):** billig, aber nur vom Boden aus und ohne
  Dämmerung und Nacht in brauchbarer Qualität; keine Luftperspektive aus demselben Modell.
- **Marching der Atmosphäre pro Pixel:** genau, aber teuer; die Tabellen kosten fast nichts und
  sind für Himmel, Umgebungslicht und Luftperspektive dieselben.
- **Nebel im Gitter der Lichter (32 × 18 × 48):** zu grob für scharfe Kegel der Taschenlampe; ein
  eigenes Gitter mit eigener Tiefe (1 bis 300 m statt 0,1 bis 500 m) passt besser, die Lichter
  liest es trotzdem aus der Bitmaske der Lichterzellen.
- **Uhr auf jedem Client selbst zählen:** driftet und springt bei jeder Korrektur; mit dem Tick des
  Schnappschusses ist sie ohne zusätzliche Nachricht genau.
- **Umgebungslicht als kleine Würfeltextur:** genauer für Spiegelungen, aber teurer zu filtern;
  für diffuses Licht reichen neun Koeffizienten. Spiegelungen bleiben bei R6.6.
