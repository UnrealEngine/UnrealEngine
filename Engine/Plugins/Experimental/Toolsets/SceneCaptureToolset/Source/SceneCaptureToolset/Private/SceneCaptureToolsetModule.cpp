// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"
#include "Recording/EditorViewportRegistry.h"
#include "Recording/SceneCaptureRecorder.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "SceneCaptureToolset.h"
#include "RenderResourceCaptureSubsystem.h"
#include "SceneCaptureToolsetValidation.h"

class FSceneCaptureToolsetModule : public IModuleInterface
{
	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

	virtual void StartupModule() override
	{
		UE::SceneCaptureToolset::Recording::FSceneCaptureRecorder::Get().Initialize();
#if WITH_EDITOR
		if (GIsEditor && !IsRunningCommandlet())
		{
			UE::SceneCaptureToolset::Recording::StartTrackingEditorViewportInteraction();
		}
#endif
		UToolsetRegistry::RegisterToolsetClass(USceneCaptureToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(URenderResourceCaptureSubsystem::StaticClass());

		UE::SceneCaptureToolset::ValidateSfgVisualizeFlagNames();
		UToolsetRegistry::EnableCookedRuntimeSupport("SceneCaptureToolset");
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(URenderResourceCaptureSubsystem::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(USceneCaptureToolset::StaticClass());
#if WITH_EDITOR
		UE::SceneCaptureToolset::Recording::StopTrackingEditorViewportInteraction();
#endif
		UE::SceneCaptureToolset::Recording::FSceneCaptureRecorder::Get().Shutdown();
	}
};

IMPLEMENT_MODULE(FSceneCaptureToolsetModule, SceneCaptureToolset)
