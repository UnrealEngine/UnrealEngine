// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"
#include "RayTracingDynamicGeometryUpdateManagerInterface.h"
#include "RenderGraphDefinitions.h"

#if RHI_RAYTRACING

struct FRayTracingAccelerationStructureSize;
class FRayTracingGeometry;
class FRDGBuilder;
class FRHIBuffer;
class FRHICommandList;

UE_DEPRECATED(5.6, "Use IRayTracingDynamicGeometryUpdateManager instead of FRayTracingSkinnedGeometryUpdateQueue");
class FRayTracingSkinnedGeometryUpdateQueue : public IRayTracingDynamicGeometryUpdateManager
{
	UE_DEPRECATED(5.6, "This function has been deprecated. Use the generic AddGeometryToUpdate instead.")
	void Add(FRayTracingGeometry* InRayTracingGeometry, const FRayTracingAccelerationStructureSize& StructureSize)
	{
		AddGeometryToUpdate(InRayTracingGeometry);
	}

	UE_DEPRECATED(5.6, "This function has been deprecated. Use the generic RemoveGeometryToUpdate instead.")
	void Remove(FRayTracingGeometry* RayTracingGeometry, uint32 EstimatedMemory = 0)
	{
		RemoveGeometryToUpdate(RayTracingGeometry);
	}

	UE_DEPRECATED(5.6, "This function has been deprecated - scratch buffer size is auto computed during AddDynamicGeometryUpdatePass")
	uint32 ComputeScratchBufferSize() const
	{
		return 0;
	}
	
	UE_DEPRECATED(5.5, "This function has been deprecated. Use the version that takes GraphBuilder as input.")
	void Commit(FRHICommandList& RHICmdList, FRHIBuffer* ScratchBuffer) {}

	UE_DEPRECATED(5.6, "This function has been deprecated because logic is merged with the dynamic geometry manager and is not needed anymore.")
	void Commit(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags = ERDGPassFlags::Compute) {}
};

#endif // RHI_RAYTRACING
