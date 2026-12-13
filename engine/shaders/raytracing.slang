// Instanzen der TLAS (R6.6, ADR 0061): ein Thread je Platz der Instanztabelle schreibt eine
// VkAccelerationStructureInstanceKHR. Die Lage kommt aus der Instanz (Zeilen der Matrix relativ
// zum Anker), die BLAS aus dem Eintrag der Strahlen (render::RayTable). Plätze ohne BLAS, weiter
// als die Weite der TLAS oder Pflanzen hinter dem Ende ihres Ausblendens bleiben leer. So entsteht
// die TLAS jedes Bild auf der GPU, ohne dass die CPU die Instanzen kennt.
//
// Leere Plätze sind keine inaktiven Instanzen (BLAS 0 oder Maske 0): lavapipe stürzt beim
// Durchlaufen einer TLAS mit vielen davon ab. Sie zeigen stattdessen auf eine winzige BLAS weit
// unter der Welt, mit einem Bit der Maske, das kein Strahl abfragt (ray_mask_none).

#include "scene.slang"

static const uint instance_fade = 8;

// Wie render::GpuInstance (192 Bytes), nur was hier zählt.
struct TlasSource
{
    float4 model[3];
    float4 sphere;
    float4 offset;
    uint64_t vertices;
    uint64_t meshlets;
    uint64_t words;
    uint first_meshlet;
    uint meshlet_count;
    uint material;
    uint id;
    uint2 palette;
    uint first_index;
    uint flags;
    uint64_t previous_vertices;
    float4 previous_model[3];
};

// Wie rhi::AccelerationInstance (64 Bytes).
struct TlasInstance
{
    float4 transform[3];
    // Bits 0–23: eigene Kennung (Platz), 24–31: Maske
    uint custom_and_mask;
    // Bits 0–23: Versatz in der Tabelle der Shader (0), 24–31: Schalter
    uint offset_and_flags;
    uint64_t blas;
};

// Wie render::detail::TlasPush.
struct TlasPush
{
    TlasSource* instances;
    RayRecord* records;
    TlasInstance* output;
    uint count;
    // Weite der TLAS in Metern
    float distance;
    // Kamera relativ zum Anker
    float4 camera;
    // BLAS für leere Plätze (ein Dreieck, nie getroffen)
    uint64_t empty;
    uint64_t reserved;
};

[[vk::push_constant]]
ConstantBuffer<TlasPush> push;

// VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR | ..._FORCE_OPAQUE_BIT_KHR; mit
// Alpha-Maske ..._FORCE_NO_OPAQUE_BIT_KHR statt undurchsichtig (rt.slang prüft das Material).
static const uint tlas_instance_flags = 0x01 | 0x04;
static const uint tlas_instance_alpha_flags = 0x01 | 0x08;
// Bit der Maske für leere Plätze; Strahlen fragen nur ray_mask_shadow (1) und ray_mask_light (2) ab.
static const uint ray_mask_none = 0x80;

[shader("compute")]
[numthreads(64, 1, 1)]
void tlas_instances_main(uint3 id : SV_DispatchThreadID)
{
    let slot = id.x;
    if (slot >= push.count)
    {
        return;
    }
    let record = push.records[slot];
    TlasInstance result;
    // Leere Plätze liegen weit unter der Welt, außerhalb jedes Strahls.
    result.transform[0] = float4(1.0, 0.0, 0.0, 0.0);
    result.transform[1] = float4(0.0, 1.0, 0.0, -1.0e6);
    result.transform[2] = float4(0.0, 0.0, 1.0, 0.0);
    result.custom_and_mask = (slot & 0xFFFFFF) | (ray_mask_none << 24);
    result.offset_and_flags = tlas_instance_flags << 24;
    result.blas = push.empty;
    let blas = uint64_t(record.blas.x) | (uint64_t(record.blas.y) << 32);
    if (blas != 0 && record.mask != 0)
    {
        let instance = push.instances[slot];
        let distance = length(instance.sphere.xyz - push.camera.xyz) - instance.sphere.w;
        var visible = distance <= push.distance;
        if ((instance.flags & instance_fade) != 0)
        {
            visible = visible && distance <= asfloat(instance.palette.y);
        }
        if (visible)
        {
            result.transform = instance.model;
            result.custom_and_mask = (slot & 0xFFFFFF) | ((record.mask & 0xFF) << 24);
            result.blas = blas;
            if ((record.flags & ray_record_alpha) != 0)
            {
                result.offset_and_flags = tlas_instance_alpha_flags << 24;
            }
        }
    }
    push.output[slot] = result;
}
