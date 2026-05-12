// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Material_SpriteCard.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Material_SpriteCard)

UNiagaraSkill_Material_SpriteCard::UNiagaraSkill_Material_SpriteCard()
{
	Description = TEXT("Authoring guidance for Sprite-renderer master materials and instances — the largest and most-used Niagara material category. Covers the three shading variants: Additive (flares, sparks, fire, hot-centers, halos, lens flares), Translucent Lit + Unlit pair (smoke, dust, soft glows), and Translucent Refraction (distortion, heat haze, shockwave). Provides step-by-step recipes for authoring a new master from stock nodes and step-by-step recipes for instancing off an existing master. Use whenever the requested look will be rendered by a Niagara Sprite renderer — camera-facing card, no 3D depth. Assumes the Niagara Material Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Material — Sprite Card

## When to Use This Category

Sprite Card masters drive the **Sprite renderer** — camera-facing cards, no 3D depth. The largest material category in any Niagara library. Covers:

- Additive surfaces — flares, sparks, fire, hot-centers, halos, lens flares, sub-UV streaks.
- Translucent body surfaces — smoke, dust, soft glows, fog cards, atmosphere cards.
- Refraction surfaces — heat haze, distortion ripples, shockwave fronts, cloak shimmer.

If the surface needs 3D shape per particle (chunks, debris, mesh smoke body), it's a Mesh particle — see Niagara Material Mesh Particle. If it's a connecting strip (trail, beam), it's a Ribbon — see Niagara Material Ribbon. If it's projected onto world geometry, it's a Decal — see Niagara Material Decal.

---

## Three Shading Variants

| Variant | Blend Mode | Shading Model | `ParticleColor.RGB` → | Used for |
|---|---|---|---|---|
| **Additive** | Additive (or Translucent with additive output) | Unlit | Emissive | Flares, sparks, fire, hot-centers, halos, lens flares, sub-UV streaks |
| **Translucent (Lit / Unlit pair)** | Translucent | Default Lit (Lit half) / Unlit (Unlit half) | Both Emissive and Base Color (Lit) / Emissive only (Unlit) | Smoke, dust, soft glows, fog cards |
| **Refraction** | Translucent | Unlit | (See variant section — refraction strength replaces emissive as the primary output) | Distortion, heat haze, shockwave fronts |

Pick a variant up front. A single master that gates between additive, translucent, and refraction via switches is a maintenance liability — the slots have different parameter expectations and different cost shapes.

---

## Before You Author or Instance

**Run Master Material Search first** (per the Fundamentals skill). The search is mandatory for both authoring and instancing — instancing off the wrong master ships the wrong shading model or blend mode and the visual breaks when paired with the rest of the asset's emitter set.

**For authoring a new master, the Master Material Authority STOP applies** — present the proposed recipe to the user and wait for explicit go-ahead before creating. This rule lives in the Fundamentals skill; this skill does not duplicate it but every authoring walkthrough below assumes the STOP has been taken and confirmed.

**For instancing an existing master, no STOP is required** — instances are the normal authoring surface. Create freely and override parameters per the walkthroughs below.

---

## Variant S1 — Additive

### When to use

The bright, glow-driving surface for any element that should *add* light to the scene rather than dim what's behind it. Hot-bright cards, where the read comes from intensity. Common subjects:

- **Flares** — central flash sprites, halos, lens flares. Often two-tone (Center + Edge).
- **Sparks** — small bright cards on spark emitters.
- **Fire body cards** — additive flame-flipbook layers.
- **Hot-centers** — the bright core of an explosion or muzzle flash.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `CenterColor` + `EdgeColor` | Vector | Tint(s). Two-tone form is the dominant flare / halo pattern. |
| `Intensity` *or* `CenterBrightness` + `EdgeBrightness` | Scalar | Emissive amplitude. |
| `CenterPower` + `EdgePower` | Scalar | Companion exponents on two-tone masters (controls falloff sharpness). |
| `Use Eye Adaptation` | Static switch (default true) | Per-instance opt-out for inverse adaptation compensation. |
| `Radius`, `Hardness` | Scalar | Sphere-mask radial falloff (when used). |
| `Depth Fade Distance` | Scalar | Depth fade. |
| `NearCameraFadeDistance` | Scalar | Camera-distance fade (when used). |
| `FlipbookSpeed` *or* SubUV bindings | Scalar / texture | When the card animates as a flipbook. |

### Authoring a new master — step-by-step

(After the Master Material Authority STOP has been confirmed.)

1. **Set Material domain and shading.** Material Domain = Surface. Shading Model = Unlit. Blend Mode = Additive (or Translucent with additive output if the project's convention favors that).
2. **Build the emissive trunk** per Fundamentals — Emissive Trunk:
   - `TextureSampleParameter2D` (or `TextureSampleParameterSubUV` if animated) for the source texture.
   - Multiply RGB by `ParticleColor.RGB`.
   - Multiply by the tint vector parameter (`Color`, or `CenterColor`/`EdgeColor` blended by a sphere-mask or noise lerp).
   - Multiply by the intensity scalar parameter (`Intensity`, or `CenterBrightness`/`EdgeBrightness` again blended).
   - Multiply by `EyeAdaptationInverse`, gated by `StaticSwitchParameter("Use Eye Adaptation", default true)`.
   - Connect to `MP_EmissiveColor`.
3. **Build the alpha trunk:**
   - Source alpha (typically `TextureSample.A`).
   - Multiply by `ParticleColor.A`.
   - If radial falloff is wanted: multiply by `SphereMask` driven from `TextureCoordinate(0)` per Fundamentals — Sphere Mask.
   - Add `DepthFade` per Fundamentals — Depth Fade (the master is in the translucent family, so depth fade is allowed and almost always wanted).
   - Optionally multiply by camera-distance fade per Fundamentals — Camera-Distance Fade.
   - Connect to `MP_Opacity`.
4. **Add `DynamicParameter`** with semantically-named channels per Fundamentals — Dynamic Parameters, if the consumer wants per-particle animated material values.
5. **Add `ParticleColor.A` and `ParticleColor.RGB` early** in their respective trunks, before any tint parameter, so per-particle modulation layers underneath master-level tuning.
6. **Save and validate** — confirm the master compiles, parameter set is named per conventions, and the static-switch defaults give the expected look without instance overrides.

### Instancing an existing master — step-by-step

)NGSKILL")
		TEXT(R"NGSKILL(1. **Master Material Search** confirmed by the user (per Fundamentals). Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Right-click the chosen master** in the content browser → Create Material Instance. (Or duplicate an existing nearby instance and re-parent if a near-variant already exists.)
3. **Name and locate the instance** per Fundamentals — Where to Put New Masters and Instances:
   - Generally-useful variant: same library subfolder as the master.
   - Per-cosmetic / per-weapon: inside the consuming asset's folder.
   - Per-system bespoke: co-located with the consuming Niagara System.
4. **Override parameters** to taste. Typical first overrides on an additive instance:
   - `Color` (or the Center/Edge pair) — the new tint.
   - `Intensity` — usually a scalar tuning pass against the new tint.
   - `Depth Fade Distance` — leave at the master's default unless the consuming context demands otherwise.
   - SubUV texture parameter — when the instance swaps the flipbook image.
5. **Validate in the consuming Niagara System.** Confirm the instance reads correctly against the rest of the emitter set; an instance can pass in isolation but break when layered.

---

## Variant S2 — Translucent (Lit + Unlit Pair)

### When to use

Soft, body-shaped surfaces that *occlude* what's behind them rather than adding to it. The Lit / Unlit pair convention applies — these masters ship as a pair from the start, not as a single master. See Fundamentals — Lit / Unlit Pairs for the rationale.

Common subjects:

- **Smoke** — the dominant use case. Sub-UV flipbook smoke is the norm.
- **Dust** — kicked-up dust, atmospheric dust, dust puffs.
- **Soft glows** — the diffuse halo around a hot-center (often paired with an Additive hot-center on the same emitter).
- **Fog cards** — atmospheric volume cards, mist layers.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `Tint` | Vector | Master tint. |
| `Intensity` | Scalar | Brightness multiplier (matters most on the Unlit half). |
| `Density` *or* `Opacity Scale` | Scalar | Master alpha multiplier. |
| `FlipbookSpeed` | Scalar | SubUV playback rate. |
| SubUV texture parameters | Texture / TextureObject | Flipbook image, motion vectors (Pattern B), or static texture. |
| `Depth Fade Distance` | Scalar | Depth fade — required on translucent. |
| `NearCameraFadeDistance` | Scalar | Camera-distance fade. |
| `Lit Contribution Scale` | Scalar | (Lit half only) optional damping of dynamic-light contribution. |
| `Use Eye Adaptation` | Static switch (default true) | Per-instance opt-out. Less load-bearing on the Unlit half but still recommended. |

### Authoring the Lit + Unlit pair — step-by-step

(After the Master Material Authority STOP has been confirmed.)

**Lit half:**

1. **Material domain / shading.** Material Domain = Surface. Shading Model = Default Lit. Blend Mode = Translucent.
2. **Build the SubUV sample** per Fundamentals — SubUV / Flipbook (Pattern A for simple smoke, Pattern B with motion vectors for hero smoke that would otherwise show ghosting).
3. **Build the color routing.** Multiply the SubUV RGB by `ParticleColor.RGB`, then by the master tint vector parameter. Wire the result into **both** `MP_EmissiveColor` (for the self-illuminated component) **and** `MP_BaseColor` (for the lit component). Per Fundamentals — Particle Color, Sprite — Lit Translucent uses both destinations.
4. **Build the alpha trunk.** SubUV alpha × `ParticleColor.A` × `Density` parameter → `DepthFade` → `MP_Opacity`.
5. **Add `EyeAdaptationInverse`** gated by `StaticSwitchParameter("Use Eye Adaptation", default true)` on the emissive contribution before `MP_EmissiveColor`.
6. **Add `DynamicParameter`** for any per-particle modulation (dissolve noise, color jitter, etc.) per Fundamentals.

**Unlit half:**

1. **Duplicate the Lit master** and rename with the `_Unlit` suffix.
2. **Change Shading Model to Unlit.** This severs the Base Color contribution.
3. **Remove the `MP_BaseColor` connection.** All color now flows through `MP_EmissiveColor`. Per Fundamentals — Particle Color, Sprite — Unlit Translucent uses Emissive only.
4. **Save the pair together.** Keep them in the same library subfolder.

### Instancing the Translucent pair — step-by-step

1. **Master Material Search** identifies both halves (Lit and Unlit).
2. **Choose one half per the consuming context** — Lit for surfaces that must integrate with surrounding lighting (interior smoke, vehicle exhaust, indoor explosion), Unlit for hero-readable surfaces in any lighting (outdoor explosion, muzzle flash, dust kickup). The pair is the choice; instances are off whichever half fits. Then **Instance Search** (per Fundamentals) on the chosen half — query and present existing instances. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
3. **Create Material Instance** on the chosen half. Locate per Fundamentals — Where to Put New Masters and Instances.
4. **Override parameters.** Typical translucent overrides:
   - `Color` / `Tint` — themed reskin.
   - `Density` — match the consuming context's smoke thickness.
   - SubUV texture parameters — swap the flipbook for a thematically-correct smoke / dust texture.
   - `Depth Fade Distance` — usually the master's default is fine.
5. **If the same look needs both Lit and Unlit halves** in different consumer contexts, ship a matched pair of instances — `MI_FooSmoke_Lit_Inst` off the Lit master and `MI_FooSmoke_Unlit_Inst` off the Unlit master, with identical parameter overrides on both. Don't fork from a single master and try to gate via switch.

---

## Variant S3 — Refraction

### When to use

)NGSKILL")
		TEXT(R"NGSKILL(Surfaces that *bend* what's behind them rather than emit or occlude. The material samples and offsets the scene-color buffer rather than producing color directly. Common subjects:

- **Heat haze** — visible refraction over hot surfaces, near explosions, around vehicle exhausts.
- **Shockwave fronts** — radial distortion ring expanding outward from a blast.
- **Distortion ripples** — magic effect refraction, cloak shimmer, water-disturbance ripples.

These are sprite cards with a different output: instead of driving emissive or base color, the master drives the engine's `MP_Refraction` output.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Refraction Strength` | Scalar | Master amplitude of the UV displacement. |
| `Edge Soften` | Scalar | Falloff at the edge of the refraction card so it doesn't terminate hard. |
| Distortion texture parameter | Texture / TextureObject | The normal-map or displacement texture supplying the per-pixel offset direction. |
| `Scale Over Life` curve / scalar | Scalar | When the refraction surface expands (shockwave). |
| `Depth Fade Distance` | Scalar | Depth fade (translucent — allowed). |

### Authoring a new master — step-by-step

(After the Master Material Authority STOP has been confirmed.)

1. **Material domain / shading.** Material Domain = Surface. Shading Model = Unlit. Blend Mode = Translucent.
2. **Sample the distortion texture.** `TextureSampleParameter2D` (typically a normal map). Read RG channels for the per-pixel UV displacement direction.
3. **Apply the strength multiplier.** Multiply the RG sample by the `Refraction Strength` scalar parameter. Optionally scale by `ParticleColor.A` so per-particle alpha drives refraction strength along with opacity.
4. **Wire to `MP_Refraction`.** The output is the per-pixel UV offset that the engine applies to the scene-color sample behind the surface.
5. **Build the alpha trunk** as on a translucent sprite — typically `SphereMask` (radial fade for ring shapes) × `Edge Soften` curve × `DepthFade` → `MP_Opacity`. The alpha governs how much the refraction is composited over the underlying scene; opacity does still matter for refraction surfaces.
6. **Emissive output is typically left at zero** — refraction surfaces don't emit. If a faint colored fringe is wanted (a very slight glow on the shockwave ring, for example), build a tiny emissive trunk with `EyeAdaptationInverse` per Fundamentals — only on the fringe, not the refraction itself. Per Fundamentals — Inverse Eye Adaptation, the rule is less load-bearing for pure refraction but still applies to any emissive component.
7. **`DynamicParameter`** can drive `Refraction Strength` per-particle (e.g. fade refraction over the particle's lifetime via a `FlickerFade`-style channel), or animate edge softness.

### Instancing a refraction master — step-by-step

1. **Master Material Search** confirmed. Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Create Material Instance.** Locate per Fundamentals.
3. **Override parameters.** Typical refraction overrides:
   - `Refraction Strength` — usually the only floor-and-ceiling tune. Too much produces nausea; too little is invisible.
   - Distortion texture — swap for a thematically-correct distortion shape (radial for shockwave, swirly for heat haze, sharp-edged for water).
   - `Edge Soften` — match the consuming context's edge expectation.
4. **Validate against the underlying scene.** Refraction breaks if the scene behind it is uniform (no detail to refract); test against a complex-textured background, not a flat one.

---

## Common Pitfalls

- **Wrong variant for the look.** Most "this looks wrong" sprite-card complaints trace back to using the wrong variant. Hot-center cards must be Additive; smoke must be Translucent; distortion must be Refraction. Don't try to fake one variant with another — the parameter sets and cost shapes don't match.
- **Shipping only one half of the Lit / Unlit pair.** Translucent Lit and Translucent Unlit are siblings. Shipping only one forces every consumer to either accept the wrong shading or fork the master. Per Fundamentals — Lit / Unlit Pairs, ship as a pair from the start.
- **`ParticleColor.RGB` wired to the wrong destination.** Lit Translucent must wire to **both** Emissive and Base Color; Unlit Translucent and Additive wire to Emissive only. See Fundamentals — Particle Color for the table. Wiring Lit Translucent to Emissive only produces particles that don't respond to dynamic lights; wiring Unlit Translucent to Base Color only produces particles that don't appear at all.
- **`DepthFade` on Refraction.** Allowed (translucent family) and almost always wanted — refraction cards punch into walls just like translucent sprites.
- **Missing `EyeAdaptationInverse` on emissive masters.** A bright additive flare in a dark scene gets dimmed by adaptation; one in a bright scene becomes invisible. The rule applies to additive sparks, fire, hot-centers — every emissive variant. See Fundamentals — Inverse Eye Adaptation.
- **Default `Param1`/`Param2` names on `DynamicParameter`.** The Niagara-side `DynamicMaterialParameters` module binds by string match; default names provide no semantics. See Fundamentals — Dynamic Parameters for the `Subject - Property` naming convention.
- **Sub-UV master with `SubImageSize` left at (1,1) on the renderer.** Niagara-side configuration; not a material-side bug, but a frequent cause of "the flipbook isn't animating." See Niagara Renderers — SubUV Hard Dependencies for the Niagara-side wiring.

---

## Cross-References

)NGSKILL")
		TEXT(R"NGSKILL(- **Niagara Material Fundamentals** — assumed loaded. Universal stock-node patterns (emissive trunk, Inverse Eye Adaptation, SubUV variants, sphere mask, depth fade, particle color routing table, dynamic parameters, camera-distance fade, switches), naming conventions, library locations, Master Material Search, and the Master Material Authority STOP.
- **Niagara Material Mesh Particle** — for surfaces that need 3D shape per particle (chunks, debris, mesh hero cores, mesh smoke body). The additive-mesh and lit-mesh recipes share the parameter shapes of S1 and S2 but ship on a Mesh renderer.
- **Niagara Material Ribbon** — for connecting strips (trails, beams, lightning splines).
- **Niagara Material Decal** — for surfaces projected onto world geometry. Different rule set entirely (no `ParticleColor`, no `DynamicParameter`, decal-specific blend modes).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
