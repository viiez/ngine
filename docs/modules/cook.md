# ngine.cook

**Aufgabe:** Asset-Pipeline (ASSET-03, [ADR 0036](../adr/0036-cooked-assets-ktx2-cache.md)): kocht
Quelldateien in die Laufzeitformate von `ngine.asset`. glTF-Modelle werden zu gekochten Modellen
mit Tangenten nach MikkTSpace (TD-21) und Meshlets, ihre Bilder zu KTX2 mit Basis Universal;
Texturen des Terrains zu KTX2 mit BC7. Nur Editor, `ngine_cook` und Tests linken das Modul; Spiel
und Server lesen nur, was im Cache liegt.

**Schnittstelle:** `generate_tangents()`, `build_meshlets()` (meshoptimizer,
[ADR 0043](../adr/0043-gpu-driven-meshlets.md)), `encode_ktx2()` mit `TextureSettings`,
`cook_model()` und `cook_image()` mit `CookSettings`, `model_cooker()` und `image_cooker()` für den
Ressourcen-Manager, `cook_all()` mit `CookReport`, `BackgroundCook` für den Editor.

**Threading:** `BackgroundCook` startet je Modell einen Hintergrundjob, immer nur einen zugleich. Die
Kodierung zu KTX2 hat eigene Threads neben dem Job-System (`TextureSettings::threads`): `cook_all()`
nutzt alle Kerne, `BackgroundCook`, `image_cooker()` und `model_cooker()` höchstens die Hälfte, weil
daneben Bilder entstehen.

**Abhängigkeiten:** `asset`, `jobs`; privat `math`, `meshlet`, `filesystem`, `world` (Tabelle der
Terrain-Materialien). KTX-Software in `ktx_encode.cpp`, MikkTSpace in `tangents_mikktspace.cpp`,
meshoptimizer in `meshlets_meshoptimizer.cpp`.

**Fallstricke**

- `ngine_cook` kocht in `assets/.cache`; ein zweiter Lauf kocht nichts, solange die Stempel passen
  (die CI prüft das).
- Die Stempel entstehen vor dem Lesen der Quellen (`gltf_files()` nennt sie vorab). Wer während des
  Kochens speichert, bekommt höchstens eine Fassung, die der Cache als veraltet erkennt und neu kocht.
- Klänge werden nicht gekocht (TD-56).

**Tests:** `tests/cook/` (13 Testfälle, `[cook]`), mit Kopien der Beispiel-Assets in eigenen Ordnern.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R2.5).

- Asset-Pipeline: glTF zu gekochten Modellen (`cook_model()`, `cook_all()`, `model_cooker()` für den Lader des Renderers), Tangenten nach MikkTSpace (`tangents_mikktspace.cpp`), Bilder zu KTX2 mit Basis Universal (`encode_ktx2()`, Adapter `ktx_encode.cpp`), Kochen im Hintergrund über `ngine.jobs` mit Fortschritt (`BackgroundCook`, R3.4), Einzeltexturen zu KTX2 mit BC7 (`cook_image()`, `image_cooker()`, R4.3); nur Editor, Werkzeug `ngine_cook` und Tests linken es ([ADR 0036](../adr/0036-cooked-assets-ktx2-cache.md)).
