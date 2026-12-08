// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/CompositeShadowReflectionCatcherComponent.h"
#include "ShowFlags/LightingShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"

#include "CompositeRenderTargetPool.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "Composite"

UCompositeShadowReflectionCatcherComponent::UCompositeShadowReflectionCatcherComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;

	ShowFlags.AsMutable<FCoreShowFlags>().SetAtmosphere(false);
	ShowFlags.AsMutable<FPostProcessShowFlags>().SetGrain(false);
	ShowFlags.AsMutable<FLightingShowFlags>().SetScreenSpaceReflections(false);
}

#undef LOCTEXT_NAMESPACE
