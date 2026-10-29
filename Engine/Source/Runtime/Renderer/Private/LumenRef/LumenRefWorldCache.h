// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "RenderGraphFwd.h"

class FViewInfo;
class FRHIRayTracingShader;
class FLumenRefViewContext;

namespace LumenRefWorldCache
{
	bool IsEnabled(const FViewInfo& View);
	bool IsDebugEnabled(const FViewInfo& View);

	void PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
	void PrepareHardwareRayTracingLumenMaterial(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	void InitFrameTemporaries(
		FRDGBuilder& GraphBuilder,
		FViewInfo& View,
		FLumenRefViewContext& ViewContext,
		ERDGPassFlags ComputePassFlags);

	void Update(
		FRDGBuilder& GraphBuilder,
		FViewInfo& View,
		FLumenRefViewContext& ViewContext,
		ERDGPassFlags ComputePassFlags);
}