// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Reference.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Reference)

UNiagaraSkill_Reference::UNiagaraSkill_Reference()
{
	Description = TEXT("General Niagara reference data — currently the Real-World Scale Reference (centimeter and centimeter/second tables for picking realistic particle dimensions and velocities under Unreal's 1 unit = 1 cm convention). Designed to grow over time as additional reference tables and lookups are added. Consult before setting any particle scale, mesh scale, sprite size, or initial velocity so particles aren't accidentally sub-centimeter or unrealistically slow.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Reference

## Real-World Scale Reference

**Always derive particle sizes from real-world dimensions. Never guess small.**

Unreal uses **1 unit = 1 cm**. Particle scale below 1.0 produces sub-centimeter particles — almost always unintentionally tiny. Estimate the real-world size in cm; set scale min/max to that range. If your scale values are below **5** for anything larger than a spark or dust mote, they're almost certainly too small.

| Particle | Real-world | Scale |
|---|---|---|
| Spark / ember | 0.5–2 cm | 0.5–2 |
| Dust mote / fine debris | 1–3 cm | 1–3 |
| Confetti piece | 3–5 cm | 3–5 |
| Leaf / petal | 5–15 cm | 5–15 |
| Small rock / chunk | 10–30 cm | 10–30 |
| Fireball / explosion core | 50–300 cm | 50–300 |

Velocity (1 unit/s = 1 cm/s):

| Motion | Speed |
|---|---|
| Gentle float / drift | 20–100 cm/s |
| Slow fall / flutter | 50–200 cm/s |
| Moderate burst / toss | 200–600 cm/s |
| Energetic burst / explosion | 600–2000 cm/s |
| Fast projectile / shockwave | 2000–10000 cm/s |
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
