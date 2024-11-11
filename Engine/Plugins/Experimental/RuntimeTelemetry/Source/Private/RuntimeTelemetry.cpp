// Copyright Epic Games, Inc. All Rights Reserved.

#include "RuntimeTelemetry.h"
#include "StudioTelemetry.h"
#include "Misc/CoreDelegates.h"
#include "Containers/Map.h"
#include "HAL/LowLevelMemTracker.h"

#ifdef USE_IOSTOREONDEMAND
#include "IO/IoStoreOnDemand.h"
#endif


FRuntimeTelemetry& FRuntimeTelemetry::Get()
{
	static FRuntimeTelemetry RuntimeTelemetryInstance;
	return RuntimeTelemetryInstance;
}

void FRuntimeTelemetry::RecordEvent_IoStoreOnDemand(const FString& Context)
{
#ifdef USE_IOSTOREONDEMAND	
	using namespace UE::IoStore;

	if (FStudioTelemetry::Get().IsSessionRunning())
	{
		if (FIoStoreOnDemandModule* OnDemandModule = FModuleManager::Get().GetModulePtr<FIoStoreOnDemandModule>("IoStoreOnDemand"))
		{
			// Only record event data if IoStoreOnDemand is enabled
			if (OnDemandModule->IsEnabled())
			{
				const int SchemaVersion = 1;

				TArray<FAnalyticsEventAttribute> Attributes;
				OnDemandModule->ReportAnalytics(Attributes);

				Attributes.Emplace(TEXT("SchemaVersion"), SchemaVersion);
				Attributes.Emplace(TEXT("Context"), Context);

				FStudioTelemetry::Get().RecordEvent("Core.IoStoreOnDemand", Attributes);
				FStudioTelemetry::Get().FlushEvents();
			}
		}
	}
#endif
}

void FRuntimeTelemetry::RecordEvent_LLMSystemMemory(const FString& Context)
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER
	if (FStudioTelemetry::Get().IsSessionRunning())
	{
		TMap<FName, uint64> LLMTrackedMemoryMap;
		FLowLevelMemTracker::Get().GetTrackedTagsNamesWithAmount(LLMTrackedMemoryMap, ELLMTracker::Default, ELLMTagSet::None);

		for (TMap<FName, uint64>::TConstIterator It(LLMTrackedMemoryMap); It; ++It)
		{
			const int SchemaVersion = 1;

			TArray<FAnalyticsEventAttribute> Attributes;

			Attributes.Emplace(TEXT("SchemaVersion"), SchemaVersion);
			Attributes.Emplace(TEXT("Context"), Context);
			Attributes.Emplace(TEXT("Name"), It->Key);
			Attributes.Emplace(TEXT("Size"), It->Value);

			FStudioTelemetry::Get().RecordEvent("Memory.LLM.System", Attributes);
		}
	}
#endif
}

void FRuntimeTelemetry::RecordEvent_LLMAssetClassMemory(const FString& Context)
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER && LLM_ALLOW_ASSETS_TAGS
	if (FStudioTelemetry::Get().IsSessionRunning())
	{
		TMap<FName, uint64> LLMTrackedMemoryMap;
		FLowLevelMemTracker::Get().GetTrackedTagsNamesWithAmount(LLMTrackedMemoryMap, ELLMTracker::Default, ELLMTagSet::AssetClasses);

		for (TMap<FName, uint64>::TConstIterator It(LLMTrackedMemoryMap); It; ++It)
		{
			const int SchemaVersion = 1;

			TArray<FAnalyticsEventAttribute> Attributes;

			Attributes.Emplace(TEXT("SchemaVersion"), SchemaVersion);
			Attributes.Emplace(TEXT("Context"), Context);
			Attributes.Emplace(TEXT("Name"), It->Key);
			Attributes.Emplace(TEXT("Size"), It->Value);

			FStudioTelemetry::Get().RecordEvent("Memory.LLM.AssetClass", Attributes);
		}
	}
#endif
}

void FRuntimeTelemetry::RecordEvent_LLMAssetMemory(const FString& Context)
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER && LLM_ALLOW_ASSETS_TAGS
	if (FStudioTelemetry::Get().IsSessionRunning())
	{
		TMap<FName, uint64> LLMTrackedMemoryMap;
		FLowLevelMemTracker::Get().GetTrackedTagsNamesWithAmount(LLMTrackedMemoryMap, ELLMTracker::Default, ELLMTagSet::Assets);

		for (TMap<FName, uint64>::TConstIterator It(LLMTrackedMemoryMap); It; ++It)
		{
			const int SchemaVersion = 1;

			TArray<FAnalyticsEventAttribute> Attributes;

			Attributes.Emplace(TEXT("SchemaVersion"), SchemaVersion);
			Attributes.Emplace(TEXT("Context"), Context);
			Attributes.Emplace(TEXT("Name"), It->Key);
			Attributes.Emplace(TEXT("Size"), It->Value);

			FStudioTelemetry::Get().RecordEvent("Memory.LLM.Asset", Attributes);
		}
	}
#endif
}

void FRuntimeTelemetry::StartSession()
{
	// Register a call back to intercept the point where the game is shutting down
	FCoreDelegates::OnEnginePreExit.AddLambda([this]()
		{
			RecordEvent_IoStoreOnDemand(TEXT("EnginePreExit"));
			RecordEvent_LLMSystemMemory(TEXT("EnginePreExit"));
			RecordEvent_LLMAssetClassMemory(TEXT("EnginePreExit"));
			RecordEvent_LLMAssetMemory(TEXT("EnginePreExit"));
		}
	);
}

void FRuntimeTelemetry::EndSession()
{
}
