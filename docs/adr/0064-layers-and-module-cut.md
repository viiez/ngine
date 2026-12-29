# 0064: Welt in ECS, Terrain und Szene teilen, Spielrahmen als eigenes Modul

- **Status:** angenommen
- **Datum:** 2026-12-26

## Kontext

Das Bild der Schichten passt nicht zum Code: Core liegt in Wahrheit ganz unten, und fünf
Laufzeit-Systeme hängen an `ngine.world`, das im Bild über ihnen steht. `world` hat drei Aufgaben
(ECS, Terrain, Szenen mit Prefabs); eine Änderung an den Szenen baut deshalb 249 von 516
Übersetzungseinheiten neu. Server, Client, Vorhersage und Spielfigur liegen in `apps/common`, gemischt
mit Inhalt der Sandbox, und der Server hängt am Renderer, weil dort Komponenten wie `MeshRenderer`
stehen. Der Prototyp wird ein eigenes C++-Programm auf den Modulen der Engine (Befunde S1, E1, E2, E4 in
[R7.3](../iterations/R7.3-architecture-review.md)).

## Entscheidung

- **Acht Schichten,** von unten nach oben: Core; Plattform und RHI; Daten (`meshlet`, `asset`, `voxel`);
  Welt (`world`, `terrain`, `scene`); Laufzeit (`render`, `physics`, `audio`, `animation`, `net`,
  `replication`); Spielrahmen (`script`, `game`); Werkzeuge (`edit`, `editor_ui`, `cook`); Anwendungen.
  Importe zeigen nach unten oder ohne Zyklus auf ein Modul derselben Schicht.
- **`ngine.world` behält das ECS** (`World`, `Entity`, Transforms, Phasen, Simulation) und seinen Namen.
- **`ngine.terrain`** bekommt Terrain, Materialien des Terrains und Vegetation.
- **`ngine.scene`** bekommt Szenen, Prefabs und die Komponenten, die beschreiben, was eine Szene zeigt:
  `MeshRenderer`, `Camera`, `PostProcess`, Lichter, `ParticleEmitter`, `Decal`, Tageszeit und
  Atmosphäre. Der Renderer liest sie, legt sie aber nicht mehr fest.
- **`ngine.game`** ist der Rahmen für ein Spiel: Spielwelt, Server, Client, Vorhersage, Spielfigur. Er kennt
  weder Renderer noch Fenster; das Programm zeichnet die Welt. Inhalt der Sandbox (Spielplatz, Bälle, feste
  Pfade) bleibt in `apps/`.
- **Die CI prüft die Schichten** an den Importen im Code und an den Angaben in CMake.

## Konsequenzen

- Die Namen in Szenen, Prefabs und Skripten bleiben, denn sie kommen aus der Reflection, nicht aus dem
  Namensraum. In C++ ändern sich Importe und Namensräume an vielen Stellen; deshalb läuft der Umzug allein.
- Eine Änderung an der Schnittstelle der Szenen baut noch 191 von 531 statt 249 von 516 Übersetzungseinheiten
  (gemessen nach dem Umzug, Ziel Q13). Gerechnet waren 81; das galt, bis die Komponenten des Aussehens dazukamen, denn seitdem importiert auch
  der Renderer `ngine.scene`. Eine Änderung an den Rümpfen baut eine einzige.
- Ein Server lässt sich ohne `ngine.render` und damit ohne Vulkan binden.
- Drei Module mehr mit Seite, Tests und CMake-Ziel. Vor dem Teilen müssen vier Kopplungen in `world` weg
  (S1).

## Erwogene Alternativen

- **Nur das Bild ändern:** löst die Pfeile auf dem Papier, aber weder die Bauzeit noch den Rahmen für den
  Prototyp.
- **Zwei Module (ECS und Terrain), Szenen beim ECS:** Szenen laden Terrain und kennen dessen Dateien, `world`
  hinge also weiter am Terrain.
- **Neuer Name für das ECS (`ngine.ecs`):** genauer, ändert aber jeden Nutzer ohne Gewinn.
- **Eigenes Modul nur für die Komponenten des Aussehens:** ein Modul ohne eigenes Verhalten, das jeder braucht,
  der Szenen braucht.
- **`apps/common` als Vorlage kopieren:** Jeder Fehler wäre in jedem Spiel einzeln zu beheben.
