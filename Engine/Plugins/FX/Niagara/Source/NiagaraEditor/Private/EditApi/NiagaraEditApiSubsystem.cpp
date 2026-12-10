// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiSubsystem.h"

#include "EditApi/NiagaraEditApiAssets.h"
#include "EditApi/NiagaraEditApiCodeModules.h"
#include "EditApi/NiagaraEditApiCompilation.h"
#include "EditApi/NiagaraEditApiEmitters.h"
#include "EditApi/NiagaraEditApiEventHandlers.h"
#include "EditApi/NiagaraEditApiLightweight.h"
#include "EditApi/NiagaraEditApiLiterals.h"
#include "EditApi/NiagaraEditApiParameterBindings.h"
#include "EditApi/NiagaraEditApiRenderers.h"
#include "EditApi/NiagaraEditApiScripts.h"
#include "EditApi/NiagaraEditApiSimulationStages.h"
#include "EditApi/NiagaraEditApiSystems.h"
#include "EditApi/NiagaraEditApiStacks.h"
#include "EditApi/NiagaraEditApiUserParameters.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiSubsystem)

void UNiagaraEditApiSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Assets = NewObject<UNiagaraEditApiAssets>(this);
	CodeModules = NewObject<UNiagaraEditApiCodeModules>(this);
	Compilation = NewObject<UNiagaraEditApiCompilation>(this);
	Emitters = NewObject<UNiagaraEditApiEmitters>(this);
	EventHandlers = NewObject<UNiagaraEditApiEventHandlers>(this);
	Lightweight = NewObject<UNiagaraEditApiLightweight>(this);
	Literals = NewObject<UNiagaraEditApiLiterals>(this);
	ParameterBindings = NewObject<UNiagaraEditApiParameterBindings>(this);
	Renderers = NewObject<UNiagaraEditApiRenderers>(this);
	Scripts = NewObject<UNiagaraEditApiScripts>(this);
	SimulationStages = NewObject<UNiagaraEditApiSimulationStages>(this);
	Systems = NewObject<UNiagaraEditApiSystems>(this);
	Stacks = NewObject<UNiagaraEditApiStacks>(this);
	UserParameters = NewObject<UNiagaraEditApiUserParameters>(this);
}
