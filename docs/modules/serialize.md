# ngine.serialize

**Aufgabe:** Daten lesen und schreiben: JSON für Dateien, die Menschen lesen und diffen
(Szenen, Einstellungen; [ADR 0020](../adr/0020-scene-format-json.md)), ein Binärformat für
Schnappschüsse, Netz und gekochte Daten, und beides für reflektierte Typen.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:json` | `json::Value` (Werttyp, Kopieren kopiert den Baum), `Object` mit fester Reihenfolge der Schlüssel, `parse()` nach RFC 8259 mit `ParseError`, `write()` mit `WriteOptions` (kürzeste Darstellung von Gleitkommazahlen, die beim Lesen gleich bleibt) |
| `:binary` | `BinaryWriter` und `BinaryReader`: Zahlen in Little Endian, Texte mit vorangestellter Länge |
| `:reflected` | `to_json()`, `from_json()`, `write_binary()`, `read_binary()` für reflektierte Typen |

**Abhängigkeiten:** `core`, `reflect`.

**Fallstricke**

- `from_json()` füllt ein vorhandenes Objekt: Fehlende Felder behalten ihren Wert, unbekannte
  Schlüssel werden übergangen. So bleiben ältere Dateien lesbar.
- `write_binary()` schreibt die Felder in der Reihenfolge der Registrierung ohne Namen: Eine neue
  Reihenfolge der Felder macht alte Binärdaten unlesbar.
- Eingaben von außen (Dateien, Netz): `parse()` lehnt mehr als 256 Ebenen ab, `BinaryReader`
  prüft jede Länge gegen den Rest des Puffers und liefert `false` statt zu lesen.

**Tests:** `tests/serialize/` (19 Testfälle, `[serialize]`).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- JSON (`json::Value`, `parse`, `write`), Binärformat (`BinaryWriter`/`BinaryReader`) und beides für reflektierte Typen ([ADR 0020](../adr/0020-scene-format-json.md)).
