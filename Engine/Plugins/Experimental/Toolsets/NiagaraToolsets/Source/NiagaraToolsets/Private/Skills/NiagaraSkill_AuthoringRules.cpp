// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_AuthoringRules.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_AuthoringRules)

UNiagaraSkill_AuthoringRules::UNiagaraSkill_AuthoringRules()
{
	Description = TEXT("Universal authoring rules for Niagara — practical do / don't conventions, script-stack module ordering, sim-target choice and module compatibility, lifecycle patterns, the canonical universal modules (Initialize Particle, Collision, Random Values), and User Variable conventions. Load alongside Niagara Fundamentals for any Niagara authoring or modification task. Pure read-only inspection or work limited to System Properties / User Variables can skip it.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Authoring Rules

## CRITICAL — Master Material Authority

**Master Materials (`M_*`) are lead-owned. STOP and ASK before creating or modifying any master material.** Routine authoring on instances (`MI_*`) is the normal path. Full rule and procedure: see Niagara Material Fundamentals — Master Material Authority.

---

## General Authoring Rules

- **NEVER use Niagara scripts whose Library Visibility is Hidden or Unexposed.** The `FindNiagaraScripts` visibilities filter is the search-layer enforcement of this rule (see Niagara Toolset Info).
- **Use only the exposed version when a script has multiple versions.**
- **Check a script's description and input tooltips before using it** — they carry context the body doesn't.
- **When examining a module asset, also check its properties** — defaults, gates, and edit-conditions on the asset itself can change how the module behaves in a stack.
- **Prefer Dynamic Inputs over HLSL** for data transformation. Reach for HLSL only when no Dynamic Input fits.
- **Particles only move if velocity is added or forces are applied.** A static emitter with no `AddVelocity` and no force modules will spawn particles that sit at their spawn position and fade — that's the expected behavior, not a bug.

---

## Sim Target — CPU vs GPU

A single System can mix CPU and GPU emitters freely.

- **CPU** — low-count, hero, lifecycle-managed, ribbons, mesh chunks, lights, gameplay-event-driven. Required for platforms without compute shaders.
- **GPU** — high-count noise-driven sprite sprays. Won't run without compute support.

**Readable-baseline rule:** if shipping to platforms without compute, every emitter that contributes to the *minimum readable look* must be CPU. GPU emitters are scalability-gated additions, not the readable baseline.

### Module compatibility — GPU-only and Both

Most modules run on both sim targets, but some are GPU-only.

- **GPU-only modules** — modules that depend on GPU-only data interfaces (distance-field sampling, GPU noise volumes, certain mesh-sampling paths). These often carry the **`_GPU` suffix** in the module name (e.g. `AvoidDistanceFieldSurfaces_GPU`) — use the suffix as a quick discoverability signal before consulting the schema.
- **Both targets, with caveats** — `Collision`, sampling modules, and `HLSL Expressions` (must compile on both VMs — see Niagara HLSL).

The schema is canonical for any specific module — check it when uncertain.

**Failure mode.** Placing a module on the wrong sim target produces a **stack compile error** visible both in the Niagara editor UI and in the log. Read the error to confirm which module is incompatible; the message names the offender. The emitter will not run until the incompatibility is resolved (move the module, switch the emitter's sim target, or substitute a compatible module).

**Authoring rule.** When a module is required for the look but is single-target, that requirement constrains the emitter's sim target choice. Don't try to route around the constraint with HLSL or scratch-pad logic — pick the matching sim target, or substitute a compatible module if the cross-target equivalent exists.

---

## Script Stack Ordering

| Script | Order |
|---|---|
| **System Update** | `SystemState` is module #1. Optional `SetParameters` modules follow to publish system-wide constants. |
| **System Spawn** | Empty by default. Use only for one-shot system-level initialization. |
| **Emitter Update** | `EmitterState` first (lifecycle, loop behavior, scalability). Then spawn modules: `SpawnBurst_Instantaneous`, `SpawnRate`, `SpawnPerUnit`, `SpawnParticlesFromOtherEmitter`. Spawn modules stack; `EmitterState` is unique. |
| **Particle Spawn** | `InitializeParticle` first. Then a *location* (`ShapeLocation`, `SocketLocation`, `SystemLocation`). Then *velocity adders* (`AddVelocity` modes Linear / From Point / In Cone, plus `InheritVelocity`). Then *force initializers* (`ApplyInitialForces`, one-shot `CurlNoiseForce`). `DynamicMaterialParameters` is also valid here when the value should be set once per-particle and stay fixed for the particle's life (per-particle randomization, per-particle tint that doesn't animate). |
| **Particle Update** | `ParticleState` first. Then forces (`GravityForce`, `Drag`, `CurlNoiseForce`, `AccelerationForce`). Then `Collision` (when used) — placed **directly before** `SolveForcesAndVelocity`. Then `SolveForcesAndVelocity` — exactly once. After: modulators (`ScaleSpriteSize`, `ScaleSpriteSizeBySpeed`, `ScaleMeshSize`, `ScaleColor`, `SpriteRotationRate`, `UpdateMeshOrientation`, `DynamicMaterialParameters` for time-based animation, `ScaleRibbonWidth`, `SubUVAnimation`, `KillParticles`). The same emitter can have `DynamicMaterialParameters` in both Spawn and Update — Spawn for initial per-particle setup, Update for animation. |

**Rule:** force/velocity adders run *before* `SolveForcesAndVelocity`; modulators run *after*. Reordering breaks motion silently.

**`SolveForcesAndVelocity` uniqueness.** At most one per emitter. Multiple force adders feed into the one Solve. Emitters with no forces (e.g. a flash that just fades) don't include it at all.

**Single-instance modules:** `SystemState`, `EmitterState`, `ParticleState`, `InitializeParticle`, `SolveForcesAndVelocity`. Spawn modules are stackable.

---

## Lifecycle — one-shot, continuous, bounded

`EmitterState` Loop Behavior:

| Pattern | Loop Behavior | Use for |
|---|---|---|
| **One-shot** | Once + `bSelfDisableWhenLooping` true | Impacts, explosions, deploys, bursts. The runtime only knows it's a one-shot if the asset says so — otherwise it leaks instances. |
| **Continuous looped** | Infinite | Trails, idles, status auras, ambient. |
| **Bounded looped** | N loops | Fixed-duration status, one-shot-with-tail. |

---

## Initialize Particle

)NGSKILL")
		TEXT(R"NGSKILL(The primary initialization module on most emitters. Exposes a wide range of initial-state inputs (color, sprite size, mesh size, mass, lifetime), many gated behind mode enums or edit-condition bools.

**Configure initial values here first** — query the full parameter list (including hidden options) and prefer setting attributes on this module rather than adding a separate Set / Initialize module. Do not add a `Set Color` module if Initialize Particle exposes a Color input; same for sprite size, mesh size, mass, lifetime.

**Hue Shift:** has no effect on a neutral (white) base color. Set base color to **RED (1, 0, 0)** for hue shift to work.

---

## Collision Module

Works on **both CPU and GPU**. The module exposes sim-target-specific options and ships with sensible defaults that switch based on the emitter's `SimTarget`. Authoring `Collision` on a GPU emitter is valid.

**Opaque-material caveat.** Niagara collision is depth-based on GPU. With opaque-material renderers, the opaque pixels themselves can interfere with the depth read — particles miss real geometry or pop on their own pixels. The fix is the **Partial Depth** option, which restricts the read to scene depth excluding the particles' own contribution.

**Rule:** when adding `Collision` to an emitter whose renderer material is opaque, set Partial Depth.

---

## Random Values

For "spawn between 10 and 20" / "live for 1–3 seconds": don't pick a number yourself, configure Niagara's randomness so the runtime value falls in the requested range. In preference order:

1. **Random Min/Max on the relevant module.** Many modules expose paired min/max inputs (often gated behind a mode enum). Check first.
2. **Random Dynamic Input** — `Random Range Float`, `Random Range Vector`. Use when the module doesn't expose min/max.

A request for "10 to 20" means "configure the randomness," not "pick one for me."

---

## User Variables — Context vs Art-tuning

| Role | Type | Examples |
|---|---|---|
| **Context** (read by effect, set by gameplay/UI) | bool, int32, Vector3f | game state flags, surface ID, direction normal, ribbon ID, animation section |
| **Art tuning** (read by effect, set by downstream artist) | LinearColor, float, ColorCurve Data Interface, Vector3f | global color, global scale, smoke color, color-over-lifetime curve, intensity, noise scale |

**Rule:** cosmetic-tier templates expose only Context; downstream reskins are done via Material Instances, not float tuning. Gameplay-tier (explosions, abilities) expose both.

For systems with many emitters consuming the same master color/intensity/scale, publish via a System Spawn `SetParameters` module so a single User Variable change reskins the whole asset.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
