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

void FRuntimeTelemetry::RecordEvent_MemoryLLM(const FString& Context)
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER
	if (FStudioTelemetry::Get().IsSessionRunning())
	{
		auto RecordLLMMemoryEvent = [](const FString& Context, const FString& TagSet, TMap<FName, uint64>& LLMTrackedMemoryMap)
			{
				for (TMap<FName, uint64>::TConstIterator It(LLMTrackedMemoryMap); It; ++It)
				{
					const int SchemaVersion = 1;

					TArray<FAnalyticsEventAttribute> Attributes;

					Attributes.Emplace(TEXT("SchemaVersion"), SchemaVersion);
					Attributes.Emplace(TEXT("Context"), Context);
					Attributes.Emplace(TEXT("TagSet"), TEXT("None"));
					Attributes.Emplace(TEXT("Name"), It->Key);
					Attributes.Emplace(TEXT("Size"), It->Value);

					FStudioTelemetry::Get().RecordEvent("Core.Memory.LLM", Attributes);
				}
			};

		// None TagSet
		TMap<FName, uint64> LLMTrackedNoneMemory;
		FLowLevelMemTracker::Get().GetTrackedTagsNamesWithAmount(LLMTrackedNoneMemory, ELLMTracker::Default, ELLMTagSet::None);
		RecordLLMMemoryEvent(Context, TEXT("None"), LLMTrackedNoneMemory);
	
		// AssetClasses TagSet
		TMap<FName, uint64> LLMTrackedAssetClassesMemory;
		FLowLevelMemTracker::Get().GetTrackedTagsNamesWithAmount(LLMTrackedAssetClassesMemory, ELLMTracker::Default, ELLMTagSet::AssetClasses);
		RecordLLMMemoryEvent(Context, TEXT("AssetClasses"), LLMTrackedAssetClassesMemory);
		
		// Asset TagSet	
		TMap<FName, uint64> LLMTrackedAssetMemory;
		FLowLevelMemTracker::Get().GetTrackedTagsNamesWithAmount(LLMTrackedAssetMemory, ELLMTracker::Default, ELLMTagSet::Assets);
		RecordLLMMemoryEvent(Context, TEXT("Assets"), LLMTrackedAssetMemory);
	}
#endif
}

void FRuntimeTelemetry::StartSession()
{
	// Register a call back to intercept the point where the game is shutting down
	FCoreDelegates::OnEnginePreExit.AddLambda([this]()
		{
			RecordEvent_IoStoreOnDemand(TEXT("EnginePreExit"));
			RecordEvent_MemoryLLM(TEXT("EnginePreExit"));
		}
	);
}

void FRuntimeTelemetry::EndSession()
{
}
