# ngine.reflect

**Aufgabe:** Eigene Reflection ([ADR 0018](../adr/0018-own-reflection.md)): Typinformationen für
Komponenten und Daten, damit Szenen, Editor, Netz und Skripte Felder kennen, ohne die Typen zu
kennen. Jede Komponente ist ein Struct, das hier registriert ist.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:type` | `TypeId` (FNV-1a des Namens, stabil über Builds), `Kind`, `Field` mit `Range` und `Hint` für den Editor, `Enumerator`, `TypeOps` (Lebenszyklus ohne den Typ zu kennen), `TypeInfo`, Konzept `Reflectable` |
| `:registry` | `TypeRegistry` mit `add<T>("Name").field("x", &T::x)`, `TypeBuilder` (auch `require<Andere>()`: Wer diese Komponente bekommt, bekommt die andere mit), `TypeKey` (nur innerhalb eines Laufs) |

```cpp
types.add<Velocity>("Velocity").field("x", &Velocity::x).field("y", &Velocity::y);
```

**Abhängigkeiten:** `core`.

**Threading:** Die Registry wird beim Start aufgebaut und danach nur gelesen; dann dürfen alle
Threads ohne Sperre zugreifen. `TypeInfo`-Zeiger bleiben gültig, solange die Registry lebt.

**Fallstricke**

- `TypeKey` ist nicht stabil und darf nicht gespeichert werden; gespeichert wird `TypeId`.
- Den Namen eines Typs nicht ändern: `TypeId` hängt daran, alte Szenen fänden den Typ nicht mehr.
- Grundtypen (`bool`, Ganz- und Gleitkommazahlen, `string`) sind von Anfang an registriert.

**Tests:** `tests/reflect/` (9 Testfälle, `[reflect]`).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Typinformationen (`TypeRegistry`, `TypeInfo` mit Index der Registrierung, Felder mit Bereich und Hinweis für den Editor, Enums mit Namen, `TypeOps`, Merkmal `transient` für berechnete Komponenten) über eine Builder-API ([ADR 0018](../adr/0018-own-reflection.md)).
