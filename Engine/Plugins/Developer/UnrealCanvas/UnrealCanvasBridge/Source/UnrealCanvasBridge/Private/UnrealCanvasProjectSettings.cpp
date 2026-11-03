// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasProjectSettings.h"
#include "UnrealCanvasBridgeModule.h"
#include "Modules/ModuleManager.h"

#if WITH_EDITOR
void UUnrealCanvasProjectSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Switching the project target swaps the --project-config the server was
	// launched with; the registry is locked per process, so restart.
	if (PropertyChangedEvent.Property &&
		PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UUnrealCanvasProjectSettings, ProjectTarget))
	{
		if (FUnrealCanvasBridgeModule* Module = FModuleManager::GetModulePtr<FUnrealCanvasBridgeModule>("UnrealCanvasBridge"))
		{
			Module->RestartServer();
		}
	}
}
#endif
