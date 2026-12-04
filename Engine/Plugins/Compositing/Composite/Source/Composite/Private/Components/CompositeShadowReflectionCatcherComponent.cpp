// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/CompositeShadowReflectionCatcherComponent.h"
#include "ShowFlags/PostProcessShowFlags.h"

#include "CompositeRenderTargetPool.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "Composite"

UCompositeShadowReflectionCatcherComponent::UCompositeShadowReflectionCatcherComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;

	ShowFlags.SetAtmosphere(false);
	ShowFlags.AsMutable<FPostProcessShowFlags>().SetGrain(false);
	ShowFlags.SetScreenSpaceReflections(false);
}

#undef LOCTEXT_NAMESPACE
