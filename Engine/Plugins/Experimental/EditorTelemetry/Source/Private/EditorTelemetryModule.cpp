// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorTelemetryModule.h"
#include "EditorTelemetry.h"
#include "StudioTelemetry.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FEditorTelemetryModule, EditorTelemetry);

void FEditorTelemetryModule::StartupModule()
{
#if !UE_BUILD_SHIPPING
	if (FStudioTelemetry::Get().IsSessionRunning())
	{
		// StudioTelemetry session has already started
		FEditorTelemetry::Get().StartSession();
	}
		
	FStudioTelemetry::Get().GetOnStartSession().AddLambda([this]()
		{
			// StudioTelemetry session has just started
			FEditorTelemetry::Get().StartSession();
		}
	);
	
	FStudioTelemetry::Get().GetOnEndSession().AddLambda([this]()
		{
			// StudioTelemetry session is about to end
			FEditorTelemetry::Get().EndSession();
		}
	);
#endif
}

void FEditorTelemetryModule::ShutdownModule()
{
	FEditorTelemetry::Get().EndSession();
}
