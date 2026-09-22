// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "SceneCaptureToolset.h"
#include "SceneCaptureToolsetValidation.h"

class FSceneCaptureToolsetModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(USceneCaptureToolset::StaticClass());

		UE::SceneCaptureToolset::ValidateSfgVisualizeFlagNames();
		UToolsetRegistry::EnableCookedRuntimeSupport("SceneCaptureToolset");
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(USceneCaptureToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FSceneCaptureToolsetModule, SceneCaptureToolset)
