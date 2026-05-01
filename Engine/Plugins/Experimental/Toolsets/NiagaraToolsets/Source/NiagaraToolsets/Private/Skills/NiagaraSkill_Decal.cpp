// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Decal.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Decal)

UNiagaraSkill_Decal::UNiagaraSkill_Decal()
{
	Description = TEXT("**Niagara EMITTER authoring** for Decal effects — the particle-system side of a flat, surface-projected mark placed at a hit or footfall location. Covers spawn, lifetime, location, fade curves, the renderer choice (Niagara Decal renderer vs sprite-with-decal-material vs mesh-with-flat-decal-plane), the no-solver rule (decals don't move once placed), surface-variant patterns for footprints that need to differ by ground type, and the long-lifetime fade convention. Decals are most often a **single-emitter companion within a larger system** (an impact or footstep) rather than a standalone asset. Use whenever building or modifying the Niagara emitter for a bullet hole, scorch mark, footprint, blood splat, mud splatter, paint splatter, ability footprint indicator, ground-projected status marker, or any \"flat mark on a surface that fades over time\" effect. **For the master/instance MATERIAL side** (Deferred Decal domain rules, `DecalColor` / `Decal Lifetime Opacity` nodes, blend mode restrictions, the no-`Particle*`-nodes / no-`DynamicParameter` constraint) **see Niagara Material Decal — load both when authoring a decal effect end-to-end.** Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Decal

## Purpose

Authoring guidance for surface-projected decals — flat marks left on world geometry by an impact, footstep, ability cast, or other gameplay event. Decals are static (they don't move once placed), long-lived (5–30 seconds typical, fading over time), and almost always a single-emitter companion within a larger composite system rather than a standalone asset.

This skill is a guide. Recipes below reflect production patterns; deviate when the gameplay context warrants it.

---

## When this applies

- Bullet holes, scorch marks, blast marks (impact decals).
- Footprints, mud splatters, paint marks (footstep decals).
- Blood splats, oil splats, splash marks (companion to impact or splash effects).
- Ability footprint indicators (the ground-decal that marks where an ability targets).
- Status decals (a wash of color projected on the ground under a buffed or debuffed actor).
- Any "flat mark on a surface that fades over time."

If the request is for a *3D mark with depth* — that's not a decal, that's a mesh. If the request is a *world-space ring or distortion that expands* — that's a Shockwave (see Explosion skill). Decals are flat, projected, static.

---

## System-level shape

- **Decal is almost always a single emitter within a larger composite system** (an Impact, footstep, splash, or ability effect). Standalone decal-only assets exist but are rare.
- One-shot decals (impact, footstep): `SpawnBurst_Instantaneous` count 1.
- Continuous decal under an actor (status floor decal): `SpawnRate` with a low rate, or a single particle re-bound to the actor's foot socket via `SkeletalMeshLocation` in update (the one-particle-forever pattern from Character Status Effects).
- All CPU sim. Decals don't justify GPU.

Decals are typically a layered pass within an Impact (see the Impact skill's surface-aware mesh debris pattern for an analogous layered-companion treatment) or a footstep system.

---

## Canonical decal emitter recipe

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Once for one-shot, Loop Behavior Infinite for sustained), `SpawnBurst_Instantaneous` (count 1) for one-shot, or `SpawnRate` for sustained |
| Particle Spawn | `InitializeParticle` (long lifetime — decals fade slowly, 5–30 sec typical), one of `CameraOffset` (for camera-aligned sprite decals), `SkeletalMeshLocation` (actor-attached), `SystemLocation` (decal at the system origin), or just letting the system origin set the position. `InitialMeshOrientation` when using a mesh decal and the orientation should match the surface normal — the orientation comes from the supplied `HitNormal` or surface-sample data |
| Particle Update | `ParticleState`, `DynamicMaterialParameters` (animates the fade — typically a material parameter drives alpha over `Particles.NormalizedAge`), `ScaleColor` (alpha curve). Optional `SpriteFacingAndAlignment` for sprite-vs-mesh control. **No solver** — decals don't move once placed |
| Renderer | See "Three renderer choices" below |

The defining no-solver rule: **decals don't have force or velocity adders, no `SolveForcesAndVelocity`, no `GravityForce`, no `Drag`.** The position is set once at spawn from the hit location and never changes.

---

## Three renderer choices

Decals can be rendered in three ways. Pick based on the look you want and the project's renderer support.

> **Material companion:** for the canonical material recipes — including the Deferred Decal domain constraint set (no `Particle*` nodes, no `DynamicParameter`, restricted blend modes, `DecalColor` / `Decal Lifetime Opacity` node surface) — see **Niagara Material Decal**. Load it alongside this skill whenever the work touches the decal master or instance, not just the Niagara emitter.

### Niagara Decal renderer

The built-in Decal renderer projects a decal material onto world surfaces. Material handles the surface-projection math; Niagara provides position and orientation. Pair with the `Decal Attributes` module — see Niagara Renderers — Decal renderer attributes for the canonical pattern.

Use when: the project supports Niagara Decal renderers, the look is a true projected decal that wraps to surface contours, and performance budget allows.

### Sprite renderer with a decal-style material

A camera-aligned sprite card carrying a decal-style material — depth-based fade, surface projection handled inside the material's shader graph. The Niagara side provides position; the material does the projection.

Use when: the look should be a flat camera-aligned card; performance budget is tight; the project's decal-material toolkit handles the projection.

### Mesh renderer with a flat decal mesh

A flat-plane mesh oriented to the surface, with a decal material on the mesh. Niagara provides position via spawn and orientation via `InitialMeshOrientation` set from the supplied surface normal.

Use when: the decal needs to wrap to a known flat surface (footprint on ground, splat on a wall) and the project's mesh-decal authoring is preferred. Surface-variant patterns (footprint per ground type) typically use this approach because per-surface meshes are easy to author.

---

## Surface-variant decals (footprint per ground type)

For decals that differ by physical surface — mud footprint vs sand vs stone vs grass, blood splat vs water splat per impacted material — there are two approaches per the Niagara Renderers variant patterns. Pick based on whether the material differs per surface.

**Single Mesh renderer with a Meshes array** — when each surface variant uses its own pre-baked mesh asset that already carries its own material. One Mesh renderer with N entries in its Meshes array; set `Particles.MeshIndex` from the supplied surface ID. More efficient than multiple renderers. The Meshes-array material constraint applies (see Niagara Renderers — Mesh variant selection): the material comes from the mesh asset, not from a per-index Override.

)NGSKILL")
		TEXT(R"NGSKILL(**Multiple Mesh renderers with Visibility Tag** — when the material differs per surface and pre-baking on the mesh isn't viable. N Mesh renderers (one per surface type) in the renderer list; each renderer has its own Renderer Visibility Tag; set `Particles.VisibilityTag` from the supplied surface ID per the Niagara Renderers Visibility Tag mechanism. More flexible but more renderer-cost than the Meshes array.

For most footprint cases (mud-on-mud, sand-on-sand, stone-on-stone) the per-surface mesh + material is pre-authored as a unit, so the Meshes array approach is cheaper and recommended. Reach for Visibility Tag only when material differentiation can't be achieved at mesh-asset bake time.

---

## Tuning surface (User Variables)

- `PhysicalSurface` (int32) — for surface-variant decals; drives `Particles.MeshIndex` (or `Particles.VisibilityTag` if using the multi-renderer approach).
- `Color` / `Tint` (LinearColor) — for themed decals (different damage types, faction colors, ability themes).
- `Lifetime` (float) — long-tailed fade. Decals often outlive the parent effect by 5–30 seconds; expose this so designers can tune persistence per asset.
- `HitNormal` (Vector3f) — surface normal at the hit point, used to orient mesh decals to the impacted surface. Supplied by the gameplay layer's hit-result data.
- `HitLocation` (Position type) — when the decal asset is spawned at a different location than the hit, or when sub-particles need to know the precise hit point.

Game-specific context bools (UI / preview state, current game mode) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific.

---

## Variant family pattern

- **Same recipe, different surfaces** — handled inside one emitter via the Meshes array (or Visibility Tag), gated by `PhysicalSurface`. Don't ship N decal emitters or N decal assets for the surface-variant case.
- **Same recipe, different damage types** (scorch vs blood vs mud) — drive `Color` and Material Instance overrides; share the asset.
- **Different decal architectures** (Niagara Decal renderer vs sprite-with-decal-material vs mesh-with-decal-material) — pick one per asset; don't try to gate the renderer choice inside one asset.

---

## Guidance

- **Decals don't move.** No `SolveForcesAndVelocity`, no force modules, no velocity adders. The position is set once at spawn from the hit location and never changes. If the asset has any of those modules on the decal emitter, something is wrong.
- **Use a long lifetime** (5–30 seconds typical). Drive alpha fade via `DynamicMaterialParameters` mapped to `Particles.NormalizedAge` through a curve, not via short-lived particle expiry.
- **For surface variation, use the Meshes array + `Particles.MeshIndex`** when each surface mesh carries its own material (the typical case for footprints). Reach for the Visibility Tag + multi-renderer approach only when material differentiation can't be done at mesh-asset bake time.
- **Don't ship N decal emitters or N decal assets** to cover surface variants. One emitter, surface-driven via a User Variable.
- **Camera-aligned sprite decals must use a decal-style material** — the depth fade and surface-projection math live in the material's shader graph, not in Niagara.
- **For surface-projected mesh decals, orient via `InitialMeshOrientation`** set from the supplied surface normal (`HitNormal` User Variable). The orientation is set once at spawn and the decal stays on the surface.
- **Decals are typically companion emitters inside a larger impact, footstep, or ability system** — not standalone assets. Treat them as one layer in the parent system's emitter set.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Niagara Material Decal** — **the canonical material recipe and constraint set for Decal masters and instances.** Pairs directly with this skill — load both when authoring a Decal effect end-to-end. Covers the Deferred Decal domain rules (no `Particle*` nodes, no `DynamicParameter`, restricted blend modes, `DecalColor` / `Decal Lifetime Opacity` instead).
- **Impact** — decals are most often a companion emitter inside an Impact system; the Impact skill's surface-aware mesh debris pattern uses the same Meshes-array variant convention.
- **Niagara Performance and Optimization** — for the Niagara Decal renderer's runtime cost and scalability.
- **Character Status Effects** — for the looped status-floor-decal case (decal anchored under a buffed actor's feet via `SkeletalMeshLocation` in update).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
