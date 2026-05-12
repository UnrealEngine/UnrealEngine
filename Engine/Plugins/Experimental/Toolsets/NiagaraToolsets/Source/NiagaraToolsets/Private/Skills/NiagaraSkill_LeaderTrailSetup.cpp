// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_LeaderTrailSetup.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_LeaderTrailSetup)

UNiagaraSkill_LeaderTrailSetup::UNiagaraSkill_LeaderTrailSetup()
{
	Description = TEXT("Defines the two-emitter architecture for Niagara effects where trail particles follow a **lead particle simulated inside Niagara** — i.e. the lead's path is computed by particle simulation (RotateAroundPoint, velocity, forces, curve-following) inside a dedicated invisible lead emitter, and trail particles spawn from the lead's per-tick position via SpawnParticlesFromOtherEmitter / SampleParticlesFromOtherEmitter. Use this skill for orbital tendrils, magic spiral trails, lasso or whip arcs, computed-path projectile wakes, or any effect where the lead's trajectory is computed by particle simulation rather than read from an external world actor. Covers the lead+trail emitter pair, Attribute Reader binding, renderer configuration per trail type (ribbon, sprite, mesh, mixed), and frame-0 origin-artifact prevention. **Distinct from the Attached Trails skill**, which covers trails behind external world actors (system attached to a projectile, vehicle / character socket sampling, anim-notify-driven weapon swings).");
	Instructions = TEXT(R"NGSKILL(
# Niagara Lead + Trail Setup

## Purpose

Defines the correct Niagara architecture for any effect where trail particles follow a moving lead particle. This covers ribbon trails, sprite trails, mesh debris trails, projectile wakes, orbital tendrils, or any effect described as "a trail that follows a point."

The correct approach always requires **two emitters** when the trail spawns from a simulated lead particle's position.

> **Exception:** A single emitter with a ribbon renderer attached to a moving actor produces a simple trail without a second emitter. This skill targets the more complex case where a lead particle defines the path and trail particles are spawned from it.

---

## Core Architecture: Two Emitters

Both emitters must use the **same Sim Target**. CPU is more stable for ribbons. Default to CPU unless particle counts justify GPU.

### Emitter 1 — Lead Particle

Long-lived (or looping) particles that defines the path. They are **never rendered directly** — their sole purpose is to provide position data for the trail emitter to sample.

**Properties:**
1. *(Optional, multi ribbon trails)* **Requires Persistent IDs** : `True` - Necessary for ribbon IDs to be transfered to trail particles.

**Emitter Update:**
1. **EmitterState** — modern lifecycle module. Do NOT use the deprecated `EmitterLifeCycle`.
2. **SpawnBurst_Instantaneous** — Spawn Count: The total number of trails required. Default to `1` if not specified.

**Particle Spawn:**
1. **InitializeParticle** — unified initialization module.
   - Lifetime: long enough to cover the desired trail length. Mental model: trail-particle lifetime × number of visible trail segments.
   - Position Mode: suit the effect (Simulation Position with offset, linked to an emitter attribute, etc.).
   - If the system uses a ribbon trail: leave Ribbon Width Mode, Ribbon Facing Mode, Ribbon Twist Mode all `Unset` — this emitter does not render.

**Particle Update:**
1. **ParticleState** — kills the particle when its lifetime elapses.
2. Movement/position logic for the specific effect (RotateAroundPoint, velocity, forces, etc.). This is where the lead particle's path is defined.

---

### Emitter 2 — Trail

Continuously spawns short-lived particles at the lead particle's current position. These particles form the visible trail via whichever renderer the effect requires.

**Emitter Update:**
1. **EmitterState**
2. **SpawnParticlesFromOtherEmitter**
   - Attribute Reader binding: set `EmitterBinding.bindingMode` to `"Other"` and `EmitterBinding.emitterName` to the **exact** name of the lead emitter (case-sensitive). Mismatched names = no trail particles.
   - Spawn Rate: tune for trail density (e.g. 50–100 for ribbons; lower for sprite/mesh trails where overlap is acceptable).
   - Calculate Spawn Rate Per Particle: `true`
   - Spawning Enabled: `true`
   - Minimum Age Spawn Threshold: ~`0.333` — prevents spawning on the lead's first frame, which causes an artifact spike at the system origin.
   - Maximum Age Spawn Threshold: `1.0`

**Particle Spawn:**
1. **InitializeParticle**
   - Lifetime: short (e.g. 0.5–2.0 s). Shorter = tighter/shorter trail.
   - Position Mode: `Simulation Position` (overridden by SampleParticlesFromOtherEmitter below).
   - **Ribbon trails:** set Ribbon Width Mode to `Direct Set` with a base width. Leave other ribbon modes `Unset` unless required.
   - **Sprite trails:** set Sprite Size Mode. Consider enabling Sub-UV if using a flipbook.
   - **Mesh trails:** set Mesh to the desired static mesh. Scale as needed.
2. **SampleParticlesFromOtherEmitter**
   - Emitter Sampling Mode: `Sequential`
   - Position Sampling: `Apply to Attribute` — copies the lead particle's world position onto each new trail particle.
   - *(Optional, ribbon trails)* Particle ID Sampling: `Apply Sampled ID as Ribbon ID` - ensures multiple ribbons are separate and follow a single leader.
   - All other sampling modes (Velocity, Color, Age, Lifetime, etc.): `Disabled` unless the effect needs them. Enabling Velocity sampling is useful for sprite/mesh trails that should inherit the lead's momentum.

**Particle Update:**
1. **ParticleState**
2. **SolveForcesAndVelocity** — required dependency when using SampleParticlesFromOtherEmitter or any force module. Place after all force modules.
3. *(Optional, ribbon trails)* **ScaleRibbonWidth** — taper the ribbon over the trail particle's lifetime. Drive `Ribbon Width Scale` with a FloatFromCurve Dynamic Input linked to `Particles.NormalizedAge`. A linear (0,1)→(1,0) curve produces a clean taper to zero at the tail.
4. *(Optional, sprite/mesh trails)* **ScaleColor** / **ScaleSpriteSize** / **ScaleMeshSize** — fade or shrink trail particles over lifetime using the same FloatFromCurve approach for smooth falloff.

---

## Renderer Configuration

Only the **trail emitter** has an enabled renderer. The lead emitter should have no enabled renderers.

### Ribbon Trail
- **Ribbon Renderer** — FacingMode: `Screen`.
- Disable any leftover Sprite Renderer from templates.

### Sprite Trail
- **Sprite Renderer** — Alignment and Facing modes to taste. Sort Mode: `SortByAge` or `SortByDistance` for correct blending of overlapping translucent sprites.
- Consider enabling **Cutout Texture** on the sprite material to reduce overdraw.

### Mesh Trail
- **Mesh Renderer** — Enable **Per-Particle Frustum Culling** and **Distance Culling** for performance.
- Align mesh orientation to velocity if the trail needs directionality (bind Mesh Orientation to a normalized velocity vector).

### Mixed Trail
- Multiple renderers on the same trail emitter are valid. A ribbon + sprite combination (ribbon for the core, sprites for secondary sparks) is a common pattern. Shared simulation logic keeps overhead low.

---

## Bounds

)NGSKILL")
		TEXT(R"NGSKILL(- **Lead emitter:** Fixed bounds are acceptable since there is only one particle.
- **Trail emitter:** Dynamic bounds are acceptable since particle count varies. For high-performance scenarios, use Fixed bounds sized to the maximum expected trail extent.

---

## Critical Rules

1. **Two emitters for lead+trail.** A single emitter with a ribbon renderer renders every particle as one continuous ribbon — there is no way to separate "lead" from "trail." For sprite/mesh trails, a single emitter cannot sample its own particles' prior positions to spawn new particles at those locations.

2. **Attribute Reader binding must name the lead emitter exactly.** The `emitterName` string is case-sensitive. Mismatches silently produce zero trail particles.

3. **Use modern modules.** `EmitterState` (not the deprecated `EmitterLifeCycle`) and `InitializeParticle` (not the deprecated `InitializeRibbon`). The toolset only exposes the modern unified versions, so the unsuffixed names are correct.

4. **Minimum Age Spawn Threshold (~0.333) on SpawnParticlesFromOtherEmitter.** Without it, trail particles spawn at the system origin on frame 0 before the lead has moved, creating an artifact.

5. **Taper/fade modules belong in the trail emitter's Particle Update.** Use dedicated modules (ScaleRibbonWidth, ScaleColor, ScaleSpriteSize) with FloatFromCurve rather than HLSL expressions inside InitializeParticle for readability.

6. **Lead particle lifetime ≥ trail duration.** If the lead dies before trail particles expire, the trail vanishes prematurely.

7. **Same Sim Target.** The Attribute Reader requires both emitters share CPU or GPU simulation. Mixing targets causes the reader to fail silently.

8. **Trail parameters should be sampled from the leader** Parameters specified per trail/ribbon should be defined on the leader emitter and sampled on the trail emitter. Color is the perfect example.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Attached Trails** — the complementary skill for trails behind external world actors (projectiles, vehicle / character socket sampling, anim-notify-driven weapon swings). Different architecture; pick one based on whether the lead's trajectory comes from inside Niagara or from an outside actor.
- **Niagara Material Ribbon** — for the materials behind ribbon-rendered trail particles (R1 Trail or R2 Beam recipes depending on whether the trail body or spline-anchored beam look is wanted).
- **Niagara Material Sprite Card** — for the materials behind sprite-rendered trail particles when the trail uses sprites instead of (or alongside) ribbons.
- **Niagara Material Mesh Particle** — for the materials behind mesh-rendered trail particles when the trail uses mesh chunks (rare — typically additive M1 hero-core-style instances).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
