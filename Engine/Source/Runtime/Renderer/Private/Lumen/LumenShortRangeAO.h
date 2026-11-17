// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "RHIDefinitions.h"

enum EPixelFormat : uint8;
class FRHIRayTracingShader;
class FViewInfo;

namespace LumenShortRangeAO
{
	bool ShouldApplyDuringIntegration();
	bool UseBentNormal();
	EPixelFormat GetTextureFormat();
	uint32 GetDownsampleFactor();
	uint32 GetRequestedDownsampleFactor();
	bool UseTemporal();
	float GetTemporalNeighborhoodClampScale();
	float GetFoliageOcclusionStrength();

#if RHI_RAYTRACING
	void PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
#endif
};