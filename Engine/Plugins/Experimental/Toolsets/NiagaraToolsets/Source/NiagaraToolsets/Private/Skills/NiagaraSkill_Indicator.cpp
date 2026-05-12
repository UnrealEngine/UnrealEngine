// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Indicator.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Indicator)

UNiagaraSkill_Indicator::UNiagaraSkill_Indicator()
{
	Description = TEXT("Guidance for authoring **Indicator** Niagara Systems — floating glyphs, icons, arrows, or beacons placed in world space (or screen space) to communicate gameplay state to the player. **The indicator IS the visual** — a separate marker added near or above an actor or location, not a glow on the actor itself. Use this skill for objective markers, interaction prompts (\"press X here\" floating glyphs), quest markers, target indicators, timer countdowns, directional pointers, off-screen pointers, beacons, and any \"data-driven world-space marker\" use case. Indicators are characterized by a **heavy User Variable surface** — the icon texture, color, position, lifetime, and intensity are all runtime-configured so a single asset serves many indicator instances. Covers the canonical multi-emitter set (icon + accents + corona + dim background), the heavy User Variable convention, the runtime-supplied dynamic material pattern, and the lifecycle modes (one-shot prompt vs sustained marker). **For looped auras, halos, or glows on the actor or item itself** (where the actor IS the canvas, not a separate floating glyph) **see Niagara Character Status Effects** — Buff / Halo / Aura. Assumes the Niagara Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Indicator

## Purpose

Authoring guidance for indicators — Niagara Systems whose primary job is to communicate gameplay state to the player. Indicators can be screen-space UI surfaces ("press X here" prompts, off-screen direction arrows) or in-world gameplay markers (capture-point beacons, area-of-interest pings, quest-goal destination flags, radar pings). What unifies them is their data-driven role: an indicator's appearance, position, lifetime, and color are supplied by the gameplay layer per-instance.

The defining characteristic: an indicator is **heavily configured at runtime via User Variables**. Icon texture, color, lifetime, position, intensity — all supplied by the gameplay layer per-instance, so one indicator asset serves many indicator types and many gameplay contexts (UI-style prompts and world-placed beacons alike).

This skill is a guide. Recipes below reflect production patterns; deviate when the gameplay context warrants it.

---

## When this applies

UI-style and HUD-adjacent markers:

- Interaction prompts ("press X here", "talk to NPC").
- Target indicators on enemies, allies, or interactable objects.
- Directional indicators (off-screen objective arrow, compass markers).
- Item highlights when something is interactable or important.
- Tutorial pointers, tutorial-prompt visuals.

In-world gameplay markers:

- Quest objective markers and goal flags placed at world destinations the player must reach.
- Area-of-interest pings — a "look here" radar ping, a hazard zone marker, a temporary spotlight on a region.
- Capture-point and control-zone beacons.
- Timer countdowns or readiness beacons placed on objects or in arenas.
- Spawn-point or rally-point markers.

What unifies both: the indicator's appearance, position, lifetime, and color are runtime-configured via User Variables; one indicator asset serves many indicator types and contexts.

If the request is for a *world-actor highlight* that's part of the actor's looped visual state — that's a Buff / Aura, not an Indicator (the Aura is an emergent property of the actor; an Indicator is data-driven and gameplay-supplied). If the request is for a *projected mark on a surface* — that's a Decal. The Indicator class is specifically for runtime-configured markers, whether displayed as UI overlays or as world-placed gameplay objects.

---

## System-level shape

- **3–6 emitters typically**, each a different visual pass (icon mesh, ring, radial rays, soft glow, dim background card).
- Lifecycle is mode-dependent:
  - **One-shot prompt** — Loop Behavior Once + brief lifetime. Appears, holds, fades out. Used for momentary prompts.
  - **Sustained marker** — Loop Behavior Infinite. Runs while the gameplay condition is active; ends via component destroy or a fade-out User Variable.
- All CPU sim. Indicators run continuously across many instances and must work on every platform.
- The defining characteristic is the **heavy User Variable surface** — see the dedicated section below.

---

## Canonical indicator emitter set

| Emitter role | Particle Spawn | Particle Update | Renderer |
|---|---|---|---|
| **Icon mesh** (the readable iconography — star, cross, target, exclamation mark, custom shape) | `InitializeParticle`, `InitialMeshOrientation` | `ParticleState`, `DynamicMaterialParameters` (animates icon material — pulse, scale-in, color drive), `ScaleColor`, `ScaleMeshSize` | 1× Mesh + optional 1× Light |
| **Sparkles / accent particles** (small flair around the icon — sparkle, twinkle, fleck) | `InitializeParticle`, `InitialMeshOrientation` | `ParticleState`, `DynamicMaterialParameters` | 1× Mesh (small sparkle mesh) |
| **Rays / radial beams** (spokes radiating outward from the icon) | `InitializeParticle`, `InitialMeshOrientation` | `ParticleState`, `DynamicMaterialParameters`, `ScaleColor`, `ScaleMeshSize` | 1× Mesh |
| **Soft corona / outer glow** (the diffuse halo around the icon) | `InitializeParticle` | `ParticleState`, `DynamicMaterialParameters`, `ScaleColor`, `ScaleSpriteSize` | 1× Sprite |
| **Darken / vignette background** (a dim card behind the icon to give it contrast against complex world backgrounds) | `InitializeParticle` | `ParticleState`, `DynamicMaterialParameters`, `ScaleColor`, `ScaleSpriteSize` | 1× Sprite |

If the indicator includes a hero light (for indicators that should illuminate nearby geometry — beacon-style markers in dark areas), pair the icon mesh with a Light renderer. Most pure-UI indicators skip the light.

There's no solver in any of these — indicators don't move once placed (analogous to decals; the position is set at spawn from a User Variable).

---

## The heavy User Variable surface — the defining characteristic

What sets indicators apart from other Niagara classes is how much of the look is **runtime-configured**, not authored at edit time. The same on-disk asset serves many indicator types via User Variables.

Typical exposed variables:

- **`Tint`** (LinearColor) — overall color of the indicator. Drives every emitter's material color via system-level publish (see below).
- **`Strength`** (float) — master intensity multiplier; drives material parameters across emitters.
- **`IconLifetime`** (float) — how long the indicator displays before fading. Drives particle lifetime and material fade curves.
- **`IconLocation`** (Position type / NiagaraPosition) — world position of the indicator, supplied per-instance.
- **`MID`** (MaterialInterface) — a runtime-supplied Material Instance Dynamic ("MID" is the engine's standard abbreviation for Material Instance Dynamic) for the icon. Allows the gameplay layer to swap the icon material per indicator type.
- **`NewIcon`** (Texture) — runtime-supplied icon texture, fed into the dynamic material as the icon's image. Combined with `MID`, this is what makes one asset serve many icon types.
- **`WaveIntensity`** (float) — drives a "pulse" wave material parameter for animated heartbeat-style emphasis.

)NGSKILL")
		TEXT(R"NGSKILL(Indicators commonly also expose context-specific tint values per state (e.g. one indicator asset that handles several gameplay flag types, with a different tint per type — these are project-specific and not part of the general guidance).

### System-level cascade

Use a **System Spawn `SetParameters` module** to compute derived values once per indicator instance — multiplied tints (Tint × Strength), pre-scaled intensities, blended colors. Publish those derived values as system-level attributes; emitters consume the published constants rather than reading the User Variables directly each frame.

This is the same cascade pattern as the Explosion skill's master-color publish — one System Spawn computation, all emitters read the result. For indicators it's especially important because indicators run constantly and per-frame User Variable reads add up.

---

## Multi-state indicator pattern (when one asset serves several gameplay states)

When one indicator asset needs to serve several visually-related but distinct gameplay states (e.g. one directional-indicator asset that handles "objective", "danger", "item-pickup", "interaction"), the production pattern is:

- Author multiple emitter sets in one asset, one set per state.
- Expose a state User Variable (typically an int32 or enum).
- Gate which emitters fire via the state value.

Implementation of the gating depends on project conventions — emitter-level enable/disable on state matching, Visibility Tag with state-driven attribute writes, or runtime emitter selection by index. Pick the approach that matches your project's Niagara state-handling tooling.

If the visual recipes for the states diverge significantly (different emitter sets, different materials, different counts), ship as separate sibling assets instead. The multi-state-in-one-asset pattern earns its complexity only when most of the recipe is shared and just a tint or material differs.

---

## Tuning surface (User Variables)

Beyond the heavy-runtime-configuration set above, additional indicator-specific variables include:

- `IconScale` (float) — overall scale of the icon and accents.
- `FadeInDuration` / `FadeOutDuration` (float) — separate timing for the appear and disappear animations (typically driven by material parameter curves rather than particle lifetime).
- `WorldRotation` (Quat or Vector3) — when the indicator should rotate to point at something (e.g. directional indicator pointing toward an objective).

Game-specific context bools (UI / preview state, current game mode) belong on the User Variable surface when the gameplay layer needs them, but their names and meanings are project-specific.

---

## Variant family pattern

- **Same shape, different gameplay meaning** (objective vs danger vs interaction) — drive `Tint`, `MID`, and `NewIcon` from gameplay; share the asset.
- **Same gameplay role, different scale** (mini-map indicator vs world-space indicator) — usually separate assets. The structural recipes diverge enough (small mini-map indicators may not need rays or corona at all) that one asset doesn't cover the range.
- **Sustained marker vs one-shot prompt** — different lifecycles. Often easier to ship as siblings than to gate the lifecycle inside one asset.
- **Multi-state indicator** — one asset with multiple emitter sets gated by a state User Variable, only when the recipes share heavily.

---

## Guidance

- **Expose every visual configuration as a User Variable.** Indicators are designed to be reskinned at runtime, not at edit time. Tint, Strength, Icon texture, Material, Position, Lifetime, Intensity — all User Variables.
- **Use a System Spawn `SetParameters` to compute derived values** (tinted colors, scaled intensities) once per instance from the User Variables. Bind emitter material parameters to those system-level constants rather than reading User Variables directly each frame.
- **The icon mesh is the hero.** Rays, sparkles, corona, dim background — accents. None should outshine the icon visually.
- **Use `DynamicMaterialParameters` heavily.** Most of an indicator's "feel" (pulse, glow, scale-in, fade) comes from animated material parameters on the icon material rather than from particle scale or color modulation.
- **There is no solver in indicator emitters.** Like decals, indicators don't move once placed; no force / velocity adders, no `SolveForcesAndVelocity`. Position is set at spawn from `IconLocation` and stays put.
- **Light renderer is optional.** Only add when the indicator should illuminate nearby geometry (beacon in a dark room). For pure UI-style markers, skip the light entirely.
- **All emitters are CPU sim.** Indicators run continuously across many instances and must work on every platform.
- **Multi-state indicators only if recipes share heavily.** When state-specific recipes diverge, ship as separate sibling assets instead of forcing a multi-emitter-gated single asset.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Decal** — for ground-projected markers (different architecture: surface-projected mesh / sprite vs world-space icon-mesh).
- **Character Status Effects** — for actor-attached looped highlights (item highlights, character-bound buff visuals; the per-frame socket sampling pattern is shared).
- **Niagara Performance and Optimization** — for keeping always-loaded indicator instances within budget; indicators are often the densest Niagara-System count in a scene.
- **Niagara Material Sprite Card** — for the materials behind the soft corona / outer glow and dim background card layers (S2 Translucent recipe).
- **Niagara Material Mesh Particle** — for the materials behind the icon mesh, sparkle accents, and rays / radial beams layers (M1 Translucent Additive recipe). The icon material is typically driven via Material Instance Dynamic at runtime — this is the standard substitute for the per-particle dynamic parameters on indicator masters.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
