// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeUtilities.h"

void UE::Composite::ConfigureSceneCapture(USceneCaptureComponent2D& InComponent, const ESceneCapturePrimitiveRenderMode InPrimitiveRenderMode)
{
	InComponent.PrimitiveRenderMode = InPrimitiveRenderMode;
	InComponent.CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
	InComponent.bUseRayTracingIfEnabled = true;
	InComponent.bMainViewFamily = true;
	InComponent.bMainViewResolution = true;
	InComponent.bMainViewCamera = true;
	// Inherit main view camera post-process settings to match main view DoF for example.
	InComponent.bInheritMainViewCameraPostProcessSettings = true;
	InComponent.bIgnoreScreenPercentage = true;
	InComponent.bConsiderUnrenderedOpaquePixelAsFullyTranslucent = true;
	InComponent.UnlitViewmode = ESceneCaptureUnlitViewmode::CaptureOrCustomRenderPass;

	InComponent.PostProcessSettings.bOverride_ReflectionMethod = true;
	InComponent.PostProcessSettings.ReflectionMethod = EReflectionMethod::Lumen;
	InComponent.PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
	InComponent.PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;
	InComponent.PostProcessSettings.bOverride_LumenFinalGatherScreenTraces = true;
	InComponent.PostProcessSettings.LumenFinalGatherScreenTraces = false;
	InComponent.PostProcessSettings.bOverride_LumenReflectionsScreenTraces = true;
	InComponent.PostProcessSettings.LumenReflectionsScreenTraces = false;
	// While hit lighting is more expensive, it significantly minimizes artifacts & noise. Here we default with higher-quality settings.
	InComponent.PostProcessSettings.bOverride_LumenRayLightingMode = true;
	InComponent.PostProcessSettings.LumenRayLightingMode = ELumenRayLightingModeOverride::HitLighting;
}

