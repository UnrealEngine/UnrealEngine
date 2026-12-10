// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneProxies/DeferredDecalProxy.h"

#include "Components/DecalComponent.h"
#include "Decals/DecalDesc.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "SceneProxies/DecalSceneProxy.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

FDeferredDecalProxy::FDeferredDecalProxy(const UDecalComponent* InComponent)
	: InvFadeDuration(-1.0f)
	, InvFadeInDuration(1.0f)
	, FadeStartDelayNormalized(1.0f)
	, FadeInStartDelayNormalized(0.0f)
	, FadeScreenSize(InComponent->FadeScreenSize)
	, DecalColor(InComponent->DecalColor)
{
	Component = InComponent;
	DecalMaterial = FDecalSceneProxy::GetEffectiveDecalMaterial(InComponent->GetDecalMaterial());
	SetTransformIncludingDecalSize(InComponent->GetTransformIncludingDecalSize(), InComponent->CalcBounds(InComponent->GetComponentTransform()));
	SortOrder = InComponent->SortOrder;

#if WITH_EDITOR
	// We don't want to fade when we're editing, only in Simulate/PIE/Game
	if (!GIsEditor || (InComponent->GetWorld() && InComponent->GetWorld()->IsPlayInEditor()))
#endif
	{
		InitializeFadingParameters(InComponent->GetWorld()->GetTimeSeconds(), InComponent->GetFadeDuration(), InComponent->GetFadeStartDelay(), InComponent->GetFadeInDuration(), InComponent->GetFadeInStartDelay());
	}
}

FDeferredDecalProxy::FDeferredDecalProxy(const USceneComponent* InComponent, UMaterialInterface* InMaterial)
	: InvFadeDuration(-1.0f)
	, InvFadeInDuration(1.0f)
	, FadeStartDelayNormalized(1.0f)
	, FadeInStartDelayNormalized(0.0f)
	, FadeScreenSize(0.1f)
{
	Component = InComponent;
	DecalMaterial = FDecalSceneProxy::GetEffectiveDecalMaterial(InMaterial);

	SetTransformIncludingDecalSize(FTransform::Identity, InComponent->CalcBounds(InComponent->GetComponentTransform()));
	SortOrder = 0;

#if WITH_EDITOR
	// We don't want to fade when we're editing, only in Simulate/PIE/Game
	if (!GIsEditor || (InComponent->GetWorld() && InComponent->GetWorld()->IsPlayInEditor()))
#endif
	{
		InitializeFadingParameters(InComponent->GetWorld()->GetTimeSeconds(), 1.0f, 1.0f, 0.0f, 0.0f);
	}
}

FDeferredDecalProxy::FDeferredDecalProxy(const FDecalDesc& Desc)
	: InvFadeDuration(-1.0f)
	, InvFadeInDuration(1.0f)
	, FadeStartDelayNormalized(1.0f)
	, FadeInStartDelayNormalized(0.0f)
	, FadeScreenSize(Desc.FadeScreenSize)
	, DecalColor(Desc.DecalColor)
{
	Component = Desc.Component;
	DecalMaterial = Desc.DecalMaterial;
	SetTransformIncludingDecalSize(Desc.TransformWithDecalScale, Desc.Bounds);
	SortOrder = Desc.SortOrder;

	// We don't want to fade when we're editing, only in Simulate/PIE/Game
	if (Desc.bShouldFade)
	{
		InitializeFadingParameters(Desc.InitializationWorldTimeSeconds, Desc.FadeDuration, Desc.FadeStartDelay, Desc.FadeInDuration, Desc.FadeInStartDelay);
	}
}

FDeferredDecalProxy::~FDeferredDecalProxy() = default;

void FDeferredDecalProxy::SetTransformIncludingDecalSize(const FTransform& InComponentToWorldIncludingDecalSize, const FBoxSphereBounds& InBounds)
{
	ComponentTrans = InComponentToWorldIncludingDecalSize;
	Bounds = InBounds;
}

void FDeferredDecalProxy::InitializeFadingParameters(float AbsSpawnTime, float FadeDuration, float FadeStartDelay, float FadeInDuration, float FadeInStartDelay)
{
	if (FadeDuration > 0.0f)
	{
		InvFadeDuration = 1.0f / FadeDuration;
		FadeStartDelayNormalized = (AbsSpawnTime + FadeStartDelay + FadeDuration) * InvFadeDuration;
	}
	if (FadeInDuration > 0.0f)
	{
		InvFadeInDuration = 1.0f / FadeInDuration;
		FadeInStartDelayNormalized = (AbsSpawnTime + FadeInStartDelay) * -InvFadeInDuration;
	}
}

bool FDeferredDecalProxy::IsShown(const FSceneView* View) const
{
	return false;
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS
