// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataDrivenConsoleVariablesRuntimeSubsystem.h"

#include "DataConsoleVariableRegistrar.h"

bool UDataDrivenConsoleVariablesRuntimeSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !GIsEditor;
}

void UDataDrivenConsoleVariablesRuntimeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AssetListener.Start();
}

void UDataDrivenConsoleVariablesRuntimeSubsystem::Deinitialize()
{
	AssetListener.Stop();

	GDataConsoleVariableRegistrar.UnregisterAll();

	Super::Deinitialize();
}
