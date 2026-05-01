// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Material_MeshParticle.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Material_MeshParticle)

UNiagaraSkill_Material_MeshParticle::UNiagaraSkill_Material_MeshParticle()
{
	Description = TEXT("Authoring guidance for Mesh-renderer master materials and instances — particles that render as 3D meshes rather than camera-facing cards. Covers the three shading variants: Translucent Additive (hero cores, blade sheen, energy bursts), Translucent Lit (volumetric mesh smoke body, fog body), and Masked / Alpha-tested two-sided (debris, leaves, petals, confetti, shrapnel). Provides step-by-step recipes for authoring a new master from stock nodes and for instancing off an existing master. Use whenever the requested look will be rendered by a Niagara Mesh renderer — particles with 3D shape, often physically reactive. Assumes the Niagara Material Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Material — Mesh Particle

## When to Use This Category

Mesh Particle masters drive the **Mesh renderer** — particles that render as 3D meshes per particle. Distinct from sprite cards in three ways: the surface has actual 3D shape, lighting reads on the mesh's normals (when Lit), and physically-reactive collision is meaningful. Covers:

- **Hero core surfaces** — bright additive 3D shapes for explosion cores, blade sheens, energy bursts.
- **Volumetric body surfaces** — Lit mesh smoke / fog cubes that read scene lighting and integrate with surrounding atmospherics.
- **Debris surfaces** — masked / alpha-tested chunks that fall, collide, and bounce. Leaves, petals, confetti, shrapnel.

If the surface is a 2D card (smoke, flares, sparks), it's a Sprite — see Niagara Material Sprite Card. If it's a connecting strip, it's a Ribbon — see Niagara Material Ribbon. If it's projected onto world geometry, it's a Decal — see Niagara Material Decal.

---

## Three Shading Variants

| Variant | Blend Mode | Shading Model | `ParticleColor.RGB` → | Used for |
|---|---|---|---|---|
| **Translucent Additive** | Translucent (additive output) | Unlit | Emissive | Hero cores, blade sheens, energy bursts |
| **Translucent Lit** | Translucent | Default Lit | Both Emissive and Base Color | Volumetric mesh smoke body, fog body |
| **Masked / Alpha-tested** | Masked | Default Lit (Two-Sided) | Base Color (primarily); sometimes both | Debris, leaves, petals, confetti, shrapnel |

The Masked variant is the only one in the four-recipe framework where `DepthFade` cannot be used — Masked is opaque-to-the-depth-test by design, and `DepthFade` requires the translucent rendering path. See Fundamentals — Depth Fade.

---

## Before You Author or Instance

**Mesh particle look comes from the static mesh asset, not the material.** See Niagara Renderers — Mesh renderer — look comes from the mesh asset. For most "this mesh looks wrong" cases the right move is to swap the static mesh asset (different shape, different bake, different baked-in material), not to author a new material instance. This skill applies when a renderer-side material is genuinely needed — typically because the mesh's baked material doesn't fit the Niagara use, doesn't expose the per-particle attributes (`ParticleColor` / `DynamicParameter`) the emitter wants to drive, or because the same mesh needs different materials across consuming systems.

**Run Master Material Search first** (per the Fundamentals skill). The search is mandatory for both authoring and instancing.

**Master Material Authority STOP applies to authoring** — present the recipe and wait for explicit go-ahead. See Fundamentals.

**Instancing does not require the STOP** — instances are the normal authoring surface.

---

## Variant M1 — Translucent Additive (Hero Core / Blade Sheen)

### When to use

Bright, bloom-driving 3D surfaces. The mesh is a 3D shape (sphere for explosion cores, blade-shaped for sheens, custom-authored for energy bursts) but the shading is purely additive — the surface adds light to whatever's behind it. Common subjects:

- **Hero explosion cores** — the bright sphere mesh that briefly inflates and fades.
- **Blade sheens** — the edge-glow on a swung weapon, anchored to a blade-shaped mesh.
- **Energy bursts** — radial bright shapes on ability casts.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `Tint` | Vector | Master tint. |
| `Intensity` *or* `Emissive Intensity` | Scalar | Bright amplitude. Drives bloom heavily. |
| `Use Eye Adaptation` | Static switch (default true) | Per-instance opt-out. |
| `Scale Over Life` | Scalar / curve binding | When the mesh inflates / shrinks over lifetime. |
| `Depth Fade Distance` | Scalar | Depth fade — required (translucent). |
| Texture parameter (optional) | Texture / TextureObject | If the hero core has a noise / detail overlay. |

### Authoring a new master — step-by-step

(After the Master Material Authority STOP has been confirmed.)

1. **Material domain / shading.** Material Domain = Surface. Shading Model = Unlit. Blend Mode = Translucent (additive output via the emissive trunk; do not enable the deprecated Additive blend mode).
2. **Build the emissive trunk** per Fundamentals — Emissive Trunk. The same shape as a Sprite Additive: texture (optional) × `ParticleColor.RGB` × tint × intensity × `EyeAdaptationInverse` (gated) → `MP_EmissiveColor`.
3. **Build the alpha trunk.** Source alpha (often `1.0` for solid mesh cores, scaled by `ParticleColor.A`) × `DepthFade` → `MP_Opacity`. If the mesh is a sphere with a falloff toward its silhouette, multiply by a `Fresnel` node for a smooth edge.
4. **`DynamicParameter`** for per-particle modulation (intensity flicker, color jitter) per Fundamentals — Dynamic Parameters.
5. **Mesh-side note:** the mesh asset's normals shape how the additive surface reads at glancing angles. A faceted sphere reads differently than a smooth one even at the same shading model — the master's job is just to drive emissive; the mesh asset's job is to drive shape.

### Instancing — step-by-step

1. **Master Material Search** confirmed. Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Create Material Instance.** Locate per Fundamentals — Where to Put New Masters and Instances.
3. **Override parameters.** Typical first overrides:
   - `Color` — themed reskin.
   - `Intensity` — tune against the new tint and the consuming Niagara System's expected bloom budget.
   - Mesh choice — the **mesh asset is set on the Niagara Mesh renderer, not on the material**. The material doesn't know which mesh it's applied to.
4. **Validate.** Hero cores are bloom-heavy; over-instancing on intensity blows out bloom downstream.

---

)NGSKILL")
		TEXT(R"NGSKILL(## Variant M2 — Translucent Lit (Volumetric Body)

### When to use

Mesh-shaped surfaces that read scene lighting — the 3D analog of a Translucent Lit sprite, but the mesh provides actual volume rather than a flat card. Common subjects:

- **Volumetric mesh smoke body** — bespoke chunky-body layer for explosions where flat sprite smoke isn't enough.
- **Fog body** — large-volume fog cubes / spheres that integrate with atmospheric lighting.
- **Plasma / energy field bodies** — translucent volumes that should respond to nearby light sources.

This variant is bespoke compared to M1 and M3 — most explosions and most smoke effects use sprite-rendered translucent (S2 in the Sprite Card skill) rather than mesh-rendered. Reach for M2 only when the volumetric read genuinely needs 3D shape.

**No `Collision` module on the consuming Niagara emitter.** Mesh-rendered smoke / fog bodies do not bounce off geometry — physically-reactive collision is the wrong tool here. Collision belongs on M3 (debris).

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `Tint` | Vector | Master tint. Wires to both Base Color and Emissive. |
| `Density` | Scalar | Master alpha multiplier. |
| `Intensity` | Scalar | Self-illuminated component (rarely large; the mesh is mostly lit). |
| `Lit Contribution Scale` | Scalar | Optional damping of dynamic-light contribution. |
| `Depth Fade Distance` | Scalar | Depth fade — required. |
| `Use Eye Adaptation` | Static switch (default true) | Per-instance opt-out. |

### Authoring — step-by-step

(After the Master Material Authority STOP has been confirmed.)

1. **Material domain / shading.** Material Domain = Surface. Shading Model = Default Lit. Blend Mode = Translucent.
2. **Build the color routing.** Source texture (or constant color for purely-lit volumes) × `ParticleColor.RGB` × tint vector. Wire the result into **both** `MP_BaseColor` (for the lit component, primary) and `MP_EmissiveColor` (for the self-illuminated component, scaled by the intensity scalar). Per Fundamentals — Particle Color, Mesh — Lit Translucent uses both destinations.
3. **Add `EyeAdaptationInverse`** on the emissive contribution before `MP_EmissiveColor`, gated by `StaticSwitchParameter("Use Eye Adaptation", default true)`.
4. **Build the alpha trunk.** Source alpha × `ParticleColor.A` × `Density` → `DepthFade` → `MP_Opacity`.
5. **`DynamicParameter`** for any per-particle modulation per Fundamentals.
6. **No SubUV.** Volumetric mesh body usually doesn't animate via flipbook — the volumetric read comes from 3D shape and lighting. If a flipbook is wanted, the surface is probably a sprite, not a mesh.

### Instancing — step-by-step

1. **Master Material Search** confirmed. Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Create Material Instance.** Locate per Fundamentals.
3. **Override parameters.** Typical:
   - `Color` / `Tint` — themed.
   - `Density` — match consuming context.
   - `Intensity` — usually small; the lit component carries the read.

---

## Variant M3 — Masked / Alpha-tested (Debris)

### When to use

Physically-reactive 3D chunks. The surface is opaque-to-the-depth-test (Masked blend mode), with alpha cutout for thin shapes (leaves, petals, confetti) and full opacity for solid debris (rocks, shrapnel, wood chips). Common subjects:

- **Mesh shrapnel** — the gravity-and-collision-driven 3D debris from explosions.
- **Surface-aware debris** — wood chips on wood, sparks-and-shavings on metal, etc.
- **Leaves, petals, confetti** — thin two-sided masked debris.
- **Falling debris / destruction chunks** — solid masked debris.

The fingerprint of an M3 surface on the Niagara side is the `Collision` + `InitialMeshOrientation` + `UpdateMeshOrientation` triplet plus `KillParticles` for end-of-life cleanup. The material side complements this with masked alpha and (for thin debris) two-sided rendering.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `Tint` | Vector | Master tint. Wires to Base Color (primarily). |
| `Mask Threshold` | Scalar | Alpha cutout threshold. Higher = more cut-away. |
| `Roughness` | Scalar | Lit shading parameter. |
| `Specular` | Scalar | Lit shading parameter. |
| Texture parameter (Albedo) | Texture / TextureObject | Surface diffuse. |
| Texture parameter (Normal, optional) | Texture / TextureObject | Surface normal. |

**No `DepthFade`.** Masked is opaque-to-the-depth-test, and `DepthFade` requires the translucent path — adding it produces a compile error. See Fundamentals — Depth Fade.

### Authoring — step-by-step

(After the Master Material Authority STOP has been confirmed.)

)NGSKILL")
		TEXT(R"NGSKILL(1. **Material domain / shading.** Material Domain = Surface. Shading Model = Default Lit. Blend Mode = Masked. **Two-Sided = true** for thin debris (leaves, petals, confetti); false for solid debris (rocks, shrapnel).
2. **Build the base color routing.** Source albedo texture × `ParticleColor.RGB` × tint vector → `MP_BaseColor`. For surface variants where the same master serves multiple debris types, the per-variant texture comes from a `TextureObjectParameter` swapped on the instance.
3. **Optional emissive.** If the debris should glow (hot shrapnel, sparking metal), add a small emissive trunk with `EyeAdaptationInverse` per Fundamentals. Most debris is non-emissive.
4. **Wire the alpha mask.** Source albedo alpha (or a separate mask texture) → `Mask Threshold` scalar → `MP_OpacityMask`. Niagara's `ScaleColor` can still affect the mask via `ParticleColor.A` if the consumer wants per-particle dissolve; multiply `ParticleColor.A` into the mask before the threshold compare.
5. **Wire normals** if the surface has a normal map: `TextureSampleParameter2D` (Sampler Type = Normal) → `MP_Normal`.
6. **Roughness and Specular** as scalar parameters; default values matched to the typical debris (rough wood ~0.8, smooth metal ~0.3).
7. **`DynamicParameter`** for per-particle modulation if needed (e.g. fade-out via animated mask threshold).

### Instancing — step-by-step

1. **Master Material Search** confirmed. Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Create Material Instance.** Locate per Fundamentals.
3. **Override parameters.** Typical:
   - Albedo texture — swap for the per-surface variant.
   - Normal texture (when present) — swap to match.
   - `Color` — usually a subtle tint adjustment, not a wholesale recolor (debris shouldn't drift far from the surface it represents).
   - `Roughness` — match the surface (rougher for wood, smoother for metal).
4. **Surface-aware debris note:** the consuming Niagara emitter typically uses a Mesh renderer with a Meshes array, one entry per surface variant. Each entry's material can come from the mesh asset's bake or from the renderer's Override Material. The Meshes array does not support per-index material override. If the project's debris convention requires per-variant material, ship one Mesh renderer per surface (using Visibility Tag to gate which renders) rather than relying on the Meshes array. See Niagara Renderers for the Meshes array and Visibility Tag mechanics.

---

## Common Pitfalls

- **Mixing M1 (additive) with a Lit shading model.** Hero cores must be Unlit + Translucent — they're additive. Setting Shading Model to Default Lit on a hero core makes it dim and weird; the surface should *add* light, not receive it.
- **`Collision` on M2 (lit volumetric smoke body).** Mesh smoke does not bounce off geometry. Collision is M3-only. If the consuming emitter has Collision on a mesh smoke body, that's a Niagara-side bug, not a material bug — but the master should not be authored to expect collision-driven attributes.
- **`DepthFade` on M3 (Masked debris).** Compile error. Masked is opaque-to-the-depth-test; `DepthFade` requires translucent. See Fundamentals — Depth Fade. The absence of depth fade on M3 is correct, not an oversight.
- **Two-Sided false on thin debris.** Leaves and confetti viewed from behind read as invisible if Two-Sided is false. Set Two-Sided = true for any thin masked debris; false is correct only for solid chunks.
- **`ParticleColor.RGB` wired to Emissive only on M2 (Lit smoke).** Lit Translucent must wire to **both** Emissive and Base Color. Wiring to Emissive only produces particles that don't respond to dynamic lights — the whole point of choosing M2 over M1 was the lit shading.
- **Missing `EyeAdaptationInverse` on M1 / on M3's emissive trunk.** Same rule as everywhere else: bright emissive without inverse adaptation gets dimmed in dark scenes and lost in bright ones. See Fundamentals — Inverse Eye Adaptation.
- **Instance switching the mesh asset.** The mesh is set on the Niagara Mesh renderer, not on the material instance. A material instance can swap textures and tune parameters; the mesh shape is the renderer's concern.

---

## Cross-References

- **Niagara Material Fundamentals** — assumed loaded. Universal stock-node patterns, naming conventions, library locations, Master Material Search, Master Material Authority STOP.
- **Niagara Material Sprite Card** — for camera-facing card surfaces. The S1 (Additive) and S2 (Lit Translucent) recipes share the parameter shapes of M1 and M2 but ship on a Sprite renderer; pick the renderer first, then the variant.
- **Niagara Material Ribbon** — for connecting strips.
- **Niagara Material Decal** — for surfaces projected onto world geometry. Different rule set entirely.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
