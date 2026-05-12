// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_CharacterStatusEffects.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_CharacterStatusEffects)

UNiagaraSkill_CharacterStatusEffects::UNiagaraSkill_CharacterStatusEffects()
{
	Description = TEXT("Guidance for authoring **Character Status Effects** — looped Niagara Systems where the actor (character, item, or world actor) IS the canvas, with auras, halos, glows, washes, and animated material breathing painted onto the actor itself. Covers three closely-related variants in one skill: Buff / Halo / Aura (positive or neutral looped state — looped aura on the caster during a channeled ability, looped glow on an interactable or important item, character buff glows, world-actor auras); Heal / Regen (positive feedback for healing, regeneration, shield restoration — instant pulse and over-time flavors); and Status Debuff (negative state visualization — burn, poison, freeze, bleed, infected — with actor-attached, area-effect, and camera-space sub-patterns). All three share the same core architecture: looped lifecycle, actor attachment via per-frame socket sampling, per-bone partitioning, one-particle-forever hero glows, and animated material parameters for breathing / pulsing. Use this skill for any \"looped glow on a character or world actor\" request, any healing feedback, or any negative status visualization. **For floating glyphs / icons / arrows / beacons placed near an actor or location** (where the marker IS the visual, not a glow on the actor — \"press X here\" prompts, objective markers, off-screen pointers) **see Niagara Indicator**. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Character Status Effects

## Purpose

Authoring guidance for looped, attached particle systems that visualize persistent state. The class spans three intent-driven variants that share architecture:

- **Buff / Halo / Aura** — neutral or positive looped state. Looped aura on the caster during a channeled ability, looped glow on an interactable or important item, character buff glows, world-actor auras.
- **Heal / Regen** — positive feedback for healing or restoration. Instant heal pulse, heal-over-time, channeled siphons.
- **Status Debuff** — negative looped state. Burn, poison, freeze, bleed, infected. Includes actor-attached, area-effect, and camera-space sub-patterns.

This skill is a guide. Recipes below reflect production patterns; deviate when the gameplay context warrants it, but understand which rules are load-bearing.

---

## When this applies

- Looped glow / halo / aura on a character or world actor (looped glow on an interactable item, channeled-ability aura on the caster, buff state).
- Healing or regeneration feedback on a character (instant pulse or sustained over-time).
- Shield restoration or channeled siphon effects.
- Negative status visualization on a character — on-fire, poisoned, frozen, bleeding, infected.
- Area-effect damage zones — poison cloud volumes, freeze zones, hazard fields.
- Camera-space status overlays — frozen lens, infected vignette, blood overlay.

If the effect is *one-shot at the moment of contact* — that's an Impact, not a Status Effect. If it's a *sustained area expansion at detonation* — that's an Explosion. If the visual is a *floating glyph, icon, or arrow* placed near an actor or location — where the marker IS the visual rather than a glow on the actor — that's an Indicator (see Niagara Indicator).

---

## Three variants, one skill

The variants share infrastructure but differ in visual intent and a few per-variant emitter recipes:

| Variant | Lifecycle | Distinguishing layers | Color / motion semantics |
|---|---|---|---|
| **Buff / Halo / Aura** | Loop Behavior Infinite | Core glow mesh + halo sprite + decoration sprites + optional decal projector | Warm or neutral; gentle pulse; subtle motion |
| **Heal / Regen** | Loop Behavior Infinite (over-time) or Loop Behavior Once (instant) | Per-bone decal wash + rising specs + multi-card flare + light | Warm / soft / upward; green or blue tint; never red |
| **Status Debuff** | Loop Behavior Infinite (sustained) | Per-bone status visual + colored light + optional area-effect cloud or camera-space overlay | Cold / sickly / threatening; status-specific palette |

The shared architecture (next section) is identical across all three. Skip to the variant-specific recipe further down once you've got the shared parts.

---

## Shared architecture

### Looped lifecycle

`EmitterState` Loop Behavior is **Infinite** on every visible emitter for buffs, sustained debuffs, and heal-over-time. Stop is driven externally — the gameplay layer destroys the component or sets a fade-out User Variable when the underlying state ends. **Don't use bounded N-loops or `bSelfDisableWhenLooping`** for sustained state visualizations; they couple visual duration to loop count and you lose the ability to end mid-loop cleanly.

The exception is **instant heal pulse** — Loop Behavior Once with a brief lifetime (~1 second), one heroic burst.

### Actor attachment via `SkeletalMeshLocation` in Particle Update

The signature pattern across all three variants: place `SkeletalMeshLocation` (or `SocketLocation`) in the **Particle Update** script, not the Spawn script. Each tick, the module re-reads the bone or socket transform, anchoring the particle to the moving rig live. Without this, particles freeze in space at their spawn position while the character keeps walking.

For non-character world actors (loot chests, doors, props), use `SocketLocation` referencing a named socket on the carrying mesh.

### Per-bone partitioning via `PartitionParticles`

For multi-bone visualizations (on-fire flames on every limb, poison puffs on torso/arms/legs, per-bone heal wash), use `PartitionParticles` to pre-allocate one particle per bone slot. Then `SkeletalMeshLocation` indexed by partition ID scatters them across the rig. This keeps the bone-to-particle mapping consistent across LOD changes and avoids per-frame spawn overhead.

The pattern: spawn N particles once via `SpawnBurst_Instantaneous`, partition via `PartitionParticles`, and let `SkeletalMeshLocation` do the per-frame tracking.

### One-particle-forever pattern

For socket-anchored hero glows and lights: `SpawnBurst_Instantaneous` count 1 + `SocketLocation` in Particle Update + Loop Behavior Infinite = one particle that persists forever, re-reading its socket transform every tick. Used for the central hero glow on a buff, the hero light on a heal, the colored debuff light. **Don't loop-spawn at high rate** just to keep one particle alive — that's wasteful and flickers under interruption.

### Animated material parameters drive the breathing

The breathing / pulsing / sickly-throbbing motion in these effects almost always comes from animated **material parameters**, not from particle scale alone. `DynamicMaterialParameters` on every loop-driven mesh and sprite emitter, with values driven over normalized age via `InterpolateOverTime` or curve-based Dynamic Inputs. The material does the visual work; Niagara just feeds it the curve.

The material-side dependency rule from Niagara Renderers applies here especially — `DynamicMaterialParameters` writes are silent if the material doesn't declare matching `Dynamic Parameter` nodes. Verify the material wiring before suspecting Niagara.

---

## System-level shape

)NGSKILL")
		TEXT(R"NGSKILL(- 3–5 emitters typical for buffs and heals; 2–5 for debuffs (some camera-space variants are 2 emitters total).
- Most emitters CPU sim. High-count decoration sprites may promote to GPU at High tier.
- Lifecycle: as described in Shared Architecture above (Infinite for sustained; Once for instant heal pulse).
- Cleanup: external (component destroy or fade-out User Variable). Don't ship with `bSelfDisableWhenLooping` true for sustained state visualizations.

---

## Buff / Halo / Aura recipe

The looped body-attached pattern. 3–5 emitters depending on richness.

### Core glow / corona mesh

The central readable shape — a sphere, ring, or custom hero shape that defines the aura's silhouette. Often spawned via the one-particle-forever pattern.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1 for one-particle-forever) |
| Particle Spawn | `InitializeParticle`, optional `CameraOffset`, optional `DynamicMaterialParameters` (for one-time per-particle initialization of material values that don't animate) |
| Particle Update | `ParticleState`, `SocketLocation` (in update for live tracking), `DynamicMaterialParameters` (animated material params drive the breathing — time-based, this is the typical placement), optional `ScaleMeshSize` and `ScaleColor` for breathing |
| Renderers | 1× Mesh (sphere, ring, or custom hero shape) |

### Soft halo / outer glow sprite

A wider falloff card around the core glow — softens the edge and adds visual weight.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1) or low-rate `SpawnRate` |
| Particle Spawn | `InitializeParticle`, optional `CameraOffset` |
| Particle Update | `ParticleState`, `SocketLocation` (in update), `DynamicMaterialParameters` |
| Renderers | 1–2× Sprite |

### Bone-attached looping mesh (per-bone variants)

For buffs that attach to multiple bones (an on-fire glow on every limb, a power-up that glows from each major joint).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count = number of bone slots) |
| Particle Spawn | `PartitionParticles`, `InitializeParticle`, `InitialMeshOrientation`, `DynamicMaterialParameters` (for per-particle initialization), `CameraOffset` |
| Particle Update | `ParticleState`, `ScaleMeshSize`, `SolveForcesAndVelocity`, `SkeletalMeshLocation` (placed in update so it tracks bones live), `InterpolateOverTime` (for animated tint or scale curves), `DynamicMaterialParameters` (for time-based animated material params) |
| Renderers | 1× Mesh per bone-set |

### Decoration sprites (rising hearts, sparkles, gold flecks, dust, runes)

Loop ambient flair that drifts up or out from the actor. Adds character to the aura without dominating it.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (volume around target), `AddVelocity` (gentle outward or upward) |
| Particle Update | `ParticleState`, `Drag`, `GravityForce` (or negative for rising), `AccelerationForce`, `SolveForcesAndVelocity`, `ScaleSpriteSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite |

### Decal projector (ground-projected ring under the actor)

Marks the actor's footprint on the ground — useful for looped glow on interactable items, channeled-ability auras, and aura halos that should read on the floor as well as around the actor.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle`, `CameraOffset`, `PartitionParticles` |
| Particle Update | `ParticleState`, `SkeletalMeshLocation` (track the actor's pelvis or root bone), `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite + 1× Mesh (paired decal-stage) |

---

## Heal / Regen recipe

Character-attached positive feedback. 4–7 emitters; instant and over-time share the same recipe.

### Per-bone decals (sprite cards anchored to multiple bones)

The wash of healing color across the body. One sprite card per bone slot, partitioned and tracked live.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count = number of bone slots) |
| Particle Spawn | `PartitionParticles` (one particle per bone slot), `InitializeParticle` |
| Particle Update | `ParticleState`, `SkeletalMeshLocation` (in update — tracks the bones live), `CameraOffset`, `DynamicMaterialParameters` (drives the wash fade), `ScaleColor` |
| Renderers | 1× Sprite (decal-style material) |

### Rising squares / specs (the small upward-floating particles)

The "healing energy" decorations rising around the actor. Two `SpawnRate` modules layered on the same emitter give layered density (a denser inner stream plus a sparser outer drift).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, two `SpawnRate` modules layered for density |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (Cylinder — tall narrow cylinder around the actor), `AddVelocity` (gentle upward) |
| Particle Update | `ParticleState`, `Drag`, `SolveForcesAndVelocity`, `ScaleColor`, `ScaleSpriteSize`, `CameraOffset` |
| Renderers | 1× or 2× Sprite |

### Flares (multi-card hero accent)

The bright bloom at the source. Multi-card sprite stack anchored to a hero bone (pelvis or chest).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` |
| Particle Spawn | `InitializeParticle`, `SkeletalMeshLocation` (anchored to a single hero bone — pelvis or chest), `CameraOffset` |
| Particle Update | `ParticleState`, `ScaleColor` |
| Renderers | 4× Sprite (multi-card flare stack) |

### Hero light

Single short-lived light particle. The light-renderer rule from Niagara Renderers applies — count of one, brief lifetime (~0.5 s).

)NGSKILL")
		TEXT(R"NGSKILL(| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle` |
| Particle Update | `ParticleState` |
| Renderers | 1× Light + 1× Sprite (paired) |

### Instant vs over-time

The same emitter set serves both flavors — only the spawn modes and lifetimes differ:

- **Instant heal**: `SpawnBurst_Instantaneous` everywhere; particle lifetime ~1 second; one heroic pulse. Loop Behavior Once.
- **Heal over time**: `SpawnRate` on the squares emitter (continuous flow); per-bone decals re-burst on a timer; light re-bursts on each heal tick (don't loop-spawn the light); lifetime indefinite until the heal ends. Loop Behavior Infinite.

The asset structure is identical between flavors. Ship as two sibling assets sharing the same recipe rather than gating the modes inside one asset.

### Channeled siphon additions

For shield siphons, restoration channels, and similar incoming-energy flavors, add:

- **Edge-glow mesh** anchored to the actor's silhouette (`SkeletalMeshLocation`-anchored).
- **Wisps mesh** — small mesh particles drifting *inward* toward the actor (visualizes the incoming energy).
- **Cross-sparkles** paired with the squares — small cross-shaped sprites for additional sparkle.
- A second wash-decals emitter with a different timing for a layered fade.

---

## Status Debuff recipes

Negative state visualization. Three sub-patterns: actor-attached (looped effect on the affected character), area-effect (a damage cloud volume), and camera-space (overlays the player's vision).

### Actor-attached (looped per-bone)

Same skeleton as the Buff / Aura per-bone variant, with debuff-specific visual treatment.

#### Per-bone flame / poison puffs

The looped status visual anchored to multiple body parts (chest, arms, legs, head).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count = number of bone slots) |
| Particle Spawn | `PartitionParticles`, `InitializeParticle`, `InitialMeshOrientation`, `DynamicMaterialParameters` (for per-particle initialization), `CameraOffset` |
| Particle Update | `ParticleState`, `ScaleMeshSize`, `SolveForcesAndVelocity`, `SkeletalMeshLocation` (in update), `InterpolateOverTime` (animated material or scale curves), `DynamicMaterialParameters` (for time-based animated material params) |
| Renderers | 1× Mesh per status type |

#### Light source (status-colored glow)

The colored light that reads at distance. Color matched to status (green poison, blue freeze, orange fire).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle` |
| Particle Update | `ParticleState` |
| Renderers | 1× Light |

#### Edge-glow mesh (rim light around the affected silhouette)

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle`, `SkeletalMeshLocation`, `CameraOffset`, `InitialMeshOrientation` |
| Particle Update | `ParticleState`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Mesh |

### Area-effect (poison-cloud pattern)

For volumetric status zones — poison clouds, gas, freeze volumes. The Niagara System sits at a world location with the volume defined by a spawn shape.

#### Smoke / cloud body

Volumetric sub-UV smoke filling the area-effect bounds. Sprite-rendered (smoke is sprite, never mesh — see Niagara Renderers — Smoke convention).

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `CameraOffset`, `ShapeLocation` (the area-effect volume) |
| Particle Update | `ParticleState`, `SpriteRotationRate`, `Drag`, `GravityForce` (low — cloud rises slowly), `SolveForcesAndVelocity`, `ScaleSpriteSize`, `SubUVAnimation`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 1× Sprite |

#### Radial mesh (the visible ground footprint)

A hero mesh marking the area's boundary on the ground — a poisoned ground patch, frozen disc, infected ring. Without this, players can't tell where the area ends.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle` |
| Particle Update | `ParticleState`, `UpdateMeshOrientation`, `ScaleMeshSize`, `ScaleColor`, `DynamicMaterialParameters` |
| Renderers | 2× Mesh (paired body + halo) |

#### Edge mesh (rim around the radial)

Defines the boundary of the area-effect.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1) |
| Particle Spawn | `InitializeParticle` |
| Particle Update | `ParticleState`, `ScaleColor` |
| Renderers | 1× Mesh |

#### Bubbles / floaters (small accent particles)

Drifting through the cloud — gives volume and visible debris.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation`, `AddVelocity` (gentle upward) |
| Particle Update | `ParticleState`, `ScaleSpriteSize`, `ScaleColor`, `CurlNoiseForce`, `GravityForce`, `Drag`, `SolveForcesAndVelocity` |
| Renderers | 1× Sprite |

### Camera-space (frozen lens / infected vignette)

For status effects that overlay the player's vision — frozen lens, blinded blur, infected vignette, blood overlay. The material does most of the visual work; Niagara just provides the screen-aligned particle and animates intensity curves.

#### Screen frost / vignette

Single full-screen card that fades in and out via material parameter animation.

)NGSKILL")
		TEXT(R"NGSKILL(| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnBurst_Instantaneous` (count 1, single screen-aligned particle) |
| Particle Spawn | `InitializeParticle` |
| Particle Update | `ParticleState`, `DynamicMaterialParameters` (animates the frost intensity curve), optionally a second `DynamicMaterialParameters` for additional layered parameters, `ScaleColor`, `KillParticles` |
| Renderers | 1× Sprite (screen-aligned material) |

#### Screen specs

Small particles drifting across the screen — frost crystals, ash flecks, infection spores.

| Block | Modules |
|---|---|
| Emitter Update | `EmitterState`, `SpawnRate` |
| Particle Spawn | `InitializeParticle`, `ShapeLocation` (in screen-space coordinates) |
| Particle Update | `ParticleState`, `ScaleSpriteSize`, `ScaleColor`, `SolveForcesAndVelocity` |
| Renderers | 1× Sprite |

---

## Color and motion palette

Match the visual to the status semantics. The palette is part of the recipe — substituting one debuff's recipe with another debuff's color produces the wrong visual read.

| Status | Color | Motion / shape |
|---|---|---|
| **Buff / positive** | Warm, neutral, often gold or character-themed | Gentle pulse, subtle drift |
| **Heal / Regen** | Warm, soft, green or blue tint (never red — reads as damage) | Upward-rising specs, gentle bloom |
| **Burn / fire** | Orange, red | Rising smoke, embers, pulsing |
| **Poison** | Green, yellow | Downward-drooping smoke, rising bubbles, slow drift |
| **Freeze** | Pale blue | Sharp specs, frost-edge mesh, no body animation |
| **Infected** | Purple, pink | Distortion or wave material params on screen-space variant |

---

## Tuning surface (User Variables)

Common across all three variants:

- `Color` or `Tint` (LinearColor) — themed reskin per variant. Heal Color, Buff Color, Status Color.
- `Intensity` (float) — multiplier driving material parameters (e.g. "stack count" for poison: 1 stack vs 5 stacks).
- `Variant` (float / int32) — selects a visual variant within the same asset (intensity tier, element type) without forking.

Variant-specific:

- **Buff / Aura**: motion-reactive floats (e.g. `PlayerSpeed`, `Lean`, `Twist`) when the buff visualization reacts to actor motion. `RibbonIDOffset` if the buff includes ribbons and multiple instances can stack on one actor. A `Reactive` bool that fires a one-shot reaction layer when an external event signals (damage, ability tick).
- **Heal**: For heal-over-time, may expose a `TickRate` float so the visual pulse syncs with the heal tick.
- **Status Debuff**: For area-effect variants, `Radius` (float) drives the radial mesh scale. For per-bone actor-attached variants, typically no User Variables — configured by attachment.

Game-specific context bools (UI / preview state, current game mode) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific and not part of this general guidance.

---

## Variant family pattern

- **Buff vs Debuff (same architectural skeleton, different palette / mesh / material)** — usually ship as separate assets. The structural changes (different per-bone mesh, different palette, different motion) are big enough that a User Variable toggle becomes complex.
- **Instant heal vs Heal over time** — ship as **two sibling assets** sharing the recipe; differences are spawn modes and lifetimes only.
- **Themed reskins** (a poison aura tinted for different factions, a buff with multiple visual themes) — drive `Color`, `Tint`, `Intensity` User Variables from gameplay; share the asset.
- **Status types** (burn vs poison vs freeze) — each is its own asset. The recipe is similar but the meshes, materials, and palette differ enough that they can't share an asset cleanly.
- **Camera-space and area-effect variants of a status** — separate assets from the actor-attached version. The architecture differs enough (screen-aligned single-particle vs volumetric vs body-tracked).

---

## Guidance

)NGSKILL")
		TEXT(R"NGSKILL(- **Loop Behavior Infinite is the contract** for sustained state visualizations. Cleanup via component destroy or fade-out User Variable, not via Loop Count. Verify there's no `bSelfDisableWhenLooping` true.
- **`SkeletalMeshLocation` lives in Particle Update, not Spawn**, so the particle re-reads the bone transform every tick and tracks the moving rig live. Same for `SocketLocation` on socket-anchored hero glows.
- **One-particle-forever pattern** (`SpawnBurst_Instantaneous` count 1 + `SocketLocation` in update + Loop Behavior Infinite) for hero glows and lights. Don't loop-spawn at high rate just to keep up.
- **For per-bone variants, partition once at spawn** (`PartitionParticles`) and let `SkeletalMeshLocation` in update do the per-frame tracking. Don't spawn-per-bone every frame.
- **Animated material parameters drive the breathing**, not particle scale alone. `DynamicMaterialParameters` on every loop-driven mesh and sprite emitter, with values driven by `InterpolateOverTime` or curves over normalized age.
- **Decoration sprites need `Drag` plus a slight reverse `GravityForce`** to drift up rather than fall. Without it they read as "dropped."
- **Multi-card flares** (typically 4 sprites) for hero blooms — single-sprite flares look thin.
- **Light is single-burst, low count, brief lifetime** — for heal-over-time, the light re-bursts on each heal tick, not via `SpawnRate`.
- **Match the palette to the status semantics** (see Color and motion palette). Don't substitute one debuff's recipe with another's color and call it done.
- **Area-effect debuff clouds need a radial mesh** (visible ground footprint) plus a smoke body. Without the radial, players can't tell where the area ends.
- **Area-effect smoke uses low gravity** (50–150 cm/s²) so the cloud rises slowly. Standard 980 collapses the cloud instantly.
- **Camera-space variants are intentional.** When a status affects the player's vision (frozen, blinded), the most readable solution is a screen-aligned sprite, not actor-space. Use the camera-space recipe.
- **Light color must match the status** — green for poison, blue for freeze, orange for fire. The light is what reads at distance.
- **Smoke is sprite-rendered, no `Collision`** — the rule from Niagara Renderers applies here too. Status puffs, poison clouds, freeze fog: sprite. The mesh layers are for hero shapes (radial, edge, glow), not for smoke.
- **Decal-projection layers need `PartitionParticles`** to keep the decal aligned to the actor's root bone consistently across LOD changes.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Sparks** — for sparks / flares accents on top of these effects (hit reactions on a buff, sparkle accents on a heal).
- **Niagara Performance and Optimization** — for keeping these always-loaded effects within budget.
- **Niagara Material Sprite Card** — for the materials behind the soft halo, decoration sprites, multi-card flares, and screen-space camera-overlay layers (S1 Additive and S2 Translucent recipes).
- **Niagara Material Mesh Particle** — for the materials behind the core glow mesh, per-bone status meshes, edge-glow rim mesh, and area-effect radial / edge meshes (M1 Additive and M2 Lit recipes).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
