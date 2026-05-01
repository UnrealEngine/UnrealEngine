// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_CoordinateSpaces.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_CoordinateSpaces)

UNiagaraSkill_CoordinateSpaces::UNiagaraSkill_CoordinateSpaces()
{
	Description = TEXT("Understanding and manipulating transform coordinate spaces in Niagara — Local Space (particles relative to the system origin, inheriting movement and rotation), World Space (absolute world coordinates, fixed regardless of system movement), and Simulation Space (context-dependent, toggles between World and Local based on the emitter's Local Space flag). Use this skill when authoring or debugging effects whose particles need specific coordinate-space behavior — character-attached effects in Local Space, environmental effects in World Space, mixed-mode emitters using Simulation Space — or when investigating why a force, velocity, or position attribute behaves unexpectedly relative to the system or world origin. Also covers per-module coordinate-space defaults (Gravity defaults to World, Add Velocity defaults to Local) and the Position-vs-Vector type distinction for LWC compliance.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Coordinate Spaces

Defines the coordinate system for particle simulations, dictating how positions and transforms are interpreted.

* **Local Space:** Particles are relative to the Niagara system origin, inheriting its movement and rotation. Best for effects attached to moving objects.
* **World Space:** Particles use absolute world coordinates, remaining fixed regardless of system movement. Best for environmental effects like smoke or trails.
* **Simulation Space:** A context-dependent setting that toggles between World and Local based on the emitter's **Local Space** flag.

#### Key Logic
* **Local:** Inherits system transforms.
* **World:** Isolates particles from system movement.
* **Simulation:** Respects the emitter-level Local Space override.

#### Module Interactions
Modules can operate in independent spaces:
Example 1: **Gravity** defaults to **World Space** (defined by Coordinate Space input), allowing particles in a **Local** emitter to fall toward the ground naturally regardless of the system’s orientation.
Example 2: **Add Velocity** defaults to **Local Space** (defined by Rotation Coordinate input), conforming velocity to the system's orientation regardless of the emitter's Local Space setting.

> [!IMPORTANT]
> **Position types are special.** Maintain **Position** data types to ensure **Large World Coordinate (LWC)** compliance. Do not convert to **Vector** unless no other option exists.

---

## Related topics

- **Niagara Fundamentals** — assumed loaded. The Type System note (use `NiagaraPosition` not `FVector` for 3D positions) intersects directly with the LWC rules here.
- **Niagara HLSL** — the CPU/GPU compatibility rules for HLSL expressions intersect with the coordinate-space distinctions when an expression touches positions.
- **Lead+Trail setup** and **Beam** — both touch the LWC Position-vs-Vector distinction in their per-tick position-write recipes.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
