// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiSubsystem.h"

#include "EditApi/NiagaraEditApiParameterBindings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiSubsystem)

void UNiagaraEditApiSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ParameterBindings = NewObject<UNiagaraEditApiParameterBindings>(this);
}
