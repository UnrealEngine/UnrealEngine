// Copyright Epic Games, Inc. All Rights Reserved.

#include "RuntimeTelemetry.h"
#include "StudioTelemetry.h"
#include "Misc/CoreDelegates.h"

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
	if (FStudioTelemetry::IsAvailable())
	{
		const int SchemaVersion = 1;
		using namespace UE::IoStore;

		if (FIoStoreOnDemandModule* OnDemandModule = FModuleManager::Get().GetModulePtr<FIoStoreOnDemandModule>("IoStoreOnDemand"))
		{
			// Only record event data if IoStoreOnDemand is enabled
			if (OnDemandModule->IsEnabled())
			{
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

void FRuntimeTelemetry::StartSession()
{
	// Register a call back to intercept the point where the game is shutting down
	FCoreDelegates::OnEnginePreExit.AddLambda([this]()
		{
			RecordEvent_IoStoreOnDemand(TEXT("EnginePreExit"));
		}
	);
}

void FRuntimeTelemetry::EndSession()
{
}
