// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
