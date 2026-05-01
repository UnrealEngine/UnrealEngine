// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Material_Decal.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Material_Decal)

UNiagaraSkill_Material_Decal::UNiagaraSkill_Material_Decal()
{
	Description = TEXT("**Master Material and Instance authoring** for Niagara Particle Decal effects — the shader/material side of a surface projected onto world geometry by a Niagara Decal renderer. Covers the additive surface stamp recipe and the constraints unique to the Deferred Decal material domain (no `Particle*` nodes, no `DynamicParameter`, restricted blend modes, and the decal-specific `DecalColor` / `Decal Lifetime Opacity` node surface). Provides step-by-step recipes for authoring a new master from stock nodes and for instancing off an existing master. Use whenever the work involves creating, modifying, or instancing a Decal-domain master material for bullet holes, scorch marks, footprints, ground-projected status markers, or surface energy stamps. **For the Niagara EMITTER side** (spawn, lifetime, location, the renderer choice between Niagara Decal renderer / sprite-with-decal-material / mesh-with-flat-plane, the no-solver rule, surface-variant patterns) **see Niagara Decal — load both when authoring a decal effect end-to-end.** Assumes the Niagara Material Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Material — Particle Decal

## When to Use This Category

Decal masters drive the **Niagara Decal renderer** — surfaces projected onto world geometry. The decal is a deferred surface stamp; it doesn't render as a card or a mesh, it modifies the GBuffer of the geometry behind it. Common subjects:

- **Bullet holes** — small surface marks at impact points.
- **Scorch marks** — burnt patches after explosions, fire damage stains.
- **Footprints** — character / vehicle footprints on the ground.
- **Blood splats** — blood pooling on surfaces after impacts.
- **Ground-projected status markers** — a glowing footprint under a buffed actor, a colored disc marking an area effect.
- **Surface energy stamps** — temporary glowing marks on hit surfaces from energy weapons or abilities.

If the surface is a card (smoke, flares), it's a Sprite — see Niagara Material Sprite Card. If it's a 3D shape per particle, it's a Mesh — see Niagara Material Mesh Particle. If it's a connecting strip, it's a Ribbon — see Niagara Material Ribbon.

---

## The Decal-Specific Constraint Set

Decal materials live under a different rule set than Sprite, Mesh, and Ribbon. **The full constraint set is documented in the Fundamentals skill — Decal-Specific Constraints.** Restated here as a checklist for the authoring walkthrough:

- **Material Domain = Deferred Decal.** Set this first; without it the rest of the rules are irrelevant.
- **Allowed Blend Modes:** `Translucent`, `AlphaComposite` (Premultiplied Alpha), or `ColoredTransmittance` only. Other blend modes (Opaque, Masked, Additive, Modulate) are not supported on the Decal domain.
- **No `Particle*` nodes.** `ParticleColor`, `ParticleSubUV`, `ParticlePositionWS`, `ParticleRandom`, and any other `MaterialExpressionParticle*` node will not work on a Deferred Decal master. Per-particle data does not reach the decal material through the same path as Sprite / Mesh / Ribbon.
- **No `DynamicParameter`.** Per-particle dynamic parameter channels are unavailable. Per-decal modulation comes from `DecalColor`, `Decal Lifetime Opacity`, and material-instance parameters set by the gameplay layer (Material Instance Dynamic).
- **Use the decal-specific nodes:**
  - **`DecalColor`** — per-decal color input. The decal-domain analog of `ParticleColor`'s color role.
  - **`Decal Lifetime Opacity`** — per-decal alpha-over-lifetime curve. Niagara feeds this from the particle's `NormalizedAge`.

These constraints apply to **every** Decal master. The recipe below is built around them.

---

## Single Recipe — Additive Surface Stamp

The dominant Decal use case. A surface stamp that fades over the decal particle's lifetime. Variants of this recipe cover scorch marks, bullet holes, footprints, ground glows, and most other Decal-driven looks.

A purely "shaded surface decal" (modifying the geometry's normal / roughness / base color rather than emitting) is also possible on the Deferred Decal domain, but it's a less common Niagara use case and follows the same wiring shape with the outputs targeting the relevant material attributes (`MP_BaseColor`, `MP_Normal`, `MP_Roughness`) instead of `MP_EmissiveColor`. Skill content below focuses on the additive surface stamp; the shaded variant is a parameter-set divergence, not an architectural divergence.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `Tint` | Vector | Master tint. Multiplied with `DecalColor` for per-decal color modulation. |
| `Intensity` | Scalar | Emissive amplitude. |
| `Use Eye Adaptation` | Static switch (default true) | Per-instance opt-out. |
| Decal texture parameter | Texture / TextureObject | The stamp shape — bullet hole, scorch silhouette, footprint, energy ring. |
| `Lifetime Fade Curve` | (handled by `Decal Lifetime Opacity`) | The per-decal alpha-over-lifetime shape. |
| `Edge Soften` | Scalar | Softens the stamp's outer edge. |
| Optional normal texture parameter | Texture / TextureObject | When the decal modifies the surface normal (impact dent, footprint indent). |
| Optional `Roughness` / `Specular` | Scalar | When the decal modifies surface shading rather than just emitting. |

---

## Authoring a New Master — Step-by-Step

(After the Master Material Authority STOP has been confirmed. The STOP applies to Decal masters the same as the other three categories — see Fundamentals — Master Material Authority.)

)NGSKILL")
		TEXT(R"NGSKILL(1. **Set Material Domain.** **Deferred Decal**. This is mandatory; the rest of the recipe assumes the domain is set.
2. **Set Blend Mode.** `Translucent`, `AlphaComposite` (Premultiplied Alpha), or `ColoredTransmittance` per the consuming context's compositing requirement. `Translucent` is the most common for additive surface stamps.
3. **Set Shading Model.** Unlit (for additive surface stamps). Default Lit if the decal is modifying the underlying geometry's shading.
4. **Sample the decal texture.** `TextureSampleParameter2D` reads the stamp shape. UV input is `TextureCoordinate(0)` — the decal's projection UV is automatically supplied by the Decal renderer.
5. **Build the color routing using `DecalColor`** (not `ParticleColor`):
   - Decal texture RGB × `DecalColor.RGB` × master tint vector parameter (`Color`) × `Intensity` scalar parameter × `EyeAdaptationInverse` (gated by `StaticSwitchParameter("Use Eye Adaptation", default true)`).
   - Wire to `MP_EmissiveColor` for additive surface stamps. Per Fundamentals — Particle Color (Decal row): `ParticleColor` is unavailable; `DecalColor` plays the analogous role.
6. **Build the alpha trunk using `Decal Lifetime Opacity`** (not `ParticleColor.A`):
   - Decal texture alpha × `DecalColor.A` × `Decal Lifetime Opacity` × `Edge Soften` (typically a sphere mask or radial gradient at the edge of the stamp).
   - Wire to `MP_Opacity`.
7. **Optional normal output.** If the decal modifies the underlying surface's normal (impact dent, footprint indent): sample a normal-map `TextureSampleParameter2D` (Sampler Type = Normal) and wire to `MP_Normal`. The normal output blends with the underlying geometry's normal per the Decal Blend Mode.
8. **Optional shading attributes.** For decals that modify base color or roughness on the underlying surface, set Shading Model = Default Lit, and wire `MP_BaseColor` / `MP_Roughness` / `MP_Specular` from corresponding parameters.
9. **No `DynamicParameter`** — the engine does not support it on Deferred Decal materials. Per-particle modulation comes from `DecalColor` and `Decal Lifetime Opacity` (both fed by Niagara's particle attributes), and from material-instance parameters set per-spawn at the gameplay layer.
10. **No `DepthFade`** — Deferred Decals already integrate with scene depth via the projection mechanism; `DepthFade` is unnecessary and conceptually incompatible with the decal compositing path.

---

## Instancing an Existing Decal Master — Step-by-Step

1. **Master Material Search** confirmed (per Fundamentals). For Decal-domain masters, the search-results table should include a column or note flagging Material Domain = Deferred Decal so the right master is identified — instancing a Sprite or Mesh master into a Niagara Decal renderer slot will not produce a working decal. Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Create Material Instance.** Right-click the chosen Decal master → Create Material Instance.
3. **Locate the instance** per Fundamentals — Where to Put New Masters and Instances:
   - Generally-useful variant: same library subfolder as the master (typically `ParticleDecal/`).
   - Per-cosmetic / per-weapon: inside the consuming asset's folder.
   - Per-system bespoke: co-located with the consuming Niagara System.
4. **Override parameters.** Typical first overrides on a Decal instance:
   - `Color` / `Tint` — themed.
   - Decal texture parameter — swap for the desired stamp shape (different bullet hole texture, different scorch silhouette).
   - `Intensity` — tune against the new tint.
   - `Edge Soften` — match the consuming context.
5. **For per-spawn modulation** that can't be baked into a single instance (e.g. each footprint should be a slightly different shade), the gameplay layer should use a Material Instance Dynamic (MID) and set the parameters per spawn at the call site. This is the substitute for `DynamicParameter` on the Decal domain.

---

## Niagara-Side Pairing

A Decal master is only half the story; the consuming Niagara emitter has to be set up correctly:

- **Renderer.** Niagara Decal renderer (not Sprite, Mesh, or Ribbon).
- **`Decal Attributes` module.** Pair the Decal renderer with the `Decal Attributes` module on Particle Spawn (and Particle Update for time-varying values) so the renderer reads the right particle attributes for color, lifetime, and projection bounds. See Niagara Renderers — Decal renderer attributes for the canonical pattern.
- **Particle Update — no solver, no force adders, no velocity adders.** Decals don't move once placed; the position is set once at spawn from the hit location and never changes. See the Niagara Decal skill for the full Niagara-side recipe.

The Niagara Decal class skill covers the Niagara-side architecture; this material skill covers the master / instance side. The two are designed to be loaded together when authoring a Decal effect.

---

## Common Pitfalls

)NGSKILL")
		TEXT(R"NGSKILL(- **Trying to use `ParticleColor`.** It does not work on Deferred Decal masters. The compile won't necessarily produce a hard error in every engine version, but the values will not flow through. Use `DecalColor` instead. See Fundamentals — Decal-Specific Constraints.
- **Trying to use `DynamicParameter`.** Same — the channels do not reach Decal masters. For per-particle modulation, route through `DecalColor` / `Decal Lifetime Opacity` or set Material Instance Dynamic parameters at the gameplay layer.
- **Wrong Blend Mode.** Opaque, Masked, Additive, and Modulate are not supported on the Deferred Decal domain. Use `Translucent`, `AlphaComposite`, or `ColoredTransmittance`. See Fundamentals — Decal-Specific Constraints.
- **Forgetting to set Material Domain.** A Surface-domain master that a Niagara Decal renderer references will not project correctly. The Material Domain switch is the load-bearing one; everything else flows from it.
- **Reaching for `DepthFade`.** Not applicable on Deferred Decals — the projection mechanism integrates with depth natively. Adding `DepthFade` is conceptually wrong here even if it doesn't always produce a compile error on the Decal domain.
- **Missing `EyeAdaptationInverse` on additive surface stamps.** The same rule as elsewhere — bright emissive without inverse adaptation gets dimmed in dark scenes and lost in bright ones. See Fundamentals — Inverse Eye Adaptation.
- **Trying to drive per-decal animation from inside the material.** Most per-decal animation should come from `Decal Lifetime Opacity` (which Niagara feeds from `NormalizedAge`) rather than from material-side time-based math. Material-side `Time` works but is less aligned with the per-decal lifecycle.

---

## Cross-References

- **Niagara Material Fundamentals** — assumed loaded. Universal stock-node patterns, naming conventions, library locations, Master Material Search, Master Material Authority STOP, and the canonical Decal-Specific Constraints section.
- **Niagara Material Sprite Card** — for camera-facing card surfaces. The decal silhouette texture is sometimes shared with a Sprite Additive variant of the same look (e.g. an explosion ships both a sprite-rendered hot-center and a decal-rendered scorch mark).
- **Niagara Material Mesh Particle** — for 3D-shape-per-particle surfaces.
- **Niagara Material Ribbon** — for connecting strips.
- **Niagara Decal** — the Niagara-side class skill for Decal effects (renderer choice, no-solver rule, surface-variant patterns). Pairs with this materials skill when authoring a complete Decal effect.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
