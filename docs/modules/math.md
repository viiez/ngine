# ngine.math

**Aufgabe:** Eigene, kleine Mathematik für Spielwelt und Rendering (CORE-10,
[ADR 0025](../adr/0025-own-math-mixed-precision.md)): Vektoren, Matrizen, Quaternionen,
Projektionen und Strahlen nach den Konventionen der Engine. Weltpositionen rechnen in 64 Bit
([ADR 0012](../adr/0012-64bit-world-coordinates.md)), alles für die GPU in 32 Bit.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:scalar` | `radians()`, `degrees()`, `clamp()`, `smoothstep()`, `near()`, `pi` |
| `:vector` | `TVec2`, `TVec3`, `TVec4` mit `Vec2` … `Vec4`, `IVec2`, `IVec3`, `DVec3`; `dot()`, `cross()`, `length()`, `normalize()`, `lerp()`, `min()`, `max()` |
| `:matrix` | `TMat3`, `TMat4` mit `Mat3`, `Mat4`, `DMat3`; `transpose()`, `determinant()`, `inverse()`, `try_inverse()` |
| `:quaternion` | `Quat` (x, y, z, w); `angle_axis()`, `slerp()`, `look_rotation()`, `from_euler()`, `to_euler()`, Umwandlung in Matrizen |
| `:transform` | `compose()`, `look_at()`, `perspective()`, `perspective_reverse_z()` (unendlicher Horizont), `orthographic()` |
| `:affine` | `Affine`: Drehung, Skalierung und Scherung in 32 Bit, Verschiebung in 64 Bit; `inverse()`, `try_inverse()`, `decompose()` |
| `:ray` | `Ray` in 64 Bit, nächste Punkte zu Gerade und Strecke, Schnitt mit Ebene und Kugel |

**Konventionen:** rechtshändig, y oben, die Kamera blickt entlang −z; Spaltenvektoren (`P * V * M`),
Matrizen spaltenweise im Speicher wie in Vulkan; Winkel im Bogenmaß, Tiefe im Clip-Raum 0 bis 1.

**Abhängigkeiten:** `core`.

**Threading:** reine Werttypen und Funktionen ohne Zustand.

**Fallstricke**

- `inverse()` liefert bei einer Skalierung von 0 unendlich oder NaN. Wer die Matrix nicht selbst baut
  (Lage eines Elternteils, Werte aus dem Inspector), nimmt `try_inverse()` und lässt die Lage stehen,
  wenn es keine Umkehrung gibt. Ein NaN in einem `Transform` landet sonst in der Szene.
- `decompose()` legt eine Spiegelung immer in `scale.x`. Wer eine Drehung aus der Welt in die Achsen
  eines gespiegelten Elternteils übersetzt, muss den Drehsinn umkehren (`Gizmo::drag_to()`).
- Alles rechnet skalar; der Compiler vektorisiert, wo er kann. Seit x86-64-v3
  ([ADR 0067](../adr/0067-x86-64-v3-baseline.md)) nutzt er dafür AVX2. Eine eigene SIMD-Schicht kommt erst mit dem
  ersten Code, der sie braucht (entschieden in [R7.4](../iterations/R7.4-foundation.md)).
- `ngine.voxel` darf für bitgleiche Ergebnisse nur `f64` mit Grundrechenarten und `sqrt` nutzen
  ([ADR 0039](../adr/0039-deterministic-noise-rule-generator.md)); nicht jede Funktion hier erfüllt das.

**Tests:** `tests/math/` (19 Testfälle, `[math]`), dazu ein Abgleich mit GLM als Orakel
(`math_oracle_tests.cpp`; GLM nur in den Tests).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Eigene Mathematik: `Vec3`, `DVec3`, `Mat4`, `Quat` …, Projektionen und Blickmatrix nach den Konventionen der Engine, `Affine` mit 64-Bit-Verschiebung und `decompose()` ([ADR 0025](../adr/0025-own-math-mixed-precision.md)), Strahlen und Schnitte für Treffertests (`:ray`, R2.3).
