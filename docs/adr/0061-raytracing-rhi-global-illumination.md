# 0061: Raytracing in der RHI, TLAS auf der GPU und globale Beleuchtung mit Probes

- **Status:** angenommen
- **Datum:** 2026-12-13

Ergänzt [ADR 0017](0017-platform-baseline-feature-tiers.md) (optionale Stufen der GPU),
[ADR 0028](0028-lights-cascaded-shadows.md) (Schatten der Sonne),
[ADR 0043](0043-gpu-driven-meshlets.md) (GPU-getriebenes Zeichnen) und
[ADR 0056](0056-persistent-instances-anchor-quality-levels.md) (dauerhafte Instanzen und Anker).

## Kontext

Bis R6.5 kommt das Umgebungslicht aus dem Himmel (sphärische Harmonische, ADR 0059), überall
gleich: In einer gegrabenen Höhle ist es so hell wie auf der Wiese, und nichts hellt eine dunkle
Ecke auf, in die Licht durch eine Öffnung fällt. Schatten der Sonne kommen aus vier Kaskaden mit
harten Kanten. Für das Horror-Spiel sollen Höhlen dunkel sein, Licht soll von hellen Flächen
weiterwandern, und Schatten sollen mit dem Abstand weicher werden.

Raytracing ist seit ADR 0017 eine optionale Stufe (`Features::ray_tracing`); die Baseline-GPU kann
es nicht, ohne müssen Kaskaden und ein Rückfall reichen. Offen waren: welche Form von Raytracing
(Pipelines oder Ray Queries), wie die RHI Beschleunigungsstrukturen anbietet, wie die TLAS zu den
GPU-getriebenen Instanzen kommt, ohne dass die CPU jede Instanz je Bild anfasst, wann BLAS gebaut
werden (Graben, Streaming, verformte Figuren), wie indirektes Licht entsteht, und was ohne die Stufe
gilt.

## Entscheidung

- **Nur Ray Queries:** Strahlen laufen inline in Compute- und Fragment-Shadern
  (`VK_KHR_ray_query`), keine Raytracing-Pipelines mit Shader-Tabellen. Die Stufe verlangt
  dazu `shaderInt64`; gemeinsame Strukturen halten 64-Bit-Adressen als zwei Wörter, damit Shader
  ohne Raytracing kein `shaderInt64` brauchen.
- **Beschleunigungsstrukturen in der RHI:** `AccelerationStructure` (Bottom oder Top) auf eigenem
  Speicher, Größen über `Device::blas_sizes()`/`tlas_sizes()`, Bau über
  `CommandList::build_blas()`/`build_tlas()` mit Arbeitsspeicher ab einem ausgerichteten Versatz
  und `acceleration_barrier()`. Instanzen der TLAS sind `AccelerationInstance` (64 Bytes) in einem
  gewöhnlichen Puffer. Ohne die Stufe liefert die RHI Größe 0 und keine Struktur.
- **BLAS je Geometrie, Bau mit Budget:** `render::RayTable` hält je Platz der Instanztabelle,
  welche BLAS die Instanz hat. Eine BLAS gehört zu einem Teilnetz (Kennung aus Fassung und Teil,
  geteilt von allen Instanzen), zu einer Fassung eines Chunks der Stufen 0 und 1 oder zu einer
  verformten Figur (jedes Bild neu, `FastBuild`, außerhalb des Budgets). Neue BLAS baut jedes Bild
  nach Abstand zur Kamera, bis `blas_budget` Dreiecke erreicht sind, mindestens eine. Bis die neue
  Fassung eines Chunks gebaut ist, zeigt sein Platz die alte (markiert als alt: Treffer kennen
  deren Dreiecke nicht). Was niemand mehr nutzt, fällt nach einigen Bildern weg.
- **TLAS jedes Bild auf der GPU:** Ein Compute-Pass schreibt je Platz der Instanztabelle eine
  `AccelerationInstance` aus der Instanz (Lage relativ zum Anker) und ihrem Eintrag der Strahlen;
  Instanzen weiter als `ray_distance` und ausgeblendete Pflanzen bleiben leer. Danach baut der
  Pass die TLAS neu. Leere Plätze sind keine inaktiven Instanzen (Adresse 0 oder Maske 0, an denen
  lavapipe abstürzt), sondern zeigen auf eine winzige BLAS weit unter der Welt mit einem Bit der
  Maske, das kein Strahl abfragt.
- **Weiche Schatten der Sonne:** Mit Raytracing `soft_shadow_rays` Strahlen je Pixel (geschichtet
  über die Scheibe mit `sun_angle`) in einen Kegel um die Sonne, bis `soft_shadow_distance`; was weiter zur Sonne liegt, kommt aus den
  Kaskaden an der Stelle so weit Richtung Sonne. Zum Rand der TLAS gehen die Strahlen in die
  Kaskaden über. Das Rauschen wandert nur mit TAA über die Bilder.
- **Verdeckung (AO) nach dem Vorwärts-Pass:** Der Vorwärts-Pass schreibt den Anteil des
  Umgebungslichts in Alpha des HDR-Ziels. Ein Compute-Pass rechnet die Verdeckung je Pixel, mit
  Raytracing über kurze Strahlen (`ao_rays`), sonst im Bildraum gegen die Tiefe (`ao_samples`),
  ein zweiter glättet sie im Bild und über Bilder (Verlauf über die Bewegungsvektoren, verworfen,
  wo der Abstand zur Kamera nicht passt) und zieht sie vom Umgebungslicht ab. Durchsichtiges und Linien zeichnet
  danach ein eigener Pass.
- **Indirektes Licht über Probes (nach DDGI):** Ein Gitter aus Probes in Kaskaden um die Kamera,
  eingerastet auf das Raster der Welt, die Probes in der Mitte ihrer Zellen, ringförmig gespeichert.
  Jedes Bild kommt jede `gi_update_period`-te Probe dran: Strahlen auf einer gedrehten
  Fibonacci-Kugel, Licht am Treffer aus Sonne (mit Schattenstrahl), Emission und dem, was die
  Probes dort schon wissen (mehrere Sprünge über die Bilder); Fehlschüsse sehen den Himmel.
  Bestrahlung (8 × 8 Texel, oktaedrisch) und Abstand (12 × 12, Mittel und Quadrat für den Test
  nach Tschebyschow gegen Lecks) mischen sich mit dem alten Wert, große Änderungen schneller.
  Probes in Geometrie (viele Rückseiten) geben kein Licht. Das diffuse Umgebungslicht kommt dann
  aus den Probes, das glänzende sieht nur den Anteil des Himmels, der ankommt.
- **Alpha-Masken in Strahlen:** Netze mit Maske oder Durchsichtiges (nur für Schatten) stehen
  nicht undurchsichtig in der TLAS; Ray Queries prüfen am Kandidaten das Alpha des Materials gegen
  die Schwelle, wie die Schattenkarten.
- **Varianten statt Verzweigung:** Die Vorwärts-Shader gibt es mit und ohne `NGINE_RAY_QUERY`
  (`pbr_rt`, `terrain_rt`, `grass_rt`). Ein Gerät mit der Stufe nimmt immer die Varianten; Schalter
  im Frame entscheiden, was gilt.
- **Rückfall ohne Raytracing:** Kaskaden, Verdeckung im Bildraum, Umgebungslicht aus dem Himmel.
  Gilt ohne die Stufe, mit `--baseline`, mit `Renderer::ray_tracing = false` (Sandbox
  `--no-raytracing`) und auf Stufe Niedrig. Weiten, Budget, Strahlen und Gitter hängen an den
  Qualitätsstufen.

## Konsequenzen

- Die CPU fasst für die TLAS keine Instanz je Bild an; nur geänderte Einträge der Strahlen gehen
  hoch. Die TLAS wächst mit der Instanztabelle (mit Luft), nicht mit der Zahl der sichtbaren
  Instanzen.
- Gegrabene Chunks bekommen ihre Struktur über das Budget verteilt; bis dahin werfen sie mit der
  alten Form Schatten. Ein frisches Teilnetz ohne BLAS ist für Strahlen unsichtbar, bis sie gebaut
  ist.
- BLAS werden weder verdichtet noch in Pools zusammengelegt; jede hat eigenen Speicher.
- Probes rechnen über viele Bilder: Nach einem Sprung der Kamera oder einem Lichtwechsel braucht
  das indirekte Licht einige Bilder. Zwei Bilder nacheinander sind mit Probes nie bitgleich; Tests,
  die das verlangen, schalten sie ab.
- Indirektes Licht kennt nur Sonne, Himmel und Emission, keine Spot- und Punktlichter.
- Wind biegt Pflanzen nur im Shader; ihre BLAS stehen still. Schatten per Strahl und Bild weichen
  bei Wind leicht voneinander ab.
- Zwei Varianten je Vorwärts-Shader verdoppeln deren Pipelines auf Geräten mit der Stufe.

## Erwogene Alternativen

- **Raytracing-Pipelines mit Shader-Tabellen:** mehr Möglichkeiten (Rekursion, Treffer-Shader je
  Material), aber eine zweite Art Pipeline in der RHI und mehr Verwaltung. Für Schatten, Verdeckung
  und Probes reichen Ray Queries.
- **TLAS auf der CPU aus den sichtbaren Instanzen:** braucht jede Instanz je Bild auf der CPU, genau
  das, was ADR 0056 abgeschafft hat.
- **TLAS nur aktiver Instanzen (verdichtet):** kleiner, aber die Zahl kennt erst die GPU; ein
  indirekter Bau oder ein Lesen zurück. Leere Plätze kosten wenig.
- **Screen-Space-GI oder Licht nur aus Lightmaps:** sieht nichts außerhalb des Bildes; Lightmaps
  passen nicht zu einem Terrain, das man abgraben kann.
- **Voxel-Cone-Tracing über das Voxel-Terrain:** eigene Voxelisierung auch der Netze und viel
  Speicher; Probes mit Strahlen nutzen die TLAS, die es für Schatten ohnehin gibt.
- **Weiche Schatten nur über PCSS in den Kaskaden:** kein Raytracing nötig, aber Halbschatten
  bleiben eine Schätzung und Kontaktschatten ungenau. PCSS bleibt eine Option für den Rückfall.
