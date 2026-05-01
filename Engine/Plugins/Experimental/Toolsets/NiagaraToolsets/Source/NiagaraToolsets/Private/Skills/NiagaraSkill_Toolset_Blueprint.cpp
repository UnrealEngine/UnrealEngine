// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_Toolset_Blueprint.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Blueprint.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_Toolset_Blueprint)

UNiagaraSkill_Toolset_Blueprint::UNiagaraSkill_Toolset_Blueprint()
{
	Description = TEXT("Overview of the Niagara Blueprint toolset — creating Blueprint actor wrappers around Niagara Systems or Components. Consult when the user wants a reusable Blueprint-based effect actor, designable parameters via Blueprint, or any case described as \"wrap this effect in a Blueprint\".");
	Instructions = TEXT(R"NGSKILL(
# Niagara Blueprint Toolset Overview

This toolset constructs Blueprint actor wrappers around Niagara content. Two construction entry points are exposed:

- **From a System asset** — builds a Blueprint actor whose root `NiagaraComponent` is configured to use the given System.
- **From an existing Component** — builds a Blueprint actor that mirrors a placed component's configuration (System reference plus any current overrides).

## What a Blueprint wrapper buys you

- Designable defaults: User Parameters become Blueprint-editable variables.
- Blueprint-callable methods: enable / disable, override variables, swap systems at runtime.
- Reusability: a normal actor that can be placed in levels, attached to other actors, or spawned by gameplay code.

## When to use

- The user wants the effect as a placeable actor with designer-friendly knobs.
- The effect needs to be driven by Blueprint or other gameplay code.
- A team workflow benefits from Blueprint-level customisation rather than asset-level edits.

## When NOT to use

- The effect is a one-shot played from existing gameplay code that already knows how to spawn a Niagara System — a wrapper would be unnecessary indirection.

---

## Related skills

- **Niagara Fundamentals** — core Niagara vocabulary.
- **Niagara Blueprint Interop** — rules for bridging Blueprint with Niagara variables and User Parameters.
- **Niagara Performance and Optimizations** — performance considerations when designing reusable Blueprint-wrapped effects.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
