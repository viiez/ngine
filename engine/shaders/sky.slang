#pragma once

// Gemeinsame Rechnungen von Himmel und Nebel (R6.4, ADR 0059): Medium der Atmosphäre nach
// Hillaire (2020), Lesen der Tabellen, Umgebungslicht aus sphärischen Harmonischen und das
// Auftragen von Luftperspektive und Nebel auf eine Fläche. Wer die Datei einbindet, hat vorher
// scene.slang eingebunden. Dieselben Formeln ohne GPU in render::atmosphere_transmittance(),
// fog_density() und sh_basis() (sky.cpp).

static const float sky_pi = 3.14159265359;

// --- Medium der Atmosphäre (km) ----------------------------------------------------------------

struct Medium
{
    float3 rayleigh;
    float mie;
    float3 extinction;
};

Medium medium_at(Sky* sky, float height)
{
    let rayleigh_density = exp(-max(height, 0.0) / sky.planet.z);
    let mie_density = exp(-max(height, 0.0) / sky.planet.w);
    let ozone_density = max(0.0, 1.0 - abs(height - 25.0) / 15.0);
    Medium m;
    m.rayleigh = sky.rayleigh.rgb * rayleigh_density;
    m.mie = sky.mie.x * mie_density;
    m.extinction = m.rayleigh + (sky.mie.x + sky.mie.y) * mie_density + sky.ozone.rgb * ozone_density;
    return m;
}

float rayleigh_phase(float cos_theta)
{
    return 3.0 / (16.0 * sky_pi) * (1.0 + cos_theta * cos_theta);
}

float henyey_greenstein(float cos_theta, float g)
{
    let g2 = g * g;
    let denominator = 1.0 + g2 - 2.0 * g * cos_theta;
    return (1.0 - g2) / (4.0 * sky_pi * denominator * sqrt(max(denominator, 1e-6)));
}

// Entfernung von einem Punkt im Abstand r vom Mittelpunkt mit Kosinus mu zur Hochachse bis zur
// Kugel mit Radius radius (nach außen), negativ ohne Schnitt.
float ray_to_sphere(float r, float mu, float radius)
{
    let discriminant = r * r * (mu * mu - 1.0) + radius * radius;
    return discriminant < 0.0 ? -1.0 : -r * mu + sqrt(discriminant);
}

// Erster Schnitt mit dem Boden (Kugel des Planeten), negativ ohne.
float ray_to_ground(float r, float mu, float radius)
{
    let discriminant = r * r * (mu * mu - 1.0) + radius * radius;
    if (discriminant < 0.0 || mu > 0.0)
    {
        return -1.0;
    }
    return -r * mu - sqrt(discriminant);
}

// Abbildung der Tabelle der Durchlässigkeit (Bruneton 2017, wie bei Hillaire).
float2 transmittance_uv(Sky* sky, float r, float mu)
{
    let bottom = sky.planet.x;
    let top = sky.planet.y;
    let h = sqrt(max(0.0, top * top - bottom * bottom));
    let rho = sqrt(max(0.0, r * r - bottom * bottom));
    let discriminant = r * r * (mu * mu - 1.0) + top * top;
    let d = max(0.0, -r * mu + sqrt(max(discriminant, 0.0)));
    let d_min = top - r;
    let d_max = rho + h;
    return float2((d - d_min) / max(d_max - d_min, 1e-6), rho / h);
}

void transmittance_params(Sky* sky, float2 uv, out float r, out float mu)
{
    let bottom = sky.planet.x;
    let top = sky.planet.y;
    let h = sqrt(max(0.0, top * top - bottom * bottom));
    let rho = h * uv.y;
    r = sqrt(rho * rho + bottom * bottom);
    let d_min = top - r;
    let d_max = rho + h;
    let d = d_min + uv.x * (d_max - d_min);
    mu = d == 0.0 ? 1.0 : (h * h - rho * rho - d * d) / (2.0 * r * d);
    mu = clamp(mu, -1.0, 1.0);
}

// Durchlässigkeit von (r, mu) bis ins All aus der Tabelle.
float3 transmittance_to_space(Sky* sky, float r, float mu)
{
    let uv = transmittance_uv(sky, r, mu);
    return sample_texture_level(sky.textures.x, sky.textures.w, uv).rgb;
}

// Mehrfachstreuung aus der Tabelle (Hillaire 2020, Ψ_ms je Einheit der Beleuchtung).
float3 multiple_scattering(Sky* sky, float r, float mu_light)
{
    let uv = float2(saturate(mu_light * 0.5 + 0.5),
                    saturate((r - sky.planet.x) / (sky.planet.y - sky.planet.x)));
    return sample_texture_level(sky.textures.y, sky.textures.w, uv).rgb;
}

// Licht, das am Punkt (Abstand r, Kosinus zur Hochachse mu_light) von einem Himmelskörper
// ankommt: Durchlässigkeit, null im Schatten des Planeten.
float3 light_at(Sky* sky, float r, float mu_light)
{
    if (ray_to_ground(r, mu_light, sky.planet.x) > 0.0)
    {
        return float3(0.0);
    }
    return transmittance_to_space(sky, r, mu_light);
}

// Abbildung der Himmelsansicht (Hillaire): u ist der Azimut in der Welt (wiederholt), v die Höhe
// mit mehr Auflösung am Horizont.
float2 sky_view_uv(Sky* sky, float3 direction)
{
    let r = sky.planet.x + max(sky.mie.z, 0.001);
    let horizon = sqrt(max(r * r - sky.planet.x * sky.planet.x, 0.0));
    let beta = acos(clamp(horizon / r, -1.0, 1.0));
    let zenith_horizon = sky_pi - beta;
    let zenith = acos(clamp(direction.y, -1.0, 1.0));
    var v = 0.0;
    if (zenith < zenith_horizon)
    {
        var coord = zenith / zenith_horizon;
        coord = 1.0 - sqrt(max(1.0 - coord, 0.0));
        v = coord * 0.5;
    }
    else
    {
        let coord = (zenith - zenith_horizon) / max(beta, 1e-4);
        v = sqrt(saturate(coord)) * 0.5 + 0.5;
    }
    let azimuth = atan2(direction.z, direction.x);
    return float2(azimuth / (2.0 * sky_pi) + 0.5, v);
}

float3 sky_view_direction(Sky* sky, float2 uv)
{
    let r = sky.planet.x + max(sky.mie.z, 0.001);
    let horizon = sqrt(max(r * r - sky.planet.x * sky.planet.x, 0.0));
    let beta = acos(clamp(horizon / r, -1.0, 1.0));
    let zenith_horizon = sky_pi - beta;
    var zenith = 0.0;
    if (uv.y < 0.5)
    {
        var coord = 1.0 - 2.0 * uv.y;
        coord = 1.0 - coord * coord;
        zenith = zenith_horizon * coord;
    }
    else
    {
        let coord = uv.y * 2.0 - 1.0;
        zenith = zenith_horizon + beta * coord * coord;
    }
    let azimuth = (uv.x - 0.5) * 2.0 * sky_pi;
    let s = sin(zenith);
    return float3(s * cos(azimuth), cos(zenith), s * sin(azimuth));
}

// --- Umgebungslicht -----------------------------------------------------------------------------

// Basis der sphärischen Harmonischen bis Grad 2 (wie render::sh_basis()).
void sh_basis(float3 d, out float basis[9])
{
    basis[0] = 0.282095;
    basis[1] = 0.488603 * d.y;
    basis[2] = 0.488603 * d.z;
    basis[3] = 0.488603 * d.x;
    basis[4] = 1.092548 * d.x * d.y;
    basis[5] = 1.092548 * d.y * d.z;
    basis[6] = 0.315392 * (3.0 * d.z * d.z - 1.0);
    basis[7] = 1.092548 * d.x * d.z;
    basis[8] = 0.546274 * (d.x * d.x - d.y * d.y);
}

// Bestrahlung aus dem Himmel geteilt durch π (wirkt wie eine Strahldichte), in Richtung n.
float3 sky_ambient(Sky* sky, float3 n)
{
    float basis[9];
    sh_basis(n, basis);
    var e = float3(0.0);
    for (uint i = 0; i < 9; ++i)
    {
        e += sky.sh[i].rgb * basis[i];
    }
    return max(e, float3(0.0)) / sky_pi + sky.ground.w;
}

// Mittlere Strahldichte des Himmels über alle Richtungen (für den Nebel).
float3 sky_average(Sky* sky)
{
    return max(sky.sh[0].rgb, float3(0.0)) * (0.282095 / sky_pi) + sky.ground.w;
}

// --- Nebel (m) ----------------------------------------------------------------------------------

// Dichte ohne Rauschen auf Höhe height relativ zur Kamera (wie render::fog_density()).
float fog_density_at(Sky* sky, float height)
{
    return sky.fog.x * exp(-sky.fog.z * max(height - sky.fog.y, 0.0));
}

// Optische Tiefe ohne Rauschen auf einem geraden Weg ab der Kamera (wie
// render::fog_optical_depth()).
float fog_optical_depth(Sky* sky, float dir_y, float length)
{
    let start = fog_density_at(sky, 0.0);
    let k = sky.fog.z * dir_y * length;
    let factor = abs(k) < 1e-4 ? 1.0 - 0.5 * k : (1.0 - exp(-k)) / k;
    return min(start * length * factor, sky.fog.x * length);
}

// Koordinate w im Gitter des Nebels für eine Tiefe (wie render::fog_lookup_w()).
float fog_w(Sky* sky, float depth)
{
    let z = float(sky.fog_cells.z);
    let slice = log(max(depth, sky.fog_grid.x) / sky.fog_grid.x) * sky.fog_grid.y;
    return clamp((slice - 0.5) / z, 0.5 / z, 1.0 - 0.5 / z);
}

// Luftperspektive auf das Licht einer Fläche am Punkt world (kamerarelativ, m) im Pixel pixel.
float3 apply_aerial(Frame* frame, float3 color, float3 world, float2 pixel)
{
    let sky = frame.sky;
    if ((sky.fog_cells.w & sky_aerial) == 0)
    {
        return color;
    }
    let uv = pixel * sky.aerial.yz;
    let w = sqrt(saturate(length(world) * 0.001 / sky.aerial.x));
    let ap = bindless_textures_3d[NonUniformResourceIndex(sky.volumes.y)].SampleLevel(
        bindless_samplers[sky.textures.w], float3(uv, w), 0.0);
    // Ganz nah fehlt die erste Schicht: bis dahin linear einblenden.
    let near = saturate(w * 32.0);
    return color * lerp(1.0, ap.a, near) + ap.rgb * near;
}

// Nebel auf das Licht am Punkt world (kamerarelativ, m) im Pixel pixel: aus dem Gitter und
// dahinter geschlossen ohne Schatten.
float3 apply_fog(Frame* frame, float3 color, float3 world, float2 pixel)
{
    let sky = frame.sky;
    if ((sky.fog_cells.w & sky_fog) == 0)
    {
        return color;
    }
    let uv = pixel * sky.aerial.yz;
    let distance = length(world);
    let direction = world / max(distance, 1e-4);
    let depth = dot(world, frame.camera_forward.xyz);
    let far = sky.fog_grid.z;
    var result = color;
    if (depth > far)
    {
        let start = distance * far / depth;
        let tau = fog_optical_depth(sky, direction.y, distance) -
                  fog_optical_depth(sky, direction.y, start);
        let transmittance = exp(-max(tau, 0.0));
        let phase = henyey_greenstein(dot(direction, frame.sun_direction.xyz), sky.fog_albedo.w);
        let light = (frame.sun_color.rgb * phase + sky_average(sky)) * sky.fog_albedo.rgb;
        result = result * transmittance + light * (1.0 - transmittance);
    }
    let fog = bindless_textures_3d[NonUniformResourceIndex(sky.volumes.x)].SampleLevel(
        bindless_samplers[sky.textures.w], float3(uv, fog_w(sky, depth)), 0.0);
    return result * fog.a + fog.rgb;
}

// Luftperspektive und Nebel auf eine Fläche.
float3 apply_atmosphere(Frame* frame, float3 color, float3 world, float2 pixel)
{
    return apply_fog(frame, apply_aerial(frame, color, world, pixel), world, pixel);
}
