// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Fire.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Fire)

UNiagaraSkill_Fire::UNiagaraSkill_Fire()
{
	Description = TEXT("Guidance for authoring **Fire** Niagara Systems — looped, upward-rising flames built from stacked sprite layers with ember sparks, smoke, and a Light emitter. Use this skill for environmental flames (campfire, fireplace, torch, candle, brazier), character-attached fire (on-fire status visual, sword-on-fire aura, magic flame ability), looped large flames (lava bubbles, hearth fire, prop fires), and event-driven flame bursts and fireballs (one-shot ability casts, ignition events, themed magical detonations). Covers the canonical looped-fire emitter set, the upward-acceleration + wind + curl-noise motion signature, the SubUV flipbook fire-body convention, and the flame-burst variant pattern (which uses Explosion architecture with fire-themed materials). Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Fire

## Purpose

Authoring guidance for fire effects. The class spans two intent-driven sub-classes that share most of the architecture:

- **Looped fire** — campfire, fireplace, torch, candle, character on fire, sword-on-fire aura, lava bubbles. Loop Behavior Infinite, continuous spawn, persistent until externally stopped.
- **Flame burst / fireball event** — one-shot ignition events, magic ability casts, themed detonations. Loop Behavior Once, `SpawnBurst_Instantaneous`. Architecturally closer to a fire-themed Explosion than to looped fire.

Both share the visual signature: stacked SubUV flipbook fire-body sprites, upward acceleration, wind and curl-noise turbulence, ember and smoke layers, and a single hero light. They differ in lifecycle (continuous vs one-shot) and in some of the support layers.

This skill is a guide. Recipes below reflect production patterns; deviate when the gameplay context warrants it.

---

## When this applies

- Environmental flames — campfire, fireplace, torch, candle, brazier, lava patches, hearth fires.
- Character-attached fire — on-fire status visual, sword-on-fire aura, magic flame ability bound to a hand, hair-on-fire, body-burning effect.
- Prop fires — burning wreckage, flaming barrel, smoldering object.
- Flame burst events — magical fire-cast detonations, ignition, fire-elemental ability releases.
- Fireball weapons — projectile fireballs (use Fire's flame-body recipe attached to the projectile via the Attached Trails projectile pattern).

If the request is for a sustained explosion with a smoke body — that's an Explosion, not a Fire. If the request is for a trail of fire behind a moving object (rocket exhaust, flaming projectile wake) — that's an Attached Trail with a fire-themed flame layer; see the Attached Trails skill.

---

## System-level shape

**Looped fire:**
- 4–7 emitters typical.
- All visible body emitters: `SpawnRate` continuous.
- Light emitter: `SpawnBurst_Instantaneous` count 1 with `EmitterState` Loop Behavior Infinite (one particle, looped — re-bursts at the same position each loop).
- All CPU sim baseline. High-count ember sprays may promote to GPU at High tier.

**Flame burst:**
- 5–7 emitters following Explosion architecture (intro flash, hero core, body smoke, debris, light), with fire-themed materials in place of generic explosion textures.
- All visible emitters: `SpawnBurst_Instantaneous`, often layered (2–3 stacked bursts at slightly different times for layered punch).
- Loop Behavior Once.

---

## The fire motion signature

Three forces, applied in update on every fire-body and ember emitter, give fire its readable upward-rising motion:

- **`AccelerationForce` upward** — the rising. Without this, fire doesn't rise. Tune values: 200–800 cm/s² for tall flames; 50–200 cm/s² for hearth/candle/small fires.
- **`WindForce`** — leans the flame correctly with world wind. If world wind isn't available in the project, wire the input to a neutral Data Interface rather than leaving it absent — flames that ignore wind read as static and disconnected from the world.
- **`CurlNoiseForce`** — turbulence. Gives the flame its irregular dancing shape. Without it, fire flickers as straight columns.

These three together are the load-bearing forces. Drag is sometimes added but is not part of the signature; gravity is **not** used (fire rises against gravity, so gravity-zero is implicit — `AccelerationForce` upward replaces it).

The flipbook component:

- **SubUV-flipbook materials are the fire body's substance.** The flame texture is animated (`SubImageSize` on the renderer matches the flipbook grid, `SubUVAnimation` module in Particle Update drives the animation). Both are mandatory — missing either gives a flat or static look.
- **Stack at least two fire-body sprite emitters** with different flipbook timings, scales, and shapes. Single-layer fire reads flat; layered fire reads dimensional.

---

## Looped fire recipe

The canonical multi-emitter looped fire. Mix and match based on richness; minimum is body + body-secondary + embers + smoke + light.

### Fire body — main flame layer

The hero animated SubUV sprite layer.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite), `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere for hearth fires, Cone or Cylinder for directed flames like a torch), optional `AddVelocity` (small upward bias) |
| Particle Update | `ParticleState`, `AccelerationForce` (upward), `CurlNoiseForce`, `WindForce`, `SolveForcesAndVelocity`, `SpriteRotationRate`, `SubUVAnimation` (drives the flipbook), `ScaleSpriteSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite (additive blend, fire-flipbook material) |

### Fire body — secondary layer

Same recipe with a different shape, different flipbook timing, and a different material instance (lower / hotter / wider). Stacked behind or in front of the main body for dimensionality.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite), `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (different shape from main), optional `AddVelocity` |
| Particle Update | Same module list as main body, with different tuning values |
| Renderers | 1× Sprite (different fire material) |

### Embers / rising sparks

Small bright dots flying outward and upward from the fire base. The signature spark trio (`Drag` + `AccelerationForce` upward + `ScaleSpriteSizeBySpeed`) gives them their readable rise-and-fade behavior.

)NGSKILL")
		TEXT(R"NGSKILL(| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite), `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere — the fire base), `AddVelocity` (mode: From Point — radial outward and slightly upward) |
| Particle Update | `ParticleState`, `AccelerationForce` (upward — counters gravity for the slow-rise look), `Drag`, `CurlNoiseForce`, `WindForce`, `SolveForcesAndVelocity`, `ScaleSpriteSizeBySpeed` (signature spark behavior), `ScaleColor`, optional `MaintainInCameraParticleScale` for distance read |
| Renderers | 1× Sprite (small additive ember card) |

See the Sparks skill for the spark recipe in detail. Embers in fire are sparks with `AccelerationForce` upward replacing the standard `GravityForce` downward.

### Smoke (rising column)

The slow-rising smoke above the fire. Sub-UV flipbook smoke material (sprite-rendered, no `Collision` per the smoke-is-sprite rule from Niagara Renderers).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite), `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere, narrower than the fire body), `AddVelocity` (gentle upward) |
| Particle Update | `ParticleState`, `AccelerationForce` (upward, lower than embers — smoke rises slowly), `Drag`, `CurlNoiseForce`, `WindForce`, `SolveForcesAndVelocity`, `SpriteRotationRate`, `SubUVAnimation` (animated smoke flipbook), `ScaleSpriteSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite (smoke flipbook material) |

### Hero light

Single short-lived particle providing illumination on nearby surfaces. Re-bursts each loop iteration, regardless of the fire's overall lifecycle.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite), `SpawnBurst_Instantaneous` (count 1, looped) |
| Particle Spawn | `InitializeParticle`, `Light Attributes` (sets initial Color, Radius, Falloff Exponent from User Variables), optional `SystemLocation` |
| Particle Update | `ParticleState`, optional `Light Attributes` (drives time-varying radius / color over `Particles.NormalizedAge`) |
| Renderers | 1× Light |

The light's color, radius, and falloff are authored via the stock **`Light Attributes`** module (per Niagara Renderers — Light renderer attributes), driven from User-tunable `Intensity`, `Color`, and `Radius` variables. The Light renderer does not use a material, so `DynamicMaterialParameters` has no effect here.

GPU-expensive at scale. Tag Mid or High tier; rely on the sprite fire body for Baseline.

### Wide flare / corona

The bright halo around the flame (sometimes a one-shot at fire start, sometimes loop-spawned for sustained fires).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState` (Loop Behavior Infinite), `SpawnBurst_Instantaneous` for one-shot start halos, `SpawnRate` for sustained halos |
| Particle Spawn | `InitializeParticle`, optional `CameraOffset`, `DynamicMaterialParameters` (for per-particle flare-color initialization) |
| Particle Update | `ParticleState`, `ScaleColor` |
| Renderers | 1× Sprite + optional 1× Light |

---

## CPU + GPU pairing (high-tier scalability)

When fire needs to read richer on capable hardware, ship a **CPU-only baseline** and a **GPU-enhanced** variant of the fire body emitter in the same system, gated by scalability tier:

- **CPU fire body** — Baseline tier. Sprite-rendered flame body, lower particle count, runs everywhere including platforms without compute-shader support. The minimum readable fire.
- **GPU fire body + embers** — High tier. Higher count, adds the ember spawn pass, often with `CurlNoiseForce` for advected motion. Carries the volumetric richness and the detail.

Both emitters share the same spawn shape and motion signature so the result degrades gracefully to a CPU-only flame body on lower tiers. **Don't ship GPU-only fire** for any system that has to run on a platform without compute support — the fire would be invisible there.

---

## Flame burst event variant

For one-shot fire events — magic fire-cast detonations, ignitions, themed fire-elemental ability releases — the architecture is **structurally a fire-themed Explosion**, not a looped fire with a one-shot lifecycle. Don't try to convert a looped fire to a burst by switching Loop Behavior; re-author with the burst recipe.

The flame burst recipe maps onto the Explosion canonical layered set (see the Explosion skill) with fire-themed materials substituting the generic explosion textures:

- **Intro flash** → fire-tinted hero card mesh with a fire flash texture.
- **Hero core glow** → large SubUV flame fireball — scales rapidly via `ScaleSpriteSize` on a SubUV flipbook flame material.
- **Wide flash mesh** → wider fire halo card.
- **Hero light** → fire-colored light, single-particle, brief lifetime.
- **Body smoke** → fire-themed smoke flipbook (orange/black smoke).
- **Streaks / spike streaks** → radial sprite streaks (gravity + drag, 0.5–1.0 sec lifetime) for explosive expansion read.
- **Flame licks** → mid-size fire sprite cards anchored to a `ShapeLocation`, modulated by `DynamicMaterialParameters` and `SubUVAnimation` — the visible "flame fingers" reaching out from the burst.
- **Corona burst** → paired sprite + light flash at t=0.
- **Dark background card** — a dim, large card behind everything, gives the flame mass to read against (counter-intuitive but important — flames need contrast to read).

For the full layered set with module recipes, see the Explosion skill. For the fire-specific look, swap materials and add the flame-licks and dark-background layers.

**Layer 2–3 `SpawnBurst_Instantaneous` modules at slightly different times** (e.g. t=0, t=0.05, t=0.12) on the body emitters for staggered expansion. A single instantaneous burst reads as a flat pop; staggered expansion reads as the flame "blooming."

---

## Tuning surface (User Variables)

)NGSKILL")
		TEXT(R"NGSKILL(- **`Fire Color`** (LinearColor) — themed reskin (blue magic flame, green plague fire, red default fire).
- **`Wind Strength`** (float) — local override of world wind for this specific fire (a torch in a wind-shielded room can have its own wind value).
- **`Intensity`** (float) — multiplier driving material parameters across all emitters via `DynamicMaterialParameters`. Drives both visual intensity and light brightness.
- **`Wind Direction`** (Vector3f) *(optional)* — when the world wind direction isn't already supplied by the engine and the flame needs explicit wind axis control.

For character-attached fires, additional context bools may be needed (e.g. a body-part-hidden bool that disables limb fire when an actor's body part is hidden). Their names are project-specific.

For burst variants, also expose:

- **`Burst Scale`** (float) — overall scale of the burst.
- **`Burst Duration`** (float) — how long the flame body persists.

Game-specific context variables (UI / preview state, current game mode) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific.

---

## Variant family pattern

- **Size** (small candle, hearth fire, large bonfire, hero campfire) — usually separate assets. The acceleration values, spawn rates, and per-emitter scales differ enough that one parameter doesn't cover the range cleanly.
- **Theme** (default fire, magic blue flame, plague green flame, demon purple flame) — same asset, drive the `Fire Color` User Variable from gameplay; reskin via Material Instances on the renderer materials.
- **Attached vs environmental** — different assets. Attached fires use `SocketLocation` on every emitter (anchored to bones); environmental fires use static-position emitters. The structural difference is enough to warrant separate assets.
- **Looped fire vs flame burst** — separate assets, different recipes. Don't try to gate the lifecycle inside one asset.

---

## Guidance

- **Stack at least two fire-body sprite emitters** with different SubUV flipbook timings and materials. Single-layer fire reads flat; layered fire reads dimensional.
- **`AccelerationForce` upward is the signature module.** Without it, fire doesn't rise. Use 200–800 cm/s² for tall flames, 50–200 for hearth or candle.
- **Always pair fire body emitters with `WindForce`** so the flame leans with world wind. If wind isn't available in the project, wire the input to a neutral Data Interface rather than leaving it absent — wind-less fires read as disconnected from the world.
- **`CurlNoiseForce` gives the flame its dancing shape.** Without it, fire flickers as straight columns.
- **Smoke is sprite-rendered, no `Collision`** — same rule as everywhere else.
- **The Light emitter spawns one particle on burst** (count 1) with `EmitterState` Loop Behavior Infinite — re-bursts each loop, regardless of the fire's overall lifecycle. Don't loop-spawn the light at high rate.
- **Embers use `AccelerationForce` upward, not `GravityForce`** — they're rising sparks. The signature spark trio (`Drag` + acceleration + `ScaleSpriteSizeBySpeed`) still applies; the difference is the acceleration is up, not down. See the Sparks skill.
- **Environmental fires need both Smoke and Embers.** Embers rise short and fast; smoke rises long and slow. Each serves a different visual purpose; one alone is incomplete.
- **For character-attached fire, every emitter uses `SocketLocation`** in Particle Update (per the Character Status Effects pattern) so the flame tracks the moving rig live. Use multiple sockets for limb fire, one per limb or partitioned via `PartitionParticles`.
- **Burst variants follow Explosion architecture, not looped-fire architecture.** Don't switch Loop Behavior on a looped fire and call it a burst — re-author from the Explosion recipe with fire-themed materials. See the flame-burst section above.
- **For flame bursts, layer 2–3 `SpawnBurst_Instantaneous` modules at slightly different times** rather than one large burst — staggered expansion reads as more dynamic.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Explosion** — for the flame-burst variant architecture; flame bursts are fire-themed explosions structurally.
- **Sparks** — for the embers / rising sparks layer in detail.
- **Character Status Effects** — for the on-fire status visual when fire is attached to a character (uses the looped fire body pattern + the per-bone partitioning convention).
- **Attached Trails** — for projectile fire trails (rocket exhaust, flaming arrow); the fire-body recipe is reused as a layer alongside the Attached Trails machinery.
- **Niagara Material Sprite Card** — for the materials behind the SubUV flipbook fire body, ember sparks, smoke column, and wide flare layers (S1 Additive for fire body / embers / flares, S2 Translucent for smoke).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
