// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/CompositeShadowReflectionCatcherComponent.h"

#include "Engine/TextureRenderTarget2D.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "Composite"

UCompositeShadowReflectionCatcherComponent::UCompositeShadowReflectionCatcherComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;
	CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;

	bUseRayTracingIfEnabled = true;
	bMainViewFamily = true;
	bMainViewResolution = true;
	bMainViewCamera = true;
	// Inherit main view camera post-process settings to match main view DoF for example.
	bInheritMainViewCameraPostProcessSettings = true;

	ShowFlags.SetAtmosphere(false);
	ShowFlags.SetAllowPrimitiveAlphaHoldout(false);
	ShowFlags.SetGrain(false);
	ShowFlags.SetBloom(false);
	ShowFlags.SetEyeAdaptation(false);
	ShowFlags.SetLocalExposure(false);
	ShowFlags.SetPostProcessMaterial(false);
	ShowFlags.SetScreenSpaceReflections(false);
	//Note: This can cause temporal ghosting artifacts on moving shadows, but remains preferable over the otherwise default shadow noise.
	ShowFlags.SetTemporalAA(true);

	PostProcessSettings.bOverride_ReflectionMethod = true;
	PostProcessSettings.ReflectionMethod = EReflectionMethod::Lumen;

	PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
	PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;

	PostProcessSettings.bOverride_LumenFinalGatherScreenTraces = true;
	PostProcessSettings.LumenFinalGatherScreenTraces = false;

	PostProcessSettings.bOverride_LumenReflectionsScreenTraces = true;
	PostProcessSettings.LumenReflectionsScreenTraces = false;

	// While hit lighting is more expensive, it significantly minimizes artifacts & noise. Here we default with higher-quality settings.
	PostProcessSettings.bOverride_LumenRayLightingMode = true;
	PostProcessSettings.LumenRayLightingMode = ELumenRayLightingModeOverride::HitLighting;
}

UTextureRenderTarget2D* UCompositeShadowReflectionCatcherComponent::FindOrCreateRenderTarget(int32 InSizeX, int32 InSizeY)
{
	// TODO: Temporary solution, evaluate alternatives.
	if (!IsValid(TextureTarget))
	{
		const FName RTName = MakeUniqueObjectName(GetTransientPackage(), UTextureRenderTarget2D::StaticClass(), TEXT("ShadowReflectionCatcherRT"));
		TextureTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), RTName, RF_Transient);
		TextureTarget->SizeX = InSizeX;
		TextureTarget->SizeY = InSizeY;
		TextureTarget->RenderTargetFormat = ETextureRenderTargetFormat::RTF_RGBA16f;
		TextureTarget->bForceLinearGamma = true;
		//TextureTarget->bSupportsUAV = true;

		TextureTarget->UpdateResource();
	}

	TextureTarget->ResizeTarget(InSizeX, InSizeY);

	return TextureTarget;
}

#if WITH_EDITOR
void UCompositeShadowReflectionCatcherComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

#undef LOCTEXT_NAMESPACE
