// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatComponent.h"
#include "Modules/ModuleManager.h"

#include "GaussianSplatRenderer.h"

#include "Engine/World.h"
#include "SceneInterface.h"

#define LOCTEXT_NAMESPACE "GaussianSplatsActor"

UGaussianSplatComponent::UGaussianSplatComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, PointScaleFactor(1.0f)
	, OpacityScale(1.0f)
	, bInvertToneCurve(false)
	, InverseToneCurveStrength(1.0f)
	, bInvertExpandGamut(true)
{
}

bool UGaussianSplatComponent::HasValidSplatData() const
{
	return IsValid(Asset) && (Asset->GetNumSplats() > 0);
}

void UGaussianSplatComponent::OnRegister()
{
	Super::OnRegister();

	if (IsTemplate())
	{
		return;
	}

	const UWorld* World = GetWorld();
	if (!World || !World->Scene)
	{
		return;
	}

	const EShaderPlatform Platform = World->Scene->GetShaderPlatform();
	ActiveRenderer = FGaussianSplatRendererRegistry::Get().SelectRenderer(Platform);
	if (ActiveRenderer)
	{
		ActiveRenderer->OnComponentRegistered(this);
	}
}

void UGaussianSplatComponent::OnUnregister()
{
	Super::OnUnregister();

	if (ActiveRenderer)
	{
		ActiveRenderer->OnComponentUnregistered(this);
		ActiveRenderer = nullptr;
	}
}

void UGaussianSplatComponent::RebindRenderer()
{
	if (!IsRegistered())
	{
		return;
	}

	const UWorld* World = GetWorld();
	if (!World || !World->Scene)
	{
		return;
	}

	const EShaderPlatform Platform = World->Scene->GetShaderPlatform();
	IGaussianSplatRenderer* NewRenderer = FGaussianSplatRendererRegistry::Get().SelectRenderer(Platform);

	if (NewRenderer == ActiveRenderer)
	{
		return;
	}

	if (ActiveRenderer)
	{
		ActiveRenderer->OnComponentUnregistered(this);
	}
	ActiveRenderer = NewRenderer;
	if (ActiveRenderer)
	{
		ActiveRenderer->OnComponentRegistered(this);
	}
}

#undef LOCTEXT_NAMESPACE
