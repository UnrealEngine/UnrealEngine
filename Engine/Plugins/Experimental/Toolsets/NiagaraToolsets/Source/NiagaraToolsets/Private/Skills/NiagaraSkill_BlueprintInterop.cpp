// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_BlueprintInterop.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Blueprint.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_BlueprintInterop)

UNiagaraSkill_BlueprintInterop::UNiagaraSkill_BlueprintInterop()
{
	Description = TEXT("Rules for bridging Blueprint with Niagara — disambiguating Blueprint variables from Niagara User Parameters, the Int32 trick for enum SetVariables, and the `User.`-prefix pitfall in Set Niagara Variable Blueprint nodes. Consult any time a Blueprint reads or writes a Niagara parameter.");
	Instructions = TEXT(R"NGSKILL(
# Blueprint / Niagara Interop

- If a variable could be either a Blueprint variable or a Niagara User Parameter, ask for clarification before acting.
- Set a Niagara user parameter from Blueprint via the `Set Niagara Variable` node (type-specific variants).
  - **Parameter name:** no `User.` prefix — pass just the name (`Color`, not `User.Color`).
  - **Enums:** no enum-specific variant exists. Use the `Int32` variant and wire the enum value directly — Niagara converts internally.
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Blueprint::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
