// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Sparks.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Sparks)

UNiagaraSkill_Sparks::UNiagaraSkill_Sparks()
{
	Description = TEXT("Guidance for authoring a **Sparks** Niagara emitter — a high-count, fast-moving, gravity-affected sprite spray. Use whenever the request involves sparks of any kind: impact sparks, electrical arcs throwing off sparks, grinder/welder sparks, fireplace embers rising, vehicle exhaust sparks, projectile spark trails, ambient environmental sparks, or any \"small bright fast particles flying outward and falling.\" Covers the canonical sparks emitter recipe (location → velocity → forces → solver → speed-driven scaling), the CPU/GPU sim-target choice for scalability, common parent contexts (impact, explosion, ambient), and the signature `ScaleSpriteSizeBySpeed` rule that gives sparks their readable look. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Sparks

## Purpose

Authoring guidance for spark emitters. Sparks are small, bright, fast-moving sprite particles, gravity-affected, that fly outward from a source and shrink as they slow. They are most often a building-block emitter inside a larger system (an impact, explosion, projectile trail, fireplace, grinder) rather than a standalone asset, but the recipe is the same in either context.

This skill is a guide. The recipe below is the canonical one observed across production-quality spark emitters; deviations are fine, but the signature behaviors called out under Guidance are what make sparks read as sparks.

---

## When this applies

- Impact sparks (radial pop from a contact point).
- Explosion sparks (radial spray from the explosion origin).
- Continuous environmental sparks (grinder, welder, fireplace embers, vehicle exhaust, lava drips, sparking machinery).
- Projectile spark trails (sparks emitted along a moving lead — see also the Lead+Trail setup skill).
- Directional spark sprays (cone biased toward a supplied direction).

Sparks are *almost always* paired with other emitters as part of a layered system. A standalone sparks asset is rare; a standalone sparks *emitter inside another system* is the norm.

---

## System / emitter shape

- **One emitter is sufficient** in most cases. Standalone sparks → one emitter, one renderer, done. Sparks inside a parent system → one emitter contributed alongside flash, smoke, debris, etc.
- **Spawn pattern depends on context.** Spawn modules drive how particles enter the simulation; `EmitterState` (one per emitter) controls how long the emitter stays alive.
  - One-shot (impact, explosion) → `SpawnBurst_Instantaneous`, `EmitterState` Loop Behavior Once.
  - Continuous (grinder, ambient, fireplace) → `SpawnRate`, `EmitterState` Loop Behavior Infinite.
  - Burst-plus-tail (initial pop with a fading rate stream) → `SpawnBurst_Instantaneous` and `SpawnRate` together in the same Emitter Update stack. The single `EmitterState` Loop Behavior must be Infinite so the emitter outlives the burst; retire it via `bSelfDisableWhenLooping` plus a finite duration.
  - Sparks following a moving point → `SpawnPerUnit`, which keeps density stable across speed.
- **Sim Target: CPU is the safe baseline.** Promote to GPU only when concurrent count justifies it (typically >500 live particles). See the CPU + GPU pairing section below.

---

## Canonical sparks emitter recipe

The recipe is organized by stack block. Module ordering inside Particle Update follows the Niagara Authoring Rules invariant (force/velocity adders before `SolveForcesAndVelocity`; modulators after).

### Particle Spawn — location

Pick the spawn shape from the gameplay context. All are stock `ShapeLocation` configurations (Sphere / Box / Cylinder / Plane / Torus) or specialized stock locations.

| Source | Module | Shape config |
|---|---|---|
| Radial impact / explosion pop | `ShapeLocation` | Sphere |
| Directed spray (vent, exhaust) | `ShapeLocation` | Cone or thin Cylinder, oriented to the spray axis |
| Vertical column (chimney, fireplace) | `ShapeLocation` | Cylinder, vertical axis |
| Grinder edge / weld bead | `ShapeLocation` | Plane (the contact area) |
| Anchored to a rig | `SocketLocation` | n/a |

### Particle Spawn — initial velocity

Use the stock `AddVelocity` module. It has a velocity-mode option that selects between three behaviors; pick the one that matches the gameplay context.

| `AddVelocity` mode | When to use |
|---|---|
| **From Point** | Radial outward from a source point. The most common spark velocity for impacts and explosions — set the source to the impact / explosion origin. |
| **In Cone** | Directed spray with angular spread. Use when the sparks have a primary direction (vent, weapon muzzle, weld torch). |
| **Linear** | Constant direction, no spread. Rare for sparks — usually too uniform to read as a spray; reach for In Cone with a small angle instead. |

### Particle Spawn — initial forces (optional)

For sparks that need an immediate non-uniform bias rather than waiting for update-stage forces to take effect:

- `CurlNoiseForce` — applied once at spawn, biases each particle's trajectory immediately. Pairs with another `CurlNoiseForce` in update if the sparks should be advected continuously.
- `ApplyInitialForces` — runs the spawn-stage force evaluation. Place after the spawn-stage force adders.

### Particle Update — forces (before the solver)

These are the forces that give sparks their signature motion. `GravityForce` and `Drag` are essentially always present.

- `GravityForce` — sparks fall.
- `Drag` — sparks slow as they travel through air. Without drag, sparks shoot in straight lines forever and read as fake.
- `CurlNoiseForce` *(optional)* — turbulence. Use for advected sparks (windborne embers, smoke-borne sparks).
- `AccelerationForce` *(optional)* — for upward-rising sparks like fireplace embers, an upward acceleration counters gravity and produces the slow-rise look.
- `Collision` *(optional)* — sparks bouncing off geometry. Adds a lot of character. Works on both CPU and GPU sim targets; the module exposes sim-target-specific options and switches between them with sensible defaults. See Niagara Authoring Rules — Collision Module (including the Partial Depth setting required when the renderer's material is opaque). **Place `Collision` directly before `SolveForcesAndVelocity`** — last among the forces — not earlier in the forces block.

### Particle Update — the solver

- `SolveForcesAndVelocity` — the integrator. Used once on any emitter that has force or velocity adders, placed after the last adder and before the first modulator. Uniqueness and ordering rules are covered in Niagara Authoring Rules — Script Stack Ordering.

### Particle Update — modulators (after the solver)

These shape the appearance over the particle's lifetime. They don't change physics; they read the post-solve state.

)NGSKILL")
		TEXT(R"NGSKILL(- `ScaleSpriteSize` — overall size curve over lifetime.
- **`ScaleSpriteSizeBySpeed`** — sparks shrink as they slow down. **This is the signature spark look.** Without it, sparks look like cheap dots.
- `ScaleColor` — fade out toward end of life; often paired with a hot-to-cool color shift.
- `DynamicMaterialParameters` *(when used)* — drives per-particle material parameters over lifetime (e.g. animated hue offset, intensity decay). The material-dependency rule (writes are silently ignored if the material doesn't declare matching Dynamic Parameter nodes) is covered in Niagara Renderers — Dynamic Material Parameters; verify the renderer's material before reaching for this module.
- `MaintainInCameraParticleScale` *(optional)* — keeps sparks readable at distance by scaling them to maintain a minimum screen-space size.

### Renderer

- 1× Sprite. Material is typically a small, hot-colored additive card. Cutout texture is recommended for performance — sparks have a lot of empty alpha around the bright core.
- **Set `Alignment` to Velocity Aligned** and drive the **Y** component of `Particles.SpriteSize` from speed via `ScaleSpriteSizeBySpeed`. This is the load-bearing pairing that gives sparks their streak-on-fast-motion read; without Velocity Aligned the speed-driven scale makes no visual sense. X can be left flat or tuned independently for width variation. See Niagara Renderers — `ScaleSpriteSizeBySpeed` Pairing Rule.

---

## CPU + GPU pairing (high-tier scalability)

When the asset must look richer on capable hardware, the production pattern is to pair a CPU sparks emitter with a GPU sparks emitter inside the same system, gated by scalability tier:

- **CPU sparks emitter** — Baseline tier. Lower count, runs everywhere (including platforms without compute-shader support). Camera-near focus.
- **GPU sparks emitter** — High tier. Higher count, longer-throw spray, often with `CurlNoiseForce` at spawn for advection. Carries the volume of the spray.

Both emitters share the same spawn shape and direction so the result reads as one larger spray that gracefully degrades to a smaller CPU-only spray on lower tiers. Do not ship a GPU-only sparks emitter for any system that must run on platforms without compute support.

---

## Tuning surface (User Variables)

Sparks rarely expose their own User Variables. They typically inherit from the parent system (impact, explosion) or are tuned via Material Instance overrides on the spark sprite material.

When sparks are a standalone or semi-standalone asset, exposing the following as User Variables is reasonable:

- `Intensity` (float) — global multiplier on spawn rate / initial velocity.
- `Color` (LinearColor) — when the sparks need to tint by gameplay context (faction, surface). Even then, prefer a Material Instance per-context over a runtime float.

Avoid exposing per-emitter physics floats (gravity scale, drag coefficient) — those are authoring-time decisions, not designer tuning.

---

## Common parent contexts

How sparks fit into the systems that call them:

| Parent | Spark role |
|---|---|
| Impact | One of the four canonical passes; radial from the contact point. See the Impact skill. |
| Explosion | Radial spray from explosion origin; longer lifetime than impact sparks because the explosion itself is sustained. |
| Projectile trail | Sparks emitted along the projectile via `SpawnPerUnit` from a lead emitter. See the Lead+Trail setup skill. |
| Ambient environmental | Continuous low-count `SpawnRate`; often with `AccelerationForce` (rising embers) or `CurlNoiseForce` (windblown swirl). |
| Grinder / welder | Continuous burst from a small spawn shape, directed cone, often paired with `Collision` for floor-bounce. |

---

## Guidance

These are the patterns that hold across production-quality spark emitters. Treat them as defaults; deviate with intent.

- **`Drag` + `GravityForce` + `ScaleSpriteSizeBySpeed` are the signature spark trio.** Drop any one of them and the sparks stop reading as sparks. The shrink-on-slowdown behavior from `ScaleSpriteSizeBySpeed` is the single most identifiable cue.
- **For radial impact-style sparks, use `ShapeLocation` (Sphere) with `AddVelocity` set to From Point** (source = the impact origin). For directed sprays, use `ShapeLocation` configured as a cone (or a thin cylinder) with `AddVelocity` set to In Cone. Don't reach for `AddVelocity` set to Linear for omnidirectional sparks — it produces a uniform marching pattern that doesn't read as a spray; use a small-angle In Cone or From Point instead.
- **Pair `CurlNoiseForce` at spawn (one-shot directional bias) with `CurlNoiseForce` in update (continuous turbulence)** for advected sparks like windborne embers. They serve different roles — the spawn one biases initial trajectory, the update one perturbs continuously.
- **Promote to GPU only at High tier and only when count justifies it.** CPU sparks at low/medium counts are simpler, debuggable, and ship everywhere.
- **For ambient continuous sparks, use `SpawnRate`. For one-shot bursts, `SpawnBurst_Instantaneous`. For sparks following a moving point, `SpawnPerUnit`.** Don't use `SpawnRate` for trails — density goes wrong with speed.
- **Cutout textures on the sprite material are essentially mandatory** for spark sprites. The hot core is small relative to the bounding box; without cutouts, overdraw is wasted on empty alpha.
- **Lifetime ceiling when integrated into a burst:** spark particle lifetime <50% of the parent burst's readable beat. Otherwise sparks overhang the effect.
- **Module ordering matters.** Forces in update run before `SolveForcesAndVelocity`; modulators (`ScaleSpriteSize`, `ScaleSpriteSizeBySpeed`, `ScaleColor`) run after. Reordering is invisible at the schema level and breaks motion silently.

---

## Related topics

)NGSKILL")
		TEXT(R"NGSKILL(- **Niagara Fundamentals** — assumed loaded.
- **Impact** — sparks are one of the four canonical impact passes.
- **Lead+Trail setup** — for sparks that follow a moving lead particle (projectile trails).
- **Niagara Performance and Optimization** — for the CPU/GPU choice in detail and renderer-side optimizations (cutouts, distance culling).
- **Niagara Material Sprite Card** — for the additive sprite-card master that drives the spark sprite (S1 — Additive recipe).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
