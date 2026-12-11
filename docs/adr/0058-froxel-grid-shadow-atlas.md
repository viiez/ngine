# 0058: Froxel-Gitter für die Lichter und Atlas für die Schatten von Spot- und Punktlichtern

- **Status:** angenommen
- **Datum:** 2026-12-11

Ergänzt [ADR 0028](0028-lights-cascaded-shadows.md) (Lichter als Komponenten, Kaskaden der Sonne,
Lichtliste vorwärts).

## Kontext

Bis R6.2 geht der Vorwärts-Pass für jedes Pixel alle Lichter der Liste durch (TD-24). Mit wenigen
Dutzend Lichtern ist das schnell genug; das Spiel soll aber nachts von vielen kleinen Lichtern
leben (Laternen, Fackeln, Feuer, Leuchtkugeln), und der Nebel aus R6.4 braucht für jede Zelle des
Sichtstumpfs dieselbe Frage: welche Lichter erreichen sie. Spot- und Punktlichter werfen keine
Schatten (TD-25); die Taschenlampe der Spielfigur ohne Schatten wirkt flach, und eine Laterne
leuchtet durch Kisten hindurch. Die Laterne flackert auf dem Server und schickt jedes Bild ihre
Helligkeit an alle Clients (TD-67).

Offen waren: wie die Lichter auf Pixel verteilt werden (Kacheln im Bild, Zellen im Stumpf, tiefer
vorbereitete Listen), wie viele Schatten es geben kann und wo sie liegen, wie der Renderer
auswählt, wer einen bekommt, und wo das Flackern gerechnet wird.

## Entscheidung

- **Froxel-Gitter:** Der Sichtstumpf ist in Zellen geteilt, gleichmäßig über das Bild und
  exponentiell in der Tiefe (Vorgabe 32 × 18 × 48 von 0,1 bis 500 m, Stufen Niedrig 16 × 9 × 24 bis
  Ultra 48 × 27 × 64). Ein Compute-Pass („Lichter einsortieren“, `clusters.slang`) prüft jede Zelle
  gegen alle Lichter und schreibt eine Bitmaske mit einem Bit je Licht der Liste (8 Wörter bei 256
  Lichtern). Geprüft wird die Kugel der Reichweite gegen den Quader der Zelle im Raum der Kamera,
  beim Spot zusätzlich der Kegel gegen die Hüllkugel des Quaders. Der Vorwärts-Pass rechnet aus
  Pixel und Tiefe die Zelle und geht die gesetzten Bits durch, vereint über die Welle
  (`WaveActiveBitOr`): Alle Pixel einer Welle lesen dieselben Lichter in derselben Reihenfolge,
  Lichter fremder Zellen fallen über Reichweite und Kegel heraus. Wellen-Operationen im
  Fragment-Shader sind damit neue Pflicht der GPU (alle Desktop-GPUs und lavapipe können sie).
  Dieselbe Einteilung bekommt in
  R6.4 der Nebel. Die Rechnungen stehen in `ngine.render:clusters` auch auf der CPU, damit Tests sie
  ohne GPU prüfen.
- **Ein Atlas für alle lokalen Schatten:** eine Tiefentextur (Vorgabe 4 096², Niedrig und Mittel
  2 048²) mit fester Aufteilung: oben acht Kacheln von einem Viertel für Spotlichter, unten Platz
  für fünf Punktlichter mit je sechs Kacheln von einem Achtel (eine je Seite des Würfels). Jede
  Kachel ist ein eigener Blick der GPU-getriebenen Prüfung (ein Job wie eine Kaskade) und wird mit
  Scissor in denselben Durchgang gezeichnet; die Abbildung in die Kachel steckt in der Matrix.
  Gelesen wird mit 3 × 3 PCF, auf die Kachel begrenzt, mit Versatz entlang der Normale.
- **Budget und Vorrang:** Lichter mit `cast_shadows` bewerben sich; nur solche, deren Reichweite
  den Stumpf berührt. Zuerst die mit `shadow_priority` (Taschenlampe), dann nach Größe auf dem Bild
  (Reichweite durch Abstand zur Kamera). Das Budget hängt an der Stufe (Hoch: 8 Spots und 2
  Punktlichter). Wer leer ausgeht, leuchtet ohne Schatten.
- **Blicke als Puffer:** Kaskaden und Kacheln stehen gemeinsam in einem Puffer von `GpuShadowView`
  (Matrix, Rechteck im Atlas, Größe eines Texels). Die Schatten-Shader lesen ihre Matrix dort statt
  aus den Feldern der Kaskaden; ein Licht kennt über `GpuLight::spot.z` seinen ersten Blick.
- **Netze ohne Schatten:** `MeshRenderer::cast_shadows` (Vorgabe an); Instanzen ohne Schatten
  fallen in allen Schattenblicken heraus. So schließt das Glas einer Laterne ihr eigenes Licht
  nicht ein.
- **Flackern als Darstellung:** `PointLight::flicker` und `SpotLight::flicker` sind Felder der
  Lichter (repliziert wie die übrigen, ändern sich aber nur, wenn ein Skript sie setzt). Der
  Renderer rechnet den Faktor aus einer Zeit der Welt und einer Phase aus dem Ort des Lichts. Clients
  nehmen dafür die gezeichnete Zeit des Servers (`Mirror::render_tick()`), so sehen alle dasselbe
  Flackern, ohne dass der Server jedes Bild eine Helligkeit schickt.

## Konsequenzen

- Die Kosten des Vorwärts-Passes hängen an der Zahl der Lichter je Zelle, nicht an der Länge der
  Liste. Der Compute-Pass kostet Zellen × Lichter Tests; bei 27 648 Zellen und 256 Lichtern sind
  das rund 7 Millionen einfache Tests je Bild.
- Die Liste bleibt bei 256 Lichtern; mehr braucht mehr Wörter je Zelle (eine Konstante auf beiden
  Seiten) oder eine Liste mit Indizes statt Bits.
- Der Atlas kostet bei 4 096² und 32 Bit 64 MB. Die feste Aufteilung verschenkt Platz, wenn nur ein
  Spot Schatten wirft, dafür springt keine Kachel, wenn Lichter kommen und gehen.
- Ein Punktlicht kostet sechs Blicke in Prüfung und Zeichnen; das Budget hält sie klein.
- Terrain wirft noch keine Schatten in den Atlas, nur in die Kaskaden (TD-73).
- Das Flackern hängt an der Uhr: Wer die Zeit der Welt nicht vorgibt, flackert mit der eigenen Uhr
  des Renderers. Der Server und Clients ohne Spiegel haben kein gemeinsames Flackern.

## Erwogene Alternativen

- **Jedes Pixel nur mit den Bits seiner Zelle:** auf lavapipe mit 256 Lichtern rund 12 % teurer
  als die Vereinigung über die Welle, weil benachbarte Pixel verschiedene Schleifen laufen.
- **Kacheln im Bild (Forward+) mit Tiefengrenzen je Kachel:** braucht einen Tiefen-Vorpass und
  taugt nicht für den Nebel, der Zellen im Raum braucht.
- **Listen mit Indizes je Zelle statt Bitmasken:** sparsamer bei vielen Lichtern, aber mit einem
  zweiten Pass oder atomaren Zählern; bei 256 Lichtern sind 32 Bytes je Zelle klein genug.
- **Würfeltexturen für Punktlichter:** eine eigene Textur je Licht, eigene Durchgänge und ein
  anderer Weg im Shader; der Atlas hält alles in einer Textur und einem Durchgang.
- **Atlas mit freier Aufteilung (Quadtree) und Kachelgröße nach Bildgröße:** besser genutzt, aber
  Kacheln wechseln Größe und Ort von Bild zu Bild und flimmern; kommt in Frage, wenn mehr Lichter
  Schatten brauchen.
- **Flackern im Skript auf jedem Client (`[Everywhere]`):** bräuchte eine Ausnahme von der Warnung
  beim Schreiben replizierter Werte (TD-68) und eine gemeinsame Zeit im Skript; im Renderer ist es
  eine Zeile und für alle Lichter gleich.
