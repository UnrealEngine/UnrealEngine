// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiSubsystem.h"

#include "EditApi/NiagaraEditApiLightweight.h"
#include "EditApi/NiagaraEditApiParameterBindings.h"
#include "EditApi/NiagaraEditApiSimulationStages.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiSubsystem)

void UNiagaraEditApiSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Lightweight = NewObject<UNiagaraEditApiLightweight>(this);
	ParameterBindings = NewObject<UNiagaraEditApiParameterBindings>(this);
	SimulationStages = NewObject<UNiagaraEditApiSimulationStages>(this);
}
