// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef __cplusplus
#include "HLSLTypeAliases.h"

namespace UE::HLSL
{
#endif

/**
 * Light view-dependent data
 */
struct FLightViewData
{
	// TODO: pack members to reduce memory overhead/bandwidth
	float3 TranslatedWorldPosition;
	float ColorScale;
	float VolumetricScatteringIntensity;
	uint VirtualShadowMapId;
};

#ifdef __cplusplus
} // namespace
using FLightViewData = UE::HLSL::FLightViewData;
#endif
