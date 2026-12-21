# ngine.animation

**Aufgabe:** Skelett-Animation (ANIM-01, ANIM-02, [ADR 0050](../adr/0050-animation-gpu-skinning.md)):
Skelette und Clips aus glTF als Ressource, Zustandsautomaten aus `.animgraph`-Dateien mit
1D-Blends und Übergängen, Posen in Jobs, Paletten für das Skinning auf der GPU.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:components` | `Animator` (spielt einen Automaten auf dem Skelett seines Modells), `AnimatorParameters` (repliziert, R5.2), `PoseMode`, Ereignis `AnimationEvent` |
| `:rig` | `Rig` (Ressource), `Pose`, `LocalTransform`, `JointMatrix` (3×4, 48 Bytes); `sample()`, `blend()`, `model_space()`, `palette()`, `register_loaders()` |
| `:graph` | `AnimGraph` mit Zuständen, Parametern, Übergängen, Bedingungen und Ereignissen; `parse_anim_graph()`, `register_graph_loader()` (Hot Reload) |
| `:machine` | `StateMachine`: laufender Automat eines Animators |
| `:system` | `AnimationSystem` mit `AnimationStats` und Sichten für das Editor-Fenster „Animation“ |

**Abhängigkeiten:** `math`, `reflect`, `jobs`, `asset`, `world`; privat `filesystem`, `serialize`.
Der Renderer hängt an `animation` (Paletten, verformte Netze).

**Threading:** Der Automat läuft im Hauptthread, damit Zustand und Ereignisse auf allen Rechnern
gleich sind; Posen und Paletten rechnen Jobs. Ereignisse kommen nach `update()` über den
`EventBus`.

**Fallstricke**

- Nur 1D-Blends und eine Ebene; Ereignisse stehen im Automaten, Parameter im System (TD-61).
- Clips werden je Bild per binärer Suche je Spur abgetastet; die Hülle einer Figur ist fest
  (TD-62).

**Tests:** `tests/animation/` (9 Testfälle, `[animation]`, auch unter ThreadSanitizer).

## Im Detail

### Animation

`ngine.animation` rechnet auf der CPU, der Renderer verformt auf der GPU
([ADR 0050](../adr/0050-animation-gpu-skinning.md)). Die Physik bewegt die Figur, die Animation folgt
(keine Root Motion); nichts davon ändert die Welt, die Prüfsumme der Simulation bleibt.

```mermaid
flowchart LR
    cs["C#: SetAnimFloat, OnAnimEvent"] --> sys
    graph_file[".animgraph<br/>(Hot Reload)"] --> res
    gltf["glTF / Cache<br/>Skin, Clips"] --> res
    res["ResourceManager<br/>Rig, AnimGraph"] --> sys
    sys["AnimationSystem<br/>Automaten, Posen, Paletten in Jobs<br/>(nach der Simulation des Bildes)"]
    sys -->|"AnimationEvent über EventBus"| cs
    sys -->|"Palette je Netz"| skin
    skin["Renderer: Compute-Pass Skinning<br/>Bereich je Instanz und Frame im Flug"] --> passes["Culling, Schatten, Vorwärts, ID-Puffer<br/>(Mesh Shader oder indirekt)"]
```

- Posen rechnet das System nur, wo sie jemand braucht: `PoseMode::Visible` nur mit Renderer,
  `Always` auch auf Server und mit `--headless`, `Never` nie. Der Automat läuft immer.
- Die Hüllkugeln der Meshlets eines Netzes mit Skin umschließen alle Posen der Clips (beim Kochen
  bzw. beim Bauen der Meshlets), die Instanz nimmt ihre Vereinigung. So bleibt das Culling ohne
  Pose auf der CPU richtig.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R4.6).

- Animation (R4.6, ANIM-01, ANIM-02): Skelett und Clips eines Modells als Ressource `Rig` mit `register_loaders()` (aus dem Cache oder glTF), `Pose`, `sample()`, `blend()` (nlerp), `palette()` als 3×4-Matrizen `JointMatrix` (`:rig`); Automat als Asset `AnimGraph` (`.animgraph`, JSON mit Parametern `float`, `bool`, `trigger`, Zuständen mit Clip oder 1D-Blend und Ereignissen, Übergängen mit Bedingungen, Dauer und `after_end`, `parse_anim_graph()`, `register_graph_loader()`, `:graph`); `StateMachine` ohne Welt und Sperren mit weicher Überblendung und eingefrorener Pose bei Übergängen mitten in einer Überblendung (`:machine`); Komponente `Animator` mit `PoseMode` `Visible`, `Always`, `Never` und Ereignis `AnimationEvent` (`:components`); `AnimationSystem` rechnet Automaten, Posen und Paletten pro Bild in Jobs, schickt Ereignisse sortiert über den `EventBus` und schreibt nichts in die Welt (`:system`, [ADR 0050](../adr/0050-animation-gpu-skinning.md)).
