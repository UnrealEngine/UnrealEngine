// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightSceneProxy.h"

/**
 * One light's in-place colour and brightness update, built by the Mass light builder (FMassLocalLightProxyBuilder::TryBuildRadianceUpdate).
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
