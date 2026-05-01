// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_SpriteTumbling.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_SpriteTumbling)

UNiagaraSkill_SpriteTumbling::UNiagaraSkill_SpriteTumbling()
{
	Description = TEXT("Explains how to set up and tune tumbling/spinning rotation on Niagara sprite particles using the AerodynamicDrag → SolveForcesAndVelocity → AlignSpriteToMeshOrientation pipeline. Use when creating or debugging effects that require particles to visibly spin as they move (confetti, leaves, debris, petals, etc.).");
	Instructions = TEXT(R"NGSKILL(
# Niagara Sprite Tumbling

This skill covers how to make sprite particles visibly tumble/spin as they fall or move, using the GPU-compatible mesh orientation pipeline.

---

## When this applies

Sprite tumbling is a *technique*, not a use case. Reach for it whenever the look calls for sprite particles that visibly rotate in 3D as they move, in any of the following contexts:

- **Ambient drifters** — leaves, paper, petals, snow flakes, confetti drifting in wind. Primary consumer; see Niagara Ambient Drift.
- **Explosion-ejected confetti / paper debris** — celebratory explosions, party-popper bursts, document-stack hits. See Niagara Explosion.
- **Impact-ejected lightweight debris** — paper, petals, leaves kicked up by impacts on stacks of paper, foliage strikes, clothing-hit reactions. See Niagara Impact.
- **Magic / cosmetic flair** — tumbling glyphs, spinning runes, rotating ability tokens that should read as 3D rather than 2D billboards.

Anywhere the same 3-module pipeline is the right answer, this skill applies. The pipeline is unchanged across consumers — only the surrounding emitter recipe differs.

---

## The Tumbling Pipeline

Sprite tumbling in Niagara is driven by a four-module chain. All four must be present and correctly configured:

1. **InitialMeshOrientation** (Particle Spawn) — Sets a random starting orientation for each particle.
2. **AerodynamicDrag** (Particle Update) — Applies torque (rotational force) driven by the particle's velocity, causing it to spin. Also applies linear drag.
3. **SolveForcesAndVelocity** (Particle Update) — Integrates the angular velocity into `Particles.MeshOrientation`. Must come **after** AerodynamicDrag.
4. **AlignSpriteToMeshOrientation** (Particle Update) — Reads `Particles.MeshOrientation` and orients the sprite accordingly. Must come **after** SolveForcesAndVelocity.

This chain is the correct GPU-compatible approach for per-particle sprite tumbling. Do **not** use Sprite Rotation Rate alone if you want full 3D tumbling — that only rotates the sprite in 2D screen space.

**CRITICAL** - Inspect the state of the emitter before adding more modules. Do not add duplicates. If a Drag module already exists ASK PERMISSION before replacing it with AerodynamicDrag.

---

## Key Inputs to Tune on AerodynamicDrag

| Input | Purpose | Typical Range (confetti/leaves) |
|---|---|---|
| **Rotation Strength Min** | Minimum torque applied per frame | 2 – 4 |
| **Rotation Strength Max** | Maximum torque applied per frame | 5 – 8 |
| **Aerodynamic Rotational Drag** | How quickly spin decelerates over time | 0.01 – 0.05 |

- **Low Rotation Strength + high Rotational Drag** → slow, quickly-damped spin (heavy debris)
- **High Rotation Strength + low Rotational Drag** → vigorous persistent tumbling (confetti, light petals)

---

## Square / Uniform Sprite Size for Confetti

To render confetti as squares (1:1 aspect ratio), use **Random Uniform** sprite size mode in `InitializeParticle`. This writes equal width and height automatically. The `ScaleSpriteSize` module with a uniform curve will also scale both axes identically.

Real-world confetti size is 3–5 cm → set Uniform Sprite Size Min/Max to **3–5** (1 unit = 1 cm in Unreal).

---

## Sprite Renderer: Alignment and Facing Mode

For tumbling to display correctly, the Sprite Renderer's **Alignment** and **FacingMode** properties must be set appropriately. Both default to **`Automatic`**, which is the recommended setting for tumbling effects.

### Alignment
Controls how the sprite's "up" axis (imagine an arrow pointing up on the texture) is oriented relative to particle attributes.

| Value | Behavior |
|---|---|
| **`Automatic`** ✅ | Selects between `Unaligned` and `CustomAlignment` depending on whether the `SpriteAlignment` particle attribute binding is valid. When `AlignSpriteToMeshOrientation` is present, `Particles.SpriteAlignment` is written, so `Automatic` correctly activates `CustomAlignment` and respects the mesh orientation. |
| `Unaligned` | Sprite up-axis is always screen-up. Ignores any alignment attribute. Tumbling will appear flat/locked. |
| `VelocityAligned` | Sprite up-axis aligns to the particle's velocity direction. |
| `CustomAlignment` | Explicitly reads `Particles.SpriteAlignment` to orient the sprite. Equivalent to what `Automatic` resolves to when the tumbling pipeline is active. |

### FacingMode
Controls how the sprite billboard orients itself relative to the camera.

| Value | Behavior |
|---|---|
| **`Automatic`** ✅ | Selects between `FaceCamera` and `CustomFacingVector` depending on whether the `SpriteFacing` particle attribute binding is valid. When `AlignSpriteToMeshOrientation` is present, `Particles.SpriteFacing` is written, so `Automatic` correctly activates `CustomFacingVector` and uses the mesh orientation to tilt the sprite away from purely facing the camera, producing realistic 3D tumbling. |
| `FaceCamera` | Sprite always fully faces the camera. Combined with rotation this gives 2D spin only — no 3D tilt. |
| `FaceCameraPlane` | Faces the camera plane (no parallax tilt). |
| `CustomFacingVector` | Explicitly reads `Particles.SpriteFacing`. Equivalent to what `Automatic` resolves to when the tumbling pipeline is active. |
| `FaceCameraPosition` | Faces directly toward the camera position rather than the camera plane. |
| `FaceCameraDistanceBlend` | Blends between `FaceCameraPlane` and `FaceCameraPosition` based on distance. |

### Key Rule
**Always verify `Alignment` and `FacingMode` are set to `Automatic` (or `CustomAlignment`/`CustomFacingVector` explicitly) when using the tumbling pipeline.** If either is left at a non-custom mode (e.g. `Unaligned`, `FaceCamera`), the sprite will ignore `Particles.SpriteAlignment` / `Particles.SpriteFacing` and tumbling will not display correctly regardless of how the modules are configured.

---

## Notes

)NGSKILL")
		TEXT(R"NGSKILL(- The `AerodynamicDrag` module automatically enables the rotational solver in `SolveForcesAndVelocity` when rotation inputs are non-zero — no need to manually toggle a 'Manually Enable Rotational Solver' flag.
- `Particles.MeshOrientation` is the shared attribute written by the solver and read by `AlignSpriteToMeshOrientation`. Do not rename or remove it.
- `AlignSpriteToMeshOrientation` writes both `Particles.SpriteAlignment` and `Particles.SpriteFacing`, which are then consumed by the renderer via its bindings. With `Automatic` mode on both renderer properties, this entire chain is self-configuring.
- This pipeline works on **GPU simulation**. On CPU, the same approach applies but verify `AlignSpriteToMeshOrientation` is available.
- For purely 2D spin (billboard rotation only), use a **Sprite Rotation Rate** module instead — simpler but less realistic.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded.
- **Niagara Authoring Rules** — Script Stack Ordering: the force/velocity-adders-before-`SolveForcesAndVelocity`, modulators-after rule applies to the tumbling pipeline (with the additional constraint that `AlignSpriteToMeshOrientation` must come after the solve, since it reads `Particles.MeshOrientation`).
- **Niagara Renderers** — Sprite renderer Alignment / FacingMode settings are part of the tumbling pipeline; the renderer-side configuration is covered there.
- **Ambient Drift** — the primary consumer of this pipeline. Leaves, paper, petals, and other tumbling drifters use the chain documented here.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
