// Copyright Epic Games, Inc. All Rights Reserved.

#include "Subsystems/PCGEditorSubsystem.h"

#if WITH_EDITOR

void UPCGEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	IPCGBaseSubsystem::InitializeBaseSubsystem();
}

void UPCGEditorSubsystem::Deinitialize()
{
	IPCGBaseSubsystem::DeinitializeBaseSubsystem();
	Super::Deinitialize();
}

void UPCGEditorSubsystem::Tick(float DeltaTime)
{
	IPCGBaseSubsystem::Tick();
}

ETickableTickType UPCGEditorSubsystem::GetTickableTickType() const
{ 
	return ETickableTickType::Always; 
}

TStatId UPCGEditorSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FPCGEditorSubsystemTickFunction, STATGROUP_Tickables);
}

#endif // WITH_EDITOR
