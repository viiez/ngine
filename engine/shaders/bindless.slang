// Der bindlose Descriptor-Satz, den alle Pipelines teilen (ADR 0026). Shader erreichen Texturen
// und Sampler über Indizes, die die RHI vergibt (Texture::sampled_index(), storage_index(),
// Sampler::index()); die Indizes kommen meist über Push Constants oder Puffer.
//
// Satz 0, Binding 0: Texturen zum Lesen (Zustand ShaderRead)
//         Binding 1: Sampler
//         Binding 2: Storage-Texturen (Zustand ShaderWrite)
// Seit R6.4 teilen sich 2D- und 3D-Texturen Binding 0 und 2 (zwei Namen für dasselbe Feld).

[[vk::binding(0, 0)]]
Texture2D<float4> bindless_textures[];

[[vk::binding(1, 0)]]
SamplerState bindless_samplers[];

[[vk::binding(2, 0)]]
RWTexture2D<float4> bindless_storage[];

// 3D-Texturen (R6.4: Luftperspektive, Nebel) liegen in denselben Feldern; diese Namen lesen und
// schreiben sie mit der passenden Dimension. Welcher Index welche Art hat, weiß der Renderer.
[[vk::binding(0, 0)]]
Texture3D<float4> bindless_textures_3d[];

[[vk::binding(2, 0)]]
RWTexture3D<float4> bindless_storage_3d[];

// Ein Index kann innerhalb eines Draws von Pixel zu Pixel wechseln; NonUniformResourceIndex sagt
// das dem Compiler, damit es auf jeder GPU richtig gelesen wird.
float4 sample_texture(uint texture, uint sampler, float2 uv)
{
    return bindless_textures[NonUniformResourceIndex(texture)].Sample(
        bindless_samplers[NonUniformResourceIndex(sampler)], uv);
}

// Mit vorgegebenen Ableitungen der Koordinaten: für Abtastungen in Verzweigungen, die nicht alle
// Pixel eines 2×2-Blocks nehmen; dort sind die Ableitungen sonst undefiniert (lavapipe: NaN).
float4 sample_texture_grad(uint texture, uint sampler, float2 uv, float2 dx, float2 dy)
{
    return bindless_textures[NonUniformResourceIndex(texture)].SampleGrad(
        bindless_samplers[NonUniformResourceIndex(sampler)], uv, dx, dy);
}

// Ohne Ableitungen (Compute-Shader): immer die oberste Stufe.
float4 sample_texture_level(uint texture, uint sampler, float2 uv)
{
    return bindless_textures[NonUniformResourceIndex(texture)].SampleLevel(
        bindless_samplers[NonUniformResourceIndex(sampler)], uv, 0.0);
}

RWTexture2D<float4> storage_texture(uint index)
{
    return bindless_storage[NonUniformResourceIndex(index)];
}
