// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Renderers.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Renderers)

UNiagaraSkill_Renderers::UNiagaraSkill_Renderers()
{
	Description = TEXT("Renderer-side authoring guidance for Niagara — covers the Renderer choice (Sprite / Mesh / Ribbon / Light / Particle Decal / Component), Light Attributes and Decal Attributes module patterns, the smoke-is-sprite convention, the mesh-look-comes-from-the-mesh-asset rule, Meshes array, Visibility Tag, DynamicMaterialParameters material dependency, SubUV Hard Dependencies, ScaleSpriteSizeBySpeed pairing rule, Renderer Info Data Interfaces, and routing to the Materials companion skill set. Load when configuring renderers, picking a renderer for a use case, or wiring Niagara modules to renderer expectations. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Renderers

## Renderer choice

| Renderer | Use when |
|---|---|
| **Sprite** | Default. Camera-facing cards. Smoke, sparks, flares, dust, streaks. |
| **Mesh** | Chunky 3D — debris, hero cores, shrapnel. |
| **Ribbon** | Trails, beams, connecting threads. Anchored to ordered particles. |
| **Light** | Hero accents only. **One particle, low count, very short lifetime.** Never on a high-count emitter. |
| **Particle Decal** | Surfaces projected onto world geometry — bullet holes, scorch marks, footprints, ground-projected status markers. Pairs with the `Decal Attributes` module. |
| **Component** | Per-particle Blueprint/Actor. Very expensive; reserve for set pieces. |

---

## Light renderer rule

Hero accent illumination only. Constraints are hard: count of one, very short lifetime (~≤0.1s for impact flashes; longer for hero explosion cores but still short), and the Light particle is its own emitter — never a Light renderer added to a high-count emitter (sparks, smoke, debris).

## Light renderer attributes

The Light renderer **does not use a material** — it parameterizes a runtime point light directly. Per-particle behavior comes from particle attributes that the renderer's bindings read each frame. Do **not** reach for `DynamicMaterialParameters` to drive a Light renderer; it has no effect.

**Use the stock `Light Attributes` module to author light values.** It's the canonical path — placeable in Particle Spawn or Particle Update — and it manages the attribute writes the Light renderer expects. Inspect the module's schema for the available fields and modes; default options are sensible. Reach for direct attribute writes (`Set Variable` on `Particles.LightRadius` etc.) only when you need a behavior the module doesn't expose.

**Authoring pattern:**

1. **Particle Spawn — `Light Attributes`** sets initial values, typically driven from User Variables (`Intensity`, `Color`, `Radius`) so designers can re-tune without re-authoring.
2. **Particle Update — `Light Attributes`** (when needed) drives time-varying values, e.g. radius shrinking or color fading over `Particles.NormalizedAge` via curve Dynamic Inputs.
3. **User Variables** expose the tuning surface; publish via `SetParameters` in System Spawn for assets where multiple emitters consume the same master values.

**What does NOT drive the Light renderer:**

- `DynamicMaterialParameters` — Light renderers don't use materials. Per-particle modulation goes through `Light Attributes` (or direct attribute writes).
- `ScaleSpriteSize`, `ScaleMeshSize` — write attributes the Light renderer doesn't read. No-ops for a Light-only emitter (though some `Light Attributes` radius-calculation modes can read `Particles.SpriteSize`; check the module schema).

---

## Decal renderer attributes

The Decal renderer projects a Deferred Decal material onto world geometry. Unlike the Light renderer, **it does use a material** — see the Niagara Material Decal skill for the master / instance recipes and the Deferred Decal domain constraints (no `Particle*` nodes, no `DynamicParameter`, restricted blend modes, `DecalColor` / `Decal Lifetime Opacity` instead).

**Use the stock `Decal Attributes` module to author decal values.** Same shape as `Light Attributes` — placeable in Particle Spawn or Particle Update, manages the attribute writes the Decal renderer expects. Inspect the module's schema for the available fields and modes; default options are sensible. Reach for direct attribute writes only when you need a behavior the module doesn't expose.

**Authoring pattern** mirrors the Light renderer pattern:

1. **Particle Spawn — `Decal Attributes`** sets initial values (size, orientation, color, fade timing) typically from User Variables.
2. **Particle Update — `Decal Attributes`** (when needed) drives time-varying values via curve Dynamic Inputs.
3. **User Variables** expose the tuning surface (`Color`, `Lifetime`, `HitNormal`, etc.).

**Decal-specific reminders** (also in Niagara Material Decal):

- The Decal material has its own per-decal modulation surface — `DecalColor` and `Decal Lifetime Opacity` — distinct from the Niagara `DynamicMaterialParameters` pipeline (which doesn't reach decal materials).
- Decal emitters don't move once placed — no force / velocity adders, no `SolveForcesAndVelocity`. Position is set once at spawn and stays.

---

## Smoke convention — sprite-rendered, no collision

Smoke, dust, fog cards, and other soft translucent body cards are **sprite-rendered**. The canonical form is a sub-UV flipbook material on a Sprite renderer. Mesh-rendered volumetric body smoke exists (see Niagara Material Mesh Particle recipe M2) but is bespoke — used only when 3D volumetric shape genuinely matters; the default is Sprite.

**Do not add a `Collision` module to a smoke emitter.** Soft body cards do not bounce off geometry — they're translucent atmospherics, not physical objects. Collision belongs on physically-reactive debris (mesh shrapnel — Niagara Material Mesh Particle recipe M3) and on certain spark variants where bouncing is intentional. A `Collision` module on a smoke / dust / fog emitter is almost always a misconfiguration.

---

## Mesh renderer — look comes from the mesh asset

For Sprite and Ribbon renderers, the look is the material's job — the geometry is incidental (a flat card or an extruded strip generated from particle positions). **For Mesh renderers, the look comes primarily from the static mesh asset.** The mesh carries its own geometry, surface detail, UVs, and material assignments; the Niagara side mostly spawns particles, sets transforms, and drives a few attributes (color, scale) that the mesh's own material can read.

**Workflow implication when modifying a mesh renderer's look:**

)NGSKILL")
		TEXT(R"NGSKILL(- **First consider swapping the static mesh asset.** A different mesh shape, a higher-quality bake, or a mesh that ships with a different baked-in material is usually the right answer.
- **Override Materials is the exception, not the default.** Reach for the renderer's Override Materials parameter only when:
  - The mesh's baked material is genuinely wrong for the Niagara use (e.g. ships with Lit but you need Unlit), **or**
  - The same mesh needs different materials across consuming systems and re-baking isn't viable, **or**
  - A per-particle attribute (color, dynamic parameter, etc.) is required and the mesh's baked material doesn't wire `ParticleColor` / `DynamicParameter` nodes through to its output. Without those nodes, Niagara's `ScaleColor` and `DynamicMaterialParameters` modules have no path into the rendered surface — a material override that does support them is needed.
- **Most mesh particle authoring is mesh-asset authoring**, not material authoring. Load Niagara Material Mesh Particle when a renderer-side material recipe is genuinely needed; for routine "this looks wrong" mesh work, the right starting point is the mesh asset itself.

## Mesh variant selection — Meshes array

A single Mesh renderer supports a **Meshes array** — each element is a different static mesh asset. Per-particle mesh choice is driven by `Particles.MeshIndex`, which indexes directly into the array. **More efficient than authoring multiple Mesh renderers** for the same purpose.

**Material constraint.** The Meshes array does **not** support per-index material overrides. Each entry's material comes from the static mesh asset itself, OR from the renderer's **Override Materials** parameter — which applies uniformly to every mesh in the array, not per-index. If different variants need different materials, bake them onto the mesh assets. If per-particle material differentiation can't be achieved that way, fall back to Visibility Tag (below) — one renderer per material.

Author: one Mesh renderer with N entries → set `Particles.MeshIndex` in Particle Spawn from the supplied variant ID (e.g. `User.PhysicalSurface`). Per-particle attribute write at spawn, not stack-level branching.

## Renderer selection — Visibility Tag

When particles need different *renderers* (not just different meshes), use the visibility-tag mechanism. Most renderers (Sprite, Mesh, Light, Decal) support a **Renderer Visibility Tag** value; set `Particles.VisibilityTag` per particle and each particle is drawn only by the renderer whose tag matches. **Ribbon renderers do not support visibility tags** — split a ribbon stream via separate emitters or ribbon-ID disambiguation instead.

Use Visibility Tag when the *renderer* differs (Sprite vs Mesh vs Light). Use the Meshes array when only the *mesh* differs but the renderer is still Mesh — it's cheaper.

---

## Multi-renderer single-emitter stacking

A single emitter can carry **multiple renderers on the same particle stream** — the same particle position drives all of them simultaneously. Up to 4 renderers per emitter is a recurring high-value pattern. Common combinations:

- **Ribbon + Sprite + Light + Mesh** — one particle stream drives a ribbon trail, sprite flash card, point light, and mesh shape simultaneously (tracer-style effects where every component shares the trajectory).
- **Sprite + Decal + Light + Ribbon** — same particle position emits as a card, projects a decal onto nearby surfaces, illuminates a light, and threads a ribbon connection (arcing electrical / lightning effects).
- **Light + Sprite + Decal** — the canonical "impact light-decal" combo: one short-lived particle illuminates the area, draws a flash card, and stamps a surface decal at the same instant.
- **2× Component renderers** — paired Component renderers driven by one particle (camera-shake / post-process hookups on explosions and fires).

The cost of an additional renderer on an existing particle stream is far lower than authoring a new emitter that simulates its own particles. Reach for stacking whenever the same particle position needs to drive multiple visual or scene-graph contributions simultaneously.

**Sim-target constraint.** All renderers on a stacked emitter share the emitter's sim target. Light, Decal, and Component renderers force the emitter to CPU (per the Light renderer rule above and the equivalent for Decal / Component); when those are present, the entire stack is CPU. That's usually the right tradeoff for these use cases — count is low and the renderer mix justifies CPU.

**Visibility Tag still applies.** Each renderer in the stack can carry its own Renderer Visibility Tag, so a subset of particles can drive a subset of renderers. The stack is composable, not all-or-nothing per particle.

---

## Dynamic Material Parameters — material dependency

`DynamicMaterialParameters` writes per-particle values to material Dynamic Parameter slots. **Writes are silently dropped if the material doesn't declare matching `Dynamic Parameter` nodes** (with the right index and channel layout) and route them through the shader graph — no error, no warning. Verify the renderer's material before reaching for this module.

---

## General notes

- For visual-appearance issues, consider whether a different material is the correct fix rather than adjusting renderer overrides.
- Most renderers support Material User Parameter bindings, which override any directly set material — check for one before reassigning.
- Many materials use flipbook textures — configure SubUV correctly when using them.

**SubUV Hard Dependencies (all three required when using a flipbook material):**

1. Set the renderer's `SubImageSize` to match the flipbook grid (e.g. 8×8). Never leave at (1,1).
2. Add a **Sub UV Animation** module to Particle Update.
3. On the Sub UV Animation module, set its `Sprite Renderer` input to the Sprite Renderer being animated.

**`ScaleSpriteSizeBySpeed` Pairing Rule (both required when using the module):**

)NGSKILL")
		TEXT(R"NGSKILL(1. Set the Sprite renderer's `Alignment` to **Velocity Aligned**. The sprite's local Y axis then follows the particle's velocity direction.
2. Drive the **Y** component of `Particles.SpriteSize` from the speed value — Y is the axis aligned to velocity, so Y-scaling stretches the sprite along its motion (the streak-on-fast-motion read sparks rely on). The **X** component can be left flat or tuned independently for width variation.

Without `Velocity Aligned`, the sprite isn't oriented to its velocity vector and the speed-driven scale produces visually nonsensical squashing / stretching. Driving X instead of Y produces sprites that get wider with speed instead of longer — also wrong for sparks and streaks.

**Renderer Info Data Interfaces:** `Sprite Renderer Info` and `Mesh Renderer Info` Data Interfaces appear as inputs on multiple module types. Set them to the intended renderer. If linked to a User Parameter, configure the renderer reference there. With multiple renderers of the relevant type, pick the correct one.

---

## Materials — Companion Skill Set

The materials feeding the renderer slots above have their own dedicated skill set. **Load the relevant material skill any time the work involves authoring a new master material, modifying an existing master, creating a material instance, or choosing which existing master a renderer should consume.**

| Skill | Covers |
|---|---|
| Niagara Material Fundamentals | Always loaded alongside any of the four below. Universal patterns: instance-first authoring, master / instance naming conventions, master search procedure, the four-recipe renderer framework, and the universal stock-node patterns (emissive trunk with Inverse Eye Adaptation, SubUV flipbook variants, sphere mask, depth fade, particle color routing, dynamic parameters, camera-distance fade, switches, decal-specific constraints). |
| Niagara Material Sprite Card | Sprite-renderer materials. Three shading variants: Additive (flares, sparks, fire, hot-centers), Translucent Lit + Unlit pair (smoke, dust, soft glows), Refraction (distortion, heat haze, shockwave). |
| Niagara Material Mesh Particle | Mesh-renderer materials. Three shading variants: Translucent Additive (hero cores, blade sheens), Translucent Lit (volumetric mesh body), Masked / Alpha-tested (debris, leaves, petals, confetti, shrapnel). |
| Niagara Material Ribbon | Ribbon-renderer materials. Two recipe variants: Trail (gradient ramp along the ribbon's V axis) and Beam (animated noise / world-space displacement). |
| Niagara Material Decal | Decal renderer materials. Single recipe (additive surface stamp) under the Deferred Decal domain — note the constraint set: no `Particle*` nodes, no `DynamicParameter`, restricted blend modes (`Translucent`, `AlphaComposite`, `ColoredTransmittance`), `DecalColor` and `Decal Lifetime Opacity` instead of `ParticleColor` / dynamic parameters. |

**Master Material Authority STOP.** Master Materials (`M_*`) are owned by leads / supervisors. Authoring or modifying a master is a lead-tier decision, not a routine task — the materials Fundamentals skill enforces a STOP-and-ASK rule before any master is created or modified. Routine authoring on instances (`MI_*`) does not require this STOP. The full rule lives in Niagara Material Fundamentals.

**Cross-reference convention.** When this skill or a Niagara class skill (Impact, Explosion, Sparks, etc.) talks about "the renderer's material" or "the material instance the emitter uses," that's the surface the NiagaraMaterial skill set authors and tunes. The two skill sets are designed to be loaded together when the work spans both Niagara System authoring and material authoring.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
