// Copyright Epic Games, Inc. All Rights Reserved.

#include "RuntimeTelemetryModule.h"
#include "RuntimeTelemetry.h"
#include "StudioTelemetry.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FRuntimeTelemetryModule, RuntimeTelemetry);

void FRuntimeTelemetryModule::StartupModule()
{
	if (FStudioTelemetry::Get().IsAvailable())
	{
		FRuntimeTelemetry::Get().StartSession();
	}

	FStudioTelemetry::Get().GetOnStartSession().AddLambda([this]()
		{
			FRuntimeTelemetry::Get().StartSession();
		}
	);
	
	FStudioTelemetry::Get().GetOnEndSession().AddLambda([this]()
		{
			FRuntimeTelemetry::Get().EndSession();
		}
	);
}

void FRuntimeTelemetryModule::ShutdownModule()
{
	
}
