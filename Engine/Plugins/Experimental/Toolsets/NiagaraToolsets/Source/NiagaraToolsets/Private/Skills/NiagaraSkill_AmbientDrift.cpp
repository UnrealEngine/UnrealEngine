// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_AmbientDrift.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_AmbientDrift)

UNiagaraSkill_AmbientDrift::UNiagaraSkill_AmbientDrift()
{
	Description = TEXT("Guidance for authoring **Ambient Drift** Niagara Systems — sparse, long-lifetime, gently-moving particles that fill a volume around the camera or world space to give an environment its character. Use this skill for dust motes, ash drift, falling snow, falling leaves, pollen, fireflies, butterflies, paper-mote interiors, biome ambient creatures, ember drift, or any \"small things gently moving in the air\" environmental effect. Covers the wind-affected motion signature (`WindForce` + `Drag` + low or zero gravity), the camera-stable scale convention (`MaintainInCameraParticleScale`), the player-attached vs world-volume sub-patterns, the two-or-three-emitter scalability split (Ground / Air / low-cost), terrain-relative spawning via static mesh sampling, and the optional GPU-only behaviors (`AvoidDistanceFieldSurfaces_GPU` for keeping flying drifters off geometry, `PointAttractionForce` for clustering creatures around perch points). Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Ambient Drift

## Purpose

Authoring guidance for ambient drifters — particles that don't *do* anything visually dramatic, they just exist in the environment to give it character. Dust in a sunbeam, snow falling outside a window, leaves drifting in a breeze, fireflies in a forest, paper motes in a stuffy interior, ash floating after a destruction event.

The defining qualities:
- **Wind-affected** — drifters lean and move with world wind.
- **Slow** — speeds in the 20–200 cm/s range; drifters look weightless.
- **Camera-stable** — visual size stays consistent as the camera moves through the volume.
- **Bounded** — drifters live in a player-relative or designer-placed volume; outside that volume they're not rendered.
- **Continuous loop** — Loop Behavior Infinite, runs as long as the gameplay layer keeps the system alive.

This skill is a guide. Recipes below reflect production patterns; deviate when the gameplay context warrants it.

---

## When this applies

- Interior atmospheric — dust motes in sunbeams, paper motes in offices, pollen in a kitchen.
- Exterior weather — falling snow, falling leaves, ash drift after a fire, pollen in spring.
- Embers / sparks rising — embers floating up from a fire (see also the Fire skill — but ambient embers without an attached fire belong here).
- Biome ambient creatures — fireflies in a forest, butterflies in a meadow, gnats in a swamp.
- Floating debris — paper, feathers, small detritus drifting after a destruction event.

If the request is for a *dense fast spray* — that's Sparks, not Ambient Drift. If the request is for a *trail behind a moving thing* — that's an Attached Trail. Ambient Drift is specifically the "small things gently filling a volume" case.

---

## Two sub-patterns

Ambient drift falls into two architectures based on how the system relates to the player.

### Player-attached

The system follows the player; spawn shape is centered on the player's position; a kill volume cleans up trailing particles when the player moves so the drift doesn't trail behind. Used for snow that follows the player through a level, dust kicked up near the player, ash near the player. Always a small perception volume (50–500 cm radius typical).

Lifecycle: continuous Loop Behavior Infinite while the player is in a region that has the drift attached.

### World-volume

The system is placed in the level by a designer with a fixed bounding box. Particles spawn within the volume, live to natural lifetime, then die. Used for biome ambient (butterflies in a forest, motes in a dungeon room, snow over a courtyard).

Lifecycle: continuous Loop Behavior Infinite while the designer-placed system is loaded.

A **hybrid** also exists — system placed in level + soft player-tracking via runtime parameter (rare, used for fireflies that congregate near the player while still being placed by a designer). Implementation is project-specific.

---

## System-level shape

- 2 to 4 emitters typical, each a different drifter type or scale tier.
- Continuous loop via `SpawnRate`. `EmitterState` Loop Behavior Infinite on every emitter.
- Sim is mixed: **always ship a CPU-only baseline emitter**. Ambient drift runs all the time and must work on every platform. GPU emitters can pair as scalability-gated additions for the rich variant.

---

## Canonical drifter emitter recipe

The shared recipe across drifter types. Specifics (exact velocity, exact spawn shape, presence of certain optional layers) tune per drifter — snow vs leaves vs fireflies all use this skeleton.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite), `SpawnRate` |
| Particle Spawn | `InitializeParticle`, plus a **spawn-shape** module — see "Spawn shape choices" below. Then **initial velocity** — `AddVelocity` (mode: Linear) for constant fall (snow, leaves, ash); `AddVelocity` (mode: In Cone) for swirling motion (fireflies, dust). Speed range 20–200 cm/s. Then optional **initial forces** — `CurlNoiseForce` (one-shot at spawn for jittered initial direction), optional `VortexForce` for tornado-like spirals (snow swirl in wind, dust devil), then `ApplyInitialForces` to evaluate the spawn-stage forces. |
| Particle Update — forces (before solver) | `Drag` (always — drifters need air resistance to look weightless), `GravityForce` (low value 50–200 for fluttering fall, or absent for upward-floating motes / fireflies — drifters never use the standard ~980 cm/s² gravity), `WindForce` (the signature module, connects to the project's wind data interface), `AerodynamicDrag` for tumbling flat objects (leaves, paper — accounts for orientation and gives the wobbling fall instead of straight drag), `CurlNoiseForce` in update for ongoing turbulence. Then `SolveForcesAndVelocity`. |
| Particle Update — modulators (after solver) | `MaintainInCameraParticleScale` (mandatory on long-lived sprite drifters — keeps visual size constant as the camera moves), `ScaleColor` (fade in / out at lifetime endpoints), `SpriteRotationRate` (slow per-particle tumble), `ScaleSpriteSize`, `ScaleSpriteSizeBySpeed` (for speed-driven streak look), `SubUVAnimation` for animated leaf tumble or animated mote sprites |
| Particle Update — lifecycle / culling | `KillParticlesInVolume` to despawn drifters that exit the bound volume (essential for player-attached patterns so drifters don't trail behind a moving player); `KillParticles` with custom conditions for state-driven removal |
| Renderers | 1× Sprite is most common. 1× Mesh for shaped objects (butterflies, leaves with detail). 1× Mesh + 1× Sprite combined when the same particle has both a mesh body and a sprite halo. |

### Spawn shape choices

)NGSKILL")
		TEXT(R"NGSKILL(- **Player-relative volume** — `ShapeLocation` (Sphere, Box, or Cylinder) centered on the system origin. Use Sphere for omnidirectional drift around the player; Cylinder for vertical drift columns (a tall thin column of falling snow); Box for designer-placed rectangular ambient regions.
- **Terrain-relative spawning (snow on ground, leaves in trees, ash on broken meshes)** — sample the world mesh via `Sample Static Mesh Distribution` (CPU or GPU).
- **Skeletal-mesh-relative** — `Sample Skeletal Mesh` for sampling skeletal meshes (e.g. spawning ambient particles around a character or animated prop).

**Important asset-side prerequisite for both mesh-sampling cases:** the source mesh asset (static *or* skeletal) must have its **"Support Uniformly Distributed Sampling"** property enabled in its asset settings before the sampling module will produce particles. For GPU sampling on static meshes, the asset additionally needs **"Support GPU Uniformly Distributed Sampling"** enabled (which itself depends on the CPU property being true). The CPU property has a memory cost on the mesh asset, so don't enable it everywhere — enable it only on meshes that drift / sampling systems will actually sample. Without these properties, the sampling modules silently fail to produce particles.

---

## Player-attached specifics

For the player-attached sub-pattern (snow that follows the player, dust around the player, ash near the player):

- **Kill volume** — `KillParticlesInVolume` with the kill volume sized **slightly larger** than the spawn volume. Particles that drift past the spawn boundary exit the kill volume and despawn, preventing trail-behind as the player moves.
- **Spawn radius** — keep small (50–500 cm typical). Beyond that range, particles are too small to read individually anyway and just consume budget.
- **The system attaches to the player**, not the world. Position writes inside the stack are world-relative offsets from the system origin (which is the player's position).

## World-volume specifics

For the world-volume sub-pattern (designer-placed biome ambient):

- **Spawn shape covers a fixed bounding box** placed by the designer in the level.
- **Particles live to natural age then die** — no kill-volume needed since the bounding box is fixed.
- **Long lifetime is fine** — particles can drift for 5–30 seconds across a wide volume; they're not consuming player-relative budget the way attached drifters are.

---

## Two-or-three-emitter scalability split

The standard scalability pattern for drift systems: ship multiple emitters with identical recipes but tuned differently, gated by the project's scalability tiering.

- **Near-camera / dense variant** — high count, full force chain (curl noise, vortex, wind, drag), GPU-friendly. Ground-level snow, dense ash near the player.
- **Far-camera / sparse variant** — lower count, simpler forces, CPU-friendly. Air-level snow at distance, sparse motes.
- **Optional low-cost variant** — simplified update (no curl noise, no vortex, single force), CPU-only. The lowest-tier emitter for low-spec platforms.

Always render only one of these at a time, never all — emitter scalability gating selects the right emitter per platform tier. Same particle data shape across all three; only the tuning and force-chain richness differs.

The system always renders one of the variants, never all three at once. Emitter-tier gating drives the choice.

---

## Optional richer behaviors

### Bug / butterfly attractors (creature-style drifters)

For drifters that should cluster around perch points or congregate in regions (fireflies near a campfire, butterflies near flower meshes), add `PointAttractionForce` toward the perch points. Force strength tunes how tightly the creatures cluster.

### Distance-field avoidance (GPU only)

For flying creature drifters (butterflies, fireflies, moths) that should avoid hitting geometry, use `AvoidDistanceFieldSurfaces_GPU`. This module is GPU-only and depends on the engine's distance-field generation being enabled — it won't work on platforms without that feature, so gate it accordingly.

These are advanced, GPU-only, high-tier additions. The CPU-only baseline emitter does not include them.

---

## Tuning surface (User Variables)

Most drift systems expose **nothing** — the configuration is bake-in. The system is dropped into the world or attached to the player, and gameplay doesn't reconfigure it.

When User Variables are exposed, typical entries:

- `Color Tint` (LinearColor) — for seasonal or themed reskins (autumn leaves, winter snow, spring pollen).
- `Spawn Density` (float) — designer-tunable density per region (more leaves in a forested area, fewer in a clearing).
- `Volume Size` (Vector3f) — designer-tunable bounding box for world-volume drifters.
- `Wind Strength` (float) — local wind multiplier overriding the world wind (a wind-shielded interior shouldn't pick up the storm wind from outside).

Game-specific context bools (UI / preview state, current game mode) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific.

---

## Variant family pattern

- **Drifter type** (snow vs leaves vs ash vs motes) — separate assets. The materials, motion tuning, and per-emitter recipes differ enough that one asset doesn't cover the range cleanly.
- **Themed reskins of one drifter type** (autumn leaves vs spring leaves, white snow vs ash) — same asset, drive `Color Tint` and Material Instance overrides; share the asset.
- **Player-attached vs world-volume** — usually different assets. The architectural differences (kill volume, spawn-shape source, follow-player vs static) are big enough to warrant separation.
- **Scalability tiers** — handled inside one asset via the two-or-three-emitter split, not as separate assets.

---

## Guidance

)NGSKILL")
		TEXT(R"NGSKILL(- **Always include `WindForce`** in the update force chain. Ambient drift is *defined by* wind response. If the project's wind data interface doesn't exist yet, set up a placeholder so the module slot is reserved.
- **Always include `MaintainInCameraParticleScale`** on long-lived sprite drifters. Scale instability as the camera moves is the most common bug in this class — without the module, drifters appear to shrink or grow as the camera passes through them.
- **`Drag` is mandatory.** `GravityForce` is reduced (low values for fluttering fall) or absent (for upward-floating motes / fireflies / embers). Don't use the standard ~980 cm/s² gravity — that produces free-fall, not weightless drift.
- **For tumbling flat objects (leaves, paper), use `AerodynamicDrag`** rather than (or in addition to) `Drag` — it accounts for orientation and gives the wobbling fall. See the Sprite Tumbling skill for the full tumbling pipeline.
- **`SpriteRotationRate` per particle (random) is mandatory** for any tumbling object — without it, tumbling cards read as static rather than tumbling.
- **`KillParticlesInVolume` is the cleanup mechanism for player-attached drifters.** Set the kill volume slightly larger than the spawn volume so drifters die just past the perception bound.
- **For terrain / world-mesh / skeletal-mesh spawning, sample stock mesh-sampling modules** rather than hand-rolling a position from the player transform (unless the system is explicitly player-attached). Verify the source mesh asset (static or skeletal) has **"Support Uniformly Distributed Sampling"** enabled for CPU sampling, plus **"Support GPU Uniformly Distributed Sampling"** on static meshes if the emitter is GPU sim — otherwise the sampling silently fails to produce particles. Memory cost on the asset is real; enable on sample-target meshes only.
- **Use the two-or-three-emitter scalability split** (Ground / Air / Low-cost) to encode cost reduction in the emitters, not in separate assets.
- **Always ship a CPU-only baseline emitter.** Ambient drift runs constantly and on every platform. GPU emitters are scalability-gated additions for richer-tier hardware.
- **Speeds: use the project's real-world scale reference** (see Niagara Reference — Real-World Scale). Snow falls 50–200 cm/s. Leaves drift 20–100 cm/s. Embers rise 100–300 cm/s. Don't guess.
- **For creature drifters (bugs, butterflies, fireflies)**, add `PointAttractionForce` for clustering and `AvoidDistanceFieldSurfaces_GPU` for keeping them off geometry. Both are GPU-only — gate the rich variant accordingly.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Sparks** — for the embers-rising case when the embers belong to a fire (use Fire's ember layer instead of Ambient Drift). When the embers are independent ambient drift (no fire), Ambient Drift is the right home.
- **Sprite Tumbling** — for the full tumbling pipeline used by leaves and paper drifters. The tumbling chain (`AerodynamicDrag` + `SolveForcesAndVelocity` + sprite-orientation pipeline) lives there.
- **Fire** — for embers attached to a fire body (Fire's ember layer is structurally a special case of ambient drift, anchored to the fire emitter rather than free-floating).
- **Niagara Performance and Optimization** — for the always-loaded budget concerns; ambient drift is one of the highest-frequency systems in a scene.
- **Niagara Material Sprite Card** — for the materials behind sprite-rendered drifters (snow flakes, dust motes, ash, mist; S1 Additive for hot embers, S2 Translucent for soft drifters).
- **Niagara Material Mesh Particle** — for the materials behind mesh-rendered drifters (butterflies, leaves, petals, snow chunks; M3 Masked / Alpha-tested two-sided for thin debris).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
