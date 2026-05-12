// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Toolset_Component.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Toolset_Component)

UNiagaraSkill_Toolset_Component::UNiagaraSkill_Toolset_Component()
{
	Description = TEXT("Overview of the Niagara Component toolset — runtime read/write of a Niagara Component's User Parameters and System assignment. Consult when the user wants to drive an effect from gameplay at runtime, swap a System on a live actor, or inspect / set User Parameters on a placed effect.");
	Instructions = TEXT(R"NGSKILL(
# Niagara Component Toolset Overview

This toolset operates on `UNiagaraComponent` instances at runtime, not on Niagara System assets.

- **System assignment** — assign or swap the Niagara System a component uses.
- **User Parameter inspection** — enumerate the User Parameters the component currently has.
- **User Parameter read/write** — get or set a specific User Parameter on the live component.

## Component vs. System

- A **Niagara System** is the asset (the template). Edit it via the System Toolset.
- A **Niagara Component** is the runtime instance. Edits via this toolset apply per-instance overrides; the underlying System asset is not modified.

## When to call

- Driving an effect's parameters from gameplay code at runtime.
- Swapping a System on a placed actor (e.g. changing a torch from "lit" to "extinguished").
- Reading the current state of a placed effect for inspection or debugging.

## Avoid

- Editing the System asset through this toolset. Asset-level changes belong to the System Toolset.
- Calling SetVariable for a parameter that doesn't exist on the underlying System — the component carries only the User Parameters defined by its assigned asset.

---

## Related skills

- **Niagara Fundamentals** — core Niagara vocabulary, especially for understanding User Parameters.
- **Niagara Performance and Optimizations** — runtime performance considerations when driving effects from gameplay.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
