// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Beam.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Beam)

UNiagaraSkill_Beam::UNiagaraSkill_Beam()
{
	Description = TEXT("Guidance for authoring **Beam / Lightning** Niagara Systems — a connecting effect drawn between two points in the world: a source (gun barrel, hand, ability emitter) and an endpoint (hit location, target actor, fixed world position). Use this skill for tracer beams, lasers, energy lances, lightning bolts, magic bolts, tether abilities, scanner rays, healing beams, channeled energy beams, or any \"line drawn from A to B\" effect. Covers three distinct sub-patterns based on visual ambition: mesh-stretch (one mesh particle stretched between the two points — sharp tracers), multi-ribbon spline (chained ribbon particles along a curved path — heavy channeled beams), and discrete bolt (single mesh particle with random orientation — one-shot lightning strikes). Also covers the endpoint-flare companion-system pattern. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Beam / Lightning

## Purpose

Authoring guidance for connecting effects drawn between two world-space points. The class spans three sub-patterns that differ in geometric strategy:

- **Mesh stretch** — one mesh particle stretched between source and endpoint via per-tick orientation. Best for sharp beams: bullet tracers, laser bolts, energy lances. Cheapest and most stable; one particle.
- **Multi-ribbon spline** — chain of ribbon particles positioned along a curved path between source and endpoint. Best for thick beams with body and halo, channeled abilities, energy beams that arc.
- **Discrete bolt** — single mesh particle representing a bolt or arc, scaled and randomly oriented. Best for lightning strikes, magic bolts, brief connectors that flash and disappear.

Each sub-pattern maps to a different gameplay use; pick one up front rather than trying to author all three in one asset.

This skill is a guide. Recipes below reflect production patterns; deviate when the gameplay context warrants it.

---

## When this applies

- Bullet tracers and weapon-fire trails (sharp, brief, one frame or two).
- Laser beams, energy lances, plasma cutters.
- Lightning bolts (one-shot strike effects).
- Magic bolts, energy projectiles drawn as a line.
- Tether abilities (connecting two characters or a character and a target).
- Scanner rays, sensor beams.
- Channeled healing or damage beams (ability holds a beam between caster and target).
- Any "line drawn from A to B" connector.

If the effect is *trailing behind a moving point* rather than *connecting two distinct points* — that's an Attached Trail, not a Beam. If the effect is a *static beam between two anchors with no source-target gameplay* — sometimes a Beam still applies, sometimes the Attached Trail or a different recipe fits better.

---

## System-level shape

| Sub-pattern | Particle count | Renderer | Use |
|---|---|---|---|
| **Mesh stretch** | 1–3 mesh particles | Mesh, oriented head-to-tail | Sharp beams — tracers, lasers, energy lances |
| **Multi-ribbon spline** | One emitter, N parallel ribbons via partitioning | 4–6 ribbons stacked | Thick channeled beams, arcing energy beams |
| **Discrete bolt** | 1 mesh particle plus light burst | Mesh + Light | Lightning strikes, brief connectors |

All three sub-patterns are CPU sim by default. None justify GPU.

Beam lifetime is short:
- Mesh-stretch tracers: ~0.05–0.15 seconds (one or two frames).
- Multi-ribbon channeled beams: looped while the ability holds (Loop Behavior Infinite).
- Discrete bolts: ~0.1–0.3 seconds.

---

## Mesh stretch — the tracer beam

One mesh particle stretched and oriented along the source→endpoint vector. Fastest to author, cheapest to render, most stable.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Once for tracers; Loop Behavior Infinite for held lasers), `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle`, then a `SetParameters` write that sets `Particles.Position` to the source position and writes a `Particles.BeamEnd` Position-type attribute from a User Variable supplied per-frame by gameplay (e.g. `User.BeamEnd`). Optional `DynamicMaterialParameters` for per-particle initial material values that don't animate. |
| Particle Update | `ParticleState`, `UpdateMeshOrientation` with the **"Orient To Vector(s)" option** configured to orient the mesh's forward axis along the source→endpoint vector (computed from `Particles.Position` and `Particles.BeamEnd`), `ScaleMeshSize` for length pulse, `DynamicMaterialParameters` (for time-based animation of material parameters), `ScaleColor` |
| Renderers | 2–3× Mesh — typically a stretched cylinder + a wider halo + an additive core. Each Mesh renderer carries its own Material Instance for layering. |

**Don't try to compute the rotation in HLSL.** `UpdateMeshOrientation`'s "Orient To Vector(s)" option is the stock answer for this case.

For tracers that follow a moving target, expose `BeamEnd` (Position type) as a User Variable so the gameplay layer can update it per-frame; the beam tracks the moving endpoint without re-spawning.

---

## Multi-ribbon spline — the heavy beam

Chain of ribbon particles positioned along a curved path between source and endpoint. Multiple parallel ribbons (body + halo + core) stack to give the beam visual weight and energy. Used for channeled abilities, energy beams that arc, and any thick beam that needs to read as more than a single line.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite for held beams), N stacked `SpawnBurst_Instantaneous` modules — each spawns one parallel ribbon's worth of particles, offset slightly so the ribbons render side-by-side |
| Particle Spawn | `PartitionParticles` — assigns each particle to a "track" so the ribbon renderer chains them in stable order. `InitializeParticle` for color, size, lifetime |
| Particle Update | `ParticleState`, a per-tick **position write** that places each particle along a curved path between source and endpoint (see "Spline positioning" below), `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 4–6× Ribbon — paired body / halo / core variants. Each renderer has its own Material Instance for layering. |

### Spline positioning — the LWC consideration

The recipe needs each particle's `Particles.Position` (a Position-type attribute) written per tick to a point along a curved path between the source and the endpoint, parametrized by the particle's `NormalizedAge` or a partition index.

**`Particles.Position` is a Large World Coordinate (LWC) Position-type attribute. Vector-type Dynamic Inputs (such as `VectorFromCurve`) cannot be assigned directly to it** — Position types require LWC compliance, Vectors do not. A direct `VectorFromCurve → Particles.Position` write is invalid.

)NGSKILL")
		TEXT(R"NGSKILL(Portable approach: compute the path point as a Position-typed value plus a Vector-typed offset where the curve drives the offset, not the Position. For a straight beam, the parametrized path is `source + t * (endpoint - source)` where `t` ranges along the partition or normalized-age. For a curved beam (arcing energy), add a perpendicular offset whose magnitude is curve-driven. The Position-typed source attribute handles LWC; the Vector-typed offset comes from a curve evaluation.

The exact Niagara wiring depends on how the project exposes Position-type writes. Don't write a single `VectorFromCurve → Particles.Position` mapping; that's invalid against the type system.

---

## Discrete bolt — one-shot lightning

A single mesh particle representing a lightning bolt or arc. Used for lightning-strike events, magic bolts, brief connectors that flash once and disappear. Reusable across many strike events as a building block.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Once), `SpawnBurst_Instantaneous` (count 1 per strike) |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (small randomized position within the strike volume), `InitialMeshOrientation` (random Z-rotation for variety per strike) |
| Particle Update | `ParticleState`, `ScaleMeshSize` driven by curve, `DynamicMaterialParameters` (animates material noise / distortion), `ScaleColor` |
| Renderers | 1–2× Mesh (the bolt mesh, often a custom asymmetric mesh with a lightning-distortion material) + companion single-particle Light emitter for the flash |

The randomized `InitialMeshOrientation` per strike means the same asset spawned ten times produces ten visually distinct bolts — a cheap source of variety without authoring per-strike assets.

---

## Endpoint-flare companion system

Beams that "hit" something almost always spawn a small companion system at the endpoint location. **The endpoint flare is a separate asset**, not an emitter inside the beam asset. Spawned by the gameplay layer at the hit location at the same time the beam fires.

Typical contents — a 4-emitter set:

- **Initial flash + light** — single-burst hero flash and short-lived hero light at the moment the beam hits.
- **Sustain glow** — looped emitter that keeps a soft glow at the hit point while the beam holds (only present on channeled beams).
- **Radial ring** — a sprite ring that expands briefly outward from the hit point.
- **Terminal pop** — small one-shot pop when the beam ends.

All `CameraOffset` plus `DynamicMaterialParameters` driven, no solver. Use `HitNormal` (Vector3) as a User Variable so the endpoint flare can align to the hit surface.

The endpoint flare's full recipe is similar to a small impact's hero-flash plus light — see the Impact skill's hero flash + light recipe as a starting point and trim to the four roles above.

---

## Tuning surface (User Variables)

- **`BeamEnd`** (Position type / NiagaraPosition) — the world endpoint of the beam, set by the gameplay layer per-frame. The defining variable for any non-discrete beam; without it, mesh-stretch and multi-ribbon beams have no second point.
- **`Color`** (LinearColor) — beam tint.
- **`Width`** / **`Intensity`** (float) — drives material parameters for thickness and brightness.
- **`HitNormal`** (Vector3f) — used by the endpoint-flare companion to align to the hit surface (not used directly by the beam itself).

For multi-ribbon spline beams, also expose:

- **`ArcAmount`** (float) — drives the perpendicular offset magnitude for arcing energy beams. Zero produces a straight beam.

For discrete bolts:

- Typically no User Variables — the strike is fully self-contained; gameplay just spawns the asset at a world location.

---

## Variant family pattern

- **Sub-pattern is an architectural choice, not a variant axis.** Don't try to gate mesh-stretch vs multi-ribbon vs discrete-bolt inside one asset. Pick the architecture, ship.
- **Themed reskins** (different damage types: fire-tinted laser, ice-tinted laser, electricity-tinted laser) — same asset, drive `Color` and `Width` User Variables; reskin via Material Instance overrides on the renderer materials.
- **Tracer vs held laser vs channeled beam** — same mesh-stretch architecture but different lifecycles. The lifecycle difference is small enough to gate via lifetime / Loop Behavior on a User Variable. Or ship as siblings if the visuals diverge.
- **Sharp tracer vs thick channeled beam** — different sub-patterns, ship as separate assets.

---

## Guidance

)NGSKILL")
		TEXT(R"NGSKILL(- **Pick the sub-pattern up front.** Mesh stretch for sharp tracers; multi-ribbon spline for thick channeled beams; discrete bolt for lightning strikes. Don't author all three in one asset.
- **For mesh-stretch beams, expose `BeamEnd` as a User Variable** so gameplay can update it per-frame. The beam tracks the moving endpoint without re-spawning.
- **Use `UpdateMeshOrientation` with the "Orient To Vector(s)" option** for source→endpoint rotation on mesh-stretch beams. Don't try to compute the rotation in HLSL.
- **For multi-ribbon beams, parallel ribbons require `PartitionParticles`** to keep their indices stable. Without partitioning, ribbons mix and look chaotic.
- **For multi-ribbon spline positioning, respect LWC.** Don't drive `Particles.Position` directly from a Vector-typed curve Dynamic Input; compute the path as a Position-typed source plus a Vector-typed curve offset.
- **The endpoint flare is a separate asset**, not an emitter inside the beam asset. Spawn it from the gameplay layer at the hit location at the same time the beam fires.
- **Beam lifetimes are short.** Mesh-stretch tracers: 0.05–0.15 sec (one or two frames). Multi-ribbon channeled beams: looped while the ability holds. Discrete bolts: 0.1–0.3 sec.
- **Each renderer carries its own Material Instance for layering** — don't put 3 ribbons on one material; differentiate via the renderer list with three Ribbon renderers, each with its own material.
- **Discrete bolts use random `InitialMeshOrientation` per strike** for free variety across many spawns. The same asset spawned ten times produces ten visually distinct bolts.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Attached Trails** — for trails that *follow* a moving point rather than *connect* two distinct points.
- **Lead+Trail setup** — for the simulated-lead-particle architecture (different from Beam's source→endpoint architecture, but shares the multi-emitter layered mindset).
- **Impact** — for the endpoint-flare companion system pattern; the endpoint flare borrows heavily from the Impact hero-flash + light recipe.
- **Niagara Performance and Optimization** — for ribbon tessellation cost (multi-ribbon beams use multiple ribbon renderers, which can be expensive at scale).
- **Niagara Material Mesh Particle** — for the materials behind the mesh-stretch and discrete bolt sub-patterns (M1 Translucent Additive recipe).
- **Niagara Material Ribbon** — for the materials behind the multi-ribbon spline sub-pattern (R2 Beam recipe — animated noise / world-space displacement).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
