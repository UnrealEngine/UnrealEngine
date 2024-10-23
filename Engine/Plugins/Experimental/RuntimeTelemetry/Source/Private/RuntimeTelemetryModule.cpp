// Copyright Epic Games, Inc. All Rights Reserved.

#include "RuntimeTelemetryModule.h"
#include "RuntimeTelemetry.h"
#include "StudioTelemetry.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FRuntimeTelemetryModule, RuntimeTelemetry);

void FRuntimeTelemetryModule::StartupModule()
{
#if !UE_BUILD_SHIPPING
	if (FStudioTelemetry::Get().IsSessionRunning())
	{
		// StudioTelemetry session has already started
		FRuntimeTelemetry::Get().StartSession();
	}

	FStudioTelemetry::Get().GetOnStartSession().AddLambda([this]()
		{
			// StudioTelemetry session has just started
			FRuntimeTelemetry::Get().StartSession();
		}
	);
	
	FStudioTelemetry::Get().GetOnEndSession().AddLambda([this]()
		{
			// StudioTelemetry session is about to end
			FRuntimeTelemetry::Get().EndSession();
		}
	);
#endif
}

void FRuntimeTelemetryModule::ShutdownModule()
{
	
}
