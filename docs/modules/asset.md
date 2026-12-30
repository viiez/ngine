# ngine.asset

**Aufgabe:** Ressourcen-Schicht: Assets über stabile Kennungen finden
([ADR 0033](../adr/0033-asset-ids-meta-resource-manager.md)), Modelle aus glTF und Bilder laden
([ADR 0027](../adr/0027-gltf-assets-material-store.md)), gekochte Daten aus dem Cache lesen
([ADR 0036](../adr/0036-cooked-assets-ktx2-cache.md)) und Ressourcen mit Verweiszählung im
Hintergrund laden. Läuft ohne GPU; den Upload macht der Renderer.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:database` | `AssetId` (0 heißt keins), `AssetRef`, `AssetType` nach Endung, `.meta`-Dateien (`write_meta()`, `parse_meta()`), `AssetDatabase` über einer Asset-Wurzel mit `refresh()` und `DatabaseChanges` |
| `:model` | `Model` mit `Mesh`, `Primitive`, `Material` (Metallic-Roughness), `Texture`, `Node`, `Skin`, `Animation`; `Vertex` (48 Bytes für Vertex Pulling), `SkinVertex`; `load_gltf()`, `gltf_files()` (Datei und ihre Quellen, liest nur das JSON), `ensure_meshlets()` |
| `:image` | `Image` (RGBA8), `decode_image()`, `load_image()` (stb_image: PNG, JPEG, TGA, BMP), Grenze der Maße (`check_image_size()`), `mip_chain()` |
| `:cooked` | `TextureData`, `decode_ktx2()` (Basis Universal, zstd), Stempel der Quellen (`SourceStamp`, `content_hash()` FNV-1a), `CookedModel`, `CookedImage`, `AssetCache` (`.nmodel`, `.ntex` je Kennung), `ImageCooker` und `ModelCooker` als Funktionen von `ngine.cook` |
| `:resources` | `ResourceManager` mit `Handle`, `ResourceState`, `LoadContext`, `ResourceStats`: `read()` im Hintergrund auf dem Job-System, `finish()` im Hauptthread, Hot Reload tauscht den Wert hinter den Handles |
| `:geometry` | `generate_normals()`, `generate_tangents()`, `make_sphere()`, `make_box()` |
| `:skin` | `sample_channel()`, `node_matrices()`, `skin_palette()`, `fit_skinned_meshlets()` |

**Abhängigkeiten:** `math`, `meshlet`, `jobs`; privat `filesystem`, `serialize`. fastgltf nur in
`gltf_fastgltf.cpp`, stb_image und KTX nur in ihren Adaptern.

**Threading:** `read()` läuft als Hintergrundjob
([ADR 0066](../adr/0066-background-jobs.md)), `finish()` und alle `Handle`s nur im Hauptthread. Der
`ResourceManager` prüft das im Debug-Build (`ThreadOwner`, TD-118).

**Fallstricke**

- `.meta`-Dateien gehören ins Repository und wandern beim Verschieben mit; fehlt eine, legt die
  Datenbank eine neue Kennung an, und Verweise darauf brechen. Ist sie da, aber nicht lesbar, bleibt
  die bekannte Kennung; ohne bekannte fehlt das Asset, bis die Datei wieder lesbar ist.
- Der Cache gekochter Modelle braucht die Quellen für die Stempel (TD-35): Ein Spiel ohne
  `assets/` kann noch nicht nur aus gekochten Dateien starten. Quellen neben dem Cache (im
  Ordner, in dem `.cache` liegt) stehen relativ in den gekochten Dateien; der Asset-Ordner samt
  Cache lässt sich deshalb verschieben und mit einem Paket ausliefern (R7.2).
- `TypeKey` gibt es hier und in `ngine.reflect` getrennt.
- Bilder und KTX2 nennen ihre Maße selbst, und die Bibliotheken legen danach Speicher an:
  `decode_image()` und `decode_ktx2()` prüfen sie vorher mit `check_image_size()` (höchstens 16384
  Pixel je Kante und 64 Mio. insgesamt). Größere Texturen lehnt die Engine also ab. Wer ein weiteres
  Format anbindet, prüft genauso.
- stb_image füllt abgeschnittene TGA-, BMP- und JPEG-Dateien auf, statt einen Fehler zu melden.
  `decode_image()` lehnt deshalb Dateien ab, die für ihre Maße zu kurz sind: Jedes Format hat eine
  Obergrenze für die Pixel je Byte (`max_pixels_per_byte()`). Fehlt nur ein Teil der Daten, bleibt
  der Rest des Bildes weiterhin leer.
- stb_image kopiert bei einem leeren IDAT-Block 0 Bytes nach `nullptr` (harmlos): Unter UBSan läuft
  `image_stb.cpp` deshalb ohne die Prüfung `nonnull-attribute`.
- KTX-Software 4.4.2 verliert Speicher, wenn ein KTX2-Kopf kaputt ist: `decode_ktx2()` prüft die
  Kennung deshalb selbst, den Rest unterdrückt `cmake/lsan.supp` (TD-104).

**Tests:** `tests/asset/` (26 Testfälle, `[asset]`).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R1.3).

- Ressourcen-Schicht: `load_gltf()` liefert `Model` (Meshes mit festem Eckpunktformat, Materialien nach Metallic-Roughness, Texturen, Bilder, Knoten) in reinen CPU-Daten, `decode_image()` RGBA8, Normalen, Tangenten und Kugeln erzeugen, Mip-Ketten auf der CPU (`mip_chain()`); Adapter `gltf_fastgltf.cpp` und `image_stb.cpp` ([ADR 0027](../adr/0027-gltf-assets-material-store.md)).
- Seit R2.4 `AssetId`, `AssetRef` und `AssetDatabase` mit `.meta`-Dateien (`:database`), `ResourceManager` mit `Handle<T>`, Laden im Hintergrund über `ngine.jobs` (seit R6.7 auch für andere Nutzer über `jobs()`) und Neuladen samt Abhängigkeiten (`:resources`, [ADR 0033](../adr/0033-asset-ids-meta-resource-manager.md)).
- Seit R2.5 gekochte Modelle (`:cooked`: Binärformat, `AssetCache` mit Stempeln der Quellen, `decode_ktx2()` nach BC7 oder RGBA8, Adapter `ktx_libktx.cpp`), Lader mit Bereitschaft (`ready`, TD-30), Assets der Art `Prefab` ([ADR 0036](../adr/0036-cooked-assets-ktx2-cache.md)).
- Seit R4.3 die Art `TerrainMaterials` (`.terrain-materials`) und gekochte Einzeltexturen (`CookedImage`, `AssetCache::load_texture()`/`store_texture()`, `ImageCooker`).
- Seit R4.6 Skins, Clips und Gewichte (`SkinVertex`, `Skin`, `Animation` im `Model`, gekochtes Format Version 3), Abtasten und Paletten ohne GPU (`:skin`: `sample_channel()`, `node_matrices()`, `skin_palette()`, `fit_skinned_meshlets()` vergrößert die Hüllen der Meshlets auf alle Posen der Clips) und die Art `AnimGraph` (`.animgraph`).
- Seit R6.5 die Art `Vegetation` (`.vegetation`).
