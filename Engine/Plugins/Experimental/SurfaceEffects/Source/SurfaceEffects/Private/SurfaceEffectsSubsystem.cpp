// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SurfaceEffectsSubsystem.h"

#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SurfaceEffectsSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SurfaceEffectsSubsystem)

namespace SurfaceEffectConsoleVariables
{
	int32 bEnabled = 1;
	FAutoConsoleVariableRef CVarEnabled(
	TEXT("SurfaceEffects.Enabled"), bEnabled,
	TEXT("Enables the Surface Effects System.\n")
		TEXT("0: Disabled, 1: Enabled"),
	ECVF_Default);

	bool bAsyncLoadData = true;
	FAutoConsoleVariableRef CVarAsyncLoadData(
	TEXT("SurfaceEffects.AsyncLoadData"), bAsyncLoadData,
	TEXT("Async load the surface effects data table at init instead of a blocking load."),
	ECVF_Default);
} // namespace SurfaceEffectConsoleVariables

void USurfaceEffectsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(USurfaceEffectsSubsystem::Initialize);

	Super::Initialize(Collection);

	const USurfaceEffectsSettings* Settings = GetDefault<USurfaceEffectsSettings>();

	if (Settings && !Settings->SurfaceEffectsDataTable.IsNull())
	{
		// The surface effects data table is streamed asynchronously during subsystem init instead of a
		// blocking LoadObject on the game thread. GetSurface() null-guards the table, so queries
		// before it finishes loading simply return no effect until the next GetSurface call.
		// However this should finish loading way before any gameplay.
		if (SurfaceEffectConsoleVariables::bAsyncLoadData && UAssetManager::IsInitialized())
		{
			const FSoftObjectPath DataTablePath = Settings->SurfaceEffectsDataTable;
			UAssetManager::GetStreamableManager().RequestAsyncLoad(DataTablePath,
				FStreamableDelegate::CreateWeakLambda(this, [this, DataTablePath]()
				{
					SurfaceEffectsData = Cast<UDataTable>(DataTablePath.ResolveObject());
				}));
		}
		else
		{
			SurfaceEffectsData = LoadObject<UDataTable>(nullptr, *Settings->SurfaceEffectsDataTable.ToString(), nullptr, LOAD_None, nullptr);
		}
	}
}

bool USurfaceEffectsSubsystem::IsEnabled()
{
	return SurfaceEffectConsoleVariables::bEnabled != 0;
}
