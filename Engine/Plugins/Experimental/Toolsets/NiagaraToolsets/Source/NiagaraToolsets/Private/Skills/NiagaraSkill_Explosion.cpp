// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Explosion.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Explosion)

UNiagaraSkill_Explosion::UNiagaraSkill_Explosion()
{
	Description = TEXT("Guidance for authoring an **Explosion** Niagara System — a heavy, layered, sustained area-effect one-shot covering an explosion or blast event — and the **Shockwave / Pressure Ring** standalone or add-on layer. Use whenever the request is for a grenade explosion, rocket detonation, missile impact, vehicle explosion, barrel pop, demolition charge, exploding prop, magical detonation, ground-slam shockwave, ability-cast pressure ring, or any \"expanding fireball with smoke, debris, and shockwave\" effect. Covers the four-pass Baseline emitter set (intro flash, hero core, wide flash, hero light), the Mid- and High-tier body layers (sprite-rendered ground smoke, blast disc, streaks, mesh shrapnel, sparks, slaved sparkles and ribbons), the optional Shockwave ring layer (which doubles as a complete standalone effect), the slaved-emitter pattern, the wide art-direction tuning surface, and variant strategies (size, theme, environment). Excludes Grid2D fluid-sim explosions — this skill targets stock-feature emitters only. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Explosion

## Purpose

Authoring guidance for stock-feature explosions: heavy, art-directable, area-effect one-shots built from a layered set of emitters rather than a fluid simulation. The look is composed of an instantaneous core flash, a brief inflating hero core, sub-UV flipbook smoke and streaks, gravity-driven shrapnel, sparks, and (at high tier) slaved sparkles and connecting ribbons.

This skill is a guide. The recipe below is the pattern observed across production-quality stock-feature explosion assets; deviate when the gameplay context warrants it, but understand which rules are load-bearing before doing so.

---

## When this applies

- Grenade, rocket, or missile detonations.
- Vehicle explosions, barrel pops, exploding props, demolition charges.
- Magical or energy detonations of similar visual scale.
- Any "expanding heavy area effect" feedback at the moment of detonation.

If the effect is *instantaneous contact feedback* without the sustained expanding body — that's an Impact, not an Explosion. If the effect is purely an expanding distortion ring with no fireball body, the Shockwave / Pressure Ring section below is what you want (it doubles as a complete standalone effect). If the effect must use a fluid simulation for the smoke body, that is **out of scope here** — this skill targets stock-feature emitters only.

---

## System-level shape

- **Lifecycle is one-shot.** Every emitter has Loop Behavior set to Once. `SystemState` is the only System Update module.
- **System Spawn typically holds one `SetParameters` module** that publishes the master color / intensity / scale values consumed by every emitter, so a single User Variable change reskins the whole asset.
- **Emitter count: 8–14 depending on tier coverage.** Far more than an impact, because an explosion sustains visually for longer and carries a richer body.
- **Bound the concurrent live count** for explosions that can fire on screen multiply (chained detonations, vehicle wrecks). Configure significance / instance budgets on the system's Effect Type and scalability settings rather than per-emitter.

---

## The canonical layered set

Each emitter is one visual pass; cumulatively they read as the explosion. Recipes are organized by tier — Baseline emitters always run; Mid and High emitters are scalability-gated.

### Baseline emitters (always run)

These four flash and light passes establish the explosion's visual beat. They give a readable "something happened" on every platform, including those without compute-shader support, even if all body layers are gated off on lowest scalability.

#### Intro flash

Frame-zero core flash, mesh-card sized to silhouette the detonation.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `InitialMeshOrientation`, `CameraOffset` |
| Particle Update | `ParticleState`, `ScaleMeshSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Mesh (flat hero card mesh) |

#### Hero core glow

The bright sphere that briefly inflates and fades — the instantly-recognizable explosion core.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `CameraOffset`, `SubUVAnimation` |
| Particle Update | `ParticleState`, `SpriteRotationRate`, `ScaleSpriteSize`, `ScaleMeshSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Mesh (sphere) + 1–2× Sprite |

#### Wide flash mesh

A broader, lower-intensity flash that lingers a fraction longer than the intro flash, giving body to the bright phase.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `CameraOffset` |
| Particle Update | `ParticleState`, `SolveForcesAndVelocity`, `ScaleMeshSize`, `ScaleColor` |
| Renderers | 1× Mesh |

#### Hero light

Single short-lived light particle on its own emitter. The light-renderer rule from Niagara Renderers applies — one light particle, low count, very short lifetime.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `CameraOffset` |
| Particle Update | `ParticleState`, `ScaleColor`, `ScaleMeshSize`, `DynamicMaterialParameters` |
| Renderers | 1× Light |

### Mid-tier emitters (scalability-gated)

The body, smoke, and debris layers that fill out the explosion. Skipped on lowest scalability; included from mid-spec upward.

#### Ground smoke (sprite, low-hugging)

Soft view-aligned smoke that hugs the ground and reads the displaced material. **Sprite-rendered with a sub-UV flipbook smoke material** — not mesh-rendered, and **not** with a `Collision` module. Smoke does not bounce off geometry; physically-reactive collision belongs on shrapnel, not smoke.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (configured for the ground footprint), `AddVelocity` (mode: From Point), `ApplyInitialForces`, `CameraOffset` |
| Particle Update | `ParticleState`, `AccelerationForce`, `Drag`, `SolveForcesAndVelocity`, `ScaleSpriteSize`, `SubUVAnimation`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite |

#### Blast disc (flipbook radial punch)

The wide low-poly flipbook radial blast — the "punch" that reads as the explosion's outward force.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere), `AddVelocity` (mode: From Point), `SubUVAnimation`, `CameraOffset` |
| Particle Update | `ParticleState`, `GravityForce`, `Drag`, `SolveForcesAndVelocity`, `ScaleSpriteSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite |

#### Streaks (flipbook radial)

Radial sub-UV streaks reaching outward from the core.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere), `AddVelocity` (mode: From Point), `SubUVAnimation`, `CameraOffset` |
| Particle Update | `ParticleState`, `Drag`, `GravityForce`, `SolveForcesAndVelocity`, `ScaleSpriteSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1–2× Sprite |

#### Mesh shrapnel chunks

)NGSKILL")
		TEXT(R"NGSKILL(Gravity- and collision-driven 3D debris. Shrapnel is the one mesh-rendered emitter that is **physically reactive** — it falls, slows, collides with world geometry, and dies on a kill condition. Surface-aware via the renderer-list pattern in Niagara Renderers when the explosion has to respond to the surface struck.

The fingerprint of a legitimate shrapnel emitter is the **`Collision` + `InitialMeshOrientation` + `UpdateMeshOrientation` triplet**, plus `KillParticles` for end-of-life cleanup. Don't replicate this fingerprint on smoke — smoke is sprite-rendered and doesn't collide.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere), `AddVelocity`, `InitialMeshOrientation`, `ApplyInitialForces`, `SubUVAnimation`, `CameraOffset` |
| Particle Update | `ParticleState`, `GravityForce`, `Drag`, `CurlNoiseForce`, `Collision`, `SolveForcesAndVelocity`, `UpdateMeshOrientation`, `ScaleColor`, `ScaleSpriteSize`, `KillParticles` |
| Renderers | 1× Sprite + 1× Mesh (with N entries in its Meshes array when surface-aware, per the Meshes-array variant pattern in Niagara Renderers) |

#### CPU sparks

The CPU spark layer. See the Sparks skill for the spark recipe in detail.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere), `AddVelocity`, `ApplyInitialForces` |
| Particle Update | `ParticleState`, `GravityForce`, `Drag`, `CurlNoiseForce`, `Collision`, `SolveForcesAndVelocity`, `ScaleColor`, `ScaleSpriteSize`, `ScaleSpriteSizeBySpeed` |
| Renderers | 1× Sprite |

### High-tier emitters (optional)

Add when the asset must look richer on capable hardware. The Baseline + Mid set provides the readable body; everything below is fidelity on top.

#### GPU sparks

High-count noise-driven spray.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `SystemLocation`, `AddVelocity`, `JitterPosition` |
| Particle Update | `ParticleState`, `GravityForce`, `Drag`, `CurlNoiseForce`, `SolveForcesAndVelocity`, `ScaleColor`, `ScaleSpriteSize`, `ScaleSpriteSizeBySpeed` |
| Renderers | 1× Sprite |

#### Sparkles spawned from smoke (slaved)

Secondary sparkles that fall off the sprite smoke leaders, spatially correlated with the smoke. Uses the slaved-emitter pattern — see below.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere, small), `AddVelocity`, `ApplyInitialForces`, `SampleParticlesFromOtherEmitter` |
| Particle Update | `ParticleState`, `GravityForce`, `Drag`, `CurlNoiseForce`, `SolveForcesAndVelocity`, `ScaleColor`, `ScaleSpriteSize`, `ScaleSpriteSizeBySpeed` |
| Renderers | 1× Sprite |

#### Connecting ribbons spawned from smoke (slaved)

Ribbons that trail outward from the smoke leader particles, giving the explosion thread-like fingers. Uses the slaved-emitter pattern.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `SampleParticlesFromOtherEmitter` |
| Particle Update | `ParticleState`, `CurlNoiseForce`, `SolveForcesAndVelocity`, `ScaleRibbonWidth`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Ribbon |

---

## Shockwave ring layer (optional, also standalone)

A flat ring mesh that scales rapidly outward from the explosion origin, simulating a pressure-wave or shockwave rolling along the ground. This is one of the most common optional add-on layers, and it doubles as a complete standalone effect on its own.

### As a layer in an explosion

Add a single Mesh emitter alongside the canonical four passes. One particle, one mesh, scale and color driven entirely by curves. The material does the visual work — radial distortion, edge falloff, internal noise — Niagara just provides position and animated bounds.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Once, duration ~0.5s), `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle` (lifetime ~0.5s), `CameraOffset` (small offset to avoid z-fighting with the ground) |
| Particle Update | `ParticleState`, `ScaleMeshSize` driven by a `Vector3FromCurve` Dynamic Input mapped against `Particles.NormalizedAge` (the entire visual scale-up), `ScaleColor` driven by a curve (alpha falloff at end of lifetime), `DynamicMaterialParameters` with up to four parameters animated via separate `FloatFromCurve` curves (typically ring thickness, edge softness, distortion amount, internal noise) |
| Renderers | 1× Mesh — a flat ring mesh with a shockwave-distortion material instance |

Tier: **Mid** when used as an explosion layer.

### As a standalone shockwave effect

The minimal ring above is the entire effect. **One emitter, one particle, four curve-driven material parameters.** No body smoke, no debris, no light unless the gameplay context calls for it. Ship as a reusable building block per visual style (a small energy ring, a large hero ring, a thin pulse ring, a wide ground-slam ring).

For a richer standalone hero shockwave (ground slam, ability cast that frames the cast), add accent layers around the ring — a single short-lived hero light, radial debris (sprite, sub-UV, gravity-and-drag), radial smoke puffs at the wave's leading edge, and radial sprite streaks for distance read. The recipe of those accent layers mirrors the explosion canonical set; the difference is the ring is the hero, not the fireball core.

### Guidance — Shockwave layer

)NGSKILL")
		TEXT(R"NGSKILL(- **The ring is one mesh particle scaled by curve.** Don't over-engineer it. The material does the visual work; Niagara just animates position, scale, and the four material parameters.
- **Lifetime is short — 0.3 to 0.6 seconds.** Anything longer reads as a held effect, not a shockwave. The "punch" comes from a fast scale-up curve in the first 30% of lifetime.
- **The ring mesh is flat by convention.** Don't substitute a 3D mesh; the ring is read as a flat surface ripple.
- **Use `CameraOffset` on the ring mesh** to avoid z-fighting with the ground when the ring is ground-aligned.
- **For layered hero shockwaves, the ring is emitter #1**; everything else is accent. Don't bury the ring under so much smoke that the wave doesn't read.
- **Light, if present, is single-particle, single-burst, low count, lifetime synced to the ring.** Don't loop-spawn the light.
- **Debris travels outward and falls** — they're not sparks, they're chunks pushed by the wave.

---

## Slaved emitters (the spawn-from-other-emitter pattern)

Two of the high-tier layers above — secondary sparkles and connecting ribbons — are spawned from another emitter's particles. The wiring uses two stock modules together:

- `SpawnParticlesFromOtherEmitter` in the slaved emitter's **Emitter Update** stack — drives spawn count from the parent emitter's particle population.
- `SampleParticlesFromOtherEmitter` in the slaved emitter's **Particle Spawn** stack — copies the chosen parent attributes (typically position, velocity) onto each newly-spawned particle.

Both modules need to name the parent emitter exactly (case-sensitive). Mismatched names produce zero slaved particles silently.

Use this pattern whenever a layer should be visually attached to another layer's particles — sparks falling off smoke leaders, ribbons trailing chunks, embers hanging off shrapnel. Don't try to re-derive the parent positions via `SystemLocation` or a static offset; that desyncs the moment the parent particles move.

For more detail on the lead-and-trail architecture in general, see the Lead+Trail setup skill.

---

## Tuning surface (User Variables)

Explosions are the canonical case for an art-direction-heavy User Variable surface. Unlike Impact (which exposes only context bools and surface IDs), explosions are designed to be reskinned by an artist tuning floats, colors, and curves directly.

Typical exposed variables, by category:

- **Master tint and shape** — global color (LinearColor), global scale (float), per-axis shape scale (Vector3f for non-uniform stretch — flatten for ground blast, elongate for vertical pillar).
- **Smoke and fire color** — secondary smoke tint (LinearColor), additional fire / flame tint (LinearColor) for the hero core, smoke color over lifetime (Color Curve via a User-exposed Color Curve Data Interface, not a flat color).
- **Material passthroughs** — heat dissipation, hue shift, noise scale, accent flare color. These pass through to material parameters on the renderer materials.

The system Spawn block should publish the master color/intensity/scale via a `SetParameters` module so a single User Variable change reskins the whole asset; downstream emitters consume the published value rather than reading the User Variable directly each frame.

Game-specific context variables (UI/preview state, current game mode, etc.) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific and not part of this general guidance.

---

## Variant family pattern

Explosion families typically vary along three axes; the right strategy for each differs.

- **Size class** (Small / Medium / Large) — implement as **separate assets**. The canonical look changes meaningfully with scale (debris piece count, smoke spread, light radius, hero core inflation curve). Trying to gate it inside one asset via a single scale float produces compromises at the extremes.
- **Theme** (default vs faction / event / weapon-class) — when themes share most of their emitter recipe and differ mainly in materials and tuning, prefer reskinning via Material Instances rather than forking the asset. When the theme requires structural changes (different emitters, different counts), ship as a separate asset.
- **Environment** (default vs water vs snow vs lava) — implement as **separate assets** when the spawn pattern of the body emitters differs fundamentally (e.g. water swaps radial ground smoke for a vertical splash column). When the change is purely cosmetic, reskin via Material Instances on the existing asset.

---

## Guidance

These are the patterns that hold across production-quality stock-feature explosion assets. Treat them as defaults; deviate with intent.

)NGSKILL")
		TEXT(R"NGSKILL(- **Layer the four Baseline passes** (intro flash, hero core, wide flash, hero light). These are the readable beat of the explosion on every platform; everything else is body and fidelity layered on top.
- **Smoke is sprite-rendered.** Use sub-UV flipbook smoke materials with the Sprite renderer. Do **not** put a `Collision` module on a smoke emitter — smoke does not bounce off geometry. Physically-reactive collision belongs only on mesh shrapnel.
- **Mesh shrapnel fingerprint:** `Collision` + `InitialMeshOrientation` + `UpdateMeshOrientation` + `KillParticles`. These four together identify a legitimate shrapnel emitter — physically reactive, oriented, and bounded by a kill condition. Don't replicate this fingerprint on any non-shrapnel layer.
- **The hero light goes on its own short-lived emitter, never tied to a high-count emitter.** Same rule as Impact: one light particle, low count, very short lifetime.
- **Layer `CurlNoiseForce` twice on body emitters** — once at spawn (initial directional turbulence bias) and once in update (continuous turbulence). They serve different roles; merging them loses the spawn-time bias.
- **Slaved layers go through `SpawnParticlesFromOtherEmitter` + `SampleParticlesFromOtherEmitter`.** Re-deriving parent positions via static offsets or `SystemLocation` desyncs the moment the parent particles move.
- **Use `CameraOffset` on flat sprite-card layers** (intro flash, hero core sprites, ground smoke, blast disc, streaks) to keep them readable in front of impacted geometry without z-fighting.
- **Expose color and intensity broadly via User Variables.** Explosions are art-directed; downstream artists reskin via the User Variable surface without forking the asset. This is the opposite of Impact's "no aesthetic User Variables" rule — explosions are the exception.
- **Publish master values via a system Spawn `SetParameters`.** Downstream emitters read the published value rather than the User Variable, so a single change cascades to every consumer.
- **GPU emitters are scalability-gated to High tier.** The Baseline emitter set must be CPU-only and must look correct on its own, since GPU emitters are off on platforms without compute support.
- **Don't ship a separate "low-spec" explosion asset.** Use scalability tiers within the same asset (Baseline / Mid / High) — see the Niagara Performance and Optimization skill for the runtime scalability mechanisms (Effect Types, Emitter Scalability, platform overrides).
- **Surface variants of the ground layer** (water, lava, snow) are separate assets, not User Variable toggles — the spawn shape of the body changes too much to gate inside one emitter cleanly.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Sparks** — the spark emitter recipe in detail; explosions use one or two spark emitters as part of the layered set.
- **Impact** — for instantaneous contact bursts (smaller, simpler, no sustained expanding body).
- **Fire** — fire-themed explosion variants (mage fireballs, themed magical detonations) reuse this skill's layered architecture with fire-themed materials. The Fire skill's Flame Burst section maps the canonical layered set onto fire-specific recipes.
- **Lead+Trail setup** — for the spawning-from-other-emitter architecture in general.
- **Sprite Tumbling** — for the tumbling pipeline used by ejected confetti / paper debris in celebratory or document-themed explosions.
- **Niagara Material Sprite Card** — for the materials behind the flash / hero core sprite / streaks / blast disc / ground smoke layers (S1 Additive and S2 Translucent recipes).
- **Niagara Material Mesh Particle** — for the materials behind the intro flash mesh, hero core mesh, wide flash mesh, and mesh shrapnel chunks (M1 Additive and M3 Masked recipes).
- **Niagara Material Ribbon** — for the connecting-ribbon slaved layer at high tier.
- **Niagara Material Decal** — for the optional scorch-mark decal companion when the explosion leaves a surface mark.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
