// Beleuchtung der Szenen-Shader (pbr.slang, terrain.slang): Sonne mit Schatten aus Kaskaden,
// Liste weiterer Lichter, Umgebung aus Himmel und Boden (ADR 0028). Seit R6.3 liest jedes Pixel
// nur die Lichter seiner Zelle im Froxel-Gitter (clusters.slang), und Spot- und Punktlichter
// werfen Schatten aus dem Atlas (ADR 0058). Wer die Datei einbindet, braucht vorher eine globale
// Variable push mit einem Feld frame (Frame*). Seit R6.4 kommt das Umgebungslicht aus dem Himmel
// (sphärische Harmonische, sky.slang), wenn die Welt eine Atmosphäre hat.

#include "sky.slang"

static const float pi = 3.14159265359;

// Raytracing (R6.6): Varianten der Shader mit NGINE_RAY_QUERY (pbr_rt.slang und andere) nehmen
// weiche Schatten der Sonne per Strahl und indirektes Licht aus den Probes, wenn der Frame sie
// einschaltet (Frame::ray_options); ohne bleibt alles wie vorher.
#ifdef NGINE_RAY_QUERY
#include "rt.slang"
#include "gi.slang"
#endif

// GGX/Trowbridge-Reitz mit alpha = roughness².
float distribution_ggx(float n_dot_h, float alpha)
{
    let a2 = alpha * alpha;
    let d = n_dot_h * n_dot_h * (a2 - 1.0) + 1.0;
    return a2 / (pi * d * d);
}

// Höhenkorrelierte Smith-Sichtbarkeit; enthält schon den Nenner 4 (n·l)(n·v).
float visibility_smith(float n_dot_l, float n_dot_v, float alpha)
{
    let a2 = alpha * alpha;
    let v = n_dot_l * sqrt(n_dot_v * n_dot_v * (1.0 - a2) + a2);
    let l = n_dot_v * sqrt(n_dot_l * n_dot_l * (1.0 - a2) + a2);
    let sum = v + l;
    return sum > 0.0 ? 0.5 / sum : 0.0;
}

float3 fresnel_schlick(float3 f0, float v_dot_h)
{
    return f0 + (1.0 - f0) * pow(1.0 - v_dot_h, 5.0);
}

// Umgebungslicht aus einer Richtung (wie eine Strahldichte): aus dem Himmel (R6.4), sonst aus
// Himmel- und Bodenfarbe.
float3 hemisphere(float3 direction)
{
    let sky = push.frame.sky;
    let fixed = lerp(push.frame.ground_color.rgb, push.frame.sky_color.rgb, direction.y * 0.5 + 0.5);
    return (sky.fog_cells.w & sky_ambient_sh) != 0 ? sky_ambient(sky, direction) : fixed;
}


// Licht aus Richtung l mit Strahldichte 1: Cook-Torrance (GGX, Smith, Schlick) und Lambert.
float3 direct(float3 n, float3 v, float3 l, float n_dot_v, float3 f0, float3 diffuse_color,
              float alpha)
{
    let n_dot_l = saturate(dot(n, l));
    if (n_dot_l <= 0.0)
    {
        return float3(0.0);
    }
    let h = normalize(v + l);
    let n_dot_h = saturate(dot(n, h));
    let v_dot_h = saturate(dot(v, h));
    let f = fresnel_schlick(f0, v_dot_h);
    let specular = f * distribution_ggx(n_dot_h, alpha) * visibility_smith(n_dot_l, n_dot_v, alpha);
    let diffuse = (1.0 - f) * diffuse_color / pi;
    return (diffuse + specular) * n_dot_l;
}

// Bilinear gefilterter Vergleich mit der Schattenkarte über Gather: 1 beleuchtet, 0 im Schatten.
// size ist die Kantenlänge der Karte in Texeln.
float compare_bilinear(uint map, float2 uv, float depth, float size)
{
    let frame = push.frame;
    let texels = bindless_textures[NonUniformResourceIndex(map)].Gather(
        bindless_samplers[frame.options.w], uv);
    // Gather liefert w = oben links, z = oben rechts, x = unten links, y = unten rechts.
    let lit = float4(depth <= texels.x ? 1.0 : 0.0, depth <= texels.y ? 1.0 : 0.0,
                     depth <= texels.z ? 1.0 : 0.0, depth <= texels.w ? 1.0 : 0.0);
    let f = frac(uv * size - 0.5);
    let top = lerp(lit.w, lit.z, f.x);
    let bottom = lerp(lit.x, lit.y, f.x);
    return lerp(top, bottom, f.y);
}

// Schatten aus einer Kaskade: PCF über 3 × 3 bilinear gefilterte Proben. Der Punkt wird entlang
// der Normale um einige Texel der Kaskade verschoben, damit flache Flächen sich nicht selbst
// beschatten.
float cascade_shadow(uint cascade, float3 world, float3 normal, float n_dot_l)
{
    let frame = push.frame;
    let offset = frame.cascade_texel[cascade] * frame.shadow_params.x * (1.0 - 0.5 * n_dot_l);
    let p = float4(world + normal * offset, 1.0);
    let base = cascade * 3;
    let s = float3(dot(frame.cascade_rows[base], p), dot(frame.cascade_rows[base + 1], p),
                   dot(frame.cascade_rows[base + 2], p));
    let uv = float2(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5);
    if (any(uv < 0.0) || any(uv > 1.0) || s.z >= 1.0)
    {
        return 1.0;
    }
    let map = frame.shadow_maps[cascade];
    let step = frame.shadow_params.y;
    var sum = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            sum += compare_bilinear(map, uv + float2(x, y) * step, s.z, frame.shadow_params.z);
        }
    }
    return sum / 9.0;
}

// Schatten der Sonne: Kaskade nach Entfernung entlang der Blickrichtung, am Ende jeder Kaskade
// weicher Übergang in die nächste, hinter der letzten ausgeblendet.
float sun_shadow(float3 world, float3 normal, float3 l, float view_depth, out uint cascade)
{
    let frame = push.frame;
    cascade = cascade_count;
    if (frame.options.y == 0 || view_depth >= frame.cascade_far[cascade_count - 1])
    {
        return 1.0;
    }
    cascade = 0;
    while (cascade < cascade_count - 1 && view_depth >= frame.cascade_far[cascade])
    {
        ++cascade;
    }
    let n_dot_l = saturate(dot(normal, l));
    var shadow = cascade_shadow(cascade, world, normal, n_dot_l);
    let blend_start = frame.cascade_blend[cascade];
    if (view_depth > blend_start)
    {
        let t = saturate((view_depth - blend_start) /
                         max(frame.cascade_far[cascade] - blend_start, 1e-4));
        let next = cascade + 1 < cascade_count ? cascade_shadow(cascade + 1, world, normal, n_dot_l)
                                                : 1.0;
        shadow = lerp(shadow, next, t);
    }
    return shadow;
}

// Zelle des Froxel-Gitters an einem Pixel (Pixelkoordinaten) in einer Tiefe entlang der
// Blickrichtung, wie render::cluster_slice() und cluster_index().
uint cluster_of(float2 pixel, float view_depth)
{
    let frame = push.frame;
    let grid = frame.cluster_grid;
    let params = frame.cluster_params;
    let x = min(uint(max(pixel.x * params.z, 0.0)), grid.x - 1);
    let y = min(uint(max(pixel.y * params.w, 0.0)), grid.y - 1);
    var z = 0u;
    if (view_depth > params.x)
    {
        z = min(uint(max(floor(log(view_depth / params.x) * params.y), 0.0)), grid.z - 1);
    }
    return x + grid.x * (y + grid.y * z);
}

// Schatten eines Spot- oder Punktlichts aus seiner Kachel im Atlas (R6.3): 1 beleuchtet, 0 im
// Schatten. Der Punkt wird entlang der Normale um einige Texel verschoben; ein Texel wächst mit
// dem Abstand zum Licht.
float local_shadow(uint view, float3 world, float3 normal, float n_dot_l, float distance)
{
    let frame = push.frame;
    let sv = frame.shadow_views[min(view, frame.local_shadows.w - 1)];
    let offset_texels = asfloat(frame.local_shadows.z);
    let texel = sv.params.x * distance;
    let p = float4(world + normal * (texel * offset_texels * (1.0 - 0.5 * n_dot_l)), 1.0);
    let clip = float4(dot(sv.rows[0], p), dot(sv.rows[1], p), dot(sv.rows[2], p), dot(sv.rows[3], p));
    if (clip.w <= 1e-6)
    {
        return 1.0;
    }
    let s = clip.xyz / clip.w;
    if (s.z <= 0.0 || s.z >= 1.0)
    {
        return 1.0;
    }
    let size = float(frame.local_shadows.y);
    let step = 1.0 / size;
    // Proben bleiben in der Kachel, damit Nachbarn im Atlas nicht durchscheinen.
    let low = sv.rect.xy + 1.5 * step;
    let high = sv.rect.zw - 1.5 * step;
    let uv = clamp(float2(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5), low, high);
    var sum = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            sum += compare_bilinear(frame.local_shadows.x, clamp(uv + float2(x, y) * step, low, high),
                                    s.z, size);
        }
    }
    return sum / 9.0;
}

// Seite eines Punktlichts, in der ein Punkt liegt (d: vom Licht zum Punkt), in der Reihenfolge
// +x, −x, +y, −y, +z, −z wie render::point_shadow_matrix().
uint cube_face(float3 d)
{
    let a = abs(d);
    if (a.x >= a.y && a.x >= a.z)
    {
        return d.x >= 0.0 ? 0 : 1;
    }
    if (a.y >= a.z)
    {
        return d.y >= 0.0 ? 2 : 3;
    }
    return d.z >= 0.0 ? 4 : 5;
}

// Achsen quer zur Richtung eines Lichts (wie render::light_basis()).
void light_basis(float3 axis, out float3 right, out float3 up)
{
    let reference = abs(axis.y) < 0.99 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    right = normalize(cross(axis, reference));
    up = cross(right, axis);
}

// Lichtmaske und Lichtprofil (R6.8, REND-23): farbiger Faktor auf das Licht für einen Punkt in
// Richtung -l vom Licht. Die Maske eines Spots liegt über seinem Kegel (wie render::cookie_uv()),
// das Profil (IES) über den Winkeln zur Achse des Lichts (wie render::bake_ies()). level ist die
// Stufe der Maske: Der Nebel nimmt eine weiche, damit feine Ringe und Kratzer in seinen groben
// Zellen nicht rauschen.
float3 light_mask_level(Light light, float3 l, float level)
{
    let cookie = asuint(light.direction.w);
    let ies = asuint(light.spot.w);
    if (cookie == no_texture && ies == no_texture)
    {
        return float3(1.0);
    }
    let frame = push.frame;
    let d = -l;
    let axis = light.direction.xyz;
    float3 right;
    float3 up;
    light_basis(axis, right, up);
    var mask = float3(1.0);
    if (ies != no_texture)
    {
        let vertical = acos(clamp(dot(d, axis), -1.0, 1.0)) / pi;
        var horizontal = atan2(dot(d, up), dot(d, right)) / (2.0 * pi);
        horizontal = horizontal < 0.0 ? horizontal + 1.0 : horizontal;
        mask *= sample_texture_level(ies, frame.effects.w, float2(horizontal, vertical)).r;
    }
    if (cookie != no_texture)
    {
        let along = dot(d, axis);
        if (along <= 1e-4)
        {
            return float3(0.0);
        }
        let cos_outer = light.spot.x > 0.0 ? clamp(-light.spot.y / light.spot.x, 1e-3, 1.0) : 1.0;
        let tan_outer = sqrt(max(1.0 - cos_outer * cos_outer, 0.0)) / cos_outer;
        let spread = along * max(tan_outer, 1e-3);
        let uv = float2(0.5 + 0.5 * dot(d, right) / spread, 0.5 - 0.5 * dot(d, up) / spread);
        mask *= bindless_textures[NonUniformResourceIndex(cookie)]
                    .SampleLevel(bindless_samplers[NonUniformResourceIndex(frame.effects.z)], uv,
                                 level)
                    .rgb;
    }
    return mask;
}

float3 light_mask(Light light, float3 l)
{
    return light_mask_level(light, l, 0.0);
}

// Beitrag eines Lichts der Liste: Abfall mit der Entfernung, weiches Ende an der Reichweite, Kegel
// des Spots, Schatten aus dem Atlas, seit R6.8 Lichtmaske und Lichtprofil.
float3 local_light(Light light, float3 world, float3 n, float3 geometric, float3 v, float n_dot_v,
                   float3 f0, float3 diffuse_color, float alpha)
{
    let type = uint(light.color_type.w + 0.5);
    var l = -light.direction.xyz;
    var attenuation = 1.0;
    var distance = 0.0;
    if (type != 0)
    {
        let to_light = light.position_range.xyz - world;
        let d2 = max(dot(to_light, to_light), 1e-8);
        distance = sqrt(d2);
        l = to_light / distance;
        attenuation = 1.0 / max(d2, 1e-4);
        let range = light.position_range.w;
        if (range > 0.0)
        {
            // Weiches Ende an der Reichweite wie in KHR_lights_punctual.
            let ratio2 = d2 / (range * range);
            let window = saturate(1.0 - ratio2 * ratio2);
            attenuation *= window * window;
        }
        if (type == 2)
        {
            let cone = saturate(dot(light.direction.xyz, -l) * light.spot.x + light.spot.y);
            attenuation *= cone * cone;
        }
    }
    if (attenuation <= 0.0)
    {
        return float3(0.0);
    }
    let n_dot_l = saturate(dot(geometric, l));
    if (light.spot.z >= 0.0 && n_dot_l > 0.0 && push.frame.local_shadows.x != no_texture)
    {
        var view = uint(light.spot.z + 0.5);
        if (type == 1)
        {
            view += cube_face(-l);
        }
        attenuation *= local_shadow(view, world, geometric, n_dot_l, distance);
    }
    if (attenuation <= 0.0)
    {
        return float3(0.0);
    }
    return direct(n, v, l, n_dot_v, f0, diffuse_color, alpha) * light.color_type.rgb *
           light_mask(light, l) * attenuation;
}

// --- Decals (R6.8, REND-22) ---------------------------------------------------------------------

// Ein Decal auf den Punkt world mit geometrischer Normale geometric: in der Box, zur Achse
// geneigt und weich zum Rand der Tiefe hin. dx, dy sind die Ableitungen von world im Bild (für die
// Mip-Stufe, weil die Schleife über die Decals die Pixel eines Blocks trennt).
void apply_decal(Decal decal, float3 world, float3 geometric, float3 dx, float3 dy,
                 inout float3 albedo, inout float roughness)
{
    let p = float4(world, 1.0);
    let local = float3(dot(decal.rows[0], p), dot(decal.rows[1], p), dot(decal.rows[2], p));
    if (any(abs(local) > 0.5))
    {
        return;
    }
    let facing = dot(geometric, decal.axis.xyz);
    let angle = saturate((facing - decal.axis.w) / max(1.0 - decal.axis.w, 1e-3) * 4.0);
    let depth = saturate((0.5 - abs(local.y)) * 8.0);
    if (angle * depth <= 0.0)
    {
        return;
    }
    let c = decal.params.z;
    let s = decal.params.w;
    let uv = float2(c * local.x - s * local.z + 0.5, s * local.x + c * local.z + 0.5);
    let lx = float2(dot(decal.rows[0].xyz, dx), dot(decal.rows[2].xyz, dx));
    let ly = float2(dot(decal.rows[0].xyz, dy), dot(decal.rows[2].xyz, dy));
    let shapes = float(decal_shape_count);
    let atlas_uv = float2((decal.params.x + uv.x) / shapes, 1.0 - uv.y);
    let ddx_uv = float2((c * lx.x - s * lx.y) / shapes, -(s * lx.x + c * lx.y));
    let ddy_uv = float2((c * ly.x - s * ly.y) / shapes, -(s * ly.x + c * ly.y));
    let frame = push.frame;
    let texel = sample_texture_grad(frame.effects.y, frame.effects.z, atlas_uv, ddx_uv, ddy_uv);
    let a = texel.a * decal.color.a * angle * depth;
    albedo = lerp(albedo, texel.rgb * decal.color.rgb, a);
    if (decal.params.y >= 0.0)
    {
        roughness = lerp(roughness, decal.params.y, a);
    }
}

// Alle Decals am Punkt world (kamerarelativ) im Pixel pixel: nur die der Zelle (wie die Lichter),
// ohne Zellen alle. Ändert Grundfarbe und Roughness vor dem Licht.
void apply_decals(float3 world, float3 geometric, float2 pixel, float3 dx, float3 dy,
                  inout float3 albedo, inout float roughness)
{
    let frame = push.frame;
    let count = frame.effects.x;
    if (count == 0)
    {
        return;
    }
    if ((frame.decal_flags & frame_decal_cells) != 0)
    {
        let grid = frame.cluster_grid;
        let cell = cluster_of(pixel, dot(world, frame.camera_forward.xyz));
        let base = grid.x * grid.y * grid.z * cluster_words + cell * decal_words;
        for (uint word = 0; word < decal_words; ++word)
        {
            var bits = frame.cluster_masks[base + word];
            while (bits != 0)
            {
                let i = word * 32 + firstbitlow(bits);
                bits &= bits - 1;
                apply_decal(frame.decals[i], world, geometric, dx, dy, albedo, roughness);
            }
        }
    }
    else
    {
        for (uint i = 0; i < count; ++i)
        {
            apply_decal(frame.decals[i], world, geometric, dx, dy, albedo, roughness);
        }
    }
}

// Schatten der Sonne an world (R6.6): mit Raytracing ray_options.z Strahlen in einen Kegel um die
// Richtung zur Sonne (weiche Halbschatten, über Bilder geglättet) bis ray_params.y Meter, was weiter weg zur
// Sonne liegt aus den Kaskaden, am Punkt so weit Richtung Sonne gemessen. Zum Rand der TLAS hin
// gehen die Strahlen in die Kaskaden über. Ohne Raytracing nur die Kaskaden.
// Weiche Schatten per Strahl für diesen Pixel erlaubt (der Fragment-Shader schaltet sie für
// Pflanzen im Wind ab, TD-84).
static bool sun_rays_allowed = true;

float sun_visibility(float3 world, float3 geometric, float3 l, float view_depth, float2 pixel,
                     out uint cascade)
{
#ifdef NGINE_RAY_QUERY
    let frame = push.frame;
    if (has_tlas(frame) && (frame.ray_options.x & frame_ray_shadows) != 0 && sun_rays_allowed)
    {
        let distance = length(world);
        let reach = frame.ray_params.y;
        let range = frame.ray_params.z;
        // Alles, was den Punkt bis reach Meter Richtung Sonne verdecken kann, liegt in der TLAS.
        let weight = saturate((range - reach - distance) / max(range * 0.25, 1.0));
        if (weight > 0.0)
        {
            var rt = 0.0;
            if (dot(geometric, l) > 0.0)
            {
                // ray_options.z Strahlen geschichtet über die Scheibe der Sonne (Vogel-Spirale),
                // je Pixel gedreht und verschoben: wenig Korn im Halbschatten, das TAA glättet.
                let count = max(frame.ray_options.z, 1u);
                let noise = pixel_noise(pixel, frame.ray_options.y);
                // Etwas zur Sonne hin: Flächen, die fast parallel zum Licht stehen, treffen sich
                // sonst selbst (Streifen auf der Schattenseite).
                let origin = world + geometric * (0.03 + distance * 0.0008) + l * 0.02;
                var visible = 0.0;
                for (uint i = 0; i < count; ++i)
                {
                    let u = float2((float(i) + noise.x) / float(count),
                                   frac(float(i) * 0.38196601 + noise.y));
                    let direction = sun_cone_direction(l, frame.ray_params.x, u);
                    visible += trace_visibility(frame, origin, direction, 0.0, reach,
                                                ray_mask_shadow);
                }
                rt = visible / float(count);
            }
            if (rt > 0.0)
            {
                // Ferne Werfer: der Punkt reach Meter Richtung Sonne in den Kaskaden.
                let far_point = world + l * reach;
                uint far_cascade = cascade_count;
                rt *= sun_shadow(far_point, l, l, dot(far_point, frame.camera_forward.xyz),
                                 far_cascade);
            }
            cascade = cascade_count;
            if (weight >= 1.0)
            {
                return rt;
            }
            let fallback = sun_shadow(world, geometric, l, view_depth, cascade);
            return lerp(fallback, rt, weight);
        }
    }
#endif
    return sun_shadow(world, geometric, l, view_depth, cascade);
}

// Leuchtdichte des diffusen Umgebungslichts aus den Probes am Pixel dieses Aufrufs und 1, wenn es
// sie gibt (R6.7): diffuse_ambient() setzt es, die Vorwärts-Pässe legen es neben der
// Bewegung für den Denoiser ab.
static float2 g_indirect_signal = float2(0.0, 0.0);

// Diffuses Umgebungslicht (wie eine Strahldichte) entlang der Normale n am Punkt world: mit
// indirektem Licht aus den Probes (R6.6), sonst aus dem Himmel. sky_share ist der Anteil des
// Himmels, der ankommt (für das glänzende Umgebungslicht).
float3 diffuse_ambient(float3 world, float3 n, out float sky_share)
{
    let sky = hemisphere(n);
    sky_share = 1.0;
#ifdef NGINE_RAY_QUERY
    let frame = push.frame;
    if (frame.probes != nullptr && (frame.ray_options.x & frame_ray_probes) != 0)
    {
        let probe = probe_irradiance(frame, world, n);
        if (probe.a > 0.0)
        {
            let indirect = lerp(sky, probe.rgb * frame.probes.params.w, probe.a);
            let lum_sky = dot(sky, float3(0.2126, 0.7152, 0.0722));
            let lum_probe = dot(indirect, float3(0.2126, 0.7152, 0.0722));
            sky_share = saturate(lum_probe / max(lum_sky, 1e-4));
            g_indirect_signal = float2(lum_probe, 1.0);
            return indirect;
        }
    }
#endif
    return sky;
}

// Licht am Punkt world (relativ zur Kamera) einer Oberfläche mit Normale n (nach Normalenkarte)
// und geometrischer Normale geometric, Grundfarbe base und Metallic-Roughness-Werten. pixel ist
// die Lage im Bild (SV_Position) für die Zelle der Lichter. ambient ist der Anteil des
// Umgebungslichts an der Farbe (R6.6, für die Verdeckung danach).
float3 shade_split(float3 world, float3 n, float3 geometric, float3 base, float metallic,
                   float roughness, float occlusion, float2 pixel, out float3 ambient)
{
    let alpha = roughness * roughness;
    let v = normalize(-world);
    let n_dot_v = max(dot(n, v), 1e-4);
    let f0 = lerp(float3(0.04), base, metallic);
    let diffuse_color = base * (1.0 - metallic);
    let frame = push.frame;
    var color = float3(0.0);

    // Sonne mit Schatten aus den Kaskaden.
    let sun = frame.sun_direction.xyz;
    let view_depth = dot(world, frame.camera_forward.xyz);
    var cascade = cascade_count;
    let shadow = sun_visibility(world, geometric, sun, view_depth, pixel, cascade);
    color += direct(n, v, sun, n_dot_v, f0, diffuse_color, alpha) * frame.sun_color.rgb * shadow;

    // Weitere Lichter: nur die der Zelle dieses Pixels (R6.3), sonst alle der Liste.
    let grid = frame.cluster_grid;
    var lights_here = 0u;
    if ((grid.w & clusters_on) != 0)
    {
        let cell = cluster_of(pixel, view_depth);
        for (uint word = 0; word < cluster_words; ++word)
        {
            let own = frame.cluster_masks[cell * cluster_words + word];
            lights_here += countbits(own);
            // Alle Pixel einer Welle gehen dieselben Lichter durch (Vereinigung ihrer Zellen):
            // gleichförmige Schleife und gleiche Lesezugriffe statt Verzweigung je Pixel. Lichter
            // fremder Zellen erreichen das Pixel nicht und tragen nichts bei.
            var bits = WaveActiveBitOr(own);
            while (bits != 0)
            {
                let i = word * 32 + firstbitlow(bits);
                bits &= bits - 1;
                color += local_light(frame.lights[i], world, n, geometric, v, n_dot_v, f0,
                                     diffuse_color, alpha);
            }
        }
    }
    else
    {
        for (uint i = 0; i < frame.options.x; ++i)
        {
            color += local_light(frame.lights[i], world, n, geometric, v, n_dot_v, f0, diffuse_color,
                                 alpha);
            ++lights_here;
        }
    }

    // Umgebung: diffus entlang der Normale, glänzend entlang der Spiegelung. Seit R6.4 aus dem
    // Himmel (Bestrahlung als sphärische Harmonische), ohne Atmosphäre aus Himmel- und Bodenfarbe.
    // Seit R6.6 diffus aus den Probes, wenn es sie gibt; das Glänzende sieht dann nur den Anteil
    // des Himmels, der dort ankommt (in einer Höhle wenig).
    let r = reflect(-v, n);
    let f_ambient = f0 + (max(float3(1.0 - roughness), f0) - f0) * pow(1.0 - n_dot_v, 5.0);
    var sky_share = 1.0;
    let diffuse_light = diffuse_ambient(world, n, sky_share);
    let glossy = lerp(hemisphere(r) * sky_share, diffuse_light, roughness);
    ambient = (diffuse_color * diffuse_light + f_ambient * glossy) * occlusion;
    color += ambient;
    if ((frame.ray_options.x & frame_show_indirect) != 0)
    {
        // Prüfung: nur das diffuse Umgebungslicht auf weißer Fläche.
        ambient = diffuse_light;
        return diffuse_light;
    }
    if (frame.options.z != 0 && cascade < cascade_count)
    {
        // Kaskaden zur Prüfung einfärben: rot, grün, blau, gelb.
        static const float3 tints[4] = {
            float3(1.0, 0.35, 0.35), float3(0.35, 1.0, 0.35), float3(0.35, 0.5, 1.0),
            float3(1.0, 1.0, 0.35),
        };
        color = color * tints[cascade] + tints[cascade] * 0.02;
    }
    if ((grid.w & clusters_show_count) != 0)
    {
        // Zahl der Lichter an diesem Pixel (R6.3): schwarz keine, blau wenige, über Grün und Gelb
        // bis Rot ab 32.
        let t = saturate(float(lights_here) / 32.0);
        let heat = saturate(float3(t * 3.0 - 1.0, 1.0 - abs(t * 3.0 - 1.5), 1.5 - t * 3.0));
        color = lights_here == 0 ? color * 0.25 : color * 0.25 + heat;
    }
    return color;
}

float3 shade(float3 world, float3 n, float3 geometric, float3 base, float metallic, float roughness,
             float occlusion, float2 pixel)
{
    float3 ambient;
    return shade_split(world, n, geometric, base, metallic, roughness, occlusion, pixel, ambient);
}

// Alpha der Vorwärts-Pässe (R6.6): Anteil des Umgebungslichts an der fertigen Farbe, wenn der
// Frame die Verdeckung danach rechnet (frame_ambient_alpha), sonst 1. lit ist die Farbe vor
// Luftperspektive und Nebel, final danach; Nebel, der dazukommt, verdeckt nichts.
float ambient_alpha(float3 ambient, float3 lit, float3 final)
{
    if ((push.frame.ray_options.x & frame_ambient_alpha) == 0)
    {
        return 1.0;
    }
    let weights = float3(0.2126, 0.7152, 0.0722);
    let total = dot(lit, weights);
    if (total <= 1e-6)
    {
        return 0.0;
    }
    let share = saturate(dot(ambient, weights) / total);
    return share * saturate(total / max(dot(final, weights), 1e-6));
}
