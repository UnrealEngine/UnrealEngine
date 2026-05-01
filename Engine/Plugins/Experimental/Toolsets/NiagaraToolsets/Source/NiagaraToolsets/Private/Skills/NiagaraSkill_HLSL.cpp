// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraSkill_HLSL.h"
#include "NiagaraToolset_Info.h"
#include "NiagaraToolset_System.h"
#include "NiagaraToolset_Component.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraSkill_HLSL)

UNiagaraSkill_HLSL::UNiagaraSkill_HLSL()
{
	Description = TEXT("Constraints on HLSL Expression Stack Inputs in Niagara — the single-rvalue form, CPU VM function restrictions (`smoothstep` and other complex shader intrinsics not supported on the CPU VM), and scope-visibility rules across script levels. Consult when writing an HLSL input on a Niagara Stack Input or when an HLSL expression needs to compile on both CPU and GPU sim targets.");
	Instructions = TEXT(R"NGSKILL(
# Niagara HLSL Expressions

**HLSL is a last resort.** Hard to read and maintain. Prefer Dynamic Inputs or module configuration.

When unavoidable:

- Single rvalue expression of the correct type. No variable declarations or `return`.
- **Must compile on both CPU and GPU.** Users may switch sim target at any time. The CPU VM doesn't fully implement HLSL — avoid complex shader intrinsics (e.g. `smoothstep`); stick to basic arithmetic and common math/trig (`sin`, `cos`, `rcp`, `abs`, `min`, `max`). If a function fails to compile on CPU, replace with basic math.
- Can reference variables in the current scope and above (Particle scripts can read `Emitter.Age`; Emitter scripts cannot read `Particles.NormalizedAge`).
)NGSKILL");
	Toolsets.Add(UNiagaraToolset_Info::StaticClass());
	Toolsets.Add(UNiagaraToolset_System::StaticClass());
	Toolsets.Add(UNiagaraToolset_Component::StaticClass());
}
