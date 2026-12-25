# ngine.editor_ui

**Aufgabe:** UI des Editors über Dear ImGui mit Docking ([ADR 0029](../adr/0029-editor-imgui-over-rhi.md)),
gezeichnet über die RHI mit einem eigenen Pass. Nur `context.cpp` und `widgets.cpp` kennen ImGui;
der Rest der Engine sieht Engine-Typen.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:context` | `Context` mit `ContextDesc`: `begin_frame()`, Fenster über `:widgets`, `end_frame()`; Eingabe als `Key` und `Cursor` |
| `:widgets` | Fenster, Docking (`DockLayout`), Eingabefelder, Bäume, Bilder; `Size`, `Point`, `UiColor`, `WindowFlags` |
| `:draw` | `UiDrawData` mit `UiVertex`, `UiCommand`, `UiRect`; `TextureId` (bindloser Index), `TextureHost` |
| `:pass` | `UiRenderer`: zeichnet die Zeichenliste im Render-Graph; `texture_id()` für Texturen der RHI (Viewport) |
| `:console` | `LogConsole` mit `ConsoleFilter` über einen `log::RingSink` |
| `:viewport` | `ViewportSize` |

**Abhängigkeiten:** `rhi`, `render`; privat `shaders`. ImGui nur in den beiden Adaptern.

**Fallstricke**

- Ändert ImGui den Schriftatlas, entsteht die ganze Textur neu (TD-26).
- `reset_layout()` gilt für alle Kontexte im Prozess (TD-27).
- Auch die Sandbox bindet das Modul.

**Tests:** `tests/editor_ui/` (9 Testfälle, `[editor_ui]`), der Pass über lavapipe.

## Im Detail

### Editor und Editor-UI

Der Editor ist eine eigene Anwendung ([ADR 0029](../adr/0029-editor-imgui-over-rhi.md)). Jeder Frame
baut zuerst die UI, dann zeichnet der Render-Graph die Szene in die Viewport-Textur und die UI in
den Backbuffer:

```mermaid
flowchart LR
    events["platform::Window<br/>Ereignisse"] --> input["editor.input<br/>(Tasten, Maus, Zeiger)"]
    input --> ctx["editor_ui::Context<br/>(ImGui)"]
    input --> fly["FlyInput<br/>(rechte Maustaste im Viewport)"]
    ctx --> panels["Fenster: Viewport, Szene, Inspector,<br/>Konsole, Statistik, Menü"]
    panels --> list["UiDrawData"]
    panels --> doc["edit::SceneDocument<br/>Befehle, Verlauf"]
    doc --> scene
    fly --> scene["ModelScene<br/>(apps/common, Modus Editor)"]
    scene --> rpass["Renderer::add_passes()<br/>in die Viewport-Textur"]
    rpass -- "Pixel aus dem ID-Puffer" --> panels
    rpass --> upass["UiRenderer::add_pass()<br/>in den Backbuffer"]
    list --> upass
```

- Die Viewport-Textur (`RGBA8Srgb`, RenderTarget und Sampled) wird importiert: neu angelegt im
  Zustand Undefined, danach ShaderRead am Anfang und Ende jedes Frames. Der UI-Pass liest sie im
  Zustand ShaderRead; die Barriere setzt der Graph.
- Die Größe folgt dem Fenster mit einem Frame Verzug (`editor_ui::ViewportSize`): Die Zeichenliste
  eines Frames zeigt auf die Textur, die beim Aufbau der UI galt.
- Texturen der UI selbst (Schriftatlas) legt der `UiRenderer` als `TextureHost` an; die Kennung ist
  der bindlose Index plus eins.
- Die Konsole liest einen `log::RingSink`, der vor allem anderen eingetragen wird; dazu schreibt
  ein `log::FileSink` nach `editor.log` im Benutzerordner. Lage und Andocken der Fenster speichert
  ImGui in `editor.ini` daneben.
- **Dokument und Verlauf** (R2.2, [ADR 0030](../adr/0030-undo-commands-reflected-values.md)): Alle
  Änderungen der Fenster laufen als Befehle über `edit::SceneDocument::execute()`. Befehle kennen
  Entities nur über stabile `EntityId`s und halten Werte als Bytes im Binärformat der Reflection.
  Solange ein Eingabefeld aktiv ist, verschmelzen Änderungen desselben Feldes; danach versiegelt
  die Hauptschleife den Verlauf.
- **Ereignisse:** Dokument und Auswahl melden `EntityChanged`, `DocumentReset`, `DirtyChanged` und
  `SelectionChanged` über einen `events::EventBus`. Die Fenster kennen sich nicht; die Auswahl
  prüft sich nach Änderungen selbst, der Fenstertitel folgt `dirty()`.
- **Inspector aus der Reflection:** `edit::inspect()` liefert Zeilen mit Art des Eingabefelds,
  Zahlentyp und Bereich; das Fenster zeichnet sie und gibt neue Werte über `edit::commit()`
  zurück. Kein Code pro Komponente.
- **Auswahl per Klick:** Der Editor fragt beim Renderer ein Pixel an (`request_pick()`). Im
  nächsten Frame zeichnet ein Pass alle Meshes mit dem unteren Teil ihrer Entity-Kennung in eine
  transiente `R32Uint`-Textur, ein zweiter kopiert das Pixel in einen Rücklesepuffer des Frames im
  Flug. Ist derselbe Platz wieder an der Reihe, ist die GPU fertig; `take_pick()` liefert die
  Entity (`World::entity_from_index()`).
- **Kamera des Editors** gehört nicht zur Szene: `ModelScene` im Modus `Editor` setzt
  `Renderer::camera_override`, damit gespeicherte Szenen keine Editor-Kamera enthalten. Szenen aus
  Dateien haben bis R2.4 keine Meshes; Hilfslinien (`editor.overlay`) zeigen Raster, Lichter und
  die Auswahl, dazu Namen als Text in der Welt.
- **Gizmos** (R2.3, [ADR 0031](../adr/0031-gizmos-own-math-ui-draw-list.md)): `edit::Gizmo` prüft
  Treffer über Strahlen aus `edit::ViewCamera` (gleiche Projektion wie der Renderer) gegen Achsen,
  Ringe und eine Kugel in der Mitte und setzt beim Ziehen `Transform` über einen
  zusammenfassenden Befehl; die Hauptschleife versiegelt den Verlauf erst nach dem Loslassen.
  `editor.viewport_tools` projiziert die Form und zeichnet sie über die Zeichenliste der UI über
  das Viewport-Bild, also immer über der Szene. Klicks auf den Gizmo gehen nicht an die Auswahl.
- **Spielen** (R2.3, [ADR 0032](../adr/0032-play-in-editor-binary-snapshot.md)):
  `SceneDocument::begin_play()` sichert die Welt im Binärformat und sperrt das Dokument
  (`read_only()`), die Hauptschleife ruft `ModelScene::simulate()` auf (Schedule mit dem System
  „Circular orbits“), `end_play()` stellt die Welt mit denselben Kennungen im Dokument und in derselben
  Reihenfolge wieder her. Der Verlauf gilt danach weiter.
- **Aufteilung des Editors:** `main.cpp` hält Schleife, Eingaben und Fenster, `editor.menu` Menü,
  Dialoge, Kurzbefehle und `PlayControls`, `editor.viewport_tools` die Werkzeuge des Viewports.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R2.1).

- Editor-UI: Adapter für Dear ImGui mit Docking (`:context`, `:widgets`; nur `context.cpp` und `widgets.cpp` kennen ImGui), Zeichenliste in Engine-Typen (`:draw`), `UiRenderer` als Pass im Render-Graph über die RHI (`:pass`), Log-Konsole (`:console`) und Viewport-Größe (`:viewport`), Zeichnen von Linien, Formen und Text in die Zeichenliste eines Fensters (R2.3); ohne Fenster und GPU testbar ([ADR 0029](../adr/0029-editor-imgui-over-rhi.md)).
