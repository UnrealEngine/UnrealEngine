// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightSceneProxy.h"

struct FLightSceneDesc
{
	const FTransform& GetTransform() const
	{
		return Transform;
	}

	FVector4 GetPosition() const
	{
		return FVector4(GetTransform().GetLocation(), 1);
	}

	FLightSceneProxy* GetSceneProxy() const
	{
		return SceneProxy;
	}

	FTransform Transform = FTransform::Identity;
	FLightSceneProxy* SceneProxy = nullptr;
};

/**
 * One light's in-place colour and brightness update, for lights added through FSceneInterface::BatchAddLights.
 * Carries what ULightComponent::UpdateColorAndBrightness reads from the component.
 */
struct FLightSceneColorDesc
{
	FLightSceneProxy* SceneProxy = nullptr;
	/** The component equivalent of ULightComponent::GetColoredLightBrightness. */
	FLinearColor ColoredBrightness = FLinearColor::White;
	float IndirectLightingScale = 1.0f;
	float VolumetricScatteringIntensity = 1.0f;
};
