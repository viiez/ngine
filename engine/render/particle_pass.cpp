module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

// GPU-Partikel (R6.8, REND-21, ADR 0063). Die CPU kennt nur Emitter: Jeder der nächsten
// max_emitters zur Kamera bekommt einen festen Bereich im Puffer der Partikel (ParticleAllocator)
// und je Bild, wie viele neue Partikel er nach der Zeit der Welt schreibt. Bewegen, Beleuchten,
// Sortieren und Zeichnen laufen auf der GPU (particles.slang): ein Compute-Pass nach allem
// Undurchsichtigen und Durchsichtigen, dann ein Draw mit vormultipliziertem Alpha in das HDR-Bild.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.profile;
import ngine.rhi;
import ngine.world;
import :renderer_detail;

namespace ngine::render {

using detail::FrameInfo;
using math::Vec3;
using math::Vec4;
using rhi::ResourceState;

namespace {

u32 groups_for(u32 count, u32 group) {
    return (count + group - 1) / group;
}

// Höchstens so viele Plätze im Puffer: Der Platz eines Partikels hat 22 Bits im Eintrag der
// Sortierung.
constexpr u32 max_particle_budget = 1u << 20;

// Seed eines Emitters aus dem Ort, an dem er zuerst erscheint, und seiner Form: auf allen Clients
// gleich, auch wenn die Entities dort andere Nummern haben.
u32 emitter_seed(math::DVec3 position, ParticleShape shape) {
    const auto cell = [](f64 value) {
        return static_cast<u32>(static_cast<i64>(std::floor(value * 4.0)));
    };
    return (cell(position.x) * 73856093u) ^ (cell(position.y) * 19349663u) ^
           (cell(position.z) * 83492791u) ^ (static_cast<u32>(shape) * 2654435761u);
}

// Größter Faktor der Skalierung einer Lage (Radius und Größe der Partikel wachsen mit).
f32 largest_scale(const math::Affine& transform) {
    return std::max({math::length(transform.linear[0]), math::length(transform.linear[1]),
                     math::length(transform.linear[2])});
}

} // namespace

bool RendererCore::ensure_particles(u32 budget) {
    budget = std::clamp(budget, 256u, max_particle_budget);
    if (particle_buffer && particle_capacity_now == budget) {
        return true;
    }
    NGINE_PROFILE_ZONE("Renderer::ensure_particles");
    // Alte Puffer gibt das Device frei, wenn die GPU fertig ist.
    particle_buffer.reset();
    particle_sort.reset();
    particle_command.reset();
    particle_indices.reset();
    particle_capacity_now = 0;
    particles_valid = false;
    emitter_states.clear();
    particle_allocator.reset(0);
    auto particles = device->create_buffer({.size = u64{budget} * sizeof(detail::GpuParticle),
                                            .usage = rhi::BufferUsage::Storage,
                                            .memory = rhi::MemoryUsage::Gpu});
    auto sort = device->create_buffer(
        {.size = (u64{detail::particle_sort_header} + 2 * u64{budget}) * sizeof(u32),
         .usage = rhi::BufferUsage::Storage,
         .memory = rhi::MemoryUsage::Gpu});
    auto command =
        device->create_buffer({.size = detail::particle_command_bytes,
                               .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect,
                               .memory = rhi::MemoryUsage::Gpu});
    auto indices =
        device->create_buffer({.size = u64{budget} * 6 * sizeof(u32),
                               .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Index,
                               .memory = rhi::MemoryUsage::CpuWrite});
    if (!particles || !sort || !command || !indices) {
        log::error("Renderer, Puffer der Partikel: {}", !particles ? particles.error()
                                                        : !sort    ? sort.error()
                                                        : !command ? command.error()
                                                                   : indices.error());
        return false;
    }
    // Zwei Dreiecke je Partikel: Ecken 4p bis 4p + 3, der Vertex-Shader liest p und die Ecke.
    std::vector<u32> quads(usize{budget} * 6);
    for (u32 p = 0; p < budget; ++p) {
        const u32 base = p * 4;
        const usize at = usize{p} * 6;
        quads[at + 0] = base;
        quads[at + 1] = base + 1;
        quads[at + 2] = base + 2;
        quads[at + 3] = base + 2;
        quads[at + 4] = base + 1;
        quads[at + 5] = base + 3;
    }
    (*indices)->write(0, std::as_bytes(std::span{quads}));
    particle_buffer = *std::move(particles);
    particle_sort = *std::move(sort);
    particle_command = *std::move(command);
    particle_indices = *std::move(indices);
    particle_capacity_now = budget;
    particle_allocator.reset(budget);
    return true;
}

detail::ParticleFrame RendererCore::prepare_particles(world::World& world, const Renderer& renderer,
                                                      bool active, math::DVec3 origin,
                                                      math::DVec3 frame_anchor, f64 time,
                                                      f32 near_plane, usize slot) {
    NGINE_PROFILE_ZONE("Renderer::prepare_particles");
    detail::ParticleFrame result;
    emitter_counts.clear();
    const auto forget = [&] {
        // Nächster Start ohne alte Partikel.
        if (!emitter_states.empty()) {
            emitter_states.clear();
            particle_allocator.reset(particle_capacity_now);
        }
        particle_anchor.reset();
        particle_time.reset();
    };
    if (!active || !renderer.particles || !particle_simulate || !particle_draw) {
        forget();
        return result;
    }
    // Emitter nach Abstand zur Kamera; die nächsten max_emitters laufen.
    struct Candidate {
        u64 entity = 0;
        ParticleEmitter emitter;
        math::Affine transform;
        f64 distance = 0.0;
    };
    std::vector<Candidate> candidates;
    world.each<const world::WorldTransform, const ParticleEmitter>(
        [&](world::Entity entity, const world::WorldTransform& transform,
            const ParticleEmitter& emitter) {
            const math::DVec3 offset = transform.position() - origin;
            candidates.push_back({.entity = entity.id(),
                                  .emitter = emitter,
                                  .transform = transform.value,
                                  .distance = math::dot(offset, offset)});
        });
    if (candidates.empty()) {
        forget();
        return result;
    }
    if (particle_atlas == rhi::invalid_index) {
        create_effect_textures();
    }
    if (particle_atlas == rhi::invalid_index || !ensure_particles(renderer.particle_budget)) {
        forget();
        return result;
    }
    while (emitter_buffers.size() <= slot) {
        emitter_buffers.emplace_back();
    }
    if (!emitter_buffers[slot]) {
        auto created =
            device->create_buffer({.size = u64{max_emitters} * sizeof(detail::GpuEmitter),
                                   .usage = rhi::BufferUsage::Storage,
                                   .memory = rhi::MemoryUsage::CpuWrite});
        if (!created) {
            log::error("Renderer, Puffer der Emitter: {}", created.error());
            forget();
            return result;
        }
        emitter_buffers[slot] = *std::move(created);
    }

    std::ranges::sort(candidates, {}, &Candidate::distance);
    if (candidates.size() > max_emitters) {
        stats.emitters_skipped += static_cast<u32>(candidates.size() - max_emitters);
        candidates.resize(max_emitters);
    }

    const f32 dt =
        particle_time ? static_cast<f32>(std::clamp(time - *particle_time, 0.0, 0.1)) : 0.0f;
    const Vec3 shift = particle_anchor ? math::to_f32(*particle_anchor - frame_anchor) : Vec3{};
    // Ein Emitter bekommt höchstens ein Viertel des Budgets.
    const u32 share = std::max(particle_capacity_now / 4, 1u);
    std::vector<detail::GpuEmitter> gpu;
    gpu.reserve(candidates.size());
    for (const Candidate& candidate : candidates) {
        const ParticleEmitter& e = candidate.emitter;
        const u32 wanted = std::min(particle_capacity(e), share);
        auto [it, inserted] = emitter_states.try_emplace(candidate.entity);
        detail::EmitterState& state = it->second;
        if (inserted) {
            const std::optional<ParticleRange> range =
                particle_allocator.allocate(wanted, std::min(wanted, 16u));
            if (!range) {
                ++stats.emitters_skipped;
                emitter_states.erase(it);
                continue;
            }
            state.range = *range;
            state.seed = emitter_seed(candidate.transform.translation, e.shape);
        } else if (wanted > state.range.count + state.range.count / 4 ||
                   wanted * 2 < state.range.count) {
            // Rate oder Lebensdauer haben sich deutlich geändert: neuer Bereich, wenn einer passt.
            const bool growing = wanted > state.range.count;
            std::optional<ParticleRange> range =
                particle_allocator.allocate(wanted, growing ? state.range.count + 1 : 1);
            if (range) {
                particle_allocator.release(state.range);
            } else if (!growing) {
                particle_allocator.release(state.range);
                range = particle_allocator.allocate(wanted);
            }
            if (range) {
                state.range = *range;
                state.next = 0;
                state.fresh = true;
            }
        }
        const u32 count = state.range.count;

        // Neue Partikel: aus der Rate seit dem letzten Bild (nach der Zeit der Welt, auf allen
        // Clients gleich nummeriert), dazu der Ausbruch, wenn der Emitter angeht.
        const bool on = e.active;
        const u64 total = on ? particles_emitted(e.rate, time) : 0;
        const u64 from_rate =
            on && state.was_active && total > state.emitted ? total - state.emitted : 0;
        const u32 burst = on && !state.was_active ? std::min(e.burst, count) : 0u;
        const auto rate_count = static_cast<u32>(std::min<u64>(from_rate, count - burst));
        const u32 spawn = burst + rate_count;
        u32 flags = 0;
        if (e.additive) {
            flags |= detail::emitter_additive;
        }
        if (e.shape == ParticleShape::Spark) {
            flags |= detail::emitter_stretch;
        }
        if (state.fresh) {
            flags |= detail::emitter_fresh;
        }

        const f32 scale = largest_scale(candidate.transform);
        const Vec3 up = candidate.transform.linear[1];
        const f32 up_length = math::length(up);
        detail::GpuEmitter& g = gpu.emplace_back();
        g.position = math::extend(math::to_f32(candidate.transform.translation - frame_anchor),
                                  std::max(e.radius, 0.0f) * scale);
        g.axis = math::extend(up_length > 1e-6f ? up / up_length : Vec3{0.0f, 1.0f, 0.0f},
                              std::clamp(e.spread_angle, 0.0f, 3.14159265f));
        g.motion = {e.speed, std::clamp(e.speed_spread, 0.0f, 1.0f), e.gravity,
                    std::max(e.drag, 0.0f)};
        g.life = {std::max(e.lifetime, 0.01f), std::clamp(e.lifetime_spread, 0.0f, 1.0f), e.wind,
                  std::max(e.turbulence, 0.0f)};
        g.size = {std::max(e.size_start, 0.0f) * scale, std::max(e.size_end, 0.0f) * scale, e.spin,
                  std::max(e.soft_distance, 0.0f)};
        g.color_start = math::extend(e.color_start, std::clamp(e.alpha_start, 0.0f, 1.0f));
        g.color_end = math::extend(e.color_end, std::clamp(e.alpha_end, 0.0f, 1.0f));
        g.look = {std::max(e.emissive, 0.0f), std::clamp(e.fade_in, 0.0f, 1.0f),
                  std::clamp(e.fade_out, 0.0f, 1.0f),
                  static_cast<f32>(std::min(static_cast<u32>(e.shape), particle_shape_count - 1))};
        g.range[0] = state.range.offset;
        g.range[1] = count;
        g.range[2] = state.next;
        g.range[3] = spawn;
        g.seed[0] = state.seed;
        g.seed[1] = static_cast<u32>(total - rate_count);
        g.seed[2] = flags;
        g.seed[3] = burst;
        emitter_counts.push_back(count);

        state.next = (state.next + spawn) % count;
        state.emitted = total;
        state.fresh = false;
        state.was_active = on;
        state.last_used = frame_number;
        stats.particle_slots += count;
        result.largest = std::max(result.largest, count);
    }
    // Emitter, die es nicht mehr gibt oder die zu weit weg sind, geben ihren Bereich frei.
    std::erase_if(emitter_states, [&](const auto& entry) {
        if (entry.second.last_used == frame_number) {
            return false;
        }
        particle_allocator.release(entry.second.range);
        return true;
    });
    stats.emitters = static_cast<u32>(gpu.size());
    if (!gpu.empty()) {
        emitter_buffers[slot]->write(0, std::as_bytes(std::span{gpu}));
    }
    particle_anchor = frame_anchor;
    particle_time = time;
    result.active = !gpu.empty();
    result.emitters = static_cast<u32>(gpu.size());
    result.dt = dt;
    result.shift = math::extend(shift, static_cast<f32>(std::fmod(time, 3600.0)));
    result.soft = renderer.soft_particles;
    result.near_plane = near_plane;
    return result;
}

void RendererCore::add_particle_passes(RenderGraph& graph, const FrameInfo& frame,
                                       const LightInputs& inputs, const ForwardTargets& targets,
                                       usize slot) {
    const detail::ParticleFrame& particles = frame.particles;
    if (!particles.active || !particle_buffer || slot >= emitter_buffers.size() ||
        !emitter_buffers[slot]) {
        return;
    }
    // Die Puffer leben über Bilder: Der letzte Draw las sie, bevor dieses Bild sie schreibt.
    const bool valid = particles_valid;
    const BufferHandle store = graph.import_buffer(
        "Partikel", *particle_buffer, valid ? ResourceState::ShaderRead : ResourceState::Undefined,
        ResourceState::ShaderRead);
    const BufferHandle sort = graph.import_buffer(
        "Partikel (Sortierung)", *particle_sort,
        valid ? ResourceState::ShaderRead : ResourceState::Undefined, ResourceState::ShaderRead);
    const BufferHandle command =
        graph.import_buffer("Partikel (Befehl)", *particle_command,
                            valid ? ResourceState::IndirectRead : ResourceState::Undefined,
                            ResourceState::IndirectRead);
    const detail::ParticlePush base{
        .frame = frame.frame_address,
        .particles = particle_buffer->device_address(),
        .emitters = emitter_buffers[slot]->device_address(),
        .sort = particle_sort->device_address(),
        .command = particle_command->device_address(),
        .capacity = particle_capacity_now,
        .dt = particles.dt,
        .atlas = particle_atlas,
        .sampler = linear_clamp,
        .shift = particles.shift,
        .view = {frame.extent.width, frame.extent.height, std::bit_cast<u32>(particles.near_plane),
                 particles.soft ? 1u : 0u},
    };

    graph.add_pass(
        particle_simulate_pass_name,
        [&](PassBuilder& pass) {
            pass.write(store, ResourceState::ShaderWrite);
            pass.write(sort, ResourceState::ShaderWrite);
            pass.write(command, ResourceState::ShaderWrite);
            // Licht und Nebel wie im Vorwärts-Pass.
            if (frame.shadows_on) {
                for (const TextureHandle map : inputs.shadow_maps) {
                    pass.read(map, ResourceState::ShaderRead);
                }
            }
            if (inputs.atlas.valid()) {
                pass.read(inputs.atlas, ResourceState::ShaderRead);
            }
            if (inputs.clusters.valid()) {
                pass.read(inputs.clusters, ResourceState::ShaderRead);
            }
            if (inputs.sky.sh.valid()) {
                pass.read(inputs.sky.sh, ResourceState::ShaderRead);
            }
            if (inputs.sky.aerial.valid()) {
                pass.read(inputs.sky.aerial, ResourceState::ShaderRead);
            }
            if (inputs.sky.fog.valid()) {
                pass.read(inputs.sky.fog, ResourceState::ShaderRead);
            }
        },
        [this, base, store, sort, command](PassContext& context) {
            rhi::CommandList& commands = context.commands;
            const rhi::Buffer& sort_buffer = context.buffer(sort);
            const rhi::Buffer& command_buffer = context.buffer(command);
            const rhi::Buffer& store_buffer = context.buffer(store);
            const auto between = [&](bool with_store, bool with_command) {
                std::vector<rhi::BufferBarrier> barriers{{.buffer = &sort_buffer,
                                                          .before = ResourceState::ShaderWrite,
                                                          .after = ResourceState::ShaderWrite}};
                if (with_store) {
                    barriers.push_back({.buffer = &store_buffer,
                                        .before = ResourceState::ShaderWrite,
                                        .after = ResourceState::ShaderWrite});
                }
                if (with_command) {
                    barriers.push_back({.buffer = &command_buffer,
                                        .before = ResourceState::ShaderWrite,
                                        .after = ResourceState::ShaderWrite});
                }
                commands.barrier({}, barriers);
            };
            detail::ParticlePush push = base;
            commands.bind_pipeline(*particle_clear);
            commands.push_constants(std::as_bytes(std::span{&push, 1}));
            commands.dispatch(groups_for(detail::particle_sort_header, 64));
            between(false, false);
            commands.bind_pipeline(*particle_simulate);
            for (u32 i = 0; i < static_cast<u32>(emitter_counts.size()); ++i) {
                push.emitter = i;
                commands.push_constants(std::as_bytes(std::span{&push, 1}));
                commands.dispatch(groups_for(emitter_counts[i], 64));
            }
            between(true, false);
            commands.bind_pipeline(*particle_prefix);
            commands.push_constants(std::as_bytes(std::span{&push, 1}));
            commands.dispatch(1);
            between(false, true);
            commands.bind_pipeline(*particle_scatter);
            commands.push_constants(std::as_bytes(std::span{&push, 1}));
            commands.dispatch(groups_for(push.capacity, 64));
        });

    graph.add_pass(
        particle_draw_pass_name,
        [&](PassBuilder& pass) {
            pass.read(store, ResourceState::ShaderRead);
            pass.read(sort, ResourceState::ShaderRead);
            pass.read(command, ResourceState::IndirectRead);
            pass.read(targets.depth, ResourceState::ShaderRead);
            if (inputs.sky.aerial.valid()) {
                pass.read(inputs.sky.aerial, ResourceState::ShaderRead);
            }
            pass.write(targets.hdr, ResourceState::ColorTarget);
        },
        [this, base, command, targets](PassContext& context) {
            detail::ParticlePush push = base;
            push.depth = context.texture(targets.depth).sampled_index();
            const rhi::Buffer& command_buffer = context.buffer(command);
            context.commands.begin_rendering(context.texture(targets.hdr), std::nullopt);
            context.commands.bind_pipeline(*particle_draw);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.bind_index_buffer(*particle_indices);
            context.commands.draw_indexed_indirect_count(command_buffer, 0, command_buffer,
                                                         detail::particle_count_offset, 1);
            context.commands.end_rendering();
        });
    particles_valid = true;
    ++stats.forward_draws;
}

} // namespace ngine::render
