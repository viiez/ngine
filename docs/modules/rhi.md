# ngine.rhi

**Aufgabe:** API-unabhängige Schnittstelle zur GPU ([ADR 0013](../adr/0013-rhi-design.md),
[ADR 0004](../adr/0004-vulkan-rhi-feature-tiers.md)) und ihr Vulkan-Backend `ngine::rhi_vulkan`
(Pflicht 1.3 mit Bindless, optional 1.4, Mesh Shader und Raytracing als Stufen;
[ADR 0017](../adr/0017-platform-baseline-feature-tiers.md)). Außerhalb des Backends kennt kein
Code Vulkan; der Renderer sieht nur diese Schnittstelle.

**Schnittstelle** (`rhi.cppm`, eine Datei)

| Bereich | Inhalt |
| --- | --- |
| Gerät | `Device` mit `DeviceDesc` (Validation, VSync, Surface, `disabled_features`, Present-Fences, Transfer-Queue), `Capabilities` mit `Features` (`mesh_shader`, `ray_tracing`), seit R7.2 mit `vendor_id`, `device_id`, `driver` und `device_local_bytes` (größter Heap im Grafikspeicher), `memory_budget()` mit `MemoryBudget` (belegt und zugestanden, über VMA und `VK_EXT_memory_budget`), `Frame` mit `begin_frame()` und `end_frame()` (seit R7.2 auch ohne Surface: `Frame::backbuffer` ist dann null, es gibt kein Acquire und kein Present), `resize()`, `execute()` (sofort, für Werkzeuge und Tests), `read_texture()`, `wait_idle()` |
| Ressourcen | `Texture` (2D und 3D, `TextureDesc`, `TextureUsage`, bindlose Indizes `sampled_index()`, `storage_index()`), `Buffer` (`BufferDesc`, `BufferUsage`, `MemoryUsage`, `device_address()`), `Sampler`, `AccelerationStructure` (BLAS und TLAS, R6.6) |
| Hochladen | `upload()` vor der nächsten Abgabe ohne Warten, `upload_async()` mit `UploadTicket` und `upload_done()` über eine eigene Transfer-Queue, wo vorhanden ([ADR 0035](../adr/0035-transfer-queue-concurrent-sharing.md)) |
| Aufzeichnen | `CommandList` mit Barrieren (`TextureBarrier`, `BufferBarrier` aus `ResourceState` vorher und nachher), `RenderingDesc`, Draws auch indirekt mit Zähler (`DrawIndexedCommand`), Compute, Mesh Shader, Bau von Beschleunigungsstrukturen |
| Pipelines | `ShaderDesc`, `GraphicsPipelineDesc` (ohne Vertex-Attribute: Vertex Pulling über Geräteadressen, [ADR 0022](../adr/0022-vertex-pulling-bda.md)), `ComputePipelineDesc`, `BlendMode`; ein gemeinsames Layout für alle Pipelines mit 128 Bytes Push Constants |
| Zeit | `gpu_timestamp()`, `calibrated_timestamp()` (TD-22) |

Das Backend teilt sich in interne Partitionen: `:instance`, `:physical_device` mit
`:requirements` (`evaluate_device()`, `device_score()`), `:context` (`DeletionQueue`,
`BindlessHeap`), `:resources`, `:command_list`, `:swapchain`, `:upload`; `device.cpp` setzt sie
zusammen.

**Abhängigkeiten:** `core`. Vulkan über volk und VMA nur im Backend.

**Threading:** Ein `Device` gehört dem Thread, der es angelegt hat, auch das Zerstören seiner
Ressourcen; der Debug-Build prüft das (`ThreadOwner`, TD-118). Ressourcen dürfen
jederzeit zerstört werden, auch während ein Frame im Flug sie nutzt; das Backend gibt sie erst frei,
wenn die GPU fertig ist.

**Fallstricke**

- Die RHI setzt keine Barrieren von selbst und merkt sich keine Zustände; das übernimmt der
  Render-Graph im Renderer ([ADR 0026](../adr/0026-render-graph-bindless.md)).
- Rückfallpfade testen: `DeviceDesc::disabled_features` schaltet Stufen auch auf starker Hardware
  ab (`--baseline`).
- `Frame::backbuffer` ist ein Zeiger und ohne Surface null. Wer ins Fenster zeichnet, prüft ihn;
  wer offscreen zeichnet (Benchmark, `--headless`), nutzt die Frames im Flug trotzdem und zeichnet
  in eigene Texturen.
- Neuer Speicher ist nicht genullt. Frisch vom Treiber stehen dort meist Nullen, wiederverwendet
  Reste alter Ressourcen: Ein Shader, der vor dem ersten Schreiben liest, fällt sonst erst spät auf,
  auf echter Hardware als `VK_ERROR_DEVICE_LOST`. Mit Validation füllt das Backend deshalb jeden
  Speicher, den die CPU erreicht, beim Anlegen mit `0xDE` (R7.2); auf lavapipe, also in allen
  GPU-Tests der CI, sind das auch Texturen, Puffer im GPU-Speicher und Beschleunigungsstrukturen.
- Neben `<ngine/profile.hpp>` gibt es mit `vulkan/vk.hpp` eine zweite eigene Header-Datei (nur die
  gemeinsamen Includes von volk und VMA, im globalen Modulfragment); sie gehört nur ins Backend.

**Tests:** `tests/rhi/` (29 Testfälle; ohne Vulkan-Treiber übersprungen, in der CI über lavapipe),
dazu `evaluate_device()` ohne GPU.

## Im Detail

### Feature-Stufen der GPU

Beim Start prüft das Vulkan-Backend jede GPU gegen die Mindestanforderung und erkennt die optionalen
Stufen ([ADR 0017](../adr/0017-platform-baseline-feature-tiers.md)). Der Renderer fragt
`device.capabilities().features` ab und wählt danach seinen Pfad; Vulkan-Typen sieht er dabei nicht.

```mermaid
flowchart LR
    query["physical_device.cpp<br/>Vulkan abfragen"] --> support["DeviceSupport<br/>(einfache Daten)"]
    support --> evaluate["evaluate_device()<br/>:requirements"]
    evaluate -->|"fehlt etwas"| skip["GPU übersprungen,<br/>Log nennt das Fehlende"]
    evaluate -->|"genügt"| caps["Capabilities::features<br/>mesh_shader, ray_tracing"]
    caps --> renderer["Renderer wählt<br/>Pfad oder Rückfallpfad"]
```

`DeviceDesc::disabled_features` schaltet Stufen ab, auch wenn die GPU sie kann. So laufen Tests und
die Sandbox (`--baseline`) auf jeder Hardware auch über die Rückfallpfade.

### Lebensdauer von GPU-Ressourcen

Jede Abgabe an die Queue signalisiert den nächsten Wert eines Timeline Semaphores. Daran hängen
die Frames im Flug (ein Frame wartet auf den Wert seines Vorgängers mit demselben Platz), der
Staging-Speicher und die Löschliste: Zerstört der Aufrufer eine Ressource, gibt das Backend sie und
ihren bindlosen Index erst frei, wenn die GPU alle Abgaben bis dahin abgearbeitet hat. Die
Präsentation deckt die Timeline nicht ab. Mit `VK_EXT_swapchain_maintenance1` bekommt deshalb
jede Präsentation eine Fence; eine alte Swapchain kommt nach einem Neuaufbau erst in die
Löschliste, wenn alle Präsentationen an sie fertig sind. Ohne die Extension wartet sie dort zwei
Abgaben länger. `vkDeviceWaitIdle` gibt es nur noch beim Beenden.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- API-unabhängige Schnittstelle: Device, Texture (Verwendungen, bindlose Indizes), Buffer (Geräteadresse, GPU- oder CPU-Speicher), Sampler (mit Anisotropie), Shader, Grafik-Pipeline (Tiefenvergleich, Tiefenversatz, Überblenden, auch nur mit Tiefe) und Compute-Pipeline, CommandList mit Barrieren über `ResourceState`, Scissor, Push Constants, Zeichnen, Dispatch und Zeitstempeln; `upload()` über Staging, für Texturen mit Mip-Stufen von der GPU; `upload_async()` mit `UploadTicket` über eine eigene Transfer-Queue, wo es eine gibt (R2.4, [ADR 0035](../adr/0035-transfer-queue-concurrent-sharing.md)), auch für blockkomprimierte Texturen (BC7, `Capabilities::bc_compression`, R2.5); Rücklesen über Puffer im Speicher `CpuRead` (`copy_texture_to_buffer()`, `Buffer::read()`); Zeitstempel der GPU ohne Warten (`calibrated_timestamp()`); `Capabilities` mit den optionalen `Features` der GPU ([ADR 0026](../adr/0026-render-graph-bindless.md)).
- Seit R6.2 ein zweites Farbziel je Pass (`RenderingDesc::second_color`, `GraphicsPipelineDesc::second_color_format`) und das Format `RG16Float` für Bewegungsvektoren.
- Seit R6.4 3D-Texturen (`TextureDesc::depth`, eine Stufe, Lesen und Storage, bindlos als `Texture3D` und `RWTexture3D` auf denselben Bindungen).
- Seit R6.6 Beschleunigungsstrukturen für Ray Queries ([ADR 0061](../adr/0061-raytracing-rhi-global-illumination.md)): `AccelerationStructure` (Bottom, Top) mit Geräteadresse, `BlasTriangles`, `AccelerationInstance` (64 Bytes) mit `instance_*`-Schaltern, `Device::blas_sizes()`, `tlas_sizes()`, `create_acceleration_structure()`, `CommandList::build_blas()`, `build_tlas()`, `acceleration_barrier()`, Zustand `AccelerationInput` und `Capabilities::acceleration_scratch_alignment`.
- Seit R6.8 `BlendMode::Premultiplied` (vormultipliziertes Alpha für Partikel).

**Vulkan-Backend** (Status: vorhanden):

- Vulkan-Backend (Pflicht 1.3, optional 1.4, Mesh Shader, Raytracing; [ADR 0017](../adr/0017-platform-baseline-feature-tiers.md)) mit volk und VMA; exportierte Partition `requirements` (Auswertung der Anforderungen, ohne GPU testbar) und `headless_surface()` für Tests, interne Partitionen `common`, `context` (Timeline, Löschliste, bindloser Satz), `instance`, `physical_device`, `resources`, `command_list`, `upload`, `swapchain`.
- Seit R6.2 ist `independentBlend` Pflicht (Farbziele mit eigenem Überblenden), seit R6.3 Wellen-Operationen (Subgroup Arithmetic) im Fragment-Shader.
- Seit R6.6 verlangt die Stufe Raytracing `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` und `shaderInt64` und schaltet sie ein, Strukturen in `resources` und Bau in `command_list`.
