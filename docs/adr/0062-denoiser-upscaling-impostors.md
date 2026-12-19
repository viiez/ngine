# 0062: Denoiser für Verdeckung und indirektes Licht, Hochskalieren im TAA und Impostors

- **Status:** angenommen
- **Datum:** 2026-12-19

Ergänzt [ADR 0057](0057-taa-motion-vectors-post-chain.md) (TAA und Bewegungsvektoren),
[ADR 0060](0060-vegetation-deterministic-distribution.md) (Vegetation) und
[ADR 0061](0061-raytracing-rhi-global-illumination.md) (Verdeckung und Probes).

## Kontext

Die Abnahme von R6.6 hat zwei Befunde hinterlassen: Das indirekte Licht aus den Probes ist auf
großen, glatten Flächen körnig (TD-89), und bewegte Objekte ziehen in der Verdeckung Schlieren nach
(TD-90). Die Verdeckung hatte nur einen Verlauf, der den Abstand zur Kamera prüft, das indirekte
Licht gar keinen im Bild. Dazu sollen schwache GPUs (Intel-UHD, Stufe Niedrig) 30 Bilder pro
Sekunde halten, und der Wald soll bis zum Horizont reichen, ohne dass jede ferne Pflanze ihre volle
Form zeichnet (TD-77).

Offen waren: wie Verdeckung und indirektes Licht über Bilder und im Bild gefiltert werden, ohne
Kanten zu verwischen und ohne bewegte Dinge nachzuziehen; woher der Denoiser das indirekte Licht
eines Pixels kennt, ohne ein drittes Ziel im Vorwärts-Pass; wo im Bildaufbau die Auflösung wechselt
und wer sie wählt; wie ferne Pflanzen aussehen und wann ihre Ansichten entstehen.

## Entscheidung

- **Ein Denoiser nach SVGF für beide Signale:** drei Compute-Pässe in der Auflösung der Szene, vor
  dem TAA. „Entrauschen (Bewegung)“ sucht je Kachel von 8 × 8 Pixeln die größte eigene Bewegung
  (Bewegungsvektor minus Bewegung durch die Kamera). „Entrauschen (Verlauf)“ holt den Verlauf
  bilinear über die Bewegungsvektoren, jedes der vier Pixel nur, wenn Abstand zur Kamera und
  Normale (aus der Tiefe) passen; die Länge des Verlaufs zählt je Pixel bis `denoise_history`
  (32 Bilder). In Kacheln mit Bewegung in der Nähe gilt höchstens ein Verlauf von vier Bildern,
  begrenzt auf Mittel ± Streuung der 3 × 3 Nachbarn auf derselben Fläche. Momente geben die
  Varianz, solange der Verlauf kurz ist, die der Nachbarn. „Entrauschen (Filter)“ ist ein Filter
  nach À-trous (5 × 5, Abstand 1, 2, 4, 8 Pixel, `denoise_passes` Stufen) mit Kanten aus Ebene,
  Normale und Varianz; die letzte Stufe trägt auf. Abstände über 1 wirken nur, solange Abstand mal
  Länge des Verlaufs höchstens 8 ist: Pixel mit langem Verlauf sind schon ruhig, und weite Abstände
  würden die Verdeckung an Kontakten verwischen. Die Varianz im Verlauf ist die seines Mittels
  (geteilt durch die Länge). Bewegungsvektoren sind ohne Jitter; die Stelle im letzten Bild ist
  Pixel minus Bewegung minus Jitter dieses Bilds, die Pixel des Verlaufs liegen um den Jitter des
  letzten Bilds daneben. Er ersetzt Verlauf und Glätten der Verdeckung aus R6.6; ohne ihn
  (`denoise`) gilt der alte Weg.
- **Indirektes Licht als Verhältnis:** Der Vorwärts-Pass legt die Leuchtdichte der Bestrahlung aus
  den Probes und ein Kennzeichen in z und w des Bewegungsziels ab (`motion_format` wird
  `RGBA16Float`). Der Denoiser filtert diese Leuchtdichte und multipliziert den Anteil des
  Umgebungslichts (Alpha des HDR-Ziels, wie die Verdeckung) mit gefiltert / roh, begrenzt auf 0,1
  bis 4. Farbe und Richtung des indirekten Lichts bleiben, wie die Probes sie liefern.
- **Geschichtete Strahlen der Probes:** Strahl i von n liegt im Band gleicher Fläche
  1 − 2(i + 1)/n ≤ y < 1 − 2i/n, je Bild nach dem goldenen Schnitt bzw. der Plastikzahl im Band
  und um die Hochachse verschoben, dazu ein fester Versatz je Probe aus ihrer Stelle im Raster der
  Welt (nicht aus ihrem Platz im Ring, sonst ändert sich das Bild fern vom Ursprung). So deckt jedes
  Bild die Kugel gleichmäßig, und aufeinanderfolgende Bilder füllen die Lücken.
- **Hochskalieren im TAA (TAAU):** Mit TAA rechnet alles bis zum TAA in `resolution_scale` mal der
  Größe des Ziels (0,25 bis 1; Stufe Niedrig 0,67, Mittel 0,85). Das TAA rekonstruiert jedes Pixel
  des Ziels aus den 3 × 3 nächsten Pixeln der Szene, gewichtet nach Abstand (Gauß) unter
  Berücksichtigung des Jitters, und mischt mit dem Verlauf nach der Sicherheit dieser Probe. Der
  Jitter hat dann 8 / Faktor² Schritte (höchstens 64), damit jedes Pixel des Ziels getroffen wird.
  Bloom, Belichtung und Tone Mapping laufen in der Größe des Ziels. Ohne TAA rechnet die Szene immer
  in voller Größe; mit Faktor 1 rechnet das TAA wie bisher.
- **Dynamische Auflösung:** `render::DynamicResolution` wählt den Faktor nach der GPU-Zeit, die die
  Anwendung aus dem `GpuProfiler` setzt (`Renderer::gpu_time`): geglättet über etwa zehn Bilder,
  neu nach der Fläche gerechnet, wenn die Zeit über 102 % oder unter 85 % des Ziels liegt, in
  Schritten von 5 % und mit 30 Bildern Pause danach.
- **Schnittstelle für fremde Verfahren:** Hochskalieren ist ein Pass im Render-Graph von der Größe
  der Szene in die des Ziels mit Farbe, Tiefe, Bewegung und Jitter als Eingang. FSR, DLSS oder XeSS
  kommen später als Adapter an dieselbe Stelle.
- **Impostors aus der Form, im Hintergrund gebacken:** Für jede Art mit eingebauter Form backt der
  Renderer auf der CPU einen Atlas mit 8 × 8 Ansichten der oberen Halbkugel (halb-oktaedrisch
  angeordnet, je 64 × 64 Texel, 2 × 2 Proben je Texel): Grundfarbe mit Deckung und Normale mit
  Tiefe, leere Texel mit der Farbe ihrer Nachbarn gefüllt. Gebacken wird erst, wenn die Art
  Impostors braucht, in kleinen Jobs (je Ansicht einer) im JobSystem der Ressourcen, hochgeladen
  im Hintergrund; bis dahin bleibt die Art ein Netz. Am Stück im Hauptthread kostete es auf dem PC
  rund 200 ms in einem Frame, und ein großer Job wäre beim Warten des Hauptthreads auf andere Jobs
  dort gelandet. Ab `impostor_distance`
  (Stufen 40 bis 130 m) zeichnet ein eigener Pass („Impostors“) je Chunk ein Rechteck je Pflanze zur
  Kamera, das die nächste Ansicht zeigt (Schnitt des Blickstrahls mit ihrer Ebene); Netz und
  Impostor teilen sich die letzten 15 % davor über ein Rauschen, das sich jedes Bild ändert, und
  das TAA glättet den Übergang. Impostors schreiben Tiefe und Bewegung und sind wie Netze beleuchtet
  (mit Probes und weichen Schatten der Sonne), werfen aber keinen Schatten und stehen nicht in der
  TLAS.

## Konsequenzen

- Die Prüfansichten `--show-indirect` und `--show-occlusion` werden ruhig; der Denoiser kostet drei
  bis sechs Compute-Pässe in der Auflösung der Szene.
- Verdeckung und indirektes Licht hängen an Bewegungsvektoren und Tiefe der Szene. Was keine
  Bewegung schreibt (z. B. Durchsichtiges), bekommt den Verlauf dessen, was dahinter liegt.
- Jede neue Auflösung der Szene verwirft den Verlauf des Denoisers und die Hi-Z-Pyramide, deshalb
  wechselt die dynamische Auflösung selten. Der Verlauf des TAA liegt in der Größe des Ziels und
  bleibt.
- Texturen werden in kleinerer Auflösung der Szene mit derselben Mip-Stufe gelesen, als wäre die
  Szene voll groß gerechnet: ohne Verschiebung der Mip-Stufe sind sie etwas unschärfer.
- Impostors entstehen nur für eingebaute Formen; Arten mit eigenem Modell bleiben Netze bis zum
  Ende der Weite. Beim Kochen statt beim Anlegen zu backen lohnt sich, sobald Arten eigene Modelle
  haben.
- Pflanzen, die als Impostor erscheinen, fehlen in der TLAS und werfen keinen Schatten; bei
  Abständen über 40 m fällt das kaum auf.

## Erwogene Alternativen

- **Getrennte Denoiser je Signal oder ReLAX/ReBLUR (NRD):** Bessere Qualität, aber eine große
  Fremdbibliothek mit eigenen Eingängen (Normale, Rauheit, Abstand je Treffer) für zwei Signale, die
  bei uns skalar sind. Ein eigener Denoiser nach SVGF reicht und bleibt erklärbar.
- **Eigenes Ziel für das indirekte Licht (RGB):** Teurer im Vorwärts-Pass (drittes Farbziel in
  allen Pipelines) und für die Farbe nicht nötig, weil das Korn in der Helligkeit liegt.
- **Mehr Strahlen je Probe:** Kostet linear, und das Korn im Bild entsteht vor allem, weil
  benachbarte Probes verschiedene Fehler haben; Schichtung und Filter im Bild helfen mehr.
- **Hochskalieren als eigener Pass nach dem TAA (räumlich, wie FSR 1):** Kein Gewinn an Details aus
  früheren Bildern; das TAA hat den Verlauf ohnehin.
- **Auflösung nur über die Qualitätsstufe:** Hält 30 Bilder nicht sicher, wenn die Szene wechselt;
  die dynamische Auflösung ist abschaltbar und sonst nur ein Regler.
- **Gröbere Form je Art statt Impostors:** Spart weniger (die Kronen sind schon einfache Formen),
  und die Zahl der Instanzen bleibt.
- **Impostors beim Kochen:** Die eingebauten Formen sind kein gekochtes Asset; sie entstehen aus
  Parametern der Art (`.vegetation`). Das Backen auf der CPU dauert je Art wenige Millisekunden.
