// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Material_Ribbon.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Material_Ribbon)

UNiagaraSkill_Material_Ribbon::UNiagaraSkill_Material_Ribbon()
{
	Description = TEXT("Authoring guidance for Ribbon-renderer master materials and instances — extruded strips that follow an ordered list of particles. Covers two recipe variants — Trail (gradient ramp along the ribbon's V axis; melee / cosmetic / projectile trails, smoke trails, swing arcs) and Beam (animated noise / world-space displacement; beams, lasers, lightning splines, channeled energy beams) — plus the ribbon-specific constraints that distinguish Ribbon authoring from Sprite (no `SubUVAnimation` flipbook support, no Renderer Visibility Tag). Provides step-by-step recipes for authoring a new master from stock nodes and for instancing off an existing master. Use whenever the requested look will be rendered by a Niagara Ribbon renderer — a connecting strip rather than a card or mesh. Assumes the Niagara Material Fundamentals skill is loaded.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Material — Ribbon

## When to Use This Category

Ribbon masters drive the **Ribbon renderer** — particles extruded into a continuous strip along an ordered ribbon path. Distinct from sprites (camera-facing cards) and meshes (3D shapes per particle). The ribbon's geometry is derived from the particle list; the master's job is to texture and shade the strip.

Covers:

- **Trails** — connecting strips that follow a moving lead. Melee swing arcs, cosmetic weapon trails, projectile wakes, smoke trails.
- **Beams** — connecting strips between two world-space points. Lasers, energy beams, channeled tethers.
- **Lightning splines** — beams with animated noise displacement for the lightning-arc look.

If the surface is a card (smoke, flares), it's a Sprite — see Niagara Material Sprite Card. If it's a 3D shape per particle, it's a Mesh — see Niagara Material Mesh Particle. If it's projected onto world geometry, it's a Decal — see Niagara Material Decal.

---

## Two Recipe Variants

| Variant | Blend Mode | Shading Model | `ParticleColor.RGB` → | Used for |
|---|---|---|---|---|
| **Trail (gradient ramp)** | Translucent (additive output) | Unlit | Emissive | Melee / cosmetic / projectile trails, smoke trails, swing arcs |
| **Beam (animated noise / spline)** | Translucent (additive output) | Unlit | Emissive | Beams, lasers, lightning splines, channeled energy beams |

Both variants are typically **additive Unlit** — ribbons are bright, glow-driving surfaces that should not receive scene lighting. A Lit Translucent ribbon variant is rare and usually the wrong call; treat it as a special case, not a default.

The two variants differ in how the texture is sampled:

- **Trail** uses a static gradient ramp texture sampled along the ribbon's V axis (across the ribbon's width / fade direction). The look comes from the ramp shape and the per-particle ribbon width.
- **Beam** uses noise textures, often animated by world-space displacement, scrolling UVs, or per-tick offsets. The look comes from the animated noise rather than a static ramp.

---

## Ribbon-Specific Constraints

A few quirks to know before authoring or instancing.

**Ribbon UVs run along U (length of ribbon) and V (across width).** A standard `TextureCoordinate(0)` reads (U, V) — U increases along the ribbon's length, V crosses its width. The gradient-ramp pattern depends on this: sample the gradient texture using V to fade across the ribbon's width.

**No `SubUVAnimation` flipbook.** Ribbon renderers do not support the per-particle SubUV animation pipeline that sprites use. If a flipbook-style animated ribbon is wanted, the animation has to come from material-side texture scrolling (UV pan over time) or animated-noise sampling, not from the Niagara `SubUVAnimation` module.

**Ribbon Renderer Visibility Tag is not supported.** Sprite, Mesh, and Light renderers support a `Renderer Visibility Tag` value; Ribbon does not. To split a ribbon stream by per-particle attribute, use ribbon-ID disambiguation (separate ribbon IDs) on the Niagara emitter side rather than visibility tags.

**`ParticleColor` is available** on Ribbon — same rules as Sprite Additive (wire to Emissive only). `DynamicParameter` is also available — same rules as elsewhere.

**`DepthFade` is allowed and recommended.** Ribbons are translucent and exhibit the same card-cuts-into-wall artifact at near-geometry. Apply per Fundamentals — Depth Fade.

---

## Before You Author or Instance

**Run Master Material Search first** (per the Fundamentals skill). Mandatory for both authoring and instancing.

**Master Material Authority STOP applies to authoring.** See Fundamentals.

---

## Variant R1 — Trail (Gradient Ramp)

### When to use

The dominant ribbon use case. A ribbon following a moving point (a swung weapon's blade, a projectile, a vehicle's wake, a smoke trail). The visual is an additive strip whose width and color fade along the ribbon's length and across its width.

Common subjects:

- **Melee swing trails** — anim-notify-driven ribbon following a weapon's blade socket.
- **Cosmetic trails** — themed weapon / character trails reskinned via instance parameters.
- **Projectile trails** — ribbons trailing a moving projectile actor.
- **Smoke trails** — additive smoke ribbon laid behind an attached emitter.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `Tint` | Vector | Master tint. |
| `Intensity` | Scalar | Emissive amplitude. |
| `Use Eye Adaptation` | Static switch (default true) | Per-instance opt-out. |
| Ramp texture parameter | Texture / TextureObject | The gradient sampled across the ribbon's V axis. The instance-level swap point for visual variety. |
| Detail texture parameter (optional) | Texture / TextureObject | Secondary noise / detail sampled along U for additional visual interest. |
| `Width Over Life` *(Niagara-side)* | Scalar | Drives the ribbon's width via `ScaleRibbonWidth`. The material reacts to whatever width Niagara provides; the parameter lives on the Niagara side, not the material. |
| `Depth Fade Distance` | Scalar | Depth fade. |
| `Opacity Curve` *(via DynamicParameter)* | Float channel | Fade-over-life via a Niagara-side curve channel. |

### Authoring a new master — step-by-step

(After the Master Material Authority STOP has been confirmed.)

)NGSKILL")
		TEXT(R"NGSKILL(1. **Material domain / shading.** Material Domain = Surface. Shading Model = Unlit. Blend Mode = Translucent (additive output via the emissive trunk).
2. **Sample the gradient ramp.** `TextureSampleParameter2D` with `TextureCoordinate(0)` as the UV input. The ramp texture is typically authored to be read along V — light at the center, dark at the edges, or any other across-width gradient. If a U-axis gradient is also wanted (fade along the ribbon's length), provide a second sample or use a 2D ramp.
3. **Build the emissive trunk.** Ramp RGB × `ParticleColor.RGB` × tint vector × intensity scalar × `EyeAdaptationInverse` (gated). → `MP_EmissiveColor`. Per Fundamentals — Emissive Trunk and Particle Color (Ribbon as Sprite-additive equivalent: Emissive only).
4. **Build the alpha trunk.** Ramp alpha × `ParticleColor.A` × `DepthFade` → `MP_Opacity`.
5. **Optional detail layer.** Add a second `TextureSampleParameter2D` with U-scrolling UVs (multiply U by `Time` to scroll along the ribbon's length) — useful for animated-energy trails. Multiply the detail into the emissive trunk between particle color and tint.
6. **`DynamicParameter`** for per-particle modulation. Useful channels: `OpacityCurve` (fade over life), `WidthScale` (when the material wants to contribute to width — usually Niagara handles width directly via `ScaleRibbonWidth`).

### Instancing — step-by-step

1. **Master Material Search** confirmed. Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Create Material Instance.** Locate per Fundamentals.
3. **Override parameters.** Typical first overrides:
   - `Color` / `Tint` — themed reskin.
   - Ramp texture — swap for a thematically-correct gradient (sharp-edged for hard-edged trails, soft for diffuse, multi-tone for two-color trails).
   - Detail texture (when used) — swap for the desired noise pattern.
   - `Intensity` — tune against the new tint.
4. **Niagara-side note.** The Niagara emitter's `ScaleRibbonWidth` taper and the `ScaleColor` curve drive the ribbon's spatial fade; the material multiplies these via `ParticleColor` and width-driven UVs. An instance can pass in isolation but produce the wrong look if the emitter side is missing the width taper — verify both sides.

---

## Variant R2 — Beam (Animated Noise / Spline)

### When to use

Connecting strips between two anchored points, often with animated noise displacement for the beam / lightning look. The ribbon is anchored to source and endpoint (rather than following a moving lead), and the strip is shorter-lived than a trail. Common subjects:

- **Energy beams** — channeled abilities, sustained energy connections between caster and target.
- **Lasers** — sharp narrow beams, typically held a few frames.
- **Lightning splines** — animated noise across the ribbon's length produces the lightning-arc shape.
- **Tether ribbons** — connecting two characters with a visible gameplay link.

### Parameter set (typical)

| Parameter | Type | Purpose |
|---|---|---|
| `Color` *or* `Tint` | Vector | Master tint. |
| `Intensity` | Scalar | Emissive amplitude. |
| `Noise Frequency` | Scalar | UV scale on the noise sampler — controls how busy the noise pattern reads. |
| `Noise Amplitude` | Scalar | Strength of the noise's contribution to color / displacement. |
| `Jitter Speed` | Scalar | Time multiplier on the noise UV pan. |
| Noise texture parameter | Texture / TextureObject | The noise sample. Often a tiling perlin or worley noise. |
| `Use Eye Adaptation` | Static switch (default true) | Per-instance opt-out. |
| `Depth Fade Distance` | Scalar | Depth fade. |

### Authoring a new master — step-by-step

(After the Master Material Authority STOP has been confirmed.)

1. **Material domain / shading.** Material Domain = Surface. Shading Model = Unlit. Blend Mode = Translucent (additive output).
2. **Sample the noise texture with animated UVs.** `TextureCoordinate(0)` × `Noise Frequency` scalar gives the base UV; add `Time` × `Jitter Speed` scalar to U (or V) for the scroll. Sample `TextureSampleParameter2D` with the resulting UV.
3. **Optional: world-space displacement instead of UV scroll.** Replace the UV with a world-space sample driven by `AbsoluteWorldPosition` — this gives lightning-style noise that doesn't slide visibly when the camera moves. More expensive; reserve for hero beams.
4. **Build the emissive trunk.** Noise sample × `ParticleColor.RGB` × tint × intensity × `EyeAdaptationInverse` (gated) → `MP_EmissiveColor`.
5. **Build the alpha trunk.** Noise alpha × `ParticleColor.A` × `Noise Amplitude` (so amplitude affects opacity falloff, not just color) × `DepthFade` → `MP_Opacity`. For a lightning-spline look, multiply by a thin centerline mask to keep the noise contained near the ribbon's center axis.
6. **`DynamicParameter`** for per-particle modulation. A common channel is `BeamFlicker` driven by a Niagara-side curve for randomized intensity flicker.
7. **Two-anchor consideration.** Beams are typically authored as a 2-particle ribbon (source + endpoint) — the ribbon's V axis remains the across-width direction; the U axis runs from source to endpoint. The noise UV scroll along U produces the moving-down-the-beam read.

### Instancing — step-by-step

)NGSKILL")
		TEXT(R"NGSKILL(1. **Master Material Search** confirmed. Then **Instance Search** (per Fundamentals) — query and present existing instances of the chosen master. If an existing instance fits, use it directly and the steps below are skipped. Continue only when the user confirms a new instance is needed.
2. **Create Material Instance.** Locate per Fundamentals.
3. **Override parameters.** Typical:
   - `Color` — themed (orange laser, blue energy, green poison).
   - `Noise Frequency` and `Noise Amplitude` — tune for the desired noise read (high-frequency lightning vs low-frequency rolling energy).
   - `Jitter Speed` — fast for crackling lightning, slow for steady beams.
   - Noise texture — swap when a different noise character is wanted.

---

## Common Pitfalls

- **Reaching for `SubUVAnimation` on a ribbon.** Not supported. Animated content on a ribbon comes from material-side texture scrolling or animated-noise sampling, not from the Niagara `SubUVAnimation` module. If a flipbook is required, the surface is probably a sprite, not a ribbon.
- **Lit Translucent shading model.** Ribbons are typically additive Unlit. A Lit Translucent ribbon is rare and usually wrong — the additive nature is what gives ribbons their characteristic glow.
- **Ribbon Renderer Visibility Tag.** Ribbon does not support the visibility tag mechanism that Sprite, Mesh, and Light support. To split a ribbon stream, use ribbon-ID disambiguation on the Niagara side.
- **Trail width baked into the master.** The ribbon's per-particle width is set on the Niagara side via `ScaleRibbonWidth` (and the `Width Over Life` curve). The material doesn't need to compute width — it just textures whatever width Niagara provides. Don't try to drive width from inside the master.
- **`ParticleColor.RGB` to Base Color.** Ribbons are Unlit; there is no Base Color destination. Wire `ParticleColor.RGB` to Emissive only.
- **Missing `EyeAdaptationInverse`.** Same rule as every emissive master. See Fundamentals — Inverse Eye Adaptation.
- **Default `Param1`/`Param2` names on `DynamicParameter`.** See Fundamentals — Dynamic Parameters for the `Subject - Property` naming convention.

---

## Cross-References

- **Niagara Material Fundamentals** — assumed loaded. Universal stock-node patterns, naming conventions, library locations, Master Material Search, Master Material Authority STOP.
- **Niagara Material Sprite Card** — for camera-facing card surfaces. R1 (Trail) shares the additive emissive shape of S1 (Sprite Additive) but ships on a Ribbon renderer.
- **Niagara Material Mesh Particle** — for 3D-shape-per-particle surfaces.
- **Niagara Material Decal** — for surfaces projected onto world geometry.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
