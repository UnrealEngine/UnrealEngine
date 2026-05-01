// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Material_Fundamentals.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Material_Fundamentals)

UNiagaraSkill_Material_Fundamentals::UNiagaraSkill_Material_Fundamentals()
{
	Description = TEXT("Foundational guidance for Niagara material authoring and modification — covers the **Master Material Authority lead-tier STOP** (creating or modifying any master material requires explicit user confirmation; instances are the routine authoring surface), instance-first authoring, master / instance naming conventions, master search procedure, the four-recipe renderer framework (Sprite Card / Mesh Particle / Ribbon / Decal), and the universal stock-node patterns (emissive trunk with Inverse Eye Adaptation, SubUV flipbook variants, sphere mask, depth fade, particle color routing, dynamic parameters, camera-distance fade, decal-specific constraints, and quality / static / shading-path branch switches). Use alongside any of the four category-specific material skills (Sprite Card, Mesh Particle, Ribbon, Decal) when authoring or modifying materials. Introduced from the Niagara Fundamentals skill.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Material Fundamentals

## CRITICAL — Master Material Authority

**Master Materials (`M_*`) are owned by leads / supervisors.** Authoring or modifying a master is a lead-tier decision, not a routine task.

**STOP and ASK before:**

- **Creating a new master material.** Even if no existing master fits the requested look, do not author one without explicit user confirmation. Present the proposed recipe (renderer category, shading variant, parameter set, why no existing master fits) and wait. The user may redirect to "instance off the closest match anyway" or escalate to a supervisor.
- **Modifying an existing master material.** Any change to a master's node graph, parameter set, default values, blend mode, or shading model requires explicit user confirmation. Master changes ripple through every instance and every Niagara System that consumes it.

**Routine authoring on instances (`MI_*`) does not require this STOP.** Instances are the normal authoring surface; create, modify, and override parameter values freely on instances per the Instance-First Authoring rule below. The STOP is specifically for the master tier.

When the user confirms master authoring or modification, proceed per the recipe in the relevant category skill (Sprite Card, Mesh Particle, Ribbon, Decal).

---

## Instance-First Authoring

Material Instances (`MI_*`) are the default authoring surface for Niagara material variation. Master Materials (`M_*`) are scarce and shared; instances multiply freely off them. When asked for a new look, the order of operations is:

1. **Find the closest master** in the project's master library (see "Master Material Search" below).
2. **Check existing instances next to that master** — your variant may already exist.
3. **If not, create a new instance** (`MI_*`) and override its parameters.
4. **Author a new master only when an existing master genuinely cannot be parameterized** to the new look. Practical thresholds for "genuinely cannot": a different shading model is required (Lit vs Unlit fork), a different blend mode is required, structurally different texture-sample wiring is required, or structurally different math is required (e.g. parallax sampling, custom UV math).

**Rule that catches the most mistakes:** when a designer asks for "a yellow version", the answer is almost always a new MI. When they ask for "a yellow lit version", check whether a Lit pair already exists on the master (or whether the right move is to author the Lit half) before forking the master.

**Direct-master reference is acceptable when no overrides are needed.** If the existing master's parameter set is already correct for the use case — no color tweak, no texture swap, no intensity change — reference the master directly from the renderer slot. Don't create an instance "by convention" when nothing is being overridden; instances exist to carry *cosmetic variation*, not to satisfy a habit. In well-organized libraries, roughly a quarter of master references are direct — masters whose parameters are already production-ready for one use case.

---

## Master / Instance Naming Conventions

| Prefix / suffix | Meaning |
|---|---|
| `M_` | Master Material (canonical). |
| `MI_` | Material Instance Constant (canonical). |
| `MT_` | Material Template (rare; treat as a master variant). |
| `_Inst` | Instance suffix. Often appended to the master's basename: `MI_Foo_Inst`. Suffix presence is reliable for visual scan; absence is not (many instances are named `MI_Foo` without the tail). |
| `_Inst_Inst` | Two-tier instance. Rare and only justified when the two tiers correspond to two distinct authoring concerns (e.g. shared variant + per-cosmetic tint). |
| `_Master` in a basename | Explicit "instance off this" target. Use this hint when authoring a master you expect to be widely instanced. |
| `_Lit` / `_Unlit` | Shading-model fork (see "Lit / Unlit pairs" below). Always shipped as a pair. |
| `_v2` / `_V2` | Versioned revision. Older versions may persist; check call sites before touching. |

### Instance Tag Categories

When authoring a new instance, embed the variant axis as a tag in the basename rather than relying on the parent folder. Common tag categories (exact spelling is project-conditional — match the existing instances in the library):

| Category | What it signals | Example pattern |
|---|---|---|
| Atlas dimension | SubUV grid size for flipbook variants | `_8x8`, `_8x16`, `_2x16` |
| Shading variant | Emissive vs default | `_Emissive` |
| Blend-mode variant | Override the master's default blend | `_Translucent`, `_Masked` |
| Surface tag | Same look, different impacted surface | `_Glass`, `_Metal`, `_Wood` |
| Gameplay-state tag | State-driven cosmetic | `_Buff`, `_DeBuff` |
| Feature lock | Instance bound to one consuming feature | `_<FeatureName>` |
| Frame variant | Specific frame from a SubUV atlas | `_Frame0`, `_Frame1`, `_Frame2` |

Tags compose left-to-right by significance: `MI_<Base>_<AtlasDim>_<Shading>_<Feature>` is a common shape. Keep tags consistent within a project so visual-scan stays cheap.

---

## Lit / Unlit Pairs

When a master could plausibly receive dynamic lights or run as self-illuminated, ship it as a **Lit + Unlit pair from the start**, not as a single master.

- **Lit** — receives dynamic lights. Use when the surface must integrate with surrounding lighting (interior smoke, vehicle exhaust, indoor explosion).
- **Unlit** — self-illuminated, cheaper, scene-light independent. Use when the surface must be hero-readable in any lighting (outdoor explosion, muzzle flash, dust kickup).

The pair is the convention for smoke, dust, and any translucent body that *could* go either way. Consumers expect to choose between the two — shipping only one half forces every downstream artist to either accept the wrong shading or fork the master.

---

## Where to Put New Masters and Instances

)NGSKILL")
		TEXT(R"NGSKILL(| Authoring intent | Location |
|---|---|
| Generally-useful color / texture variant of a library master | Same library subfolder as the master. |
| Bespoke per-cosmetic / per-weapon / per-prop / per-emote instance | Inside the consuming asset's folder. |
| Bespoke per-system instance used by exactly one Niagara System | Co-located with the consuming Niagara System. |

**Don't create master materials inside per-cosmetic / per-weapon folders.** If a per-cosmetic asset needs a fundamentally new master, the master belongs in the library; the per-cosmetic folder gets the *instance* that overrides parameters on the library master.

**Library subfolder organization** — group masters by content category, not by consuming class. Typical category subfolder names: `Flares/`, `Sparks/`, `Sprite/`, `Mesh/`, `Fire/`, `Smoke/`, `Energy/`, `Explosion/`, `ParticleDecal/`, `ShockWave/`, `Refraction/`, `Ribbon/`, `Beam/`. Pick the subfolder by what the master *renders*, not by which gameplay class consumes it — a flare master goes in `Flares/` regardless of whether impacts or explosions consume it.

---

## Master Material Search

**Mandatory before authoring any new master and before creating any new instance.** The search has two purposes: confirm the project already ships a usable master before authoring a new one, and — equally important — confirm the *correct* master before instancing. Instancing off the wrong master ships the wrong shading model, blend mode, or parameter set; the visual may look fine in isolation but breaks when paired with the rest of the asset's emitter set. The search step is non-negotiable for both authoring and instancing.

1. **Determine search scope.** If the user named a folder, search only there. Otherwise search every default path below. **Search all of them, even if earlier paths return results.**

   ```
   /Game/Effects/Materials
   /Game/Effects/Niagara/MasterMaterials
   /Game/FX/Materials
   /Game/VFX/Materials
   /Game/Materials
   /Game/NiagaraExamplesPack
   /Niagara/DefaultAssets
   /NiagaraExamplesPack
   /NiagaraToolsets
   /Engine/EngineMaterials
   ```

   The first nine cover the conventional project-side and engine-plugin locations. `/Engine/EngineMaterials` is a fallback — it ships fewer Niagara-targeted masters but is worth checking for utility / debug masters.

2. **Read each candidate's properties.** Shading model, blend mode, parameter set, and intended use. The parameter set is the most diagnostic signal: a master with `Color`, `Intensity`, and `DepthFade` parameters is almost certainly a sprite-card flare; one with `Tint`, `Density`, and `FlipbookSpeed` is a sub-UV smoke.

3. **Present found masters as a numbered table and STOP.** Wait for the user to choose. Do not author or instance until the user confirms a choice. Example table format (the names and paths below are illustrative — actual entries come from the project being searched):

   | # | Name | Renderer slot | Path |
   |---|------|---------------|------|
   | 1 | `M_Smoke_Lit` | Sprite (translucent lit) | `/Game/Effects/Materials/Smoke/` |
   | 2 | `M_Spark_Master` | Sprite (additive) | `/Game/Effects/Materials/Sparks/` |

4. **If no master fits — STOP.** Whether the search returned candidates that don't quite fit or returned no candidates at all, do not proceed to authoring on your own. Hand the decision to the user per the Master Material Authority rule at the top of this skill. Present the gap concisely ("no existing master fits because X; the proposed recipe would be Y") and wait. The user may direct you to instance off the closest available master, escalate to a supervisor, or confirm authoring.

---

## Instance Search — Before Creating a New Instance

**After the user picks a master, query existing instances of that master before creating a new one.** Most material variation in shipped projects lives in instances, not masters — there's a strong chance an existing instance already covers the requested look, or sits close enough that the work is selecting it instead of authoring fresh.

1. **Find existing instances of the chosen master.** The reference graph from the master to its instances is queryable via the asset registry — find every Material Instance whose Parent is the chosen master.
2. **Read each instance's parameter overrides.** Compare the override set against the requested look. A tight match (instance already does what was asked) saves an authoring cycle; a near match (instance is one parameter tweak away) may still be the right base.
3. **Present found instances as a numbered table and STOP.** Wait for the user to pick an existing instance or confirm that a fresh instance is needed.

   | # | Instance | Path | Notable overrides |
   |---|----------|------|---|
   | 1 | `MI_Smoke_Lit_Red` | (instance path) | Color = (1, 0.2, 0.1); Density = 0.8 |
   | 2 | `MI_Smoke_Lit_Blue` | (instance path) | Color = (0.2, 0.4, 1); Density = 1.0 |
   | … | … | … | … |
   | n+1 | (No existing instance fits — create a new one) | — | — |

4. **If the user picks an existing instance**, the work is done — use it directly in the Niagara renderer slot. No new asset is created.
5. **If the user confirms a new instance is needed**, proceed with the per-category authoring walkthrough (Sprite Card / Mesh Particle / Ribbon / Decal).

**Don't skip this step.** Creating a new instance when an existing one would have fit is duplicative authoring and bloats the project's instance graph. The "check existing instances" line in Instance-First Authoring is the principle; this section is the procedure.

---

## The Four-Recipe Renderer Framework

Every Niagara-targeted master serves one of four renderer slots. The recipe family for each lives in a dedicated category skill:

)NGSKILL")
		TEXT(R"NGSKILL(| Renderer | Skill | Covers |
|---|---|---|
| Sprite | Niagara Material Sprite Card | Smoke, dust, sparks, flares, fire, soft glows, hot-centers, halos, lens flares, sub-UV flipbooks, distortion / refraction sprites |
| Mesh | Niagara Material Mesh Particle | Hero cores, explosion body chunks, shrapnel, surface-aware debris, leaves / petals / confetti, blade sheens, mesh-rendered volumetric body |
| Ribbon | Niagara Material Ribbon | Trails (melee, cosmetic, projectile), beams, lasers, lightning splines, smoke trails, swing arcs |
| Particle Decal | Niagara Material Decal | Ground-projected glows, impact stamps, surface energy marks |

The Light renderer doesn't appear because it parameterizes a runtime point light directly, not a material — it sits outside this taxonomy.

When a master needs to drive multiple renderer slots simultaneously, ship one master per slot. A single master that supports both Sprite and Mesh shading modes through a switch is a maintenance liability; the slots have different cost shapes and different parameter expectations.

---

## Universal Stock-Node Patterns

Every Niagara-targeted master draws from the same set of stock-node patterns. Each pattern below is built entirely from `MaterialExpression*` classes shipped with the engine — no project-specific or engine-shipped material functions required. A master built from these patterns is portable across projects.

### The Emissive Trunk

The shape from sampled color to `MP_EmissiveColor` on every emissive master:

```
TextureSample(RGB) ─┐
                   Multiply
ParticleColor ─────┘
                   Multiply ── VectorParameter("Color"  | "CenterColor" / "EdgeColor")
                   Multiply ── ScalarParameter("Intensity" | "CenterBrightness" / "EdgeBrightness")
                   Multiply ── EyeAdaptationInverse
                                 (gated by StaticSwitchParameter("Use Eye Adaptation", default true))
                   ↓
              MP_EmissiveColor
```

**Parameter conventions:**

- `Color` *or* `CenterColor` + `EdgeColor` — base tint(s) (`VectorParameter`).
- `Intensity` *or* `CenterBrightness` + `EdgeBrightness` — scalar amplitude.
- `CenterPower` + `EdgePower` — companion exponents on two-tone masters.
- `Use Eye Adaptation` — `StaticSwitchParameter` to disable inverse adaptation per-instance for special cases.

The two-tone form (Center + Edge) is the dominant flare / halo pattern. Single-tone is the default for sparks, fire, and smoke.

### Inverse Eye Adaptation — the Emissive Compensation Rule

**Every emissive master must multiply its emissive output by the stock `EyeAdaptationInverse` node** before connecting to `MP_EmissiveColor`.

The engine's auto-exposure / eye-adaptation system rescales scene luminance based on the average brightness in view. Without the inverse-adaptation multiplier, a bright emissive in a dark scene gets dimmed by adaptation, and one in a bright scene becomes invisible. The `EyeAdaptationInverse` node returns the reciprocal of the current adaptation factor, canceling the effect and keeping perceived intensity stable.

Gate the multiplier with a `StaticSwitchParameter("Use Eye Adaptation", default true)` so a specific instance can hard-disable it for special cases (e.g. when the master drives a light-baked surface that shouldn't respond to runtime exposure).

Refraction / distortion masters don't strictly emit color; the inverse-adaptation rule is less load-bearing for them, but verify intent — a refraction master that also emits a faint colored fringe still benefits from adaptation compensation on that fringe.

**Project-conditional alternative.** If a project provides a wrapper material function for exposure compensation (e.g. an `MF_ExposureCompensation` or similarly-named helper that wraps `EyeAdaptationInverse`), prefer the function call over direct-node placement. The function-wrapped form gives a single point of adjustment if the project's exposure response ever needs to change — every emissive master picks up the change from one edit. The direct-node form documented above is the portable canonical and remains correct when no project wrapper exists.

### SubUV / Flipbook — Three Patterns

Pick the cheapest pattern that meets the visual requirement.

**Pattern A — `TextureSampleParameterSubUV` (single stock node).** The cheapest path; preferred for simple flipbooks (fire, simple smoke, sub-UV streaks).

- Drop a `TextureSampleParameterSubUV` and set `bBlend = true`.
- The node automatically interpolates between adjacent flipbook frames using the consuming Niagara emitter's `SubUVAnimation` time.
- UV input comes from the particle's SubUV; the texture input may be a `TextureObjectParameter` for instance-level texture swap.

**Pattern B — Motion-vector flipbook (high-quality smoke).** Use when frame-to-frame ghosting is visible with Pattern A.

- Two textures: a frame atlas + a motion-vector atlas (RG channels = per-pixel UV displacement).
- Stock graph: `ParticleSubUV` → split into integer frame index (`Floor`) + fractional (`Frac`) → sample frame N and frame N+1 from the atlas → sample motion-vector atlas → offset the two frame UVs by `±MotionVector × Frac` → `LinearInterpolate(frame_N, frame_N+1, Frac)`.
- Yields cleaner frame-to-frame interpolation than linear blend; worth it for hero smoke that would otherwise show ghosting.

**Pattern C — Manual flipbook math (legacy / non-power-of-two grids).** Reach for only when SubUV node lacks the needed feature (non-uniform grids, custom playback curves).

- `Time × ScalarParameter("FlipbookSpeed") → Floor → Modulo(frameCount)` for the integer frame index.
- Divide by columns / rows for UV offset; combine with `TextureCoordinate(0) / GridSize` for per-cell UVs.
- Sample `TextureSampleParameter2D` with the computed UV.
- Higher node count than Pattern A; only use if the SubUV node can't express the playback shape you need.

### Sphere Mask — Radial Alpha Falloff

)NGSKILL")
		TEXT(R"NGSKILL(The canonical center-bright primitive for sprite cards (flares, hot centers, halos):

```
TextureCoordinate(0) ──┐
                       SphereMask
Constant2(0.5, 0.5) ───┤    Center
                       │    Radius:    ScalarParameter("Radius")
                       │    Hardness:  ScalarParameter("Hardness")
                       ↓
                       Multiply with alpha trunk
                       ↓
                       MP_Opacity
```

`SphereMask` is the dominant radial-decay primitive. Texture supplies flavor (gradient, noise, detail); `SphereMask` supplies the dominant alpha shape.

**Parameter conventions:** `Radius`, `Hardness`, `CenterX` / `CenterY` (or a single `Vector2Parameter` for center).

### Depth Fade — the Card-Cutting-Wall Fix (translucent only)

```
[alpha trunk] ─── DepthFade ─── MP_Opacity
                  FadeDistance: ScalarParameter("Depth Fade Distance")
```

Drop a `DepthFade` node, wire the alpha trunk into `InOpacity`, expose `Depth Fade Distance` as a scalar parameter. Alpha is faded out as the surface approaches geometry behind it — prevents the hard-edge "card cutting into wall" artifact on translucent particles.

**`DepthFade` is translucent-only.** Adding it to a master with Blend Mode `Opaque` or `Masked` causes a compile error — the node depends on the translucent rendering path's access to scene depth. **Almost every translucent sprite-card master needs `DepthFade`; no opaque or masked master can have it.** Alpha-tested debris (confetti, leaves, petals, shrapnel) has hard edges by design and ships without depth fade — the absence is correct, not an oversight.

**Parameter convention:** `Depth Fade Distance` or `DepthFade`. A `DepthFade_Low` companion can be exposed and routed through `QualitySwitch` so Low quality uses a shorter fade distance.

### Particle Color — the Always-Multiply

The stock `ParticleColor` node is what lets Niagara's per-particle color reach the rendered output. Without it, the system-side `ScaleColor` modules and any `Color` attribute writes have no path into the material — they're computed but ignored.

**Where to wire `ParticleColor.RGB` depends on the renderer and shading model.** It always also feeds the alpha trunk via `ParticleColor.A`.

| Renderer / shading | `ParticleColor.RGB` typically wires into | Why |
|---|---|---|
| Sprite — Additive / Unlit Translucent | **Emissive trunk only** (`MP_EmissiveColor`) | No base-color input on unlit; emissive carries the color. |
| Sprite — Lit Translucent | **Both** Emissive and Base Color | Lit-translucent reads base color for lighting integration; emissive carries the self-illuminated component. The two together give per-particle color control over both shaded and additive contributions. |
| Mesh — Lit (Translucent or Opaque/Masked) | **Base Color** primarily; sometimes both | Mesh-rendered surfaces read base color for shading. Emissive is added when the mesh also carries a self-illuminated component. |
| Mesh — Translucent Additive | **Emissive trunk only** | Additive meshes (hero cores, blade sheen) work the same as additive sprites. |
| Decal (Deferred Decal domain) | **N/A — `ParticleColor` is not available** | Deferred decal materials don't have access to the `Particle*` material nodes. Use the decal-specific nodes (`DecalColor`, `Decal Lifetime Opacity`) instead. See the Decal-Specific Constraints section below. |

```
[base RGB] × ParticleColor.RGB → wires into Emissive and / or Base Color per the table above
[base A]   × ParticleColor.A   → continues into the alpha trunk
```

**Multiply `ParticleColor` in *before* the tint vector parameter** — the parameter is the master-level baseline; the particle color is the per-particle modulation.

The shading-model-dependent destination is the main fork. Other trunk pieces (sphere mask, dynamic parameter modulation, camera-distance fade) attach the same way regardless of where `ParticleColor.RGB` is wired. **Depth fade is the one exception** — it's translucent-only, so it can't appear on opaque or masked variants of the rows above (see the Depth Fade section).

### Dynamic Parameters — Niagara-to-Material Per-Particle Data

`MaterialExpressionDynamicParameter` exposes 4 named float channels that the Niagara `DynamicMaterialParameters` module binds to per-particle.

**Naming convention:** `Subject - Property` with a hyphen separator. Examples:

- `Emissive - LerpNoise`, `Emissive - NoiseOffsetX`, `Emissive - NoiseScale`
- `Smoke - DissolveLerpNoise`, `Smoke - DissolveNoiseOffsetX`
- Single-token semantic names: `FlickerFade`, `FlickerSpeed`, `Animation`, `ColorJitter`, `Emissive`, `NormalMultiplier`

**Avoid the default `Param1` / `Param2` / `Param3` / `Param4` names.** The Niagara-side `DynamicMaterialParameters` module binds by string match; semantic names make the binding self-documenting.

When more than 4 channels are needed, place a second `DynamicParameter` node with `parameterIndex = 1` (and a third with `parameterIndex = 2`, etc.) — each index group provides 4 fresh channels.

**Decal materials cannot use `DynamicParameter`.** Deferred Decal materials don't have access to per-particle dynamic parameter channels. Per-particle modulation on a decal must come from `DecalColor` and `Decal Lifetime Opacity` (see Decal-Specific Constraints below) or from material-instance parameters set per-spawn at the gameplay layer.

### Camera-Distance Fade

Stock-node graph for fading alpha when the camera is close enough that the card would punch into the lens:

```
CameraPositionWS ─┐
                  Distance ── Subtract ── Divide ── Saturate ── Multiply with alpha trunk
<position node>  ─┘    (CamDist)  (CamDist - NearStart)  (CamDist - NearStart) / (NearEnd - NearStart)
```

**Position node — pick the right one for the desired behavior:**

)NGSKILL")
		TEXT(R"NGSKILL(- **`ObjectPositionWS`** — the spawning actor / Niagara System component's world position. **Actor-centric, not per-particle** — every particle in the system reads the same value. The whole emitter fades in / out together as the actor moves through the camera-fade band. Use when the entire effect is treated as one unit (e.g. a system attached to the player).
- **`ParticlePositionWS`** — the per-particle world position. Each particle fades independently as it crosses the camera-fade band. Use when individual particles can be near-camera while others are far (large-volume drift, area-effect clouds).

These nodes return **world-space** positions. **If the fade math needs a per-particle position in a different space** (object-relative, camera-relative, custom), the world-space value has to be transformed into that space — typically via `TransformPosition` from World to the target space, or by subtracting another world-space reference (e.g. `ParticlePositionWS - ObjectPositionWS` for an object-relative offset). The node surface does not expose `Particle*` positions in non-world spaces directly.

**Parameter conventions:** `NearCameraFadeDistance`, `Cam Fade Length (S)`, `Cam Fade Offset (S)`, `Camera Fade Far Start`. (Several variants exist across libraries; pick one and apply consistently per master.)

### Decal-Specific Constraints

Deferred Decal materials run on a different rendering path than the other three renderer categories and have a distinct node surface. The constraints apply to **every** master targeted at the Decal renderer.

**Allowed blend modes:** `Translucent`, `AlphaComposite` (Premultiplied Alpha), or `ColoredTransmittance` only. Other blend modes (Opaque, Masked, Additive, Modulate) are not supported on the Decal domain. Set Material Domain to **Deferred Decal** before authoring.

**No `Particle*` nodes.** Decal materials cannot use `ParticleColor`, `ParticleSubUV`, `ParticlePositionWS`, or any other `MaterialExpressionParticle*` node. Per-particle data does not reach the Decal material through the same path as Sprite / Mesh / Ribbon.

**No `DynamicParameter` nodes.** Per-particle dynamic parameter channels are unavailable on Decal materials.

**Use the decal-specific nodes instead:**

- **`DecalColor`** — per-decal color input. The decal-domain analog of `ParticleColor`'s color role.
- **`Decal Lifetime Opacity`** — per-decal alpha-over-lifetime curve. The decal-domain analog of fade-driven opacity. Niagara feeds this from the particle's `NormalizedAge`.

**Per-decal modulation strategy.** When the decal needs color or intensity variation per spawn, drive it from material-instance parameters set by the gameplay / spawn layer (Material Instance Dynamic, parameter writes at spawn time) rather than reaching for `DynamicParameter`.

The Decal category skill (Niagara Material Decal) covers the full recipe; this section is the universal-fundamentals reminder that Decal masters live under a different rule set than Sprite, Mesh, and Ribbon.

### Branch Points — Static / Quality / Shading-Path Switches

Three branching constructs, all stock nodes:

- **`StaticSwitchParameter`** — compile-time branch driven by a Material Instance bool. Used for feature toggles (`Use GPU Particles`, `Use Eye Adaptation`, `Use Better Camera Fade`). Both branches compile but only one ships per instance; runtime cost is the chosen branch's cost.
- **`QualitySwitch`** — picks per Material Quality setting (Low / Medium / High / Epic). Drop into expensive subgraphs (per-pixel noise, fresnel, secondary texture samples) so Low quality skips them. Pair with the `_Low` parameter convention (`DepthFade_Low`, `Intensity_Low`).
- **`ShadingPathSwitch`** — picks per renderer (forward vs deferred). Used by cross-platform-shipping masters when forward and deferred need different output (e.g. different particle-light interaction).

**Recipe:** gate expensive layers behind `QualitySwitch`, expose the on / off as `StaticSwitchParameter`, and only reach for `ShadingPathSwitch` if forward-vs-deferred output genuinely differs.

---

## Cross-Skill Cross-References

The four category skills (Sprite Card, Mesh Particle, Ribbon, Decal) reference these universal patterns by name. When a category skill says "apply the emissive trunk" or "add depth fade", the canonical recipe lives here in this Fundamentals skill — not duplicated per category.

The category skills are responsible for the **per-renderer specifics**: which shading variants exist for that renderer, which canonical parameter set each variant ships, and the recipe-specific deviations from the universal patterns above.

---

## Summary Pattern Table

)NGSKILL")
		TEXT(R"NGSKILL(| Pattern | Stock node(s) | Where to apply |
|---|---|---|
| Emissive trunk + Inverse Eye Adaptation | `Multiply` chain + `EyeAdaptationInverse` (gated by `StaticSwitchParameter`) | Every emissive master |
| SubUV flipbook (simple) | `TextureSampleParameterSubUV` with `bBlend = true` | Simple sprite flipbooks |
| SubUV flipbook (motion vectors) | `Floor` / `Frac` + two `TextureSampleParameter2D` + `LinearInterpolate` + motion-vector sample | Hero smoke / quality flipbooks |
| Sphere mask radial alpha | `SphereMask` | Center-bright sprite cards (flares, halos, hot centers) |
| Depth fade | `DepthFade` | Almost every translucent master (Sprite, Mesh Translucent, Ribbon, Decal). Not allowed on Opaque or Masked. |
| Particle color | `ParticleColor` | Every non-Decal Niagara-targeted master. Destination (Emissive vs Base Color) is shading-model-dependent — see Particle Color section. Decal masters use `DecalColor` instead. |
| Per-particle data binding | `DynamicParameter` (semantic channel names) | Any non-Decal master that wants Niagara-side animated values. Decal masters cannot use `DynamicParameter`. |
| Camera-distance fade | `Distance` + `Saturate` + `Multiply` (with `ObjectPositionWS` or `ParticlePositionWS`) | Camera-near translucent cards |
| Quality / static / shading-path branches | `StaticSwitchParameter`, `QualitySwitch`, `ShadingPathSwitch` | Master-level feature gates |
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
