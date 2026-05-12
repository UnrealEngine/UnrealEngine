// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Impact.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Impact)

UNiagaraSkill_Impact::UNiagaraSkill_Impact()
{
	Description = TEXT("Guidance for authoring an **Impact** Niagara System — a one-shot, layered burst emitted at the moment of contact between a tool, weapon, or projectile and a surface — including the **Splash / liquid-surface variant** for water, blood, oil, mud, or any liquid-impact case. Use whenever the request is for a bullet impact, melee strike, tool hit, projectile contact, surface chip, surface debris burst, water splash, splashdown, drip / liquid drop, or any analogous \"feedback effect at the point of contact\" — solid or liquid. Covers the canonical four-pass emitter set for solid impacts, the snap-to-surface splash variant for liquid impacts, the minimal drips sub-pattern, surface-aware mesh debris via renderer lists, and the User Variable tuning surface. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Impact

## Purpose

Authoring guidance for one-shot impact effects. An impact is what plays at the instant a weapon or projectile touches a surface — a flash, a spray of sparks, a puff of smoke or dust, and surface-appropriate debris. It is layered, short-lived, and surface-aware.

This skill is a guide. The recipe below is the pattern observed across production-quality impact assets; deviate when the gameplay context warrants it, but understand which rules are load-bearing before doing so.

---

## When this applies

- Bullet, projectile, or beam hitting world geometry or a character.
- Melee weapon or tool striking a surface (sword on shield, axe on stone, hammer on wood).
- Throwable contacting a surface.
- Footstep impact on a hard surface (small variant of the same recipe).
- **Liquid-surface impacts** — water splashes, splashdowns, projectile breaking the water surface, blood / oil / mud splashes (see the Splash variant section below).
- **Drips** — oil drops, blood drips, water leaking off a surface (see the Drips sub-pattern below).
- Any "feedback effect at the moment of contact."

If the effect is *continuous along motion* rather than a one-shot at contact — that's a Trail, not an Impact. If the effect is a sustained area expansion or includes an expanding ring layer — that's an Explosion (Shockwave is covered as a sub-pattern in the Explosion skill).

---

## System-level shape

- **Lifecycle is one-shot.** Every emitter has Loop Behavior set to Once. `SystemState` is the only System Update module unless system-level constants need to be published to multiple emitters via `SetParameters`.
- **All visible emitters fire via `SpawnBurst_Instantaneous`** in their Emitter Update, with `EmitterState` configured for one-shot (loop count 1, self-disable when looping complete).
- **Emitter count: 4 minimum, more for variant-rich assets.** A minimal impact ships the four canonical passes below. A variant-rich asset that has to cover multiple variants (default vs directional, plus any stylistic alternatives) in one place can reach 12–16 emitters.
- **Bound the concurrent live count for high-fire-rate impacts.** Bullet impacts, projectile hits, and other effects that fire dozens of times per second need significance / instance-count budgeting at the system level so overlapping live instances don't accumulate. Configure this on the system's scalability and significance settings (Effect Type, scalability platform set) rather than per-emitter.

---

## The canonical four passes

Every readable impact ships at minimum these four emitters. Each is an independent visual pass and tunes independently. Adding a fifth pass is reasonable; collapsing below four reads as flat at any distance.

### 1. Hero flash + light

The bright instantaneous pop at the contact point. Multi-card so it has body when viewed from any angle, plus a single Light particle for short-lived illumination on nearby surfaces.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere, small radius), `SpriteFacingAndAlignment` |
| Particle Update | `ParticleState`, `DynamicMaterialParameters` (no forces — the flash holds position and fades; `DynamicMaterialParameters` animates the material over the flash's short life) |
| Renderers | 3–4× Sprite (multi-card flash at varied rotations/scales) + 1× Light |

Tier: **Baseline.** Always runs.

### 2. Sparks (CPU)

Fast, fine, gravity-affected radial spray. CPU so it ships to every platform. See the Sparks skill for the spark recipe in detail.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere), `AddVelocity` (mode: From Point — source = impact origin, radial outward) |
| Particle Update | `ParticleState`, `GravityForce`, `Drag`, `SolveForcesAndVelocity`, `ScaleSpriteSize`, `ScaleSpriteSizeBySpeed`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite |

Tier: **Baseline.**

### 3. Smoke / dust puff

A short-lived soft puff that reads the displaced material. Camera-offset to keep it visible against the impacted mesh and avoid z-fighting.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `CameraOffset`, `ShapeLocation` (Sphere), `AddVelocity` (mode: Linear, gentle, slightly upward) |
| Particle Update | `ParticleState`, `SolveForcesAndVelocity`, `ScaleSpriteSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1–2× Sprite |

Tier: **Baseline.**

### 4. Surface-aware mesh debris

Chunky physical debris that responds to the surface struck — wood chips on wood, sparks-and-shavings on metal, dust-and-pebbles on stone, etc. This is where the surface-aware mesh-renderer-list pattern from Niagara Renderers does its work; the mechanism is described after the table.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, `AddVelocity` (mode: In Cone — axis = surface normal, spread tuned to the surface), `InitialMeshOrientation`, `AddRotationalVelocity`, `ApplyInitialForces` |
| Particle Update | `ParticleState`, `GravityForce`, `Collision`, `SolveForcesAndVelocity`, `ScaleMeshSize`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite (small dust kicked up alongside the debris) + 1× Mesh with N entries in its Meshes array (typical 6–9 — wood, metal, stone, dirt, glass, water, etc.) |

Tier: **Mid.** Skipped on lowest scalability.

In Particle Spawn, `Particles.MeshIndex` is set from the supplied surface ID (e.g. `User.PhysicalSurface`). The Mesh renderer's Meshes array contains one entry per surface variant; each particle renders with the mesh at its index. Each per-surface mesh asset must carry its own material directly — the Meshes array does not support per-index material overrides (see Niagara Renderers — Mesh variant selection). This is a per-particle attribute write at spawn time, not stack-level branching.

---

## Higher-tier emitters (optional)

)NGSKILL")
		TEXT(R"NGSKILL(Scalability-gated additions for richer hardware. The four canonical passes above provide the readable baseline; everything below is fidelity on top.

### Sparks (GPU)

Same recipe as the CPU sparks emitter, plus `CurlNoiseForce` at spawn for advection. Higher count, longer-throw spray. Pair with the CPU spark emitter for distance-LOD: CPU runs short-lived camera-near sparks, GPU runs the larger spray at distance.

Tier: **High.**

### Directional flare / sparks / streaks

For impacts where the hit has a clear direction (projectile angle, swing follow-through), add emitters that consume a `User.Direction` vector to bias velocity. The typical wiring is `AddVelocity` set to From Point with the source positioned along the supplied direction (so the spawned particles are pushed outward along that axis), or `AddVelocity` set to In Cone with the cone axis bound to the supplied direction. Tier-gated; runs at Baseline if directional impact is the gameplay default for the asset.

---

## Tuning surface (User Variables)

Impacts expose **context** variables, not aesthetic tuning. Visual reskins are done via Material Instance overrides on the renderer materials, not by tweaking floats on the Niagara stack.

Typical exposed variables:

- `PhysicalSurface` (int32) — surface ID supplied by the gameplay layer. Drives `Particles.MeshIndex` on the mesh-debris emitter (per the Meshes-array variant pattern in Niagara Renderers) and any material-parameter overrides on smoke/dust that should tint by surface.
- `Direction` (Vector3f) — only on directional-variant assets. Drives the source-point or cone-axis input on `AddVelocity` for the directional emitters.

Game-specific context bools (UI/preview state, current game mode, faction, and so on) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific and not part of this general guidance.

Do not expose:

- Color, intensity, scale floats. These are Material Instance overrides.
- Per-platform scalability flags. The scalability tier is set on the emitter properties, not as a User Variable.

---

## Water / liquid surface variant — Splash

When the impact happens on a water or liquid surface (character entering water, vehicle splashdown, projectile breaking the surface, or a more general splash like blood, oil, or mud), the canonical four passes don't read correctly. Water and liquid impacts have their own structural recipe:

- **Water mound / dome** — a flat hero mesh on the water plane that scales up and fades, simulating the displaced liquid.
- **Foam ripple** — a wide concentric ring mesh on the water plane, marking the impact's outer expansion.
- **Water drops** — chunky outward-flying sprite drops with gravity, drag, and a `PointForce` attractor toward the impact center to keep them clustered (without it, they fly straight and read as sparks). Use `KillParticlesInVolume` (or distance-from-origin kill) to despawn drops that fall outside the relevant volume — stray drops linger far past the splash and break the read.
- **Mist** — a long-tail (1–3 second) sub-UV sprite layer rising and dispersing. The mist is what reads after the drops have fallen.
- **Sub-UV splash card** — a single-burst flipbook splash sprite as the "hero pose."

Layer at minimum four of these (mound, ripple, drops, mist) for a readable splash. Single-emitter splashes look like dust puffs.

### Snap-to-surface constraint

The mound, foam ripple, and any other plane-locked passes must be constrained to the water plane each frame, not free-flying — otherwise splash domes float in space or sink below the water. The portable mechanism is a per-tick write of `Particles.Position.Z` to the supplied water plane Z value (via a `SetParameters` module reading from a User Variable like `WaterPlaneZ`), leaving X and Y free for the splash's outward motion. Expose `WaterPlaneZ` (or a `WaterPlaneOrigin` Vector3 plus `WaterPlaneNormal` Vector3 if the water plane can be non-horizontal) as a User Variable so gameplay can supply the surface position from its water sample.

### Drips sub-pattern (minimal)

For drips — oil drops, blood drips, water leaking off a surface — drop the four-pass recipe entirely. One sprite emitter with `SpawnRate` 5–25, short lifetime, small size, downward `AddVelocity` (or inherited from the source), `GravityForce` + `Drag` + `Collision` + `SolveForcesAndVelocity` + `ScaleSpriteSizeBySpeed` + `ScaleColor`. Optionally pair with a small impact-decal splat at the bottom. Don't over-engineer drips — they're sparks with a different material.

### Tuning surface for splash variants

Add to the Impact tuning surface:

- `WaterPlaneZ` (float) or `WaterPlaneOrigin` (Vector3) plus `WaterPlaneNormal` (Vector3) — the snap-to-surface constraint.
- `Splash Color` / `Tint` (LinearColor) — themed reskin (water vs blood vs mud vs honey). For non-water splashes, the same recipe applies; only the materials change. Don't fork the asset across liquid types — reskin via Material Instance overrides on a single splash asset.
- `Intensity Multiplier` (float) — for variable-strength splashes (gentle dip vs cannonball).

### Splash-specific guidance

- **Stack `SpawnBurst_Instantaneous` modules at slightly different times** (e.g. t=0, t=0.05, t=0.12) on the drops emitter. The staggered expansion gives the splash its "rolling" look rather than a single instantaneous burst.
- **Mist needs a long-tail lifetime** (1–3 seconds), much longer than the drops (0.3–0.8 seconds). The mist is what reads after the drops have fallen.
- **`PointForce` toward the impact center keeps drops clustered.** Without it, drops fly straight outward and the splash reads as a spark spray rather than a liquid event.

---

## Guidance

These are the patterns that hold across production-quality impact assets. Treat them as defaults; deviate when you have a reason.

)NGSKILL")
		TEXT(R"NGSKILL(- **Layer at least four visual passes** (flash + light, sparks, smoke, debris). A single-emitter impact reads as flat at any distance.
- **CPU sparks are the readable baseline; GPU sparks are an addition.** Pair them for LOD when shipping to mid/high. Never ship GPU-only sparks for an impact that has to work on a platform without compute.
- **The Light renderer goes on the hero flash emitter only.** Never on sparks, smoke, or debris.
- **Surface variation is per-particle mesh-index selection, not stack-level branching.** Set `Particles.MeshIndex` from the supplied surface ID at spawn time; the Mesh renderer's Meshes array provides the per-surface meshes. Setting the attribute in Particle Spawn is fine and expected — the rule is don't fork the module stack on surface (e.g. "if metal run this module, if wood run that"); use the `MeshIndex` attribute and a single Mesh renderer instead.
- **Context-driven variation is a User Variable bool, not a separate asset.** When the gameplay layer needs the same impact to read differently in a different context, expose a context variable and have the consumed material parameters and a few stack inputs key off it. Don't ship parallel assets for context-specific looks.
- **Don't expose color or intensity as User Variables.** Drive look from Material Instance overrides on the renderer materials.
- **Use `CameraOffset` on smoke and other camera-facing soft emitters** to keep them readable against the impacted mesh and avoid z-fighting.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Sparks** — the spark emitter recipe in detail; impacts use it as one of the four passes.
- **Explosion** — for sustained area expansions rather than instantaneous contact bursts; also covers the Shockwave expanding-ring sub-pattern.
- **Sprite Tumbling** — for the tumbling pipeline when an impact ejects lightweight tumbling debris (paper, petals, leaves struck on a tree / paper stack).
- **Niagara Material Sprite Card** — for the materials behind the hero flash, sparks sprite, and smoke / dust puff layers.
- **Niagara Material Mesh Particle** — for the materials behind the surface-aware mesh debris layer.
- **Niagara Material Decal** — for the optional ground decal stamp companion when the impact leaves a surface mark.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
