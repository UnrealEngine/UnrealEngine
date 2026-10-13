// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheRayTracingGeometry.h"

#if RHI_RAYTRACING

namespace UE::SkinningCache::Private
{
	void FSkinnedRayTracingGeometry::InitResource(FRHICommandListBase& RHICmdList)
	{
		FRenderResource::InitResource(RHICmdList);
	}

	void FSkinnedRayTracingGeometry::InitRHI(FRHICommandListBase& RHICmdList)
	{
		CreateRayTracingGeometry(RHICmdList, ERTAccelerationStructureBuildPriority::Skip);
	}

	FRayTracingGeometryPool::~FRayTracingGeometryPool()
	{
		for (TUniquePtr<FSkinnedRayTracingGeometry>& Geometry : Geometries)
		{
			Geometry->ReleaseResource();
		}
	}

	int32 FRayTracingGeometryPool::Create(
		FRHICommandListBase& RHICmdList,
		const FRayTracingGeometryInitializer& Template,
		FRHIBuffer* VertexBuffer,
		uint32 VertexBufferOffset,
		int32 LODIndex,
		uint32 Slot)
	{
		FRayTracingGeometryInitializer Initializer = Template;
		for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
		{
			Segment.VertexBuffer = VertexBuffer;
			Segment.VertexBufferOffset = VertexBufferOffset;
		}

		static const FName DebugName(TEXT("SkinningCache"));
		Initializer.DebugName = FDebugName(DebugName, int32(Slot));

		TUniquePtr<FSkinnedRayTracingGeometry> Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
		Geometry->LODIndex = int8(LODIndex);
		Geometry->SetInitializer(MoveTemp(Initializer));
		Geometry->InitResource(RHICmdList);
		if (!Geometry->GetRHI())
		{
			Geometry->ReleaseResource();
			return INDEX_NONE;
		}

		Bytes += Geometry->GetSizeInfo().ResultSize;
		return Geometries.Add(MoveTemp(Geometry));
	}

	void FRayTracingGeometryPool::Release(int32 Index)
	{
		Bytes -= Geometries[Index]->GetSizeInfo().ResultSize;
		Geometries[Index]->ReleaseResource();
		Geometries.RemoveAt(Index);
	}
}

#endif
