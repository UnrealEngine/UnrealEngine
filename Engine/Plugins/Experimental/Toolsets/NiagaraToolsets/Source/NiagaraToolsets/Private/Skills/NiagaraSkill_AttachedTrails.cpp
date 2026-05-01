// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_AttachedTrails.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_AttachedTrails)

UNiagaraSkill_AttachedTrails::UNiagaraSkill_AttachedTrails()
{
	Description = TEXT("Guidance for authoring **Attached Trails** — Niagara Systems whose trail follows an **external world actor** (a projectile, vehicle, animated bone-pair, or character-ability source) rather than a particle simulated inside Niagara. The Niagara System is attached to the moving thing or samples its sockets per-frame; trail particles spawn at the system's current world position each tick. Use this skill for weapon-swing trails (sword, axe, melee swipes — driven by anim-notify states), projectile trails (rocket, missile, grenade, throwable — system follows the projectile actor), vehicle wakes (skeletal-mesh socket sampling), character-ability streaks, and foot / shoe trails. Covers two architectural sub-patterns — animation-bound trails driven by anim notifies, and projectile / rig-attached trails driven by world translation or skeletal-mesh sampling — plus the paired-ribbon-renderer convention, ribbon-ID disambiguation for concurrent trails, and the standard tuning surface. **Distinct from the Lead+Trail setup skill**, which covers trails behind a lead particle simulated inside Niagara (orbital tendrils, magic spirals, lasso/whip arcs, computed-path effects). Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Attached Trails

## Purpose

Authoring guidance for trails that follow a moving point. The class covers two distinct architectures that share the lead-and-follow pattern:

- **Animation-bound trails** — driven by an anim-notify state on a skeletal animation. Used for weapon-swing trails (melee, axe), shoe trails, and similar character-animation-bound effects. Short-lived, tied to the swing window.
- **Projectile / rig-attached trails** — driven by world translation of a spawning actor (projectile) or by per-frame sampling of a skeletal-mesh socket (vehicle, character ability). Continuous while the parent moves.

Both architectures use ribbon as the geometric backbone, optionally with sprite/mesh decoration alongside. They differ in *how the ribbon's path is fed* — anim-notify socket pairs vs. world-translation/socket-sample.

This skill is a guide. Recipes below reflect production patterns; deviate when the gameplay context warrants it, but understand which rules are load-bearing.

---

## When this applies

- Weapon-swing trails (sword, axe, melee swipe).
- Projectile trails (rocket, missile, grenade, throwable, magic projectile).
- Vehicle wakes, exhaust trails.
- Character-ability streaks (dash trails, charged-attack trails).
- Shoe / foot trails, footstep streaks.
- Any "ribbon following a moving thing."

If the trail is *not anchored to a moving point* (e.g. a static energy beam between two anchors) — that's a Beam, not an Attached Trail. If the trail is *built from sampled prior positions of a simulated lead particle* (orbital tendril, projectile wake derived from a spline) — see the Lead+Trail setup skill for the architecture; this skill covers the world-attached cases.

---

## Two architectures, one skill

### Anim-bound trail (anim notify driven)

The ribbon's head/tail positions come from a pair of skeletal sockets read by an **anim-notify state** on the AnimSequence covering the swing. The notify pushes per-tick socket transforms into the spawned Niagara System; the ribbon emitter consumes those transforms via stock socket-sample modules and emits ribbon particles between the head and tail bones each tick.

Used for: weapon swings, shoe trails, animation-driven character effects.

Lifecycle: short — bounded by the swing window. Loop Behavior typically Once or Bounded.

### Projectile / rig-attached trail (translation driven)

The ribbon's path comes from the spawning actor's world translation (free projectile) or from per-frame `SocketLocation` / `SkeletalMeshLocation` sampling on a carrying mesh (vehicle, rig-attached). The Niagara System itself follows the projectile or stays attached to the rig.

Used for: rocket trails, missile trails, grenade trails, vehicle wakes, character dash/ability trails.

Lifecycle: continuous (`SpawnRate`-based) for as long as the parent is alive. Loop Behavior Infinite.

---

## System-level shape

**Anim-bound trail:**
- 2 emitters typical: ribbon spine + sprite decoration.
- System Update: `SystemState`, plus `SetParameters` for per-instance state (e.g. ribbon-ID offset, swing-section index).
- Lifecycle: Once or Bounded; emitter is alive only during the swing.

**Projectile / rig-attached trail:**
- 4 emitters lean (ribbon spine + body smoke + glow core + light), 7–10 for hero rocket / vehicle.
- All visible-trail emitters use `SpawnRate` (continuous). Single-pop layers (Light, initial flash) use `SpawnBurst_Instantaneous`.
- All CPU sim by default. The heaviest sprite billow may promote to GPU at High tier.

---

## Anim-bound trail recipe

The two-emitter recipe.

### Ribbon spine

The hero element. Anchored to the bone-pair head/tail positions read from the anim-notify socket sample.

| Block | Modules |
|---|---|
| Particle Spawn | `InitializeParticle`, plus the stock socket-sample modules that read the bone-pair head/tail from the anim-notify state |
| Particle Update | `ParticleState`, `SolveForcesAndVelocity`, `ScaleColor`, `ScaleRibbonWidth`, `DynamicMaterialParameters` |
| Renderers | 2× Ribbon (paired core + halo, see "Paired ribbon renderers" below) |

### Sprite decoration

Constant-density sprite particles spawning along the swing arc.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnPerUnit` (not `SpawnRate` — see below) |
| Particle Spawn | `InitializeParticle`, `SocketLocation` (anchored to the named bone or socket on the carrying mesh), `InheritVelocity` |
| Particle Update | `ParticleState`, `SolveForcesAndVelocity` |
| Renderers | 1× Sprite |

### Anim-notify wiring

Ribbon trails bound to skeletal animation are driven by the engine's anim-notify system, **not by a Niagara module**. The full wiring:

1. An **AnimNotifyState_Trail** (or equivalent stock anim-trail notify state) is placed on the AnimSequence covering the swing window. It identifies the Niagara System to spawn and the two sockets defining the head/tail of the ribbon segment.
2. The notify state pushes per-tick socket transforms into the spawned Niagara System.
3. The ribbon emitter consumes those transforms via stock socket-sample modules and emits ribbon particles between the head and tail bones each tick.

Treat the anim-notify state + socket pair + ribbon emitter as **one atomic recipe**. Don't try to drive the ribbon path from inside the Niagara stack.

---

## Projectile / rig-attached trail recipe

The canonical emitter set spans Baseline through High. Pick the layers your effect needs.

### Baseline emitters

#### Ribbon spine

The trail's geometric backbone.

)NGSKILL")
		TEXT(R"NGSKILL(| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle` (color and base width set here), optional `AddVelocity` for dispersion |
| Particle Update | `ParticleState`, optional `Drag` + `SolveForcesAndVelocity` for dispersion, `ScaleColor`, `ScaleRibbonWidth`. Optional `Vector Length` Dynamic Input on the width input for speed-driven width (read the lead's velocity, take its magnitude, drive width). |
| Renderers | 1–2× Ribbon (paired core + halo) |

#### Body smoke

The wide turbulent fan behind the ribbon spine. Sprite-rendered with a sub-UV flipbook smoke material.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Sphere), `AddVelocity` (mode: In Cone — for the wide fan behind the spawn point) |
| Particle Update | `ParticleState`, `Drag`, `GravityForce`, `CurlNoiseForce`, `SolveForcesAndVelocity`, `SpriteRotationRate`, `ScaleColor`, `ScaleSpriteSize`, `DynamicMaterialParameters` |
| Renderers | 1–2× Sprite |

#### Glow core

The bright thing the trail emanates from — the visible "source" sprite.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `CameraOffset` (keeps the core readable in front of the projectile mesh), optional `SubUVAnimation` for animated cores |
| Particle Update | `ParticleState`, `ScaleSpriteSize`, `ScaleColor` |
| Renderers | 1–2× Sprite |

#### Hero light

Single short-lived light particle for hero illumination during the trail's life.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (a single attached light particle, not looped) |
| Particle Spawn | `InitializeParticle` |
| Particle Update | `ParticleState` |
| Renderers | 1× Light |

The light-renderer rule from Niagara Renderers applies — one particle, low count, very short lifetime relative to the trail. Don't loop-spawn the light.

### Mid-tier emitters

#### Embers / sparks

Small bright dots accenting the trail.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, optional `AddVelocity`, optional `ShapeLocation` |
| Particle Update | `ParticleState`, `AccelerationForce`, `Drag`, `SolveForcesAndVelocity`, `ScaleSpriteSize`, `ScaleSpriteSizeBySpeed`, `ScaleColor` |
| Renderers | 1× Sprite |

See the Sparks skill for the spark recipe in detail.

#### Streaks / radial linework

Longer thin streaks reaching outward from the spawn point.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `AddVelocity` |
| Particle Update | `ParticleState`, `AccelerationForce`, `Drag`, `SolveForcesAndVelocity`, `ScaleSpriteSize` |
| Renderers | 1× Sprite |

#### Flame mesh (when the trail represents fire)

A 3D mesh layer for rocket exhaust, sword auras, and similar fire-feeling trails.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (pinned at the source) or `SpawnRate` |
| Particle Spawn | `InitializeParticle`, optional `SkeletalMeshLocation` for rig-bound |
| Particle Update | `ParticleState`, `ScaleColor`, `ScaleMeshSize`, `DynamicMaterialParameters` |
| Renderers | 1× Mesh |

The "flowing" texture-scroll appearance comes from a UV-pan inside the **material**, not from a Niagara module. Configure the scrolling speed and direction on the Material Instance.

#### Bright edge mesh

Animated edge or heat-haze ring on a mesh.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `InitialMeshOrientation` |
| Particle Update | `ParticleState`, `ScaleMeshSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1–2× Mesh |

Same texture-scroll approach as the flame mesh — handled in the material.

### High-tier emitters

#### Air-stream ribbon (vehicle wake secondary)

Secondary thin ribbon for vehicle wake; anchored to a different socket than the main spine.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `SkeletalMeshLocation` |
| Particle Update | `ParticleState`, `ScaleColor`, `ScaleRibbonWidth`. Use the `Vector Length` Dynamic Input on the width input for speed-driven width. |
| Renderers | 1× Ribbon |

#### Wind / cone vortex mesh

Speed-driven wind-cone mesh for high-velocity vehicle effects.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `SkeletalMeshLocation`, `InitialMeshOrientation` |
| Particle Update | `ParticleState` |
| Renderers | 1× Mesh |

---

## Paired ribbon renderers

Both anim-bound and projectile-attached trails ship **two ribbon renderers** on the trail emitter, not one. Both renderers consume the same particle data; the second is offset and bound to a different Material Instance to give the trail body and depth — typically an inner core + outer halo, or a primary ribbon + soft secondary. A single ribbon renderer reads visually thin in motion.

Differentiate the two via Material Instances on each renderer; the underlying particle stack and ribbon ID stay shared.

---

## Ribbon ID disambiguation (multi-trail rigs)

When a trail asset can be spawned multiple times concurrently on the same rig — mainhand and offhand weapons, twin-blade weapons, multi-exhaust vehicles — the ribbons must read their **Ribbon ID** from a per-instance value so they don't merge into one continuous ribbon. Drive each ribbon's Ribbon ID from a User Variable like a `RibbonIDOffset` int that gameplay supplies at spawn.

Without this, two concurrent mainhand/offhand swings produce one connected ribbon zigzagging between hands. The ID must come from outside the asset (set per-instance), not from a constant inside the stack.

---

## Free-projectile vs rig-attached sub-patterns

)NGSKILL")
		TEXT(R"NGSKILL(For projectile / rig-attached trails, the source-of-position differs:

- **Free projectile** (rocket, grenade, throwable): emitters use shape-relative spawn (`ShapeLocation`) and the system itself follows the projectile's translation. Ribbon spine emits at the system origin; body smoke fans out behind via initial cone velocity.
- **Rig-attached** (vehicle, character ability with bone-bound origin): emitters use `SkeletalMeshLocation` (or `SocketLocation`) to sample a specific bone on the carrying mesh per-spawn or per-frame. Multiple ribbons can be anchored to different bones (left and right vehicle exhausts). Adds the air-stream and wind layers.

**Rule:** for rig-attached trails, *every* emitter uses `SkeletalMeshLocation` or `SocketLocation` to anchor — never world space. Mixing world-space and bone-space emitters in the same trail desyncs visibly under fast motion.

---

## Tuning surface (User Variables)

**Anim-bound trails** typically expose:

- `RibbonIDOffset` (int32) — disambiguates concurrent trails on the same actor (mainhand vs offhand). Drive each ribbon's Ribbon ID from this offset so they don't merge.
- `SwingSectionIndex` (int32) — names the active animation phase (wind-up, strike, follow-through). The trail consumes this to vary color or density mid-swing without a separate asset per phase. Consume it in material parameters (color shift, alpha) rather than branching the stack.

**Projectile trails** typically expose nothing — they're driven purely by attachment. **Rig-attached trails** (vehicle wake) sometimes expose:

- A speed/throttle float to modulate width or intensity.
- A bool gating "boost mode" emitters on or off — runtime state-driven enable, not a scalability-tier flag.

**Reskinnable trails** (themed projectiles, weapon-class variants) expose:

- `Trail Color` (LinearColor) and/or `Trail Color Curve` (Color Curve Data Interface).
- `Trail Width Multiplier` (float).
- `Trail Lifetime Multiplier` (float).

Game-specific context bools (UI/preview state, current game mode) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific and not part of this general guidance.

---

## Variant family pattern

- **Mainhand vs offhand** (same asset, different `RibbonIDOffset` value supplied at spawn) — no emitter changes, just a per-instance variable.
- **Soft / dampened variants** — same emitter stack, different Material Instance on the ribbon renderers.
- **Themed reskins** (weapon-class, projectile-element) — drive the Trail Color, Curve, Width, and Lifetime User Variables from gameplay; share the asset.

For families where the structural recipe differs (rocket vs grenade vs vehicle), ship as separate independent assets.

---

## Guidance

- **Use `SpawnPerUnit` for sprite decoration on anim-bound trails**, never `SpawnRate`. Rate-based gives streaky-fast / sparse-slow behavior as swing speed varies; per-unit keeps density constant across speed.
- **Anchor anim-bound spawns at a `SocketLocation`** referencing the named socket on the carrying mesh — never at a fixed offset.
- **Two ribbon renderers per trail emitter.** A single ribbon reads too thin in motion; differentiate via Material Instances.
- **Ribbon ID is the multi-trail key.** If the system can be spawned multiple times concurrently on one rig, the ribbon must read its ID from a User Variable so the ribbons don't merge.
- **The anim-driver wiring is set up via stock AnimNotifyState** — not via a Niagara module. Treat the anim notify + socket pair + ribbon emitter as one atomic recipe.
- **Decoration sprites should `InheritVelocity`** from the swing rather than receiving fresh velocity. Keeps the decoration trailing naturally behind the ribbon.
- **Body smoke uses `AddVelocity` (mode: In Cone) from a `ShapeLocation` (Sphere) plus curl noise.** This produces the wide turbulent fan; constant-velocity smoke looks rigid.
- **`SpriteRotationRate` on smoke emitters is mandatory** — static smoke cards read as flat. Random rotation rate per particle.
- **For rig-attached trails, every emitter uses `SkeletalMeshLocation` or `SocketLocation`** to anchor — never world space. Mixing desyncs under fast motion.
- **The Light emitter spawns one particle on burst** — let its lifetime control the trail's hero illumination duration. Don't loop-spawn the light.
- **Texture-scroll on flame and edge mesh emitters happens in the material**, not via a Niagara module. Configure UV panning on the Material Instance.
- **Glow-core emitters use `CameraOffset`** to stay visible against the projectile mesh without z-fighting.
- **Speed-driven width** (ribbon, air-stream): use the `Vector Length` Dynamic Input on the width input. Read the lead's velocity, take its magnitude, drive the width.
- **For boost / speed states on vehicle trails**, gate secondary emitters (air-stream, wind) via runtime state rather than always-on. They're expensive and only matter under fast motion.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Lead+Trail setup** — the complementary skill for trails where the lead is a particle simulated inside Niagara (orbital tendrils, magic spirals, computed paths) rather than an external world actor. Different architecture; pick one based on whether the lead's trajectory comes from inside Niagara or from an outside actor.
- **Sparks** — for the embers / sparks layer in detail.
- **Niagara Performance and Optimization** — for ribbon tessellation and renderer-side cost.
- **Niagara Material Ribbon** — for the materials behind the ribbon spine and air-stream layers (R1 Trail recipe — gradient ramp).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
