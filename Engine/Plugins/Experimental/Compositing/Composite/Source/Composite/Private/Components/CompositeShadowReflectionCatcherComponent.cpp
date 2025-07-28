// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/CompositeShadowReflectionCatcherComponent.h"

#include "CompositeRenderTargetPool.h"
#include "CompositeUtilities.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "Composite"

UCompositeShadowReflectionCatcherComponent::UCompositeShadowReflectionCatcherComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	UE::Composite::ConfigureSceneCapture(*this, ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives);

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
}

void UCompositeShadowReflectionCatcherComponent::BeginDestroy()
{
	FCompositeRenderTargetPool::Get().ReleaseTarget(TextureTarget);

	Super::BeginDestroy();
}

#if WITH_EDITOR
void UCompositeShadowReflectionCatcherComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

#undef LOCTEXT_NAMESPACE
