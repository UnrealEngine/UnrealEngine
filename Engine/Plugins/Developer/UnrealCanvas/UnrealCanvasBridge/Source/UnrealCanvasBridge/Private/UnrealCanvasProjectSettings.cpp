// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasProjectSettings.h"
#include "UnrealCanvasBridgeModule.h"
#include "Modules/ModuleManager.h"

#if WITH_EDITOR
void UUnrealCanvasProjectSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Both reach the server only at launch: switching the project target swaps the
	// --project-config (the registry is locked per process), and the server reads
	// its catalogs when it starts. So restart.
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UUnrealCanvasProjectSettings, ProjectTarget)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UUnrealCanvasProjectSettings, ExtensionCatalog))
	{
		if (FUnrealCanvasBridgeModule* Module = FModuleManager::GetModulePtr<FUnrealCanvasBridgeModule>("UnrealCanvasBridge"))
		{
			Module->RestartServer();
		}
	}
}
#endif
