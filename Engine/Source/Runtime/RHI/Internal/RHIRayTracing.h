// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIContext.h"
#include "RHIGlobals.h"
#include "RHIResources.h"

namespace UE::RHI::RayTracing
{
	// Whether the RHI reads the vertex and index buffers of a ray tracing geometry after its BLAS is built.
	// Hit shaders read them through the hit group parameters. The inline SBT needs them too: D3D12 reads the hit group parameters
	// and Vulkan keeps the buffer allocations unmovable while setting them up.
	// When false, the buffers can be streamed out after the build and the RHIs don't set up hit group parameters.
	inline bool AreGeometryBuffersRequiredAfterBuild()
	{
		return GRHIGlobals.RayTracing.SupportsShaders || GRHIGlobals.RayTracing.RequiresInlineRayTracingSBT;
	}

	// Whether Dst meets the RHICopyAccelerationStructures requirements of Mode for a copy from Src (see ERHIRayTracingAccelerationStructureCopyMode).
	inline bool IsValidAccelerationStructureCopyDst(ERHIRayTracingAccelerationStructureCopyMode Mode, const FRayTracingGeometryInitializer& Dst, const FRayTracingGeometryInitializer& Src)
	{
		return Mode == ERHIRayTracingAccelerationStructureCopyMode::Clone
			? RHIIsRayTracingGeometryTopologyEquivalent(Dst, Src)
			: RHIIsRayTracingGeometryBindingEquivalent(Dst, Src);
	}
}
